#pragma once

// The Mutable Instruments modules the synth and the mixer use, by Emilie
// Gillet (external/mutable, MIT): Plaits, the macro oscillator, and Rings,
// the resonator, as synth engines; Clouds, the granular processor, as an
// effect. Each wraps the module's own DSP, unchanged; this file keeps its
// headers (and their TEST setting) out of the rest of the app.
//
// All of it runs at 48 kHz, as the modules do: Plaits and Rings' pitches
// are corrected for another rate, their times aren't.

namespace mi
{
constexpr int kPlaitsModels = 24;
const char* plaitsModelName(int model); // "VA VCF" .. "Hi-hat"
constexpr int kRingsModels = 6;
const char* ringsModelName(int model); // "Modal" .. "String+verb"

// Plaits' panel, 0..1 (the env amounts -1..1, its attenuverters with the
// internal envelope).
struct PlaitsPatch
{
    int model = 8;
    float harmonics = 0.5f, timbre = 0.5f, morph = 0.5f;
    float decay = 0.5f, colour = 0.5f;
    float aux = 0;   // 0 the OUT output, 1 AUX, between them a blend
    float fmEnv = 0, timbreEnv = 0, morphEnv = 0;
    bool envLevel = false; // the level from the synth's envelope (LEVEL patched), else the LPG pings
};

// One voice of Plaits (one note).
class PlaitsVoice
{
  public:
    PlaitsVoice();
    ~PlaitsVoice();
    PlaitsVoice(const PlaitsVoice&) = delete;
    PlaitsVoice& operator=(const PlaitsVoice&) = delete;

    // A new note: clears what's left of the last one.
    void start();
    // Adds `frames` of mono to out. note: MIDI, fractional; gate: the trigger
    // input; level: the LEVEL input (with envLevel), 0..1.
    void render(const PlaitsPatch& p, float note, bool gate, float level, float* out, int frames, int sampleRate);
    // How loud the last block was (to free a voice that's rung out).
    float peak() const;

  private:
    struct Impl;
    Impl* impl;
};

struct RingsPatch
{
    int model = 0;
    int polyphony = 2; // 1..4
    float structure = 0.5f, brightness = 0.5f, damping = 0.5f, position = 0.5f;
};

// Rings, strummed by its internal exciter: one a strip, its own voices
// taking the notes in turn.
class Rings
{
  public:
    Rings();
    ~Rings();
    Rings(const Rings&) = delete;
    Rings& operator=(const Rings&) = delete;

    void strum(float note); // MIDI, fractional; a few queue up, one a block
    void clear();           // silence it
    // Adds `frames` of stereo (interleaved) to out, times gain.
    void render(const RingsPatch& p, float transpose, float gain, float* out, int frames, int sampleRate);
    bool ringing() const; // still sounding

  private:
    struct Impl;
    Impl* impl;
};
} // namespace mi
