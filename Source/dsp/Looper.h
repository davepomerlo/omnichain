// OmniChain - Looper: settings, commands and read-outs shared by the DSP, the processor and the UI
#pragma once
#include "Effects.h"

namespace oc
{
namespace loop
{
constexpr int kTracks = 4;
constexpr int kPageBits = 12, kPage = 1 << kPageBits;   // memory is handed out in pages of 4096 frames
constexpr int kBins = 48;                               // waveform overview points per track
constexpr double kMemoryBytes = 192.0 * 1024.0 * 1024.0; // shared by all four tracks and their undo layers
constexpr double kMaxMinutes = 12.0;

// Settings (the slot's "ext" values). The processor keeps them with the project, not in presets.
// 0 is always the default, so a looper without saved settings behaves sensibly.
enum Opt
{
    OptSync = 0,    // 0 tracks 2-4 follow the first loop (start on its downbeat, whole multiples of its length), 1 free
    OptQuant,       // 0 off, 1 beat, 2 bar, 3 loop (the first loop's downbeat)
    OptTransport,   // 0 ignore the DAW, 1 follow its play / stop and stay locked to its bars
    OptAfterRec,    // after closing a loop: 0 play, 1 overdub, 2 play and select the next track
    OptDubMode,     // 0 overdub (add), 1 replace (punch in: the old take is muted while you play over it)
    OptStartMode,   // 0 instant, 1 fade in, 2 tape start
    OptStopMode,    // 0 instant, 1 fade out, 2 tape stop, 3 at the end of the loop
    OptFadeSec,     // fade / tape time in seconds (0 = 2 s)
    OptGlide,       // 0 speed changes jump, 1 they glide like tape
    OptPlayMode,    // 0 multi (tracks play together), 1 single (starting a track stops the others: song parts)
    OptTempo,       // 0 off, 1 the first loop sets the app's tempo (standalone app; done by the processor)
    OptTrack0 = 16,
    kTrackOpts = 8,
    kNumOpts = OptTrack0 + kTracks * kTrackOpts
};
enum TrackOpt { TLevel = 0 /* dB */, TPan /* -1..1 */, TMute, TReverse, TSpeed /* octaves: -2..1 */, TOneShot };
inline int trackOpt (int track, int which) { return OptTrack0 + track * kTrackOpts + which; }

// Commands: code | (track + 1) << 8. Track bits 0 = the selected track.
enum Cmd
{
    CmdPress = 1,   // footswitch: as CmdMain, a double tap stops every track
    CmdStop, CmdPlay,
    CmdUndo,        // undo the newest layer (redo if there is nothing to undo)
    CmdClear, CmdRec, CmdDub,
    CmdMain,        // the big button: record / close / overdub / play
    CmdRedo, CmdDouble, CmdHalve,
    CmdStopAll, CmdPlayAll, CmdClearAll,
    CmdPlayStop,    // play or stop the track
    CmdRetrigger,   // back to the start of the loop
    CmdAllToggle,   // stop all if anything plays, else play all
    CmdSelect,      // make the track the selected one
    CmdNext, CmdPrev,
    CmdHoldUndo     // footswitch held: undo, and after 3 s clear
};
inline int command (int code, int track = -1) { return code | ((track + 1) << 8); }

enum State { Empty = 0, Armed, Recording, Playing, Overdubbing, Stopped };
enum Pending { PendNone = 0, PendRec, PendClose, PendPlay, PendStop, PendDub };

// Read-outs (Effect::statusX)
enum Status
{
    StSelected = 0, StMemUsed, StMemFull, StMaster, StMemSeconds, StBeatsPerBar,
    StTrack0 = 8, kTrackStatus = 10,
    StBins = StTrack0 + kTracks * kTrackStatus,
    kNumStatus = StBins + kTracks * kBins
};
enum TrackStatus { TsState = 0, TsLen /* s */, TsPos /* 0..1 */, TsUndo, TsRedo, TsPending, TsWait /* s */, TsMeter, TsBeats, TsFlags };
enum TrackFlags { FlagSynced = 1, FlagLocked = 2, FlagStopping = 4, FlagBusy = 8, FlagReplace = 16 };
inline int trackStatus (int track, int which) { return StTrack0 + track * kTrackStatus + which; }
static_assert (kNumOpts <= 64 && kNumStatus <= 256, "fits the engine's per-slot arrays");
} // namespace loop
} // namespace oc
