#if BEPINEX
using ifapp.Game.Data;
#else
using Il2Cppifapp.Game.Data;
#endif

namespace InFalsusCustomSongHook;

internal static class NativeSongDataBridge
{
    internal static void ResetSongIdJacketCache(SongData songData)
    {
        songData._Hpb = null;
    }

    internal static void ResetChartIdJacketCache(SongData songData)
    {
        songData._ipb = null;
    }
}
