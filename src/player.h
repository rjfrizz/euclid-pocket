#pragma once

#include "euclid/euclidEngine.h"
#include "sound.h"

#include <atomic>
#include <mutex>

// Runs the EUCLID engine inside the audio callback, sample-accurately: the
// engine's clock is 192 micro-steps a beat (48 a 1/16 step), and each block
// is rendered in pieces between them, so notes land on the sample they're
// due. The same lock guards the engine and the instruments; the screen takes
// it (through the engine's Output.lock) for every edit.
class Player
{
  public:
    static Player& get();

    void init(int sampleRate);
    Sound& sound() { return snd; }
    euclid::Engine& engine() { return euclidEngine; }

    void lock() { mutex.lock(); }
    void unlock() { mutex.unlock(); }

    void play();
    void stop();
    bool isPlaying() const { return playing; }

    float getTempo() const { return tempo; }
    void setTempo(float bpm);

    // The audio callback: interleaved stereo float.
    void render(float* out, int frames);

    // Frames rendered since init: during render(), the sample the engine is at.
    uint64_t frame() const { return framePos; }

    // For the level meter.
    float peak() const { return lastPeak; }

  private:
    Sound snd;
    std::recursive_mutex mutex;
    std::atomic<bool> playing{false};
    float tempo = 100.0f;
    int sampleRate = 48000;
    double samplesToNext = 0; // until the next micro-step
    uint64_t framePos = 0;
    std::atomic<float> lastPeak{0};
};
