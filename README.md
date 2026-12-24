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
  put one in `sounds/` and it's loaded at start (there's no Font setting;
  with several, a project's saved one, else the first by name). Each channel plays through its own *part* (channel
  1 is part 1, on MIDI channel 1), playing one preset, like a multitimbral
  GM module; a channel's **Sound** row picks it. (There's no Part setting:
  sets from the Tracker that share parts get one each as they load.) Sampler-output channels
  ("Mono") pick a sound per channel instead, one note at a time; their list
  starts with the samples, then the synth's presets, then the SoundFont's,
  so a sample stays the same whatever SoundFont is loaded.
- **The synth** (built in; listed after the SoundFont's presets): about 30
  presets to start from. Keys and mallets (FM Piano, E-Piano, Bell, Glass,
  Marimba, Kalimba, Clav, Organ), plucks, basses (Sub, Saw, Acid, Reese, FM),
  leads, pads (Warm, String, Glass, Air, Drone) and drums (Kick, Snare,
  Closed and Open Hat, Clap, Tom, Rim, Zap: the same pitch whatever the note).
  Each part plays its own copy, which the **Synth** page edits: two
  oscillators (sine, triangle, saw, square; FM from B to A; a detuned twin),
  noise, a pitch envelope, a resonant low / band / high pass filter with its
  own envelope, an amp envelope and an LFO. **Velocity** (on by default)
  sets how much a note's velocity moves it: soft notes quieter and darker,
  hard ones louder and brighter (the FM and filter opening). Edits are saved
  with the set.

  A patch's **Engine** (first on the Synth page) picks what makes the sound:
  **Classic** (the above), or one of two engines built on open-source
  module code (see License, below):
  - **Prism**, the macro oscillator: all 24 of its models (VA with a
    filter, phase distortion, the three six-op FM banks, wave terrain,
    string machine, chiptune, VA, waveshaper, two-op FM, grain, additive,
    wavetable, chords, speech, swarm, noise, particles, string, modal, and
    the bass drum, snare and hi-hat) with **Harmonics**, **Timbre** and
    **Morph** as on the panel, and **Out / Aux** blending its two outputs.
    A voice a note (16 of them). Its low-pass gate either **Pings** (each
    note strikes it, **LPG decay** and **LPG colour** as the knobs; the
    note's length doesn't matter) or follows **Envelope** (Env 1 opens it,
    as if LEVEL were patched: held notes sustain). **Env >** pitch, timbre
    and morph are the attenuverters with the internal envelope.
  - **Strike**, the resonator: modal, sympathetic strings, string, FM,
    sympathetic strings in chords (**Structure** picks the chord) and string
    with reverb; **Structure**, **Brightness**, **Damping** and **Position**
    as on the panel; **Polyphony** 1-4. Each note strikes it with its
    internal exciter and its voices take the notes in turn; they ring as
    Damping has them (a note's end and velocity don't change them).

  Their presets come after the Classic ones: Prism Pluck, VCF Bass, PD
  Lead, DX Keys and Bass, Terrain, Strings, Chip, Fold, FM Bell, Grain,
  Organ, Wavetbl, Chords, Speech, Swarm, Noise, Drops, String, Modal, Kick,
  Snare, Hat; Strike Modal, Mallet, Sympath, Pluck, FM, Chords, Verb. (A Mono
  channel reaches the first 48 sounds of its list: with no samples, the
  Classic presets and Prism's first 16.)
- **Samples** (`.wav`, 16/24/32-bit or float, mono or stereo, any rate): put
  them in `samples/`, in folders. They're listed after the SoundFont's
  presets in the **Sound** row, and load when the app starts.
  - **Pitched:** files named with a note (`C3.wav`, `Rhodes F#3.wav`;
    C4 = middle C, MIDI 60) make one instrument named after their folder.
    Each note plays the nearest file, repitched. A file's loop points (its
    `smpl` chunk) loop a held note.
  - **One-shots:** every other file is its own instrument, `folder/name`
    (`Kit 808/Kick`), played as recorded whatever the note. One a channel
    makes Euclidean drums: Kick on 1, Snare on 2, Hats on 3. A one-shot cuts
    off its own last hit.

## Mixer and effects

Every part (and each channel's Mono output) is a strip: **Volume** (100 as
played), **Pan**, a resonant low-pass filter (**Cutoff**, **Reso**), and sends
to a **Reverb** and a tempo-synced **Delay** (straight or ping-pong, its
repeats darker each time). Then **Master** and a limiter, so loud moments
don't clip. MIDI CCs from the modulators drive the strip: 7 volume, 10 pan,
74 cutoff, 71 resonance, 91 reverb, 93 delay. A setting a CC is holding shows
the CC's value in amber, until it's changed on the strip again.

## External MIDI

A part's **Out** (Mixer page) sends its notes, CCs and pitch bend **Here**
(the built-in sound), to **MIDI**, or **Both**, on the part's MIDI channel
(Part 1 = MIDI channel 1). Mono outputs always play here.
**MIDI out** (Settings, right column) picks the device:
- **Mac:** anything in Audio MIDI Setup (IAC, USB, Bluetooth MIDI connected
  there).
- **Android:** USB MIDI devices, and Bluetooth MIDI: choose **Scan Bluetooth**
  (allow Bluetooth the first time, then scan again), wait a few seconds, and
  the devices found join the list. Android can only connect *to* Bluetooth
  MIDI devices (synths, keyboards, adapters like CME WIDI), not be one.

The MIDI out list marks each device **USB** or **BT** (Bluetooth). A
Bluetooth device shows "(connecting)" until its link is actually up; if it
never comes up (pairing refused, out of range) the app gives up after 20
seconds, and a device that's unplugged or drops its link turns MIDI out
off, saying so, rather than still looking connected.

**Clock out** adds MIDI clock (24 a beat), start and stop. MIDI goes out
from its own thread, each message at its own time rather than in a burst
with each audio block, so the clock's pulses stay evenly spaced (a
receiver like AUM judges the tempo by their gaps) and external sounds line
up with the internal ones.
Bluetooth adds roughly 10-20 ms with some jitter; USB is tighter. A
Bluetooth link carries only a few hundred messages a second, so modulators'
CCs go out at most once every 25 ms each (the newest value), the Pocket's
own synth settings' CCs not at all, (spaced further while the link
is behind). A message the link can't take yet waits and goes again, in
order, so a clock pulse comes a little late rather than not at all; the
Mixer page's MIDI line says "catching up" meanwhile, and counts any lost
("12 lost") if it falls far behind: then send fewer strips to MIDI, or
use USB.

**Record** (Settings, right column) set to With Start: Start then records
until you stop, and the header shows REC and the time. Each take goes in
`recordings/<date> <time>/` in the app's folder: `mix.wav`, the stereo
master as you hear it, and a file for each strip a playing channel uses
(`ch1 Bass.wav`, `ch2 Pads.wav`), with its
volume and pan but before the reverb, delay and Haze. All are 24-bit,
48 kHz, the same length, and start together, so they line up in a DAW;
they run on 2 seconds after stop for the effects to ring out. Only the
app's own sound is recorded, not what a MIDI device plays.

No SoundFont comes with the app: it starts on the built-in synth, with
`assets/sets/tracker-current.eus` copied into `sets/` on first run. For
piano or GM sounds, add a free SoundFont to `sounds/`, such as
GeneralUser GS or a Salamander Grand Piano conversion. It loads when the app
starts. With two or more in `sounds/`, a **SoundFont** row appears in
Settings (right column) to pick which one is loaded; the choice is saved.

## Building on the Mac

    brew install sdl2
    make run

Or with SDL2 built from its source (`./configure --prefix=<this folder>/external/sdl2-mac
--disable-shared && make install`), which `make` uses when it's there.

`make` points at the engine in `../tracker-custom/core/source`
(`make ENGINE=...` for elsewhere).

`tools/render.cpp` renders a set to a WAV with no screen or audio device:

    c++ -std=c++17 -O2 -Isrc -Iexternal -I../tracker-custom/core/source tools/render.cpp \
        src/player.cpp src/sound.cpp src/fx.cpp src/samples.cpp src/midi.cpp src/tsf_impl.cpp \
        ../tracker-custom/core/source/euclid/euclidEngine.cpp \
        ../tracker-custom/core/source/euclid/euclidSets.cpp -o build/render
    build/render sets/tracker-current.eus - 8 out.wav 100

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

**Retroid Pocket Nova** (1280 x 960, four face buttons, two sticks): the
same APK. The screen shows the same layout, scaled, with narrow bars at the
sides. The Nova has no C or Z, so the **right stick click** is C (tap for
the progression, hold with the D-pad for a key change) and the **right
stick** is Z: push up for Heat, down for Cool, for as long as you hold it.
The **left stick** moves around: up / down
is L1 / R1 (previous / next channel), left / right L2 / R2 (previous / next
page; held left, it's L2's Stack). The face buttons work by position, as on
the Classic: the bottom one is A (hold it to change a setting) though the
Nova labels it B, and the right one is B; X and Y the same way. **Buttons**
(Settings, right column) set to By label swaps them to match the Nova's
labels instead; it's kept in pocket.cfg.

**Button test:** Select + Y shows what each button sends (and what it's
taken as) at the bottom of the screen, for checking the mapping.

## Buttons

| Handheld | Mac key | |
|---|---|---|
| D-pad | arrows | move between settings; left/right swaps the channel and global columns (Mods: moves between A-D) |
| A held + D-pad | Z + arrows | change the setting: left/right by 1, up/down by more |
| B | X | mute the channel (on letting go) |
| B held + up / down | X + arrows | the channel's pulses, one more / fewer |
| B held + left / right | X + arrows | rotate the channel's rhythm |
| C | C | progression on/off (the Prog row's), at the launch point (on letting go) |
| C held + D-pad | C + arrows | a key change to a neighbour: up the IV (gospel), right the V (Lydian), down the bVII, left the vi (drift); lands two or three bars after the launch point and stays |
| X held | A | **Fill**: more pulses on every channel; left / right for how many (+1 to +16), up / down lifts the range (the higher octaves, up to +3; SEQ channels, which play their own notes, go up an octave a step instead, up to +2) |
| Y held | S | **Freeze**: everything holds, notes ringing (at the loudness it had); left / right slides them toward the next notes, up / down adds octaves on top (each held note an octave or two up, softer); let go to carry on (while playing) |
| Z held | D | **Heat**: builds over 4 bars, a crescendo: every channel louder (velocity, and its level up to +3 dB, so held notes swell too), shorter (gate), wider (range) and busier (pulses). **Down: Cool** instead, a diminuendo: softer (velocity, and down to -9 dB), longer, narrower and sparser (fewer notes, by chance); up: back to Heat. Let go and it's back as it was at once: a subito |
| L1 / R1 | Q / E | previous / next channel |
| L2 / R2 | 1 / 3 | page: Settings, Mods, Lanes, Mixer, Synth, Sets (L2 tapped) |
| L2 held | 1 held | **Stack**: changes wait, and land together at the launch point when L2 is let go |
| Select + D-pad | Tab + arrows | the channel's notes: up an octave (up), down an octave (down), up a fifth (right), up a fourth (left), through its Transpose (an octave folded back past ±24). After fifths up, left takes them back down a fifth at a time to where it was, and only then goes up a fourth; after fourths up, right does the same |
| Select + X | Tab + A | the channel's notes the other way round (Order Back, or Fwd again) |
| Select + Z | Tab + D | the channel's notes twice as fast (Division: 1/4 to 1/8, 1/8 to 1/16, 1/16 to 1/32, 1/8T to 1/16T); again: back |
| Select + A | Tab + Z | undo: the music as it was before the last edit (notes, rhythms, lanes, key, scenes launched, these transforms), up to 32 steps back, landing at the launch point; sounds and the mix aren't in it |
| L2 + Select + D-pad | 1 + Tab + arrows | a move (A up, B right, C down, D left) into the stack |
| Select + L1 / R1 | Tab + Q / E | while Select is held, which channels Select + B acts on: All, Bed, Bass, Melody, Drums, Bed + Melody (back to All when Select is let go) |
| Select + B | Tab + X | mute the scope's channels, or bring them back, at the launch point (Bed + Melody: Drop, the groove alone). With no role picked, it first brings back a role the last Select + B took out |
| Start | Return | play / stop |
| Select + Start | Tab + Return | quit (saves); either order, or Settings' **Quit** row |
| Select (tap) | Tab | **help**: every shortcut on one screen (any button closes it) |

**Assignable X, Y and Z** (Settings, right column: X button, Y button, Z
button; the right stick is Z on the Nova): each plays, while held, one of
Fill, Freeze, Heat (the defaults) or:
- **Modes**: every channel but the drums (Role) in one mode, each starting
  from the note nearest its last; left / right picks it (Arp up, Arp
  up-down, Scale up, Scale up-down, Scale in 3s / 4s / 5s, Arp 4ths / 5ths,
  the jazz patterns, Walk, Random, Walking bass). Channels keeping their own key play on.
- **Chords**: every single note a chord; left / right picks it (Triad, 7th,
  9th, 11th, 13th, 6/9, Shell, Rootless, Altered, Sus2, Sus4, Power,
  Quartal, the dyads), up / down inverts it.
- **Double time**: everything but the drums faster or slower; left / right:
  Double time, Half time, Four times, Triplets. Let go and they're back in
  step with the bar, as if they'd never changed.
- **Spread**: every chord opened up; left / right: Open, Wide, Widest,
  Drop 2, Drop 2+4.
- **Transpose**: everything but the drums up or down; left / right: +4th,
  +5th, +8va, -4th, -5th, -8va.

Each remembers what it last picked, so a press goes straight back to it,
and the header shows what's playing (ALL ARP UP, ALL 7TH...). The help
screen shows what each key is set to.

**Sticking them:** tap X, Y or Z twice quickly and it
stays on as it is (the header says STUCK), so you can let go and use the
D-pad for anything else: Heat keeps building, Fill keeps its pulses and
range, Freeze holds. It doesn't stop between the two taps (a
quick tap stays on a moment, waiting for the second). Already holding one,
say Freeze slid toward the next notes: tap **B** and it sticks just as it
is. Hold the button again to change it with the D-pad as usual (it stays
stuck when you let go); tap it once to turn it off. Launching a scene or
Home lets go of everything stuck, as does stopping. Saving a scene (A + B) with Fill, Modes,
Chords, Double time, Spread or Transpose on bakes them in: the scene keeps
them as its channels' own settings (Mode, Chord, Division, Transpose,
pulses), so it plays that way with nothing stuck. Heat and Freeze aren't
saved. (Double time leaves a channel already at 1/32 as it is: there's no
faster division; triplets likewise from 1/4 and 1/16T.)

**Stack** (hold L2): make several changes and they wait, then land on the
same beat when you let go of L2 (at the next launch point): start a
progression (C, or a key change with C + the D-pad), put the melody into
dyads, mute the bed (B, or Select + B for a role), change pulses (B + the
D-pad), the key, any channel setting. The footer lists what's stacked, and
the channels in it have amber numbers; a rhythm change previews in its
strip. Let go without changing anything and L2 is a page back, as ever.
The effects (Haze, the reverb and the delay, on the Mixer page) wait and
land with the rest. Sounds, the mixer strips and the Synth page change at
once while you hold L2 (so you hear what you pick), and they're kept with
the stack's move; scenes,
sets and projects launch on their own (let go of L2 first). Fill, Freeze and
Heat are played live, so they aren't stacked.

**Moves** (the Sets page, under the set slots): a stack kept to play again
over any scene. Launch a stack you like, then **A + B** on a Move tile keeps
it. What it changed is kept as changes, so it does the same thing to
different music: amounts relative (pulses +2, octave up, key up a 4th, a
strip's volume +10, its Haze send, the reverb level), choices as they
were (chord Dyad 3rd, mode, mutes, a progression, a sound by its name, a
synth setting, Haze's mode), a modulator or lane as it was, whole, and
channels by their role where they have one (the Melody, the Bed), so a
move finds them in any set. **A + left / right** on the tile sets when it
comes back: it stays, or after 1, 2, 4 or 8 bars, when what it changed goes
back on the launch point (each setting only if it's still as the move left
it). Play one with **L2 + Select + the D-pad** (up A, right B, down C, left
D), on its own or with whatever else is in the stack, or with A on its
tile. Moves are the project's: saved with it (and between runs), not with a
set slot; the Tracker doesn't have them.

**Groove** (a channel's settings, after Division; the list scrolls):
**Swing** (every second step later, up to 75%), **Lay back** (every step a
little late, behind the beat), **Ghosts** (a second, quiet Euclidean
pattern on the rests, replaying the last notes softly) and **Avoid** (rest
wherever another channel plays: a bass avoiding the kick makes one line
with it). Saved in the set; the engine does them, so the Tracker has them.

**Role** (a channel's settings, under On): what the channel is for: Bed,
Bass, Melody or Drums. **A + B on the Role row** sets the channel up for it
(its rhythm at the launch point; its sound and mix too):
- **Bed**: slow (1/4), two pulses in 8, 7th chords voice-led, held legato,
  octave 4, Warm Pad.
- **Bass**: roots and fifths in SEQ, 1/8, five pulses in 16, Saw Bass,
  avoiding the Kick (or the first Drums channel).
- **Melody**: a walking line, 1/16, seven pulses in 16, octave 5 over two,
  85% chance, an accent modulator on velocity, E-Piano.
- **Drums**: one fixed-pitch drum (by its sound's name: Kick, Snare, Hat...), four
  pulses in 16.

Each setup also places the part in the mix, near or far: a melody louder,
bright and fairly dry; a bed quieter, darker and wet; bass and drums dry.
Roles are saved with the set, slots and projects. Mutes then work per role:
holding Select, L1 / R1 picks the scope and Select + B takes those channels
out (or brings them back).

**Mode** (a channel's settings, and the Mode lane): SEQ (your notes),
Random, Walk, Scale up, Scale up-down, Arp up, Arp up-down, and the scale
patterns: **Scale in 3s, 4s, 5s** (groups of notes up the scale, each group
a step higher: C D E, D E F, E F G...) and **Arp 4ths, Arp 5ths** (the scale
stacked in fourths or fifths across the range: C F B E..., C G D A...).
Then modern jazz patterns, each a cell played on every step up the scale:
**Digital 1235** (C D E G, D E F A...), **Broken 3rds** (C E, D F, E G...),
**Triads up** (C E G, D F A...), **7ths up** (C E G B, D F A C...),
**3-5-7-9** (the upper structure: E G B D, F A C E...), **Triad pairs**
(the triads on 1 and 2 in turn, C E G D F A, then an octave up) and
**Quartal cells** (three notes in 4ths: C F B, D G C...). They follow the
channel's scale, so pick it to colour them: Dorian, Lydian, the bebop or
altered scales. **Order** turns them round: Back comes down (E D C, D C B...), Ping-pong
goes up and back down. The Mode row also lists them coming down, after the
other modes (**Scale in 3s down**... **Quartal cells down**): each is the
pattern with Order set to Back, and picking one going up sets Order back to
Fwd. Range sets how far they climb.

**Walking bass** (a Mode): the chord's root on its first pulse, then scale
steps toward the next chord's root (a chord tone on each beat), and on the
step before the chord changes a note a semitone off it (or its fifth)
leading in. With a progression it walks the changes; without one, the key's
chord a bar at a time. Quarter notes (Division 1/4, Pulses = Steps) walk
like a jazz bass; Octave and Range keep it low.

**Chord** (a channel's settings, and the Chord lane): Single, Triad, 7th,
9th, Sus2, Sus4, Power, Quartal, and the two-note dyads: **Dyad 3rd, 4th,
9th, 11th**, and (after the jazz chords) **6th** and **10th** (a 3rd an
octave up), the note and one more that many steps up the scale, so the
interval follows the key (a major third on C in C major, a minor one on D).
Then the jazz chords: **11th**, **13th** (1 3 5 7 9 13), **6/9**, **Shell**
(1 3 7), **Rootless** (3 5 7 9, the note played left out: a pianist's left
hand) and **Altered** (1 3 b7 #9 b13, in semitones, whatever the scale).
**Spread** past Widest has the jazz voicings: **Drop 2** (the second note
from the top an octave down) and **Drop 2+4** (the fourth too).

**Language** (a channel's settings, under Chord %) is for single-note lines:
**Guide tones** puts the chord's 3rd or 7th on each beat; **Bebop** puts a
chord tone on each beat and makes the step before each beat a chromatic note
a semitone off it, leading in (from above or below). **Phrase** makes a line
breathe: it plays so many bars, then rests so many (Play 2, rest 2...),
counted from Play, and picks up where it left off.

With **Heat harmony** on (Settings, right column; on by default), Heat also
plays more outside as it builds: triads become 7ths and then 9ths, 7ths 9ths
and then 13ths; single notes take guide tones, then bebop's approaches; a
walking bass steps chromatically more often; and past two thirds each
dominant chord (Mixolydian, Altered, Phrygian dominant) gets its tritone
substitute. Cool plays plainer: triads and guide tones. Let go and it's back
to the written harmony. Off, Heat only moves loudness, length, range and
density.

**Prog** has the jazz progressions after the others: **Blues** (12 bars),
**Jazz blues** (with its ii-Vs, the #IV diminished and VI altered),
**Minor blues**, **ii-V-i minor** (Locrian ii, Altered V), **Tritone ii-V**
(bII7 for the V), **Rhythm A** and **Rhythm bridge** (rhythm changes),
**AABA form** (32 bars), **Fifths cycle**, **Major 3rds cycle** (Coltrane's
cycle) and **Modal vamp** (Dorian, up a half step and back).

**Voice lead** (a channel's settings, under Spread): each chord is voiced
nearest the one before. The bass (the chord's lowest note) stays where the
channel put it; the upper voices keep their notes but move by octaves to
the places closest to the last chord's, so common tones hold and the rest
move by step instead of the whole chord jumping. Saved in the set (the
engine does it, so the Tracker's firmware has it too).

A channel is shown by the name of the sound it plays (there's no Name
setting; names given on the Tracker are kept in the set but not shown).
A channel's on / off is its **On** row (Settings, left column): staged, so
it changes at the launch point; **B** mutes at once. The amber pill in the
header shows a Fill, Freeze or Heat while it's held, and the footer what the
D-pad does with it; Fill's amount is remembered. On the
**Set**
row, A + D-pad picks a file and letting go of A loads it (a set while
playing starts at the launch point).

**Mods** shows the channel's four modulators (A-D) side by side, each with
a graph of its last two seconds and only the settings that apply: Rate and
Phase for the smooth shapes, the rhythm for the Euclidean ones, Target for
Mod amount / Mod rate, CC, Delay and Fade for MIDI CC and Fine pitch.

**Dest** also lists the channel's own sound, after the engine's
destinations: its strip (Volume, Pan, Strip cutoff, Strip reso, Reverb,
Delay and Haze sends), then every setting of its synth patch on the Synth
page, for the engine it's on (a Prism channel offers Model, Harmonics,
Timbre, Morph...; Strike its Structure, Brightness, Damping...). The
modulator moves the setting around where it's set, each audio block, on a
Part or Mono channel alike (Amount 100%: the setting's whole range), and
the setting itself stays as it was saved. Each is a MIDI CC underneath, so
the Tracker sends the same to a MIDI device; other CCs reach the SoundFont
(expression 11, sustain 64).

Right past D are the **master modulators**, M1-M4, for the effects: Dest
is one of the reverb's, the delay's or Haze's settings (size, damp, level,
feedback; Haze's position, size, pitch, density, texture, feedback,
spread, reverb, level), with a smooth shape (sine, triangle, square, saws,
random steps, smooth random, drift), Amount, Rate and Phase. Synced rates
run with the music from Play; free ones (Hz) run all the time. They're saved
with the sounds and mix, so scenes keep them too.

**Lanes** starts with the channel's **Notes**: the list SEQ mode plays, one
entry a pulse (Notes: how many, up to 16; Order; Mode). A + left / right
moves a note a semitone, A + up / down an octave; editing past the end adds
notes; A + B ties a note to the one before, so they play together as a
chord. The entry playing is ringed in amber.

**Prog** (Settings, right column) lists the progressions by how they fit
the key and scale you're in: first the ones whose every chord is in it,
then ones that start in it and borrow a few notes along the way (fewest
first), then ones whose first chord isn't in it, so the key changes as
they start. A dot after "Prog" says which the one shown is (teal fits,
amber borrows, red starts elsewhere), and on the Prog row the footer says
how: "Fits C Major", "Starts in C Major, borrows Bb along the way",
"Starts in C Minor (Eb): the key changes as it starts". The order follows
the key, so change the key or scale and it changes.

**Prog** also lists **key changes** after the
progressions, in the manner of Keith Jarrett's solo concerts: long vamps,
modal colour, gospel plagal motion, moves through a shared pedal or scale.
"Koln to bVII" (a Dorian vamp until its bVII is home), "gospel to IV",
"bVII home", "Lydian to V", "drift to vi", "minor to III", "half-step slip",
"darken" (Mixolydian to minor), "up a step, sus", "up a 3rd". **C** plays one
once, and when its last chord comes the key stays there (the Key and Scale
rows show it). Play another from the new key to keep moving.

**Pitch lanes** (Settings, right column) is the Tracker's Perform >
Progression setting: **Off in prog** rests the channels' pitch lanes while a
progression plays, so they don't fight its chords; **Play** keeps them.
It's saved in the set (and starts as Off in prog).

**Held notes** (Settings, right column): what happens to notes still
sounding when the key changes (a progression's next chord, a key change
landing). **Cut clashing** (the default) releases the ones that aren't in
the new key, so common tones and pedal points ring on but a held E doesn't
sour a move to Ab; **Keep** lets every note ring to its gate; **Cut all**
releases them all. Not while Freeze holds them. Voicing, Pitch lanes and
Held notes are kept with the set, the slots and projects.

**Transform** (the Notes editor's fourth chip): pick Invert, Reverse,
Rotate (each pulse takes the notes before's; the rhythm stays), Up a step or
Down a step (in the key) with A + left / right, then A + B applies it. Tied
chords keep their shape.

**Mutate scenes** (Settings, right column; A + right, let go): scene A
becomes what's playing and B, C and D each one meaningful change from it
(Clones) or from the one before (Generations): pulses, rotation, the notes
or mode, the chord, the octave, or the groove. The footer says what each
changed; launch them on the Sets page.

**Order** (the Notes editor's chip, and the Order lane) turns scales and
arps as well as SEQ: Fwd as the mode says, Back descending (Scale up, Arp
up), Pong up and down, Rand the run's notes in no order. Walk and Rand
modes are random already.

Below it are the lanes: Pitch (the Shift lane:
semitones or scale steps added to the notes) and Mode, Division, Order,
Chord, Sample, Pulses and Grace (each step sets that setting, or `-` for the
channel's own). Right goes into the one picked: its On, Length, Advance (and
Units for Pitch), then its 32 steps as bars in two rows of 16. A + left/right
changes a step by 1, A + up/down by an octave (pitch) or 4; A + B clears it.
Drawing on a lane that's off turns it on. In the list, A + D-pad turns the
lane on or off.

**Grace** (the last lane) puts quick notes before a pulse's note: Up1 / Dn1
(from the scale step above or below), Lead (a semitone below), Up2 / Dn2 and
Up3 / Dn3 (two or three steps running into it), Mord (the note, above, the
note), Turn (above, the note, below, the note) and Flam (the note twice).
They play on the beat and the note comes in just after (1/96 each, about
25 ms at 100 bpm, squeezed into half a step on fast divisions), softer than
the note, leading into a chord's top note. For "every Nth note", set Advance
to Pulse and Length to N, with a grace on one step and the rest `-`. On a
one-shot sample (a drum) any grace is the same hit again: a flam, or a drag.

**Transpose** (after Grace) moves whatever the channel plays: down an
octave, a 5th or a 4th, 0, or up a 4th, a 5th or an octave (-8va, -5th,
-4th, 0, +4th, +5th, +8va, the bars low to high), in semitones on top of
the key. With Advance on Cycle it moves the line a cycle at a time (0,
+4th, +5th, 0 walks a riff round I IV V I); on Step or Pulse it jumps notes
within the line. Like the Pitch lane, it's off while a progression plays
when Pitch lanes is "Off in prog".

**Mixer** has a strip for each channel (its part's, or its Mono output's),
then **Effects** at the right: left /
right moves along them, up / down through the settings. Each strip sends
to the reverb, the delay and **Haze**; right again from Effects shows
Haze's own settings.

**Haze**, the granular processor, is wet only, at its own 32 kHz: what the strips send it goes into its buffer,
and comes back by **Level**. Its four modes: **Granular**
(grains of the buffer: Position where from, Size how long, Pitch, Density
how many (under noon evenly, over noon at random), Texture their shape),
**Stretch** (time-stretched and pitch-shifted), **Looping dly** (a delay:
Position its time, Pitch shifting it) and **Spectral** (a phase vocoder:
Texture quantizes, Density the refresh, Size warps). In Stretch and
Looping dly, Density diffuses and Texture filters (low-pass under noon,
high-pass over). **Feedback**, **Spread** and **Reverb**
are the Blend knob's other three; **Freeze** holds the buffer, so it
plays on with nothing sent. **Pitch from** sets a channel whose notes move
the pitch, as a sequence: each note it plays shifts Haze by its distance
from the key's root in octave 4 (C4 in C, so C3 is -12, G4 +7), on top of
Pitch, and holds until the next (to ±48 semitones). The channel still plays
its own sound: to use it only as Haze's sequence, turn its strip's Volume
down (its sends go with it) and send other strips to Haze, which then
plays their sound at its notes.
(The upstream code it's built on, since 2023,
has its stretch mode silent; it's fixed here, as `external/mutable/README.md`
says.)

**Synth** edits the channel's synth sound (when its Sound is one of the
synth's): its engine's cards (Classic four, Prism four, Strike two), left /
right between them, A + D-pad to change a setting, A + B back to the preset.

**Sets** has the 8 set slots and the scenes, as the Tracker keeps them:
**A** (on letting go) loads a slot or launches a scene, **A + B** saves what's
playing into it. Scenes A-D are snapshots of all 8 channels and the key;
launching one lands at the launch point. **Home** is the set as it was
saved (A on it plays it; A + B keeps what's playing as home). Scenes keep
the sounds and mix too: each channel's sound and synth settings, its strip
(volume, pan, filter, sends) and the effects, and launching one brings
them on its launch point with the music (just ahead of it, so the notes
on it play the new sound); Home brings back its own. Scenes saved before
this version have none kept, so they leave the sounds as they are. A new
project starts with set 1 loaded (empty), so scenes saved before you load
anything are set 1's, and loading set 1 later brings them back rather than
losing them; the same at start-up when no set is loaded and set 1 is empty.

Some edits are **kept in a scene automatically**: leaving it (launching
another scene or Home, loading a set, closing the app) writes into it, and
the loaded set's files, each of its channels' **modulators** (A-D), its
**lanes** (Pitch, Mode... Transpose), its **synth settings** (where the
channel still plays the scene's sound) and the **master modulators**
(M1-M4). Everything else (notes, rhythms, the key, which sound, the mix,
the effects) stays as you saved it with A + B, so a scene keeps its own
sounds and a live tweak to them doesn't stick. A scene launched for one role
keeps only those channels' edits.

Loading a slot shows its scenes and home but doesn't play them: what's
playing (set 1's scene A, say) plays on until you launch one of the new
set's scenes or its Home, and its sounds and mix come with that. An empty
slot loads too, with empty scenes: A + B on a scene saves what's playing
into it, and the set (its home what was playing then). Scenes and home
saved with A + B go straight into the loaded set; A + B on a slot saves
what's playing as that set's home, with the scenes shown.

While something waits for the launch point (an edit to a rhythm or the key,
a key change, a scene or set), the header counts the beats to it. **Launch**
(Settings) sets how often that comes: Bar or 2 bars for quick shifts, 4 bars
for slow ones.

Edits are heard straight away (rhythm and key changes at the launch point,
as on the Tracker with Shift held).

## Files

- `sets/` - set files (`.eus`), as on the Tracker's card: `current.eus` and
  `current.scn` (the working state and its scenes, saved on quit and when
  Android puts the app away, loaded at start), and the slots `set1.eus` to
  `set8.eus` with their scenes (`set1.scn`...) and the Pocket's sounds and
  mix (`set1.pocket`...), and each scene's sounds and mix beside its scenes
  (`current.pscn`, `set1.pscn`...; the Tracker ignores them). (Older versions kept the working state in
  `pocket.eus`; it's read once if there's no `current.eus`.)
- `projects/NAME/Euclid/` - a whole project: the working state, its scenes,
  the 8 slots and theirs, and the Pocket's sounds and mix for each, laid out
  as a Tracker project's `Euclid/` folder (copy one either way). **Project**
  (Settings, right column) opens one, after asking: let go of A and the
  footer asks, **C** opens it and any other button leaves things as they
  are. **New (empty)** (asked the same way) starts a clean slate (each channel's music cleared, the slots and scenes
  emptied; the sounds stay); **Save project** saves as a new "Project N" or
  over the one open (a new one takes the lowest free number). **Delete
  project** (A + right picks one, let go of A) asks too: **C** deletes its
  folder for good. Deleting the open one leaves what's playing, unsaved.
  Opening or starting afresh first copies what's in `sets/` to
  `sets/Previous/`.
- `sounds/` - SoundFonts.
- `samples/` - WAV files, in folders (see Sound).
- `pocket.cfg` - the same as a `.pocket` file, plus the MIDI device and
  clock, for next time.

### With the Tracker

A set file is the Tracker's own (the same code writes it), and the Pocket
keeps them as the Tracker does, so copying the whole `Sets/` folder either
way carries the working state, the 8 slots and every scene. A
set carries the 8 channels (rhythms, notes, modes, chords, modulators,
lanes), the key and the progression. It doesn't carry the tempo (on the
Tracker that's the project's), and the Tracker ignores the `.pocket` file.
A Polyend Tracker *project* (patterns, songs, its instruments and samples)
can't be opened here. A channel's sound differs between the two: on the
Tracker it's whatever is on that MIDI channel or that sample instrument of
the project; here it's the part's sound in this list.

## Plan

1. Mac: engine + SoundFont piano + a first screen. *(done)*
2. More of the Tracker's pages: SEQ note entry, modulators *(done)*, Shift lanes *(done)*, the
   Perform page (Freeze, chord and mode tools), scenes and chains.
3. Android: an APK for the Retroid. *(first build: SDL's AAudio output;
   latency and the button mapping to check on the device, Oboe if needed)*
4. MIDI out (USB, Bluetooth) *(done)*, samples *(done)*, a mixer with effects
   *(done)*, a synth of its own *(done)*; next: MIDI in (sync to a clock).

## License

EUCLID Pocket is free and open source under the [MIT License](LICENSE).
Third-party components keep their own licenses: see [NOTICE.md](NOTICE.md).
Prism, Strike and Haze are built on Émilie Gillet's open-source code for the
Plaits, Rings and Clouds modules (MIT).
