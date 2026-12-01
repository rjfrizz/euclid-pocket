# EUCLID Pocket

The EUCLID generative Euclidean sequencer, running on its own with built-in
sounds, for an Android handheld (the Retroid Pocket Classic: 1240 x 1080, a
D-pad, A B C / X Y Z, L1 L2 R1 R2). It's developed and run on a Mac too.

The sequencing engine is the Tracker's: `euclidEngine` and `euclidSets` from
[tracker-euclid](https://github.com/rjfrizz/tracker-euclid), compiled
unchanged. Rhythms, chords, spread, progressions and set files are the same,
so a Tracker set (`Sets/*.eus`) plays here.

## Sound

- **SoundFonts** (`.sf2`, played with [TinySoundFont](https://github.com/schellingb/TinySoundFont)):
  put them in `sounds/`. Each of the engine's MIDI channels 1-16 is a *part*
  playing one preset of the SoundFont, like a multitimbral GM module; a
  channel's **Sound** row picks its part's preset. Sampler-output channels
  ("Mono") pick a preset per channel instead, one note at a time.
- **Built-in FM piano** when there's no SoundFont, so there's always a sound.

`assets/sounds/florestan-subset.sf2` (from TinySoundFont's examples) is only
for testing; it's copied into `sounds/` on first run, with
`assets/sets/tracker-current.eus`. For piano, try a free piano or GM SoundFont, such as GeneralUser GS
or a Salamander Grand Piano conversion.

## Building on the Mac

    brew install sdl2
    make run

Or with SDL2 built from its source (`./configure --prefix=<this folder>/external/sdl2-mac
--disable-shared && make install`), which `make` uses when it's there.

`make` points at the engine in `../tracker-custom/core/source`
(`make ENGINE=...` for elsewhere).

`tools/render.cpp` renders a set to a WAV with no screen or audio device:

    c++ -std=c++17 -O2 -Isrc -Iexternal -I../tracker-custom/core/source tools/render.cpp \
        src/player.cpp src/sound.cpp src/tsf_impl.cpp \
        ../tracker-custom/core/source/euclid/euclidEngine.cpp \
        ../tracker-custom/core/source/euclid/euclidSets.cpp -o build/render
    build/render sets/tracker-current.eus sounds/florestan-subset.sf2 8 out.wav 100

## Android (Retroid Pocket)

GitHub Actions builds the APK on every push (`.github/workflows/android.yml`:
SDL2 2.30.9 from source, the engine from tracker-euclid's `generative`
branch). Each push to `main` is also published as a release (`build-<run>`,
version `0.1.<run>`) with the `.apk` attached.

**With [Obtainium](https://github.com/ImranR98/Obtainium)**: add the app
from `https://github.com/rjfrizz/euclid-pocket`, and it installs and updates
from the releases. **By hand**: download the `.apk` from the latest release
(or `euclid-pocket-apk` from any run's Artifacts, for a branch), copy it to
the handheld and open it (allow installing from this source when asked). CI signs every build with the same release
key (kept in the repo's Actions secrets `POCKET_KEYSTORE_BASE64` and
`POCKET_KEYSTORE_PASSWORD`, not in the repo), so a new one installs over
the last. Local builds use Android's debug key, so they won't install over a
CI build.

On first start it asks for **All files access**: allow it, then start the
app again. Its files are then in **EUCLID Pocket/** on the internal storage
(`sets/`, `sounds/`), reachable by USB or any file manager. Without it they're
in `Android/data/com.rjfrizz.euclidpocket/files/`. The folder shows at the
bottom of the screen when the app starts.

To build locally instead: JDK 17, the Android SDK with NDK 27.2.12479018 and
CMake 3.22.1, SDL2's source in `external/SDL2`, then `gradle assembleDebug`
in `android/`.

**Button test:** Select + Y shows what each button sends (and what it's
taken as) at the bottom of the screen, for checking the mapping.

## Buttons

| Handheld | Mac key | |
|---|---|---|
| D-pad | arrows | move between settings; left/right swaps the channel and global columns (Mods: moves between A-D) |
| A held + D-pad | Z + arrows | change the setting: left/right by 1, up/down by more |
| B | X | mute the channel |
| C | C | progression on/off (the Prog row's), at the launch point |
| X | A | channel on/off |
| L1 / R1 | Q / E | previous / next channel |
| L2 / R2 | 1 / 3 | page: Settings, Mods, Lanes |
| Start | Return | play / stop |
| Select + Start | Tab + Return | quit (saves) |

Y clears a step on the Lanes page; Z is free. On the **Set** and **Font**
rows, A + D-pad picks a file and letting go of A loads it (a set while
playing starts at the launch point).

**Mods** shows the channel's four modulators (A-D) side by side, each with
a graph of its last two seconds and only the settings that apply: Rate and
Phase for the smooth shapes, the rhythm for the Euclidean ones, Target for
Mod amount / Mod rate, CC, Delay and Fade for MIDI CC and Fine pitch. With a
SoundFont, CC reaches TinySoundFont, which acts on volume (7), pan (10) and
expression (11), not on a filter.

**Lanes** lists the channel's lanes at the left: Pitch (the Shift lane:
semitones or scale steps added to the notes) and Mode, Division, Order,
Chord, Sample and Pulses (each step sets that setting, or `-` for the
channel's own). Right goes into the one picked: its On, Length, Advance (and
Units for Pitch), then its 32 steps as bars in two rows of 16. A + left/right
changes a step by 1, A + up/down by an octave (pitch) or 4; Y clears it.
Drawing on a lane that's off turns it on. In the list, A + D-pad turns the
lane on or off.

Edits are heard straight away (rhythm and key changes at the launch point,
as on the Tracker with Shift held).

## Files

- `sets/` - set files (`.eus`). `pocket.eus` is saved on quit (and when
  Android puts the app in the background) and loaded at start.
- `sounds/` - SoundFonts.
- `pocket.cfg` - tempo, the SoundFont, each part's preset.

## Plan

1. Mac: engine + SoundFont piano + a first screen. *(done)*
2. More of the Tracker's pages: SEQ note entry, modulators *(done)*, Shift lanes *(done)*, the
   Perform page (Freeze, chord and mode tools), scenes and chains.
3. Android: an APK for the Retroid. *(first build: SDL's AAudio output;
   latency and the button mapping to check on the device, Oboe if needed)*
4. USB MIDI out to hardware, a simple synth of its own.
