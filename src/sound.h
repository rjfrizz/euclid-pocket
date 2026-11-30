#pragma once

#include <stdint.h>
#include <string>

struct tsf;

// The instruments: a SoundFont (any .sf2) played through TinySoundFont, or,
// with no SoundFont loaded, a small built-in FM piano so there's always a
// sound.
//
// Parts 0-15 are the engine's MIDI channels 1-16; each plays one SoundFont
// preset, as a multitimbral GM module would. Parts 16-23 are the engine's
// sampler output (channel 1-8), which picks its preset per note.
//
// Everything but load() and the preset names runs on the audio thread, under
// the player's lock.
class Sound
{
  public:
    static constexpr int kParts = 16;
    static constexpr int kSamplerParts = 8;

    ~Sound();

    // Replaces the SoundFont (nullptr or a bad file: the built-in synth).
    // Call with the player's lock held. Keeps each part's preset number.
    bool load(const char* path);
    bool hasSoundFont() const { return font != nullptr; }
    const std::string& fontName() const { return name; }

    void setSampleRate(int rate);

    int presetCount() const; // 0 with the built-in synth
    const char* presetName(int index) const;
    int partPreset(int part) const { return preset[part]; }
    void setPartPreset(int part, int index);

    void noteOn(int part, int note, int velocity);
    void noteOff(int part, int note);
    // Sampler output: one note at a time per channel, the preset chosen per note.
    void samplerOn(int ch, int presetIndex, int note, int velocity);
    void samplerOff(int ch);
    void controlChange(int part, int cc, int value);
    void pitchBend(int part, int value); // -8192..8191
    void allOff();

    // Interleaved stereo.
    void render(float* out, int frames);

  private:
    tsf* font = nullptr;
    std::string name;
    int sampleRate = 48000;
    int preset[kParts] = {};
    int samplerNote[kSamplerParts];

    // Built-in FM piano.
    struct Voice
    {
        bool on = false;
        bool held = false;
        int part = 0, note = 0;
        float freq = 0, phase = 0, modPhase = 0;
        float amp = 0, level = 0, index = 0, age = 0;
        float bend = 1;
    };
    static constexpr int kVoices = 24;
    Voice voices[kVoices];
    float partBend[kParts + kSamplerParts];
    void fmOn(int part, int note, int velocity);
    void fmOff(int part, int note);
    void fmRender(float* out, int frames);

  public:
    Sound();
};
