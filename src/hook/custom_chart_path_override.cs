using System;
using HarmonyLib;
#if BEPINEX
using _K;
#else
using Il2Cpp_K;
#endif

namespace InFalsusCustomSongHook;

/// <summary>
/// The streaming mount snapshots its logical-path list during startup.
/// The parser receives the original logical key independently of that lookup.
/// </summary>
[HarmonyPatch(typeof(_FH), nameof(_FH._IwA))]
internal static class CustomChartPathOverride
{
    private static bool _reported;

    [HarmonyPrefix]
    private static void Prefix(ref string __0)
    {
        CustomSongConfig config = CustomSongInstaller.FindActiveSongByChartKey(__0);
        string templateKey = CustomSongInstaller.GetTemplateChartKey(config);
        if (config is null || config.IsCarrierChartOverride || string.IsNullOrWhiteSpace(__0) ||
            string.IsNullOrWhiteSpace(templateKey) ||
            !string.Equals(__0, config.ChartKey, StringComparison.OrdinalIgnoreCase))
            return;

        string customKey = __0;
        __0 = templateKey;
        if (_reported) return;
        _reported = true;
        CustomSongMod.Log.Msg($"[CustomSong] chart path redirected: {customKey} -> {templateKey}");
    }
}
