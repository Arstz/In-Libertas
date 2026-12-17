#if BEPINEX
extern alias GameDataInterop;
#endif
using System;
using System.Runtime.InteropServices;
using Il2CppInterop.Runtime.Injection;
using Il2CppInterop.Runtime.Startup;
#if BEPINEX
using ifapp.Game.Data;
using Selection = GameDataInterop::_l;
#else
using Il2Cppifapp.Game.Data;
using Selection = Il2Cpp_l;
#endif

namespace InFalsusCustomSongHook;

internal static class CustomChartEligibilityOverride {
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate byte ChartEligibility(IntPtr player, IntPtr data, IntPtr song,
        byte difficulty, byte checks, IntPtr methodInfo);

    private static readonly ChartEligibility m_callback = GetEligibility;
    private static IDetour m_detour;
    private static ChartEligibility m_original;
    private static int m_songIdOffset;

    internal static void Install() {
        if (m_detour is not null) return;
        IDetour detour = null;
        try {
            IntPtr target = NativeMethodLookup.ResolveChartEligibility(out m_songIdOffset);
            detour = Il2CppInteropRuntime.Instance.DetourProvider.Create(target, m_callback);
            m_original = detour.GenerateTrampoline<ChartEligibility>();
            detour.Apply();
            m_detour = detour;
            CustomSongMod.Log.Msg("[CustomSong] installed native chart eligibility override.");
        } catch (Exception exception) {
            detour?.Dispose();
            CustomSongMod.Log.Error("[CustomSong] chart eligibility override installation failed: " + exception);
        }
    }

    private static byte GetEligibility(IntPtr player, IntPtr data, IntPtr song,
        byte difficulty, byte checks, IntPtr methodInfo) {
        if (song != IntPtr.Zero) {
            ushort songId = unchecked((ushort)Marshal.ReadInt16(song, m_songIdOffset));
            if (CustomSongInstaller.TryGetLibraryChartEligibility(songId, difficulty, out bool playable))
                return playable ? (byte)Selection._ei._sJb : (byte)0;
        }
        return m_original(player, data, song, difficulty, checks, methodInfo);
    }

    internal static void Dispose() {
        m_detour?.Dispose();
        m_detour = null;
    }
}
