using System;
using System.Collections.Generic;
using Il2CppInterop.Runtime.InteropTypes.Arrays;
#if BEPINEX
using ifapp.Game;
#else
using Il2Cppifapp.Game;
#endif
#if BEPINEX
using ifapp.Game.Common;
#else
using Il2Cppifapp.Game.Common;
#endif
#if BEPINEX
using ifapp.Game.Data;
#else
using Il2Cppifapp.Game.Data;
#endif

namespace InFalsusCustomSongHook;

internal static partial class CustomSongInstaller {
    private static CustomLibrarySnapshot _baseline;
    private static bool _reloading;

    internal static void ReloadLibrary(CustomSongConfig config, Func<bool> contentsCurrent) {
        lock (Gate) {
            if (_installing) throw new InvalidOperationException("The song library is still being installed.");
            SongData songs = _baseline?.Songs ?? FindLoadedObject<SongData>();
            PackData packs = _baseline?.Packs ?? FindLoadedObject<PackData>();
            DynamicStringMapping strings = _baseline?.Strings ?? FindLoadedObject<DynamicStringMapping>();
            if (songs is null || packs is null || strings is null)
                throw new InvalidOperationException("The game's song library is unavailable.");
            var payloads = CustomChartOverride.PrepareLibrary(config);
            if (!contentsCurrent()) throw new InvalidOperationException("The chart library changed during payload preparation.");
            CustomSongAudioOverride.Dispose();
            _baseline ??= new CustomLibrarySnapshot(songs, packs, strings);
            CustomLibrarySnapshot previous = new(songs, packs, strings);
            LibraryState state = new();
            using var jackets = CustomJacketOverride.BeginReload();
            _installing = true;
            _reloading = true;
            try {
                ClearLibraryLookups();
                _baseline.Restore();
                InstallLibrary(songs, packs, strings, config);
                if (!contentsCurrent()) throw new InvalidOperationException("The chart library changed during installation.");
                ActiveConfig = config.Collections.Length == 0 ? null : config;
                _complete = true;
                CustomChartOverride.CommitLibrary(payloads);
                jackets.Commit();
            } catch {
                ClearLibraryLookups();
                previous.Restore();
                previous.Rebuild();
                state.Restore();
                throw;
            } finally {
                _installing = false;
                _reloading = false;
            }
            ResetCollectionAssets();
            CustomPackJacketOverride.Dispose();
        }
    }

    internal static void RestoreLibrary() {
        lock (Gate) {
            _installing = true;
            try {
                ClearLibraryLookups();
                if (_baseline is not null) {
                    _baseline.Restore();
                    _baseline.Rebuild();
                }
                ResetCollectionAssets();
                CustomPackJacketOverride.Dispose();
                _baseline = null;
                _complete = false;
            } finally {
                _installing = false;
            }
        }
    }

    private static void ClearLibraryLookups() {
        LibrarySongsByChartKey.Clear();
        LibrarySongsByBaseName.Clear();
        LibrarySongIdsByChartKey.Clear();
        LibraryTemplateBaseNames.Clear();
        LibraryTemplateKeys.Clear();
        ActiveConfig = null;
        _libraryInstalled = false;
        _libraryChartDifficulties = new();
        _collections = new();
        _arcadePacks = null;
        _arcadePacksActive = false;
    }

    private sealed class LibraryState {
        private readonly CustomSongConfig m_config = ActiveConfig;
        private readonly bool m_installed = _libraryInstalled;
        private readonly bool m_complete = _complete;
        private readonly Dictionary<ushort, byte> m_chartDifficulties = _libraryChartDifficulties;
        private readonly List<LibraryCollection> m_collections = _collections;
        private readonly Il2CppReferenceArray<PackInfo> m_arcadePacks = _arcadePacks;
        private readonly bool m_arcadePacksActive = _arcadePacksActive;
        private readonly Dictionary<string, CustomSongConfig> m_charts = new(LibrarySongsByChartKey, StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string, CustomSongConfig> m_songs = new(LibrarySongsByBaseName, StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string, SongId> m_ids = new(LibrarySongIdsByChartKey, StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string, string> m_templates = new(LibraryTemplateBaseNames, StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string, string> m_keys = new(LibraryTemplateKeys, StringComparer.OrdinalIgnoreCase);

        internal void Restore() {
            Copy(m_charts, LibrarySongsByChartKey);
            Copy(m_songs, LibrarySongsByBaseName);
            Copy(m_ids, LibrarySongIdsByChartKey);
            Copy(m_templates, LibraryTemplateBaseNames);
            Copy(m_keys, LibraryTemplateKeys);
            ActiveConfig = m_config;
            _libraryInstalled = m_installed;
            _complete = m_complete;
            _libraryChartDifficulties = m_chartDifficulties;
            _collections = m_collections;
            _arcadePacks = m_arcadePacks;
            _arcadePacksActive = m_arcadePacksActive;
        }

        private static void Copy<T>(Dictionary<string, T> source, Dictionary<string, T> target) {
            target.Clear();
            foreach (var entry in source) target.Add(entry.Key, entry.Value);
        }
    }
}
