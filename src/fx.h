#pragma once

#include <vector>

// The mixer's effects, all stereo and processing in place.

// A resonant low-pass (Andrew Simper's state-variable filter: stays stable
// and smooth as the cutoff moves).
class Filter
{
  public:
    // cutoff and resonance 0-127 (127, 0: open, and skipped).
    void set(int cutoff, int resonance, int sampleRate);
    void process(float* lr, int frames);
    bool open() const { return bypass; }
    void reset();

  private:
    float a1 = 0, a2 = 0, a3 = 0, k = 2;
    float ic1[2] = {}, ic2[2] = {};
    bool bypass = true;
};

// Freeverb (Jezar's): 8 combs and 4 allpasses a side.
class Reverb
{
  public:
    void init(int sampleRate);
    void set(int size, int damp); // 0-127
    // Adds the reverb of `in` to `out`, scaled by `level`.
    void process(const float* in, float* out, int frames, float level);

  private:
    struct Comb
    {
        std::vector<float> buf;
        int pos = 0;
        float store = 0;
    };
    struct Allpass
    {
        std::vector<float> buf;
        int pos = 0;
    };
    Comb comb[2][8];
    Allpass allpass[2][4];
    float feedback = 0.84f, damp = 0.2f;
};

// A stereo delay synced to the tempo, its repeats darker each time, either
// straight or bouncing between the sides.
class Delay
{
  public:
    static constexpr int kTimes = 10;
    static const char* timeName(int t); // "1/8", "1/8 dot", ...

    void init(int sampleRate);
    void set(int time, int feedback, bool pingPong, float bpm); // time 0..kTimes-1, feedback 0-127
    void process(const float* in, float* out, int frames, float level);

  private:
    std::vector<float> buf[2];
    int pos = 0;
    int rate = 48000;
    float target = 0, current = 0; // delay in frames, slewed
    float fb = 0.4f;
    bool pong = true;
    float lp[2] = {};
};

// The master: a peak limiter (instant attack, smooth release) so loud
// moments don't clip.
class Limiter
{
  public:
    void init(int sampleRate);
    void process(float* lr, int frames);
    float reduction() const { return gain; } // 1 = none

  private:
    float gain = 1, release = 0.9999f;
};
