#if BEPINEX
extern alias GameDataInterop;
#endif
using HarmonyLib;
#if BEPINEX
using ifapp.Game;
using ifapp.Game.Data;
using ifapp.Game.Scenes;
using Selection = GameDataInterop::_l;
#else
using Il2Cppifapp.Game;
using Il2Cppifapp.Game.Data;
using Il2Cppifapp.Game.Scenes;
using Selection = Il2Cpp_l;
#endif
using NativeCollections = Il2CppSystem.Collections.Generic;

namespace InFalsusCustomSongHook;

[HarmonyPatch(typeof(Selection._qI), nameof(Selection._qI._ZAb))]
internal static class CustomArcadeModePatch {
    private static void Postfix(bool __0) => CustomSongInstaller.SetArcadePacks(__0);
}

[HarmonyPatch(typeof(PackSelectButtonContainer), nameof(PackSelectButtonContainer.Start))]
internal static class CustomSongSelectPackAssetsPatch {
    private static void Prefix(PackSelectButtonContainer __instance) =>
        CustomSongInstaller.ApplyCollectionAssets(__instance.packSelectSceneAssets);
}

[HarmonyPatch(typeof(Selection._qI), nameof(Selection._qI._Vbb))]
internal static class CustomPackMembershipPatch {
    private static void Postfix(NativeCollections.ICollection<SongId> __0) =>
        CustomSongInstaller.AddArcadePackSongIds(__0);
}

[HarmonyPatch(typeof(Selection._qI), nameof(Selection._qI._ABb))]
internal static class CustomMusicPlayEligibilityPatch {
    private static void Postfix(NativeCollections.List<SongInfo> __0) =>
        CustomSongInstaller.AddArcadeSelectableSongs(__0);
}

[HarmonyPatch(typeof(Selection._qI), nameof(Selection._qI._BBb))]
internal static class CustomMusicPlaySourcePatch {
    private static void Postfix(NativeCollections.List<SongInfo> __0) =>
        CustomSongInstaller.FilterMusicPlaySource(__0);
}

[HarmonyPatch(typeof(SongSelectScene), nameof(SongSelectScene._BM))]
internal static class CustomMusicPlayDifficultyPatch {
    private static void Prefix(SongSelectScene __instance, Selection._KI __0) {
        if (__0 is null) return;
        ChartDifficultyFlag current = __instance._iq;
        ChartDifficultyFlag chart = CustomSongInstaller.GetCollectionDifficulty(__0._a, __instance._Hq, current);
        if (chart == current) return;
        __instance._iq = chart;
        Selection._qI._gOb._Hbb(chart);
        __instance.songSelectPlayButton?._FJ(chart);
    }
}
