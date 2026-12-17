#if BEPINEX
extern alias GameDataInterop;
#endif
using HarmonyLib;
#if BEPINEX
using ifapp.Game;
using Selection = GameDataInterop::_l;
#else
using Il2Cppifapp.Game;
using Selection = Il2Cpp_l;
#endif

namespace InFalsusCustomSongHook;

[HarmonyPatch(typeof(PackSelectScene), nameof(PackSelectScene._iC))]
internal static class CustomLibraryReloadPatch {
    [HarmonyPrefix]
    private static void Prefix(PackSelectScene __instance) {
        if (__instance._Cf?.Count > 0) return;
        if (!CustomSongInstaller.IsComplete) CustomSongInstaller.ProbeForReadyData();
        bool arcade = Selection._qI._gOb?._zAb() == true;
        if (arcade) CustomSongRuntime.RefreshLibrary();
        CustomSongInstaller.SetArcadePacks(arcade);
        CustomSongInstaller.ApplyCollectionAssets(__instance.packSelectSceneAssets);
    }
}
