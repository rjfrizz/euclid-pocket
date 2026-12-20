#pragma once

#include "euclid/euclidEngine.h"
#include "fx.h"
#include "recorder.h"
#include "samples.h"
#include "synth.h"

#include <stdint.h>
#include <string>
#include <vector>

struct tsf;
namespace mi
{
class Clouds;
}

// The instruments and the mixer.
//
// Sounds: a SoundFont's presets (any .sf2, played with TinySoundFont), the
// built-in synth's presets (synth.h), then the sample instruments from
// samples/ (samples.h). One list, so a part or a Mono channel picks a sound
// by its index in it. A part playing a synth preset plays its own copy of
// it, which the Synth page edits.
//
// Strips: parts 0-15 are the engine's MIDI channels 1-16, each playing one
// sound, as a multitimbral module would; strips 16-23 are the engine's
// Mono (sampler) output, channel 1-8, which picks its sound per note. Every
// strip has its own filter, volume, pan and sends to a reverb and a delay;
// and Clouds (Mutable Instruments' granular processor, mutable.h); then a
// master volume and a limiter.
//
// Everything but load(), setSamples() and the names runs on the audio
// thread, under the player's lock; the screen takes the lock to change the
// mix.
class Sound
{
  public:
    static constexpr int kParts = 16;
    static constexpr int kSamplerParts = 8;
    static constexpr int kStrips = kParts + kSamplerParts;

    enum Out
    {
        kInternal = 0,
        kMidi,
        kBoth,
    };

    // A strip's settings, 0-127 like MIDI (pan -64..63). MIDI CCs to a part
    // (7 volume, 10 pan, 74 cutoff, 71 resonance, 91 reverb, 93 delay)
    // take over a setting until it's changed here again.
    struct Mix
    {
        int volume = 100;
        int pan = 0;
        int cutoff = 127;
        int resonance = 0;
        int reverb = 0;
        int delay = 0;
        int out = kInternal; // parts only: this one, an external MIDI device, both
        int clouds = 0;      // the send to Clouds
    };

    struct Fx
    {
        int reverbSize = 80;
        int reverbDamp = 60;
        int reverbLevel = 90;
        int delayTime = 5; // Delay::timeName
        int delayFeedback = 45;
        int delayPingPong = 1;
        int delayLevel = 80;
        int master = 100;
        // Clouds: its knobs (0-127; pitch in semitones), its mode
        // (mi::cloudsModeName) and its return.
        int cloudsMode = 0;
        int cloudsPosition = 40;
        int cloudsSize = 64;
        int cloudsPitch = 0;
        int cloudsDensity = 80;
        int cloudsTexture = 64;
        int cloudsFeedback = 20;
        int cloudsSpread = 64;
        int cloudsReverb = 40;
        int cloudsFreeze = 0;
        int cloudsLevel = 90;
        // Pitch from: 0 off, or a channel (1-8) whose notes move Clouds'
        // pitch (from the key's root in octave 4, added to Pitch).
        int cloudsPitchFrom = 0;
    };

    // A note a channel played (Player): Clouds' pitch follows it while
    // Pitch from names that channel. Semitones from the root.
    void cloudsFollow(int semitones) { cloudsNote = semitones; }
    void cloudsFollowReset() { cloudsNote = 0; }

    Sound();
    ~Sound();

    // Replaces the SoundFont (nullptr or a bad file: none, so the list
    // starts with the synth's presets).
    // Call with the player's lock held. Keeps each part's preset number.
    bool load(const char* path);
    bool hasSoundFont() const { return font != nullptr; }
    const std::string& fontName() const { return name; }

    // The sample instruments. Call with the lock held (it stops the voices
    // playing samples).
    void setSamples(std::vector<SampleInstrument>&& s);
    int sampleCount() const { return static_cast<int>(samples.size()); }

    void setSampleRate(int rate);
    void setTempo(float bpm) { tempo = bpm; }

    // The sounds: the SoundFont's presets, the synth's, then samples.
    int presetCount() const;
    const char* presetName(int index) const;
    int firstSynth() const { return fontCount(); }
    int firstSample() const { return fontCount() + synth::presetCount(); }
    // A Mono output's sound: its own order, samples first, then the synth's
    // presets, then the SoundFont's, so a sample stays the same sound
    // whatever SoundFont is loaded (and within the engine's 48).
    int monoSound(int instrument) const;
    int partPreset(int part) const;
    void setPartPreset(int part, int index);
    // A part's sample instrument by name, for saving ("" for a preset).
    std::string partSampleName(int part) const;
    bool setPartSampleByName(int part, const std::string& name);

    // The synth patch a strip plays (a part's own copy, or a Mono output's
    // last), or nullptr if it isn't playing the synth. Edit it with the
    // lock held.
    synth::Patch* stripPatch(int strip);
    int stripSynthPreset(int strip) const { return synthPreset[strip]; }
    bool patchEdited(int strip) const;
    void resetPatch(int strip); // back to its preset
    void stopPatch(int strip);  // silences the notes playing its patch (its engine changing)

    Mix& mix(int strip) { return mixes[strip]; }
    Fx& fx() { return effects; }
    // A setting changed from the screen: drops that CC's hold on it.
    void mixEdited(int strip);
    float stripPeak(int strip) const { return peaks[strip]; }
    // A CC's value holding a strip's setting (7, 10, 74, 71, 91, 93), or -1.
    int heldValue(int strip, int cc) const;
    float limiting() const { return limiter.reduction(); }

    void noteOn(int part, int note, int velocity);
    void noteOff(int part, int note);
    // Sampler output: one note at a time per channel, the sound chosen per note.
    void samplerOn(int ch, int presetIndex, int note, int velocity);
    void samplerOff(int ch);
    void controlChange(int part, int cc, int value);
    void pitchBend(int part, int value); // -8192..8191
    void allOff();

    // Interleaved stereo.
    void render(float* out, int frames);

    // Modulation targets: a strip's mix (volume, pan, cutoff, resonance,
    // reverb, delay and Clouds sends), then its synth patch's settings. A
    // channel's modulator reaches one as a MIDI CC (its CC number below),
    // so the Tracker sends the same to a MIDI device; here the player adds
    // the modulator's output straight on, each block, as `offset` (-1..1,
    // of the setting's whole range).
    static constexpr int kMixTargets = 7;
    static constexpr int kModTargets = kMixTargets + synth::kParamCount;
    static int targetOfCc(int cc); // -1 for a CC that's no target
    static int ccOfTarget(int target);
    void clearModOffsets();
    void addModOffset(int strip, int target, float offset);

    // The master modulators: four, on the effects (Fx), smooth shapes only.
    // A Mod's shape, amount, rate and phase; `cc` holds the effect (one of
    // kFxTargets + 1; 0 off). Their clock: the play position (micro-steps)
    // for synced rates, the sample count for free ones.
    static constexpr int kMasterMods = 4;
    static constexpr int kFxTargets = 14;
    static const char* fxTargetName(int target);
    euclid::Mod& masterMod(int i) { return masters[i & 3]; }
    float masterValue(int i) const { return masterNow[i & 3]; } // -1..1, as last heard
    void setClock(double microSteps, bool playing)
    {
        clockPos = microSteps;
        clockRunning = playing;
    }

    // Dynamics (Heat and Cool): every strip's level, in dB, glided to
    // (about 40 ms), so notes already sounding swell and fade too, before
    // the effects.
    void setDynamics(float db) { dynTarget = db; }

    // The recorder: the mix, and the strips it names (Recorder::strips).
    Recorder& recorder() { return rec; }

  private:
    static constexpr int kBlock = 256;

    tsf* font = nullptr;
    tsf* inst[kStrips] = {}; // copies of font, one a strip
    std::string name;
    int sampleRate = 48000;
    float tempo = 100;
    int fontPreset[kParts] = {};
    int partSample[kParts];  // a sample instrument, or -1
    int synthPreset[kStrips]; // the synth preset a strip plays, or -1
    synth::Patch patches[kStrips];
    synth::Engine synths;
    int samplerNote[kSamplerParts];
    std::vector<SampleInstrument> samples;

    Mix mixes[kStrips];
    Fx effects;
    int held[kStrips][6]; // CC values holding a setting, -1 none
    Filter filters[kStrips];
    Reverb reverb;
    Delay delay;
    mi::Clouds* clouds = nullptr;
    Recorder rec;
    int cloudsNote = 0; // Pitch from's last note (audio thread)
    std::atomic<float> dynTarget{0}; // dB (screen thread)
    float modOff[kStrips][kModTargets] = {};
    bool modAny[kStrips] = {};
    euclid::Mod masters[kMasterMods];
    float masterNow[kMasterMods] = {};
    float masterLevel[kMasterMods] = {}; // drift's walk
    int64_t masterCycle[kMasterMods] = {};
    double clockPos = 0;
    bool clockRunning = false;
    uint64_t freeSamples = 0; // the free-running clock
    float masterShape(int i, double cycles);
    void masterFx(Fx& f, int frames);
    float dynGain = 1;     // as heard, gliding to it
    float dynRamp[kBlock]; // this block's
    float recStrip[kStrips][2 * kBlock]; // each strip's block, for the recorder
    Limiter limiter;
    float peaks[kStrips] = {};
    float strip[2 * kBlock], reverbIn[2 * kBlock], delayIn[2 * kBlock], cloudsIn[2 * kBlock];

    int fontCount() const;
    void renderBlock(float* out, int frames);
    void stopStrip(int s);

    float partBend[kStrips];
    void loadSynth(int strip, int preset);

    // Sample voices.
    struct SampleVoice
    {
        const SampleData* data = nullptr;
        int strip = 0, note = 0;
        double pos = 0, inc = 1;
        float gain = 0, env = 0, attack = 0, release = 0;
        bool on = false, held = false, oneShot = false, releasing = false;
    };
    static constexpr int kSampleVoices = 64;
    SampleVoice svoices[kSampleVoices];
    void sampleOn(int strip, int instrument, int note, int velocity);
    void sampleOff(int strip, int note);
    void sampleRender(int strip, float* out, int frames);
};
