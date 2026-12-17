using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using Il2CppInterop.Runtime.InteropTypes;
using Il2CppInterop.Runtime.InteropTypes.Arrays;
#if BEPINEX
using ifapp.Game.Data;
#else
using Il2Cppifapp.Game.Data;
#endif
using UnityEngine;
using UnityEngine.AddressableAssets;

namespace InFalsusCustomSongHook;

internal static class CustomJacketOverride
{
    private static readonly object Gate = new();
    private static readonly Dictionary<string, RuntimeJacketPair> JacketsByPayload = new(StringComparer.OrdinalIgnoreCase);
    private static readonly List<DeferredJacketRecord> DeferredRecords = new();

    internal static ReloadSession BeginReload() => new();

    internal sealed class ReloadSession : IDisposable {
        private readonly Dictionary<string, RuntimeJacketPair> m_previous;
        private readonly List<DeferredJacketRecord> m_deferred;
        private bool m_committed;

        internal ReloadSession() {
            lock (Gate) {
                m_previous = new(JacketsByPayload, StringComparer.OrdinalIgnoreCase);
                m_deferred = new(DeferredRecords);
                JacketsByPayload.Clear();
                DeferredRecords.Clear();
            }
        }

        internal void Commit() => m_committed = true;

        public void Dispose() {
            lock (Gate) {
                if (m_committed) {
                    foreach (RuntimeJacketPair pair in m_previous.Values) ReleasePair(pair);
                } else {
                    foreach (RuntimeJacketPair pair in JacketsByPayload.Values) ReleasePair(pair);
                    JacketsByPayload.Clear();
                    foreach (var pair in m_previous) JacketsByPayload.Add(pair.Key, pair.Value);
                    DeferredRecords.Clear();
                    DeferredRecords.AddRange(m_deferred);
                }
            }
        }
    }

    private static void ReleasePair(RuntimeJacketPair pair) {
        bool materialsReleased = NativeJacketResolverOverride.ReleaseAssets(pair.Large.Material, pair.Small.Material);
        bool texturesReleased = NativeJacketResolverOverride.ReleaseAssets(pair.Large.Texture, pair.Small.Texture);
        if (materialsReleased && texturesReleased) pair.Dispose();
    }

    internal static bool ApplySelectorReferences(SongJacketEntry entry, CustomSongConfig config)
    {
        if (entry is null || config is null || !config.EnableLoosePngJackets) return false;
        return TryApply(entry.JacketLargeMaterial, entry.JacketSmallMaterial, config,
            (large, small) => { entry.JacketLargeMaterial = large; entry.JacketSmallMaterial = small; },
            (large, small) => { entry.JacketLargeTexture = large; entry.JacketSmallTexture = small; });
    }

    internal static bool ApplyChartReferences(SongDataChartJacketEntry entry, CustomSongConfig config)
    {
        if (entry is null || config is null || !config.EnableLoosePngJackets) return false;
        return TryApply(entry.JacketLargeMaterial, entry.JacketSmallMaterial, config,
            (large, small) => { entry.JacketLargeMaterial = large; entry.JacketSmallMaterial = small; },
            (large, small) => { entry.JacketLargeTexture = large; entry.JacketSmallTexture = small; });
    }

    internal static void QueueSelector(SongData songData, SongId songId, CustomSongConfig config) =>
        Queue(new DeferredJacketRecord(songData, songId, null, config));

    internal static void QueueChart(SongData songData, string chartId, CustomSongConfig config) =>
        Queue(new DeferredJacketRecord(songData, default, chartId, config));

    internal static void Tick()
    {
        lock (Gate)
        {
            for (int index = DeferredRecords.Count - 1; index >= 0; index--)
            {
                DeferredJacketRecord record = DeferredRecords[index];
                if (TryFinalize(record)) DeferredRecords.RemoveAt(index);
            }
        }
    }

    internal static void Dispose()
    {
        lock (Gate)
        {
            NativeJacketResolverOverride.Dispose();
            foreach (RuntimeJacketPair pair in JacketsByPayload.Values) pair.Dispose();
            JacketsByPayload.Clear();
            DeferredRecords.Clear();
        }
    }

    private static bool TryApply(
        AssetReferenceT<Material> templateLarge,
        AssetReferenceT<Material> templateSmall,
        CustomSongConfig config,
        Action<AssetReferenceT<Material>, AssetReferenceT<Material>> applyMaterials,
        Action<AssetReferenceT<Texture2D>, AssetReferenceT<Texture2D>> applyTextures)
    {
        lock (Gate)
        {
            string identity = config.JacketLargePath + "\n" + config.JacketSmallPath;
            if (!JacketsByPayload.TryGetValue(identity, out RuntimeJacketPair pair))
            {
                if (!TryLoadTemplateMaterial(templateLarge, "large", out Material templateLargeMaterial) ||
                    !TryLoadTemplateMaterial(templateSmall, "small", out Material templateSmallMaterial))
                    return false;
                RuntimeJacket large = LoadMaterial(templateLargeMaterial, config.JacketLargePath);
                try {
                    pair = new RuntimeJacketPair(large, LoadMaterial(templateSmallMaterial, config.JacketSmallPath));
                } catch {
                    large.Dispose();
                    throw;
                }
                JacketsByPayload.Add(identity, pair);
            }

            if (!NativeJacketResolverOverride.TryConfigure(pair.Large.Material, pair.Small.Material,
                out AssetReferenceT<Material> largeMarker, out AssetReferenceT<Material> smallMarker))
                return false;
            applyMaterials(largeMarker, smallMarker);
            if (NativeJacketResolverOverride.TryConfigure(pair.Large.Texture, pair.Small.Texture,
                out AssetReferenceT<Texture2D> largeTextureMarker, out AssetReferenceT<Texture2D> smallTextureMarker))
                applyTextures(largeTextureMarker, smallTextureMarker);
            return true;
        }
    }

    private static bool TryLoadTemplateMaterial(AssetReferenceT<Material> reference, string label, out Material material)
    {
        material = null;
        if (reference is null) throw new InvalidOperationException("The template " + label + " jacket reference is null.");
        var cachedOperation = reference.OperationHandle;
        object operation = cachedOperation;
        if (!cachedOperation.IsValid())
        {
            MethodInfo load = null;
            foreach (MethodInfo candidate in reference.GetType().GetMethods(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic))
            {
                if (candidate.Name == "LoadAssetAsync" && candidate.GetParameters().Length == 0)
                {
                    load = candidate;
                    break;
                }
            }
            if (load is null) throw new MissingMethodException(reference.GetType().FullName, "LoadAssetAsync");
            operation = load.Invoke(reference, null)
                ?? throw new InvalidOperationException("The template " + label + " jacket load returned null.");
        }
        MethodInfo wait = operation.GetType().GetMethod("WaitForCompletion", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic);
        object result = wait?.Invoke(operation, null);
        Material resolved = result as Material ?? (result as Il2CppObjectBase)?.TryCast<Material>();
        if (resolved is not null && resolved.Pointer != IntPtr.Zero)
        {
            material = resolved;
            return true;
        }
        if (result is null) return false;
        throw new InvalidOperationException("The template " + label + " jacket load returned " + result.GetType().FullName + ", not Material.");
    }

    private static void Queue(DeferredJacketRecord record)
    {
        lock (Gate)
        {
            foreach (DeferredJacketRecord existing in DeferredRecords)
                if (existing.Matches(record)) return;
            DeferredRecords.Add(record);
        }
    }

    private static bool TryFinalize(DeferredJacketRecord record)
    {
        if (record.SongData is null || record.SongData.Pointer == IntPtr.Zero) return true;
        if (record.IsSelector)
        {
            Il2CppReferenceArray<SongJacketEntry> entries = record.SongData.songIdJacketMaterials;
            for (int index = 0; index < entries.Length; index++)
            {
                SongJacketEntry entry = entries[index];
                if (entry is null || entry.SongId.Value != record.SongId.Value) continue;
                if (!ApplySelectorReferences(entry, record.Config)) return false;
                entries[index] = entry;
                NativeSongDataBridge.ResetSongIdJacketCache(record.SongData);
                record.SongData._ccb();
                return true;
            }
            return true;
        }

        Il2CppReferenceArray<SongDataChartJacketEntry> chartEntries = record.SongData.chartIdJacketMaterials;
        for (int index = 0; index < chartEntries.Length; index++)
        {
            SongDataChartJacketEntry entry = chartEntries[index];
            if (entry is null || !string.Equals(entry.ChartId, record.ChartId, StringComparison.OrdinalIgnoreCase)) continue;
            if (!ApplyChartReferences(entry, record.Config)) return false;
            chartEntries[index] = entry;
            NativeSongDataBridge.ResetChartIdJacketCache(record.SongData);
            record.SongData._ccb();
            return true;
        }
        return true;
    }

    private static RuntimeJacket LoadMaterial(Material template, string jacketPath)
    {
        if (template is null || template.Pointer == IntPtr.Zero)
            throw new InvalidOperationException("The template jacket material is unavailable.");
        if (string.IsNullOrWhiteSpace(jacketPath) || !File.Exists(jacketPath))
            throw new FileNotFoundException("Loose jacket is unavailable.", jacketPath);

        DecodedJacket image = JacketCodec.Decode(File.ReadAllBytes(jacketPath));
        Texture2D texture = new(image.Width, image.Height, TextureFormat.RGBA32, false);
        try
        {
            unsafe
            {
                fixed (byte* bytes = image.RgbaBottomUp)
                    texture.LoadRawTextureData((IntPtr)bytes, image.RgbaBottomUp.Length);
            }
            texture.Apply(false, true);
            Material material = new(template);
            material.SetTexture("_MainTex", texture);
            return new RuntimeJacket(material, texture);
        }
        catch
        {
            UnityEngine.Object.Destroy(texture);
            throw;
        }
    }

    private sealed class RuntimeJacket
    {
        internal RuntimeJacket(Material material, Texture2D texture) { Material = material; Texture = texture; }
        internal Material Material { get; }
        internal Texture2D Texture { get; }
        internal void Dispose()
        {
            if (Material is not null) UnityEngine.Object.Destroy(Material);
            if (Texture is not null) UnityEngine.Object.Destroy(Texture);
        }
    }

    private sealed class RuntimeJacketPair
    {
        internal RuntimeJacketPair(RuntimeJacket large, RuntimeJacket small) { Large = large; Small = small; }
        internal RuntimeJacket Large { get; }
        internal RuntimeJacket Small { get; }
        internal void Dispose()
        {
            Large?.Dispose();
            Small?.Dispose();
        }
    }

    private sealed class DeferredJacketRecord
    {
        internal DeferredJacketRecord(SongData songData, SongId songId, string chartId, CustomSongConfig config)
        {
            SongData = songData;
            SongId = songId;
            ChartId = chartId;
            Config = config;
        }

        internal SongData SongData { get; }
        internal SongId SongId { get; }
        internal string ChartId { get; }
        internal CustomSongConfig Config { get; }
        internal bool IsSelector => ChartId is null;
        internal bool Matches(DeferredJacketRecord other) =>
            SongData.Pointer == other.SongData.Pointer &&
            IsSelector == other.IsSelector &&
            (IsSelector ? SongId.Value == other.SongId.Value : string.Equals(ChartId, other.ChartId, StringComparison.OrdinalIgnoreCase));
    }
}
