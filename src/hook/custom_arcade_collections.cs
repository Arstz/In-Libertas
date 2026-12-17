using System;
using System.Collections.Generic;
using Il2CppInterop.Runtime.InteropTypes.Arrays;
#if BEPINEX
using ifapp.Game;
using ifapp.Game.Data;
using PackStyle = ifapp.Game.Data.PackSelectSceneAssets.SongSelectPackAssets;
#else
using Il2Cppifapp.Game;
using Il2Cppifapp.Game.Data;
using PackStyle = Il2Cppifapp.Game.Data.PackSelectSceneAssets.SongSelectPackAssets;
#endif
using NativeCollections = Il2CppSystem.Collections.Generic;

namespace InFalsusCustomSongHook;

internal static partial class CustomSongInstaller {
    private sealed class LibraryCollection {
        internal LibraryCollection(PackInfo pack, string title, int stylePackId) {
            Pack = pack;
            Title = title;
            StylePackId = stylePackId;
        }

        internal PackInfo Pack { get; }
        internal PackId Id => Pack.Id;
        internal string Title { get; }
        internal int StylePackId { get; }
    }
    private static List<LibraryCollection> _collections = new();
    private static Il2CppReferenceArray<PackInfo> _arcadePacks;
    private static bool _arcadePacksActive;
    private static readonly Dictionary<IntPtr, (PackSelectSceneAssets Assets, Il2CppReferenceArray<PackStyle> Styles)>
        CollectionAssets = new();

    private static LibraryCollection PlanCollection(Il2CppReferenceArray<PackInfo> stockPacks, int index,
        CustomSongCollection config, List<SongId> members) {
        PackId id = new() { Value = checked((ushort)(stockPacks.Length + index)) };
        string styleSlug = string.IsNullOrWhiteSpace(config.StylePackSlug) ? "act-4" : config.StylePackSlug;
        int styleId = -1;
        for (int i = 0; i < stockPacks.Length; i++) {
            PackInfo pack = stockPacks[i];
            if (pack is null) continue;
            if (pack.Id.Value == id.Value || string.Equals(pack.Slug, config.Slug, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException($"Custom collection '{config.Slug}' conflicts with a stock pack.");
            if (string.Equals(pack.Slug, styleSlug, StringComparison.OrdinalIgnoreCase)) styleId = pack.Id.Value;
        }
        if (styleId < 0) {
            CustomSongMod.Log.Warning($"[CustomSong] style pack '{styleSlug}' was not found; using the default card style.");
            styleId = 0;
        }

        Il2CppStructArray<SongId> songIds = new(members.Count);
        for (int i = 0; i < members.Count; i++) songIds[i] = members[i];
        return new LibraryCollection(new PackInfo {
            Id = id,
            Slug = config.Slug,
            SongIds = songIds,
        }, config.Title, styleId);
    }

    private static void InstallCollections(Il2CppReferenceArray<PackInfo> stockPacks, DynamicStringMapping strings,
        List<LibraryCollection> collections) {
        _collections = collections;
        if (collections.Count == 0) return;
        _arcadePacks = new(stockPacks.Length + collections.Count);
        for (int i = 0; i < stockPacks.Length; i++) _arcadePacks[i] = stockPacks[i];
        foreach (LibraryCollection collection in collections) _arcadePacks[collection.Id.Value] = collection.Pack;
        AppendCollectionDisplayMetadata(strings, collections);
    }

    private static void AppendCollectionDisplayMetadata(DynamicStringMapping strings, List<LibraryCollection> collections) {
        foreach (LibraryCollection collection in collections)
            AppendText(strings.packIdTypeMapping, collection.Id, collection.Title, "pack title");
    }

    internal static void SetArcadePacks(bool arcade) {
        lock (Gate) {
            if (_arcadePacks is null || _arcadePacksActive == arcade) return;
            PackData packs = _baseline.Packs;
            packs.PackInfo = arcade ? _arcadePacks : _baseline.PackInfos;
            packs.OnAfterDeserialize();
            if (arcade) {
                foreach (LibraryCollection collection in _collections) {
                    PackId id = collection.Id;
                    packs._ixA(ref id, true);
                }
                CustomSongMod.Log.Msg($"[CustomSong] registered {_collections.Count} Music Play packs: " +
                    string.Join(", ", _collections.ConvertAll(collection => collection.Title)));
            } else {
                ResetCollectionAssets();
            }
            _arcadePacksActive = arcade;
        }
    }

    internal static void AddArcadePackSongIds(NativeCollections.ICollection<SongId> songs) {
        if (!_arcadePacksActive || songs is null) return;
        foreach (ushort id in _libraryChartDifficulties.Keys) {
            SongId song = new() { Value = id };
            if (!songs.Contains(song)) songs.Add(song);
        }
    }

    internal static void AddArcadeSelectableSongs(NativeCollections.List<SongInfo> songs) {
        if (!_arcadePacksActive || songs is null) return;
        HashSet<ushort> included = new();
        for (int i = 0; i < songs.Count; i++) included.Add(songs[i].Id.Value);
        var table = _baseline.Songs.allSongInfo;
        foreach (ushort id in _libraryChartDifficulties.Keys) {
            if (!included.Add(id)) continue;
#if BEPINEX
            NativeValueList.Store(songs, table[id]);
#else
            songs.Add(table[id]);
#endif
        }
    }

    internal static void FilterMusicPlaySource(NativeCollections.List<SongInfo> songs) {
        if (_arcadePacksActive || _collections.Count == 0 || songs is null) return;
        for (int i = songs.Count - 1; i >= 0; i--)
            if (_libraryChartDifficulties.ContainsKey(songs[i].Id.Value)) songs.RemoveAt(i);
    }

    internal static ChartDifficultyFlag GetCollectionDifficulty(PackInfo pack, SongId selected, ChartDifficultyFlag current) {
        if (!_arcadePacksActive || pack is null || pack.Id.Value < _baseline.PackInfos.Length)
            return current;
        byte available = 0;
        foreach (SongId id in pack.SongIds) {
            byte mask = _libraryChartDifficulties[id.Value];
            if (id.Value == selected.Value) {
                available = mask;
                break;
            }
            available |= mask;
        }
        if ((available & (byte)current) != 0 || available == 0) return current;
        return (ChartDifficultyFlag)(available & -available);
    }

    internal static void ApplyCollectionAssets(PackSelectSceneAssets assets) {
        if (!_arcadePacksActive || assets == null || CollectionAssets.ContainsKey(assets.Pointer)) return;
        var stock = assets.packToAssets;
        if (stock is null || stock.Length == 0) return;
        Il2CppReferenceArray<PackStyle> next = new(Math.Max(stock.Length, _arcadePacks.Length));
        for (int i = 0; i < stock.Length; i++) next[i] = stock[i];
        foreach (LibraryCollection collection in _collections) {
            int styleId = collection.StylePackId;
            if (styleId >= stock.Length) styleId = 0;
            int id = collection.Id.Value;
            next[id] = stock[styleId];
            PackStyle style = next[id];
            CustomPackJacketOverride.Apply(style, styleId);
            next[id] = style;
        }
        CollectionAssets.Add(assets.Pointer, (assets, stock));
        assets.packToAssets = next;
    }

    private static void ResetCollectionAssets() {
        foreach (var (assets, styles) in CollectionAssets.Values)
            if (assets != null) assets.packToAssets = styles;
        CollectionAssets.Clear();
    }
}
