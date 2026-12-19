using System;
using HarmonyLib;
#if BEPINEX
using _d;
using _k;
using ifapp.Game;
using ifapp.Game.Scenes;
#else
using Il2Cpp_d;
using Il2Cpp_k;
using Il2Cppifapp.Game;
using Il2Cppifapp.Game.Scenes;
#endif

namespace InFalsusCustomSongHook;

internal static class ChartEndClockPatch {
    private const double kPrerollSeconds = 3;
    private const double kTailReportMs = 3000;
    [ThreadStatic] private static _lD m_updating;
    private static IntPtr m_reportedEncounter;
    private static bool m_reportedRecovery;
    private static bool m_reportedError;

    internal static void Install(HarmonyLib.Harmony harmony) {
        try {
            var update = AccessTools.DeclaredMethod(typeof(_lD), nameof(_lD._HY));
            var clock = AccessTools.DeclaredMethod(typeof(_lD), nameof(_lD._JY));
            if (update is null || clock is null)
                throw new MissingMethodException("The gameplay update or chart clock method is unavailable.");

            harmony.Patch(clock, postfix: new HarmonyMethod(typeof(ChartEndClockPatch), nameof(RecoverClock)));
            harmony.Patch(update,
                prefix: new HarmonyMethod(typeof(ChartEndClockPatch), nameof(BeginUpdate)),
                finalizer: new HarmonyMethod(typeof(ChartEndClockPatch), nameof(EndUpdate)));
            CustomSongRuntime.Log.Msg("[ChartEnd] installed chart completion clock recovery.");
        } catch (Exception exception) {
            CustomSongRuntime.Log.Warning("[ChartEnd] could not install chart completion clock recovery: " + exception);
        }
    }

    internal static void Reset() {
        m_updating = null;
        m_reportedEncounter = IntPtr.Zero;
        m_reportedError = false;
    }

    private static void BeginUpdate(_lD __instance, out _lD __state) {
        __state = m_updating;
        m_updating = __instance;
    }

    private static void EndUpdate(_lD __state) => m_updating = __state;

    private static void RecoverClock(_eh __0, GameScene._xb __1, double __2, _HD __3, ref double __result) {
        if (m_updating is not _lD gameplay || __1 != GameScene._xb._Jm) return;
        if (__result != __2 - kPrerollSeconds) {
            m_reportedEncounter = IntPtr.Zero;
            return;
        }

        try {
            if ((int)_lD._QeA != 2 || (int)_lD._reA != 2 || __0 is null || __3 is null) return;
            double lastJudgementSeconds = gameplay._AEA;
            if (!double.IsFinite(lastJudgementSeconds) || lastJudgementSeconds < 0) return;

            var sound = __0._IEb?._PFb;
            if (sound is null || sound._Yeb != IntPtr.Zero || sound._Zeb != IntPtr.Zero) return;

            var encounter = gameplay._yeA;
            var chart = LogicalNotePlayer._de;
            if (encounter is null || chart is null || encounter._PMb <= 0) return;
            int total = encounter._PMb;
            int processed = encounter._qMb;
            if (processed < total && chart._Je - lastJudgementSeconds * 1000 > kTailReportMs) return;

            bool running = __0._KEb._OEb == _eh._Eh._oEb;
            double continuedSeconds = running ? __0._eUA() + __2 : double.NaN;
            if (processed >= total && double.IsFinite(continuedSeconds) &&
                __3._Kmb(continuedSeconds, out double overriddenSeconds))
                continuedSeconds = overriddenSeconds;

            bool recovered = processed >= total && double.IsFinite(continuedSeconds) &&
                continuedSeconds >= lastJudgementSeconds;
            double nativeSeconds = __result;
            if (recovered) __result = continuedSeconds;

            if (m_reportedEncounter == encounter.Pointer && m_reportedRecovery == recovered) return;
            m_reportedEncounter = encounter.Pointer;
            m_reportedRecovery = recovered;
            string status = recovered ? "tail-clock-recovered" : "tail-clock-unavailable";
            string clocks = FormattableString.Invariant(
                $"nativeMs={nativeSeconds * 1000:F3} judgementMs={lastJudgementSeconds * 1000:F3} playbackMs={continuedSeconds * 1000:F3}");
            CustomSongRuntime.Log.Msg($"[ChartEnd] {status} chart={chart._ie} {clocks} " +
                FormattableString.Invariant($"endMs={chart._ke:F3} processed={processed}/{total} clockRunning={running}"));
        } catch (Exception exception) {
            if (m_reportedError) return;
            m_reportedError = true;
            CustomSongRuntime.Log.Warning("[ChartEnd] chart completion clock recovery failed: " + exception);
        }
    }
}
