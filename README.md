# OmniChain: modular multi-FX (VST3)

An 8-slot effects chain where any slot can hold any of 66 built-in effects, plus a **Cab IR loader**
and a **Neural Amp Modeler (NAM) loader** for free captures of real amps, pedals and cabinets. You can reorder the chain by dragging,
and the plugin reports **0 samples of latency**. A full 8-slot chain uses about 1–2 % of one CPU core.

**Download page: https://davepomerlo.github.io/omnichain/** | **[User manual](https://davepomerlo.github.io/omnichain/manual.html)** | **[Community presets](community-presets/)**

## Play without a DAW: the OmniChain app

OmniChain also runs as its own app on a Windows or Mac laptop. Plug in your guitar interface and play.
* **Windows:** `OmniChain-Windows-Setup.exe` installs the app with a Start-menu shortcut (and optionally the VST3/CLAP plugins).
* **Mac:** open `OmniChain-macOS-App.dmg` and drag OmniChain into Applications. The first time, right-click the app and choose **Open**.

The app adds a toolbar the plugin doesn't need:
* **Audio settings:** pick your interface, input channel, sample rate and buffer size. On Windows, choose your interface's
  **ASIO** driver for the lowest latency (or "Windows Audio (Exclusive Mode)" if it has none). Smaller buffers mean lower latency.
* **Input:** your guitar input starts *muted* so laptop speakers can't feed back. Click it to turn it on. Use headphones or an interface.
* **Input choice** (next to Input, shows e.g. *In 1*): lists your interface's own inputs one by one, any brand, any
  driver. Pick the input your guitar is in and only that input is opened: it plays in both ears and empty inputs add no
  hiss. Or two inputs mixed, or in stereo. In plugins: **More > Input channels** (new instances start at Mono 1; projects
  from older versions keep Stereo) and the DAW's input setting (FL Studio: give the mixer track *In 1*, not the pair). If
  OmniChain hears sound on one side only, a green bar offers to switch.
* **Tempo + Tap:** sets the tempo for synced delays, tremolos, glitch, step filter and arpeggiator. Tap four times in time.
* **Metronome** with volume. It's not recorded.
* **Tuner:** a big, accurate tuner (within 0.2 cents in testing). The output is muted while it's open.
* **Record:** saves what you play, with all effects, as a 24-bit WAV in `Documents/OmniChain Recordings`. **Recordings** opens the folder.

The app remembers your last sound, audio device and tempo between launches.

## Downloads: pick your system

Get the latest version from the **Releases** page (right-hand side of the repo page):

| Download | Contains | Use it in |
|---|---|---|
| **OmniChain-Windows-Setup.exe** | Installer: app + optional VST3/CLAP | Easiest way on Windows |
| **OmniChain-macOS-App.dmg** | The standalone Mac app | Play without a DAW on a Mac |
| **OmniChain-Windows.zip** | `OmniChain.vst3`, `OmniChain.clap`, `OmniChain.exe` | FL Studio, Ableton Live, Cubase, Reaper, Studio One, Bitwig, Cakewalk, Reason, … |
| **OmniChain-macOS.zip** (Apple Silicon + Intel, macOS 11+) | `OmniChain.component` (AU), `OmniChain MIDI.component` (AU with MIDI learn, for Logic / MainStage), `OmniChain.vst3`, `OmniChain.clap`, `OmniChain.app` | Logic Pro, GarageBand, MainStage (AU); Ableton, Cubase, Reaper, Studio One, Bitwig, FL Studio Mac (VST3) |
| **OmniChain-Linux.tar.gz** (x86-64) | `OmniChain.vst3`, `OmniChain.lv2`, `OmniChain.clap`, standalone `OmniChain` | Reaper, Bitwig, Ardour, Carla, Qtractor, … |

**Which format?** **VST3** works almost everywhere. **AU** is for Logic and GarageBand. **CLAP** is a newer open format
for hosts that support it (Bitwig, Reaper, Studio One 7). **LV2** is for Linux hosts like Ardour.
Install whichever your DAW uses. Installing several does no harm.

**Pro Tools:** Pro Tools only loads Avid's AAX format, which needs a paid Avid developer agreement and code-signing,
so it isn't included. To use OmniChain there, run it inside a free plugin "wrapper" that Pro Tools can load,
or as the standalone app routed into Pro Tools.

### Windows
1. Right-click the zip → **Properties** → tick **Unblock** → OK, then extract it.
2. Copy `OmniChain.vst3` (the whole folder) to `C:\Program Files\Common Files\VST3\`
   and `OmniChain.clap` to `C:\Program Files\Common Files\CLAP\` (create the folder if needed).
3. Rescan plugins in your DAW. In FL Studio: **Options → Manage plugins → Find installed plugins**.


**Installer error 183** ("cannot create a file when that file already exists"): an older, hand-copied OmniChain
was in the way, usually a single `OmniChain.vst3` file in `C:\Program Files\Common Files\VST3`. Installers from
v2.3.2 on clear that up by themselves. With an older installer, close your DAW, delete that `OmniChain.vst3` file
(not a folder of the same name), and run the installer again.
### macOS
1. Double-click the zip to extract it.
2. Copy the files to these folders (in Finder use **Go → Go to Folder…**):
   * `OmniChain.component` → `~/Library/Audio/Plug-Ins/Components/`
   * `OmniChain MIDI.component` → `~/Library/Audio/Plug-Ins/Components/` (optional: footswitches in Logic / MainStage, see *New in 2.4*)
   * `OmniChain.vst3` → `~/Library/Audio/Plug-Ins/VST3/`
   * `OmniChain.clap` → `~/Library/Audio/Plug-Ins/CLAP/`
3. The plugin isn't notarised by Apple (that needs a paid developer account), so macOS will quarantine it.
   Open **Terminal** and run this once:
   ```
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/OmniChain*.component ~/Library/Audio/Plug-Ins/VST3/OmniChain.vst3 ~/Library/Audio/Plug-Ins/CLAP/OmniChain.clap
   ```
   For the app: right-click `OmniChain.app` → **Open** → **Open**.
4. Logic Pro: **Logic Pro → Settings → Plug-in Manager → Reset & Rescan Selection** if it doesn't appear.
   OmniChain is under **Audio FX → OmniChain**.

### Linux
```
tar xzf OmniChain-Linux.tar.gz && cd OmniChain-Linux
mkdir -p ~/.vst3 ~/.lv2 ~/.clap
cp -r OmniChain.vst3 ~/.vst3/ && cp -r OmniChain.lv2 ~/.lv2/ && cp OmniChain.clap ~/.clap/
```

The standalone app (`OmniChain.exe` / `OmniChain.app` / `OmniChain`) lets you plug your guitar interface in and play with no DAW needed.
Set the audio device under *Options → Audio/MIDI settings*.

## New in 2.10: Tone Match, Mic & Room, reamping, smart pitch, practice tools, meters, stage view, preset packs, deeper MIDI

**Tone Match** (Filter & EQ) makes your sound match a record. Press **Song...** and pick a track (WAV, AIFF, FLAC, Ogg or MP3),
or press **Reference** and play through any sound you like. Then press **My tone** and play for about 12 seconds. A 30-band
EQ turns your tone into the reference's. **Amount**, **Smooth**, **Low / High** (only match the guitar's range), **Max** and
**Output**. The curves are saved with projects, presets and A/B. See [Tone Match](https://davepomerlo.github.io/omnichain/manual.html#tonematch) in the manual.

**Mic & Room** (Drive & Amp) puts virtual microphones in front of your cabinet. Drag a mic across the speaker (centre to
edge) and closer or further away, choose *Dynamic 57*, *Dynamic 421*, *Condenser 414* or *Ribbon 121*, blend in a second mic
and add a room mic. Put it after a Cab IR, a NAM full rig or Amp + Cab.

**Smart Harmony** (Pitch) adds one or two harmonies that stay in key: set the key and scale, pick a 3rd, 5th, 6th or
octave, and each note gets the right interval. **Capo / Whammy** shifts everything you play, chords too: a virtual capo or
down-tuning, a whammy pedal for an expression pedal, or a fixed harmony.

**DI recording and reamping** (app): **Record** now also saves the dry guitar (*... DI.wav*). Under **Recordings**, reamp a
DI file to hear it through your sound while you tweak, or render it through your sound to a new WAV in the background.

**Practice** (app, bottom left): a drum machine with eight styles, any common time signature (4/4, 3/4, 2/4, 5/4, 6/4,
7/4, 6/8, 9/8, 12/8, 5/8, 7/8) and fills round the toms that follows the app's tempo, and a song player
that slows a song down (50–150 %) or changes its key without changing the other, with an A-B loop for the hard bits. You
hear them, the recorder doesn't.

**Meters** (bottom left): a spectrum analyser with peak hold, loudness to EBU R128 (integrated, short-term, momentary
LUFS and true peak) against a target such as -14 LUFS for Spotify, an input level guide with a clip counter, and CPU per slot.

**Any window shape and themes**: drag the corner to any shape (a wider window gives the slots more room) or pick *Wide
(16:9)* / *Full width (21:9)* in the size menu. **More > Theme**: Graphite, Midnight, Tweed or High contrast.
**Stage view** (bottom left): huge preset and snapshot names, big buttons, effect tiles, tempo and the tuner, for playing live.

**Preset packs** (*.ocpack*): More > Export a preset pack puts several presets and their IRs in one file; drop a pack on
the window to install it. NAM captures are never included, only linked by name and found in your own folders.

**Deeper MIDI** (app): MIDI > *Foot controller* draws your controller (2-12 switches, 0-2 expression pedals); click a
switch, pick its job and press it to learn it. Program changes can pick presets in list order, from your own list (with
Bank Select) or snapshots 1-8, and the app's tempo follows incoming MIDI clock.

## New in 2.9: a four-track Looper

The Looper is rebuilt around the best looper pedals and plugins. Press **Open** on its slot (or **Looper**, bottom left).
See [Looper](https://davepomerlo.github.io/omnichain/manual.html#looper) in the manual.

* **Four stereo tracks** sharing about **8 minutes 45 seconds** (at 48 kHz; was 45 s), each with its own waveform,
  level, pan, mute, reverse, speed (1/4x to 2x) and one-shot.
* **Unlimited undo / redo** of overdub layers, instant however long the loop. **x2** and **1/2** the length.
* **Quantize** to the beat, bar or first loop, with a countdown. Presses up to 0.12 s late still land on the beat.
* **Tracks follow track 1**: they start on its downbeat and are whole multiples of its length.
* **Overdub or Replace** (punch in); after recording go to **Play**, **Overdub** or **Play + next track**.
* **Fade in / out, tape start / stop, stop at the end of the loop**, tape-style speed glides, **one track at a time** for song parts.
* **DAW transport follow** (plugin): loops stop and start with your DAW and stay locked to its bars.
* **Tempo from the first loop** (app), and the metronome now counts on the same beat clock as the Looper's quantize.
* **Save tracks as WAV, load or drop audio files into tracks.**
* **MIDI footswitches** for every Looper button and track; the Footswitch knob adds double-tap = stop all, hold 3 s = clear.
* Loops survive the host re-preparing audio at the same sample rate (e.g. FL Studio after a buffer size change).

## New in 2.9: ready for bass

OmniChain now covers electric bass properly, down to the low B of a 5- or 6-string (30.9 Hz).
See [Playing bass](https://davepomerlo.github.io/omnichain/manual.html#bass) in the manual.

* **Bass Preamp** (Drive & Amp), a bass drive and DI in one effect. Everything below **Low Keep** (30-500 Hz) stays
  clean, and **Blend** mixes in a level-matched two-stage drive above it, so the low end never gets muddy or thin.
  Then a four-band bass EQ (**Bass** 80 Hz, **Low Mid** 300 Hz, **High Mid** 1.5 kHz, **Treble** 4 kHz, ±15 dB) and a
  **Cab**: 8x10, 1x15, 4x10 + Horn, or Off when an amp, NAM capture or Cab IR follows.
* **Crossover in parallel routing.** **Route > Parallel A / B > Paths get: A: lows, B: highs (crossover)** sends only
  the lows (below a frequency you set, 40 Hz to 2 kHz) to path A and only the highs to path B. The split is
  phase-aligned, so with both paths empty it adds back up to your unchanged sound. Clean lows in A, fuzz in B.
* **Bass cabinets in Amp + Cab:** *8x10 Bass*, *1x15 Bass* and *4x10 Bass + Horn*. The guitar cabinets cut a low E
  by 7-14 dB; these keep it. Projects and presets made with older versions keep the cabinet they had.
* **Boost / Drive "Bass Drive" fixed.** Its clean low end was partly cancelling against the driven part (a low E came
  out 13-22 dB too quiet). It now stays at full level at every Drive setting, and in this mode **Tight** sets where
  the clean lows end (64 Hz to 510 Hz; noon is 180 Hz as before). Sounds that use Bass Drive get their low end back.
* **Tuner** (in the app): reads down to 26 Hz, so a low B tunes, and low E now also reads at 88.2 to 192 kHz.
* **Guitar Synth** tracks a bass down to low B, and catches a low note straight after a high one.
* **Cab IR Loader:** loading a bass cabinet IR moves **Low Cut** from 70 Hz to 35 Hz (only if you hadn't changed it),
  so the low notes keep their weight; a guitar IR afterwards puts it back.
* 6 new factory presets: *Bass: Clean DI, Modern Grind, Vintage 1x15, Crossover Fuzz, Slap Punch, Octave Dub*. The bass
  presets that used a guitar cabinet (*Fat Bass Amp*, *Boost: Bass Grit* and the two Cisneros-style ones) now use a bass one.

## New in 2.8: NAM A2 captures, heavier drives and boosts, kill dry

* **NAM A2 captures load and run faster.** A2 (Architecture 2) is the newest NAM standard; TONE3000 marks these
  captures "This capture uses Architecture 2 (A2)". OmniChain now uses NAM core 0.6.2 with its dedicated A2 engine,
  which runs A2 captures at about half the CPU of 2.7 (A2 Lite about 2% of one core, A2 Full about 7%) and resets
  without allocating memory, so loading or bypassing one can't cause a click in a busy DAW.
  * Both kinds of A2 file work: the usual one that holds a Full and a Lite model together (OmniChain runs the Lite one
    unless you untick **More → NAM: run A2 captures at their Lite size**), and a file that holds just one size.
    The slot now names a single-size file **A2 Full** or **A2 Lite** instead of calling it feather or nano.
  * Damaged A2 files are checked before they load, every size inside them, and are refused with a message instead of
    risking a crash. Your A1 captures (standard, lite, feather, nano, LSTM) load and sound exactly as before.
* **Heavy Distortion** (Drive & Amp). A high-gain pedal built from three cascaded gain stages with filtering between
  them, 8x oversampled at High quality (16x at Ultra). Knobs: **Gain, Bass, Mid, Mid Freq** (200 Hz to 3 kHz),
  **Treble, Tight** (how much low end goes into the clipping), **Mode** and a built-in **Gate** that listens to your
  guitar before the gain, so it shuts the hiss without choking the notes. Six modes:
  * **Crunch:** one main stage, amp-like crunch that cleans up with your picking.
  * **Lead:** smooth, compressed and singing, with a gentle mid push.
  * **Modern:** tight, thick high gain with scooped mids and a firm low end.
  * **Thrash:** very tight and bright, cuts through for fast riffs.
  * **Sludge:** loose, saturated and dark for doom and stoner tones.
  * **Razor:** the most aggressive, hard-clipped buzz with big lows and upper mids.
* **Boost / Drive** (Drive & Amp). Ten modes in one pedal: **Clean Boost** (up to +20 dB, very transparent),
  **Mid Boost, Treble Boost, Fat Boost**, then **Warm Drive, Mid Drive, Crunch, Hot Drive, Stacked** (two drive stages)
  and **Bass Drive** (keeps your low end clean while the rest drives). Knobs: **Drive, Bass, Mid, Treble, Level,
  Blend** (mixes your clean signal back in), **Mode** and **Tight**. Every drive mode is level-matched, so turning up
  Drive adds dirt, not volume. On the boosts, Drive is the boost.
  * Classic trick: **Mid Drive** with Drive at 0, Level up and Tight a little past noon, in front of a high-gain amp
    or NAM capture, tightens it right up.
* 10 new factory presets: *Heavy: Modern Rhythm, Thrash Riffs, Sludge Doom, Razor Lead, Singing Lead* and
  *Boost: Tight Metal Push, Clean Boost Lead, Stacked Blues, Treble Boost Rock, Bass Grit*.
* Your existing presets and projects load exactly as before: the Overdrive and Distortion / Fuzz are unchanged.
* **Kill dry** and **When switched off** per slot (right-click a slot's header), see [Using it](#using-it).
  Spiral and Ghost Verb now ring out after bypass, like the other delays and reverbs.
* Japanese text on a Mac no longer shows garbled characters, and uses the right Hiragino weights.

## New in 2.7.1

* **Knobs in Live view.** Each effect tile now has two big knobs, starting on the effect's two main controls.
  Right-click one to choose what it controls (any of the effect's knobs, its Mix or its Level); the choice is kept
  for that effect in every preset. Click the tile anywhere else to switch the effect on or off, as before.

## New in 2.7

* **Modulation** (**Modulation**, bottom left). Four modulators move any knob in the chain by themselves, each up to
  two knobs, around the position you set:
  * **LFO** (sine, triangle, square, saw up or down), **Envelope** (follows how hard you play), **Steps** (draw an
    8-step pattern) and **Random** (smooth random movement).
  * Free rate in Hz, or synced to the tempo and locked to the song position while your DAW plays.
  * Depth can be negative, for example an envelope that closes a filter as you dig in.
  * Quickest way in: **right-click any knob > Modulate with Mod 1**. A yellow ring round a knob shows the range it
    sweeps, and a dot shows where it is.
  * Saved with presets and projects, part of undo, and a moved slot keeps its modulation.
* **Live view** (bottom left): big tiles for the stage. One per slot to switch effects on and off, one per snapshot,
  and big preset arrows. Works with a touch screen.
* **Japanese interface** (**More > Language**): English, 日本語, or the same as your computer. Menus, buttons, tips and
  every effect description are translated; effect and knob names stay in English, as on most gear. The window
  switches straight away. Uses Yu Gothic UI on Windows and Hiragino Sans on a Mac.
* **[User manual](https://davepomerlo.github.io/omnichain/manual.html)**: everything in one page, also under **More > User manual**.
* **[Community presets](community-presets/)**: a shared collection, also under **More > Community presets**. Every
  submission is checked automatically. Presets now store factory-library captures and IRs as
  `OmniChain Library/...` instead of a full path, so they work on any computer and don't carry your user name.
* **Windows code signing is ready to switch on.** Builds sign the app, the plugins and the installer through the free
  SignPath Foundation programme as soon as its two secrets are added (see [docs/signing.md](docs/signing.md)).
  Until then, builds are unsigned as before.

## New in 2.6

* **Parallel routing** (**Route** under the title). Split the chain into **path A** and **path B** and merge them back:
  two amps panned left and right, a dry amp with a 100% wet delay and reverb beside it, parallel ("New York")
  compression, or a clean bass blended with fuzz. Choose where the split and merge happen, click slots to put them
  in path A or B, and set each path's level and pan. Slots in a path show a blue **PATH A** or orange **PATH B** tag.
  Routing is saved in presets and projects, is part of undo, and a moved slot keeps its path.
  Four new presets start with *Parallel:*.
* **Snapshots** (the 1-8 buttons under the preset name). Up to eight variations of a preset, for example clean, crunch
  and lead. Switching only moves knobs, so it is instant and **delay and reverb tails carry on** through the change.
  * Click a new snapshot to start it as a copy of the one you're on, then change it. Right-click to rename, copy or clear.
  * Snapshots are saved with your presets and projects.
  * In a DAW, automate the **Snapshot** parameter. In the app (and OmniChain MIDI), right-click a snapshot button and
    choose MIDI learn, or map *Next snapshot* / *Previous snapshot* to a footswitch.
* Smoother everywhere: every smoothed level now lands exactly on its target (32-bit smoothing used to stop a hair short).

## New in 2.5

* **Undo / Redo** (buttons under the title, or Ctrl+Z / Ctrl+Shift+Z; Cmd on a Mac). Every change you make is a step:
  knobs, effects, moving slots, loading files or presets. Up to 100 steps. DAW automation doesn't fill up the history.
* **A/B compare.** Click **B** to make a copy of the sound you're on, change it, then flip between **A** and **B**.
  **Copy** puts the sound you hear into the other slot. Both are saved with your project.
* **Preset browser** (**Browse**): search by name, effect or tag, filter by **Clean, Drive, High gain, Ambient, Delay,
  Modulation, Pitch, Bass, Lead, Experimental, Real amps, Looper**, see each preset's chain at a glance, and star your
  **Favourites**. Your own presets are under **Mine**. Click to load, double-click to load and close.
* **Two cab IRs in one slot.** In a Cab IR Loader, **Load > Blend a second IR (B)**. The **A / B** knob blends them and
  **Align B** (on by default) lines up the second IR's timing and polarity with the first, so two mics or cabinets add
  up instead of cancelling. Two new factory presets show it off: *Library: Dual Cab* and *Library: Dual Mic*.
* **Sound quality** (**More > Sound quality**): *Eco* for big live rigs, *High*, *Ultra* for the cleanest drives and amps,
  and *Auto* (the default): High while you play, Ultra when your DAW renders. Distortion now runs at 8x oversampling.
* **Tougher under the hood.** Every build now runs Tracktion's *pluginval* at its strictest level, plays every preset
  at 44.1 to 192 kHz with odd buffer sizes, runs 12 instances at once, and throws 130+ damaged files at the loaders.
  It found and fixed: project restore not always resetting a slot's on/off switch, the selected preset number not being
  saved, and a crash when a damaged .nam file has too few weights.

## New in 2.4

* **MIDI footswitches and expression pedals in the OmniChain app.** Plug in any MIDI foot controller (or a MIDI keyboard
  or knob box) and map it in a few seconds:
  1. **Right-click** the control you want: a slot's power button, any knob, the Delay's **Tap** or **Twist**, the Looper's
     buttons, the preset **<** **>** arrows, Input / Mix / Output, or Tap, Metronome, Tuner and Record in the top bar.
  2. Choose **MIDI learn**, then press the footswitch or move the pedal. Done.
  * **Footswitches** switch effects on and off, step presets, tap tempo, and drive the Looper. Twist is held as long as you hold the switch.
  * **Expression pedals** sweep any knob, for example the Wah, a delay's Feedback, or the global Mix.
  * **Latching pedals** (the ones that send *on* with one press and *off* with the next): right-click the control, or open
    **MIDI** in the top bar, and tick **Latching pedal**.
  * **Program Change** messages pick presets (factory first, then yours). Switch this off in the **MIDI** menu.
  * The **MIDI** button lists every mapping (change or remove them) and shows the last MIDI message received, which helps
    when a pedal doesn't seem to respond. MIDI devices are switched on automatically; you can see them under Audio settings.
  * Mappings belong to your rig, not to a preset: they stay the same whichever preset you load, and are remembered next time.
  * Inside a DAW, use the DAW's own MIDI learn / automation as before. Every knob, power button and the Looper's
    Footswitch are automatable there. **Logic Pro and MainStage** can also use OmniChain's own MIDI learn through
    **OmniChain MIDI**, see below.

### Footswitches in Logic Pro and MainStage: OmniChain MIDI
Logic only sends MIDI to plugins registered as *MIDI-controlled effects*, so the Mac download has a second Audio Unit,
**OmniChain MIDI**. It's the same OmniChain (same sound, same presets) with the app's MIDI learn switched on. The regular
OmniChain is unchanged, so existing projects aren't affected.

1. Make a **Software Instrument** track. In its instrument slot choose **AU MIDI-controlled Effects → OmniChain → OmniChain MIDI**.
2. In the plugin window's header, set **Side Chain** to your guitar input (for example *Input 1*), and turn on monitoring for the track.
3. Map footswitches and pedals exactly as in the app: right-click a control → **MIDI learn**. All mappings are listed
   under **More → MIDI footswitches and pedals...**. The app and OmniChain MIDI share the same mappings.

GarageBand doesn't host MIDI-controlled effects; use the regular OmniChain there.

## New in 2.3

* **Type exact values.** Click the value under any knob and type it: `375`, `437.5 ms`, `1.5 s`, `6k`, `-3 dB`, `40%`,
  or a name like `Tape` or `1/8D`. The units follow the knob, and typing works in your DAW's own parameter boxes too.
  Hold **Shift** while dragging a knob for fine moves.
* **Delay read-out you can type into.** Click the time next to Tap / Twist and type a time (`375 ms`, `1.25 s`),
  a division (`1/8D`) or a tempo (`92.5 bpm`). When synced, it shows the whole sum, for example *1/4D @ 120 BPM = 750 ms*.
* **Precise tempo in the app:** the tempo box takes two decimals (for example `92.50 BPM`). Click it to type.
* **TONE3000, offline-first.** You download tones by hand on tone3000.com. OmniChain picks them up and never needs the internet to play:
  1. In a NAM or IR slot, choose **Load → Browse TONE3000** and download what you like (the zip is fine).
  2. Come back to OmniChain. The **Load** button turns blue when new captures or IRs are waiting in your Downloads folder.
  3. Choose **Load → Import new downloads**. They're copied into `Documents\OmniChain NAM Models` / `OmniChain IRs`
     and appear under **Load → Your captures / Your IRs**. Your downloads stay where they were.
  * If your browser saves somewhere else, pick that folder under **More → Downloads folder to watch**.
  * OmniChain only looks at files on your computer. It never connects to TONE3000 or anything else, unless you use the
    optional **Pick a capture on TONE3000** (see *Real amps and cabinets for free* below).

## New in 2.2

* **Delay, rebuilt after the TC Flashback 2 X4 and the BOSS DD-8.** 15 echo types (original voicings inspired by those
  pedals, not copies): **Digital**, **Analog** (longer times get darker, like a real bucket-brigade chip), **Tape**,
  **Ping-Pong**, **Reverse**, **Digital Mod**, **Dynamic** (echoes duck while you play), **Crystal** (repeats sparkle an
  octave up), **Shimmer** (every repeat climbs), **Lo-Fi**, **Warm**, **Multi-Head** (three tape heads), **Echo + Verb**,
  **Warp** (drifting, blooming ambience) and **Glitch** (tempo-locked stutters, reverse and octave slices).
  * Delay time now goes up to **10 seconds**.
  * Changing the time on the digital types crossfades cleanly; the analog and tape types bend the pitch like the real thing.
  * **Color** sets each type's character: modulation depth, shimmer amount, crush, reverb, heads or glitch density.
  * **Tap** tempo on the slot: tap twice or more. With Sync off it sets the time; with Sync on it sets the tempo.
  * **Twist** (hold): the repeats run away into oscillation, freeze (Reverse, Glitch, Ping-Pong) or bloom into a wash
    (Crystal, Shimmer, Echo + Verb, Warp). Let go and they settle back.
  * **Trails:** bypassing a Delay, Reverb or Spring Reverb lets the echoes ring out instead of cutting them.
    Switch it off under **More → Delay & reverb trails after bypass**.
  * 12 new **Echo:** presets show off the types. Old projects, presets and effect patches load exactly as before.
  * Still zero latency, and every type uses under 1% of a CPU core.
* **Lighter NAM captures:**
  * Each NAM slot now shows the capture's size (nano, feather, lite, standard, or A2 Lite / Full) and **what it really
    costs on your computer** (measured when it loads). Heavy ones turn yellow.
  * **NAM A2 captures** (the newest TONE3000 format) hold a Full and a Lite model in one file. OmniChain runs the
    **Lite** one by default to save CPU. Change it under **More → NAM: run A2 captures at their Lite size**.
* **Easier TONE3000 downloads:** in a NAM or IR slot, **Load → Import downloads** takes `.nam`, `.wav` or the `.zip`
  TONE3000 gives you. It copies them into your own folder and loads the first one. Everything you import shows up under
  **Load → Your captures / Your IRs**. You can also drop a `.zip` straight onto a slot. **Load → Find more on TONE3000** opens the site.

## New in 2.1

* **Resizable window** in every DAW and in the app: drag the bottom-right corner, or pick **Size** (75–200%) in the header.
  OmniChain remembers the size for that project and as the default for new windows.
* **Prism Shifter** (inspired by the Rainbow Machine): polyphonic pitch shifting (play chords), a second voice,
  and **Magic** feedback that sends the shifted sound back through itself for cascading, rising tones. *Swoop* mode
  slides every note up to the interval as you pick.
* **Dream Loop** (inspired by the MOOD MKII): a wet channel (Reverb, Delay or Slip) plus an always-listening micro-looper.
  It keeps replaying your last 0.25–8 seconds, in *Env* (follows your playing), *Tape* (speed and reverse) or
  *Stretch* (slower or faster without changing pitch). **Capture: Hold** freezes the loop, and **Clock** makes it gritty and lo-fi.
* **Microverse** (inspired by the Microcosm): ten tempo-locked algorithms (Mosaic, Glide, Haze, Tunnel, Strum, Blocks,
  Interrupt, Arp, Pattern, Warp) with four variations each, plus Activity, Shape, Repeats, Filter and Space.
* **Easier patches:**
  * **Save** asks for a name and saves straight into the preset list. Changed presets show **(edited)**.
  * **More** lets you rename, delete, revert, import or export.
  * Drag a `.ocpreset` file onto the window to import it.
* **Effect patches:** right-click any slot header and choose **Save effect patch** to keep just that effect's settings.
  **Load effect patch** puts them in any slot. You can also drop `.ocslot` files onto a slot.
* **New Looper:** Record / Close loop / Overdub on one big button, plus Play/Stop, **Undo/Redo** and Clear, with a timer and
  progress bar. **Start: On first note** waits until you play. To use a single MIDI footswitch, link it to the **Footswitch**
  knob: press cycles record, play and overdub; double-tap stops; hold 1 s undoes.
* **Cleaner pitch shifting:** the shared pitch engine now aligns its grains (SOLA), which removes the warble. This improves
  Pitch Shifter, Harmonic Arp, Spiral Delay, Hyper Unison, Amp Feedback and the reverb shimmer. Measured warble sidebands dropped to about -46 to -50 dB.

## Factory library (new in 2.0)

**Can't see the captures and IRs?** They're not effects in the effect list. Pick **NAM Capture** (or **Cab IR Loader**)
in a slot, then click **Load**: the library is the menu that opens, sorted into folders.
If that menu says **"Factory library: not found"**, OmniChain set it up for you from there (v2.3.1 and later):
* **Install it now from OmniChain-...zip** appears when the download zip is in your Downloads or on your Desktop. One click unpacks it to Documents.
* **I have it: pick the zip or the OmniChain Library folder** works wherever you saved it.
* **Download it** gets `OmniChain-Library.zip` (10 MB). Then choose **Load** again.

OmniChain also looks next to the plugin, in a OneDrive Documents folder, and in an unzipped download in Downloads or on the Desktop.
**More → Open the factory library folder** shows where the one it uses is.

OmniChain now comes with a free library: **58 NAM captures** (clean, crunch and high-gain amps, pedals,
full rigs, power amps and a bass preamp) and **102 impulse responses** (13 cabinets with 5–7 mic positions each,
spaces, acoustic bodies and oddities like telephone and megaphone).
* Click **Load** on a NAM Capture or Cab IR Loader slot. The library appears as a menu, sorted into folders.
* **Windows installer:** included automatically. **Zips, DMG, Linux:** copy the `OmniChain Library` folder to your
  **Documents** folder. The Mac app also carries its own copy inside the app.
* The "Library: ..." presets load complete rigs, for example *Library: JCM2000 Crunch + Green 4x12*.
* The library also downloads separately as `OmniChain-Library.zip` from the Releases page.

The NAM captures come from the community collection at github.com/pelennor2170/NAM_models (GPLv3, credited in
`CREDITS.txt`). The IRs were designed mathematically for OmniChain from speaker, microphone and room models. They are
voiced after classic cabinet styles, but they are not recordings of real cabinets. They're CC0, so use them for anything.

## Real amps and cabinets for free: NAM captures + cab IRs

**NAM Capture** plays `.nam` files: AI captures of real amps and pedals made by the Neural Amp Modeler community.
**Cab IR Loader** plays `.wav` impulse responses: recordings of real speaker cabinets.
**IR Reverb** plays long `.wav` impulse responses (up to 2 minutes): the reverb of real halls, chambers and caves.

**Where to get them free**
* **TONE3000** (tone3000.com, formerly ToneHunt): the biggest free library, with hundreds of thousands of NAM captures and cab IRs.
  It needs a free account. Click *Download* on a tone page, then use **Load → Import downloads** in OmniChain (no need to unzip).
  To keep things light, pick the **lite**, **feather** or **nano** size of a capture, or an **A2** capture (OmniChain runs its Lite size).
* **Pick a capture on TONE3000, right from OmniChain (optional).** In a NAM or IR slot, choose
  **Load → Pick a capture on TONE3000 and download it here** (or *Pick an IR…*). TONE3000's own tone picker opens in your
  browser. Sign in there if it asks (on tone3000.com, so OmniChain never sees your password), pick a tone, and OmniChain
  downloads its files for you and loads the first one. They go into your own folders, sorted by type:
  `Documents\OmniChain NAM Models\TONE3000\Pedals` (or `Amps`, `Full rigs`, `Outboard`…) and
  `Documents\OmniChain IRs\TONE3000\Cabinets`, with an *About this tone.txt* that keeps the creator's name, licence and link.
  The standalone app and every DAW share these folders, and the files play offline from then on.
  * Nothing goes online until you pick a tone. OmniChain keeps no sign-in: each pick signs in afresh in your browser.
  * Don't want it? Untick **More → TONE3000: allow downloads inside OmniChain**. Downloading by hand (above) always works.
  * Please share links to tones rather than the files: each tone belongs to its creator and has its own licence.
  * Windows and macOS. On Linux, use the browser and **Import downloads**.
  * Powered by [TONE3000](https://www.tone3000.com). OmniChain is not made or endorsed by TONE3000.
* Classic free cab IR packs: **God's Cab** (Wilkinson Audio), **Kalthallen Cabs**, the **Origin Effects IR Cab Library**,
  and the **Redwirez** free IR library.

**How to use them**
1. Unzip the downloads anywhere. OmniChain suggests `Documents\OmniChain NAM Models` and `Documents\OmniChain IRs`.
2. Drag a `.nam` or `.wav` file from Explorer onto any slot. The slot switches to the right effect and loads it.
   You can also pick *NAM Capture* or *Cab IR Loader* in a slot's menu and click **Load**.
3. Use the small `<` `>` buttons next to Load to step through the other files in the same folder. That's the quickest way to audition a pack.
4. A NAM capture tagged **"amp head"** or **"preamp"** has no speaker, so put a **Cab IR** slot right after it.
   **"Full rig"** captures already include the cab. Don't add another.

**Tips**
* Most NAM captures are made at **48 kHz**. Set FL Studio to 48 kHz (*Options → Audio settings*) for the exact tone.
  The slot shows a yellow note if the rates differ.
* **Normalize** (on by default) evens out the volume between captures. **Input** sets how hard you hit the model, like a guitar's volume knob.
* NAM is the heaviest effect. The slot shows each capture's size and measured CPU. Feather and nano captures cost a small fraction of a standard one. Everything else stays light.
* Projects and presets remember the file *locations*. If you move or rename the files, the slot shows "File not found". Click Load to point it at the new place.

## What improved in 2.0

* **Cleaner distortion:** Overdrive, Distortion, Amp, Tape and the Ladder filter now run 2x or 4x oversampled, with no added
  latency. Measured aliasing dropped by 12–28 dB, so high notes and heavy gain sound smoother and less fizzy.
* **Amp + Cab:** a new **Master** knob and five **Voicings** (Brit Classic, US Clean, Tweed, Modern Gain, Bass Amp).
* **Overdrive:** four **Voices** (Screamer, Transparent, Blues, Treble Boost). **Distortion:** two new modes, DS hard-clip and HM chainsaw.
* **Delay:** **Ducking** (echoes step back while you play) and stereo **Spread**. **Reverb:** **Low Cut** and **Width**.
* **Compressor and Gate:** sidechain low cut, so low notes don't pump them. **EQ:** mid Q and output. **Tape:** 7.5, 15 and 30 ips speeds.
* **NAM Capture:** captures now play correctly at any project sample rate (they're converted around the capture, not
  run at the wrong speed). Every capture is auto-levelled, and there's a built-in noise **Gate**.
* **Smoother knobs:** every continuous knob glides, so automation and fast knob moves no longer zipper.
* Effects with more than six controls show them in a four-column layout. Projects and presets from 1.x load unchanged.

## The 1.2 effects in one line each

* **Wah Pedal:** Mode *Pedal* = you move it. *Auto* follows your picking, *LFO* sweeps freely, *Sync* sweeps in time with the song.
  In Auto/LFO/Sync, the Pedal knob sets how far the sweep travels.
* **Freeze Pad:** *Auto* grabs each new note and holds it as a pad. *Hold* freezes whatever is ringing at that moment
  (automate it, or map it to a footswitch). *Off* fades the pad away.
* **Step Filter:** 16-step filter patterns (rise, fall, zigzag, random) and trance-gate rhythms, locked to the song tempo.
* **Harmonic Arp:** your playing is pitch-shifted through an arpeggio (octaves, major, minor, fifths, cascade, random) on the beat.
* **Sympathetic Strings:** six virtual strings tuned to a key and chord. They ring in sympathy with your notes, like a sitar or harp.
* **Spiral Delay:** each echo is pitch-shifted again, climbing or falling forever. *Spin* bounces the spiral between speakers.
* **Ghost Verb:** a huge reverb that ducks out of the way while you play and blooms when you stop. *Swell* slows the bloom.
* **Amp Feedback:** hold a note and it blooms into singing octave (or fifth) feedback. Re-picking resets it, just like a real amp.

## The 1.3 effects and artist-style presets

* **Tap Ensemble:** up to 8 mono delay taps (15–50 ms by default), panned hard left to hard right. This is the
  "bunch of delay lines" chorus Allan Holdsworth described, which gives width with no seasick warble.
* **Guitar Synth:** follows the note you play and drives a synth voice (saw, square, organ or sub sine; -2 to +1 octave).
  Play single notes. Chords confuse any pitch tracker. *Attack* gives a slow, breathy swell, and *Sub Sine* at -1 octave makes a great bass sub.
* **Barber Pole:** a flanger or phaser that seems to rise (or fall) forever, the Shepard-tone illusion.
* **Radio Tuner:** AM radio, telephone, walkie-talkie or gramophone. *Detune* drifts you off-station into whistles and static, and *Scan* wanders the dial.
* **Orbit:** your sound circles your head with real Doppler pitch shift and head shadow. Best on headphones.
* **Melt:** every new note slowly sags in pitch and darkens, like warm tape. It resets on each new pick.
* **Chaos Echo:** four echoes whose times are steered by a Lorenz attractor. It never repeats the same way twice.

**Artist-style presets** (my own approximations from published rig descriptions, not official sounds):
* *Holdsworth-Style Legato Lead:* compression and a smooth, mid-forward Boogie-ish drive with the fizz rolled off, into an
  8-tap ensemble, a short delay and a little reverb. *Swell Chords:* auto volume swells into a clean amp and a wide tap ensemble.
* *SynthAxe-Style Lead:* Guitar Synth with a breathy attack, through the tap ensemble.
* *Cisneros-Style Sleep Fuzz Bass:* overdrive with clean blend, then Muff fuzz at 70 % mix (parallel, so the low end
  survives), into a cranked amp on the 4x10 cab with a low-mid push. *OM Dub Bass:* warm, compressed bass with tape echo and spring.
  On bass, adjust the Input knob so your bass hits the chain about as hard as a guitar would.

### Using an expression pedal with the Wah in FL Studio
Wiggle the Wah's **Pedal** knob, then choose **Tools → Last tweaked → Link to controller…** in FL Studio and move your MIDI
expression pedal. Any other knob can be linked the same way, for example Freeze Pad's *Mode* on a footswitch.

## Using it

* **Pick an effect:** use the dropdown on any slot's header.
* **Reorder:** drag a slot by its header onto another slot, or use the `<` `>` buttons. Delay and reverb tails move with the slot.
* **Right-click a header:** reset, duplicate into the next empty slot, move to the start or end, or clear.
* **Power button:** bypass (click-free). **MIX:** per-slot wet/dry (parallel compression, etc.). **LEVEL:** per-slot output trim.
* **Kill dry** (right-click a header): the slot passes only the effect, with no dry signal; the Mix slider then reads
  **WET** and sets the effect's level. Handy for a delay or reverb on a send, or in path B of the parallel routing.
  When the slot is switched off, the dry signal passes again.
* **When switched off** (right-click the header of a Delay, Reverb, Spring Reverb, Spiral or Ghost Verb):
  **Trails** lets the echoes and reverb ring out, **Hard cut** stops them at once, and **Use the global setting**
  (the default) follows **More → Delay & reverb trails after bypass**. Both settings are saved with the slot in
  projects, presets, effect patches and snapshots, and can be automated (*Slot N Kill Dry*, *Slot N Bypass Tails*).
* **Global:** Input, Mix (whole-chain dry/wet) and Output, with in/out meters.
* **Knobs:** double-click resets, Ctrl/Cmd-drag gives fine control, and hovering shows the value.
* **Presets:** 20 factory presets. **Save/Load** writes `.ocpreset` files to `Documents\OmniChain Presets`.
  They appear in the preset list automatically. Factory presets are also exposed to the host as VST programs.
* **Automation:** every knob is automatable. Each slot exposes *Type, Bypass, Mix, Level, Knob 1–8, Kill Dry, Bypass Tails*.
  The knob's text changes to match whichever effect is loaded.

## The effects

| Category | Effects |
|---|---|
| Dynamics | Noise Gate, Compressor (VCA → opto character), Transient Shaper, Limiter / Clipper, **Slow Swell** (auto volume swells) |
| Drive & Amp | Overdrive (screamer + clean blend), Distortion / Fuzz (Rat, Muff, Fuzz Face, Octave Fuzz + dying-battery bias), **Heavy Distortion** (6 high-gain modes, sweepable mids, gate), **Boost / Drive** (10 boost and overdrive modes), **Amp + Cab** (3 tube stages, tone stack, sag, 4 guitar + 3 bass cabs), Tape Machine, **Bass Preamp** (clean lows, blended drive, 4-band bass EQ, bass cab) |
| Filter & EQ | 5-band EQ, Envelope Filter (auto-wah), Ladder Filter + LFO, **Talk Box** (A-E-I-O-U formant morph) |
| Modulation | Chorus (1–4 voices), Flanger (tempo sync), Phaser (2–12 stages), Tremolo / Pan (harmonic mode), Uni-Vibe, Rotary Speaker, Ring Mod |
| Pitch | Octaver (-1 / -2 / +1), Pitch Shifter / Harmonizer (2 voices + feedback spiral) |
| Time & Space | **Delay** (15 pedal-style types up to 10 s, tap tempo, Twist, trails; host sync), Reverb (8-line FDN + **shimmer**), Spring Reverb |
| Creative | Bitcrusher, **Glitch Grid** (tempo-locked stutter / reverse / tape-stop), **Granular Cloud** |
| Utility | Stereo Imager (width, mono-bass, Haas, pan) |
| New in 1.2 | **Wah Pedal** (Cry Baby, Vox, Wide, Bass; pedal, auto, LFO or tempo sweep), **Freeze Pad**, **Step Filter**, **Harmonic Arp**, **Sympathetic Strings**, **Spiral Delay**, **Ghost Verb**, **Amp Feedback** |
| New in 1.3 | **Tap Ensemble** (8-tap Holdsworth-style chorus), **Guitar Synth** (pitch-tracking synth), **Barber Pole**, **Radio Tuner**, **Orbit**, **Melt**, **Chaos Echo** |
| New in 2.0: compressors | **FET 76** (with All-In mode), **Opto Leveler**, **Bus Compressor**, **Pedal Compressor**, **Tube Vari-Mu**, **Multiband** (3 bands, phase-aligned) |
| New in 2.0: effects | **Looper** (45 s, overdub, half/double speed, reverse, bar-synced; four tracks and about 9 minutes since 2.9), **Frequency Shifter**, **Wavefolder**, **Hyper Unison**, **Glass Bells**, **Vinyl**, **Underwater**, **Exciter**, **Doubler**, **Acoustic Simulator** |
| New in 2.1 | **Prism Shifter**, **Dream Loop**, **Microverse**, plus the redesigned **Looper** |
| New in 2.2 | **Delay** rebuilt with 15 types (Flashback 2 X4 / DD-8 inspired), Tap, Twist and trails |
| New in 2.3 | Typed knob values, typed delay time / tempo, offline-first TONE3000 downloads inbox |
| New in 2.4 | MIDI learn for footswitches and expression pedals in the standalone app and in Logic / MainStage (OmniChain MIDI) |
| New in 2.9 | **Bass Preamp**, crossover split in parallel routing, bass cabinets in Amp + Cab, tuner and Guitar Synth down to low B |
| New in 2.10 | **Tone Match** (match a song or any sound: 30-band EQ learned from a reference and your playing), **Mic & Room** (two draggable virtual mics and a room mic), DI recording and reamping in the app, **Smart Harmony** (in-key harmonies), **Capo / Whammy**, practice tools in the app (drum machine with time signatures, slow-down / key change with A-B loop), **Meters** (spectrum, LUFS / true peak, input guide, CPU per slot), any window shape, themes, **Stage view**, preset packs (.ocpack), foot controller layout, program change list with banks, MIDI clock |
| New in 2.11 | **IR Reverb** (real spaces from impulse responses up to 2 minutes long, with Decay, Predelay, Low / High Cut and Width; zero latency) |
| Loaders | **NAM Capture** (Neural Amp Modeler `.nam`), **Cab IR Loader** (`.wav/.aif/.flac`, zero-latency partitioned convolution) |

### About "zero latency"
No effect uses lookahead, so the plugin reports 0 samples to the DAW and nothing needs compensating.
The IR loader uses a head + partitioned-FFT design: the first 128 taps run directly, which hides the FFT block delay completely.
A few effects delay the sound *on purpose*, the way their hardware versions do: chorus, flanger, tape wow, pitch shifting and granular.
That delay is part of the effect, not added processing latency.

## Building from source

To build it yourself with Visual Studio (2022 or newer, with the "Desktop development with C++" workload):

```
git clone --depth 1 --branch 7.0.12 https://github.com/juce-framework/JUCE.git JUCE
git clone --depth 1 --branch v0.6.2 https://github.com/sdatkinson/NeuralAmpModelerCore.git ThirdParty/NeuralAmpModelerCore
git clone --depth 1 --branch 3.4.1 https://gitlab.com/libeigen/eigen.git ThirdParty/eigen
git clone --recursive https://github.com/free-audio/clap-juce-extensions.git ThirdParty/clap-juce-extensions   # optional: CLAP
cmake -S . -B build -A x64
cmake --build build --config Release --target OmniChain_VST3 OmniChain_CLAP OmniChain_Standalone
# macOS adds OmniChain_AU and OmniChainMIDI_AU (the MIDI-controlled effect), Linux adds OmniChain_LV2
```

The optional *Pick a capture on TONE3000* needs a TONE3000 **publishable** key (`t3k_pub_…`, from tone3000.com →
Settings → API): add `-DOMNICHAIN_TONE3000_CLIENT_ID=t3k_pub_…` to the first `cmake` line. Without one the feature is
simply left out. CI reads it from the repository variable `TONE3000_CLIENT_ID` (Settings → Secrets and variables →
Actions → Variables). Never use the secret key (`t3k_cs_…`); the build refuses it.

### Automatic builds (GitHub Actions)

Every push to `main` runs the DSP stress test, then builds Windows (Visual Studio), macOS (universal, ad-hoc signed,
both Audio Units checked with Apple's `auval`) and Linux (checked with Steinberg's VST3 validator) in parallel, and attaches the three packages to the run.
Download it from the **Actions** tab → latest run → *Artifacts* (you need to be signed in).

To publish a version anyone can download: **Actions** tab → *Build OmniChain* → **Run workflow**, type a version such as `v1.1`, and press Run.
(Pushing a git tag like `v1.1` does the same.) The zip then appears on the **Releases** page.

Code layout: `Source/dsp/` is the JUCE-free DSP engine (effects, chain, parameter catalogue). `Source/Plugin*` is the JUCE wrapper and GUI.
`tests/` holds an offline DSP stress test and a headless host test.

Adding an effect: add an entry to the `EffectType` enum and the `kInfos` table (`EffectInfo.cpp`),
write a class in `Effects.cpp`, and add it to `createEffect()`. The GUI and automation pick it up automatically.

Licence note: built on JUCE 7 under its GPLv3 option, which is fine for personal use and for sharing the source under GPLv3.
NAM support uses NeuralAmpModelerCore (MIT, Steven Atkinson) and Eigen (MPL2). CLAP support uses clap-juce-extensions (MIT).
The Windows app uses the Steinberg ASIO SDK under its GPLv3 licence option. ASIO is a trademark of Steinberg Media Technologies GmbH. NAM captures and IRs belong to their creators.
Check each pack's terms before redistributing it.
