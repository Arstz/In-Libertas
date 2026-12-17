#if BEPINEX
extern alias GameDataInterop;
#endif
using System;
using HarmonyLib;
#if BEPINEX
using SongCardModel = GameDataInterop::_l._vI;
#else
using SongCardModel = Il2Cpp_l._vI;
#endif
#if BEPINEX
using ifapp.Game.Data;
#else
using Il2Cppifapp.Game.Data;
#endif
#if BEPINEX
using ifapp.Game.Scenes.SongSelect;
#else
using Il2Cppifapp.Game.Scenes.SongSelect;
#endif

namespace InFalsusCustomSongHook;

[HarmonyPatch(typeof(LargeSongCard), nameof(LargeSongCard._vR))]
internal static class CustomSongCardCopyrightPatch
{
    [HarmonyPrefix]
    private static void Prefix(ref SongCardModel __0)
    {
        try
        {
            SongInfo song = __0?._Apb;
            if (song is null || CustomSongInstaller.FindActiveSongByBaseName(song.BaseName) is null)
                return;

            int slot = (byte)__0._bpb switch
            {
                1 => 0,
                2 => 1,
                4 => 2,
                8 => 3,
                _ => -1,
            };
            var charts = song.ChartInfos;
            SongChartInfo chart = slot >= 0 && charts is not null && slot < charts.Length
                ? charts[slot] : null;
            CustomSongConfig config = chart?.Available == true
                ? CustomSongInstaller.FindActiveSongByChartKey(chart.Id + ".spc") : null;
            string copyright = config?.ChartDesigner ?? string.Empty;
            song.Copyright = copyright.Length == 1 ? copyright + "\u200B" : copyright;
            __0._Apb = song;
        }
        catch (Exception exception)
        {
            CustomSongMod.Log.Warning("[CustomSong] song-card copyright refresh failed: " + exception.Message);
        }
    }
}
