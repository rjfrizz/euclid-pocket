#pragma once

#include <string>

#include <stdint.h>

namespace mi
{
class PlaitsVoice;
class Rings;
} // namespace mi

// The built-in synth. A patch picks its engine: Classic, Plaits or Rings.
//
// Classic: a small two-oscillator voice, subtractive or FM.
//   Osc A (sine, triangle, saw, square; a detuned twin for unison)
//   Osc B (the same waves, tuned in semitones and cents from A): heard on
//     its own (B level) and/or modulating A's phase (FM, more with Env 2)
//   Noise
//   -> a resonant filter (low, band or high pass): cutoff moved by Env 2,
//      the key and the LFO
//   -> the amp, shaped by Env 1
// Plus a pitch envelope (drums, zaps) and an LFO (vibrato, filter).
//
// Plaits (Mutable Instruments' macro oscillator, mutable.h): its 24 models,
// a voice a note, its low-pass gate pinged by the note or opened by Env 1.
// Rings (the resonator): its internal exciter strummed by each note, its
// own voices taking the notes in turn, ringing on as Damping sets.
// Tune, Keys, the LFO's vibrato and Level work for all three.
//
// A patch is a list of small ints, so it saves as a line of numbers and
// edits like any other setting.

namespace synth
{
enum Param : int
{
    kWaveA,
    kLevelA,
    kWaveB,
    kPitchB, // semitones from A
    kFineB,  // cents
    kLevelB,
    kFm,     // B into A's phase
    kFmEnv,  // more FM, by Env 2
    kNoise,
    kDetune, // A's unison twin, cents apart
    kWidth,  // square's pulse width: 0 = 50% .. 127 = narrow
    kTune,   // semitones
    kKeys,   // 1: follows the note, 0: always the same pitch (drums)
    kPitchEnv,   // semitones, falling to 0
    kPitchDecay, // its time
    kFilterType, // 0 low, 1 band, 2 high
    kCutoff,
    kResonance,
    kFilterEnv, // Env 2 to the cutoff, -64..63
    kKeyTrack,  // the cutoff following the note
    kAttack,
    kDecay,
    kSustain,
    kRelease,
    kAttack2,
    kDecay2,
    kSustain2,
    kRelease2,
    kLfoRate,
    kVibrato,
    kLfoFilter,
    kLevel,
    kVelocity, // how much velocity moves level and brightness (added last, so saved patches load)
    // Added later still, so again saved patches load (as Classic).
    kEngine, // 0 Classic, 1 Plaits, 2 Rings
    // Plaits
    kModel,
    kHarmonics,
    kTimbre,
    kMorph,
    kLpgDecay,
    kLpgColour,
    kAux,      // 0 OUT .. 127 AUX
    kLpg,      // 0: the note pings the LPG, 1: Env 1 opens it (LEVEL patched)
    kPitchMod, // the internal envelope's attenuverters, -64..63
    kTimbreMod,
    kMorphMod,
    // Rings
    kResonator,
    kPolyphony,
    kStructure,
    kBrightness,
    kDamping,
    kPosition,
    kParamCount
};

enum Format : uint8_t
{
    kNumber,
    kWave,
    kSemitones,
    kCents,
    kKeysFormat,
    kFilterFormat,
    kTime,
    kSigned,
    kRate,
    kEngineFormat,
    kPlaitsFormat,
    kRingsFormat,
    kLpgFormat,
    kAuxFormat,
};

enum EngineKind
{
    kClassic,
    kPlaits,
    kRings,
    kEngineCount
};

struct ParamInfo
{
    const char* label;
    int lo, hi, coarse, def;
    Format format;
};

const ParamInfo& paramInfo(int p);
// The value as shown ("Saw", "+7", "120 ms", "2.4 Hz").
void formatParam(int p, int value, char* out, int len);

struct Patch
{
    char name[16] = {};
    int16_t v[kParamCount] = {};
};

int presetCount();
const Patch& preset(int i);
int presetByName(const char* name); // -1 if there's none (old names too)
// A sound's name as it's called now: the Prism and Strike presets were
// "Plaits ..." and "Rings ..." in older saves.
std::string currentName(const std::string& name);

// The voices: polyphonic, each playing a strip's patch (a pointer, so
// edits are heard on the notes already sounding).
class Engine
{
  public:
    static constexpr int kVoices = 32;
    static constexpr int kPlaitsVoices = 16;
    static constexpr int kStrips = 24; // as Sound's

    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    void setSampleRate(int rate) { sampleRate = rate; }
    void noteOn(int strip, const Patch* patch, int note, int velocity);
    void noteOff(int strip, int note);
    void release(int strip); // every note on the strip
    void stop(const Patch* patch); // silence the voices playing it (before it changes)
    bool busy(int strip) const;
    // Adds the strip's voices to out (interleaved stereo).
    void render(int strip, float* out, int frames, float bend);

  private:
    struct Env
    {
        int stage = 0; // 0 off, 1 attack, 2 decay / sustain, 3 release
        float level = 0;
    };
    struct Voice
    {
        bool on = false;
        bool held = false;
        int strip = 0, note = 0;
        const Patch* patch = nullptr;
        float velocity = 1; // the level, by velocity
        float touch = 1;    // velocity as brightness: 0..1 (1 with Velocity at 0)
        double phaseA = 0, phaseA2 = 0, phaseB = 0;
        float lfoPhase = 0;
        float pitchEnv = 0; // 1 falling to 0
        Env env1, env2;
        float ic1 = 0, ic2 = 0; // the filter
        float g = 0, k = 2, a1 = 0, a2 = 0, a3 = 0;
        float incA = 0, incA2 = 0, incB = 0, fm = 0;
        int age = 0;
    };
    Voice voices[kVoices];
    int sampleRate = 48000;
    uint32_t noise = 0x12345678u;
    int ages = 0;

    void control(Voice& v, float bend); // pitches, filter, FM: every 16 samples

    // Plaits: a voice a note, its own envelope (Env 1) and LFO.
    struct PlaitsVoice
    {
        bool on = false, held = false;
        int strip = 0, note = 0;
        const Patch* patch = nullptr;
        float velocity = 1;
        Env env1;
        float lfoPhase = 0;
        int quiet = 0; // samples it's been silent
        int age = 0;
        mi::PlaitsVoice* dsp = nullptr;
    };
    PlaitsVoice plaits[kPlaitsVoices];
    void plaitsOn(int strip, const Patch* patch, int note, int velocity);
    void plaitsRender(PlaitsVoice& v, float* out, int frames, float bend);

    // Rings: one a strip, made when it's first played.
    mi::Rings* rings[kStrips] = {};
    const Patch* ringsPatch[kStrips] = {};
    float ringsLfo[kStrips] = {};
    void ringsRender(int strip, float* out, int frames, float bend);
};
} // namespace synth
