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
    int getSampleRate() const { return sampleRate; }

    float getTempo() const { return tempo; }
    void setTempo(float bpm);

    // The audio callback: interleaved stereo float.
    void render(float* out, int frames);

    // Where the engine is in its 4-bar launch cycle (micro-steps since Play,
    // as its own count: not moving while Freeze holds the clock), for the
    // screen's count to the next launch point.
    uint32_t launchPosition() const { return launchPos; }
    // Micro-steps since play (as the launch position, but not wrapping at
    // 4 bars): for a move coming back some bars later.
    uint32_t playPosition() const { return playPos; }

    // Frames rendered since init: during render(), the sample the engine is at.
    uint64_t frame() const { return framePos; }

    // For the level meter.
    float peak() const { return lastPeak; }

    // MIDI out (see midi.h): parts set to MIDI or Both send their notes,
    // CCs and pitch bend to the open device, on the part's MIDI channel.
    // With the clock on it also gets MIDI clock (24 a beat), start and stop.
    bool clockOut() const { return sendClock; }
    void setClockOut(bool on) { sendClock = on; }

    // Octaves on top (Freeze + up / down): every note a part plays also an
    // octave (or two) up, softer; changing it adds or takes away the copies
    // of the notes sounding now. 0-2.
    void setOctaves(int n);
    int octaves() const { return octavesUp; }

    // Called by the engine's output, on the audio thread.
    void midiNote(int part, int note, int velocity); // velocity 0: off
    void midiMessage(const uint8_t* bytes, int count);
    // A CC to the device: at most one a CC every kCcGapMs (the newest
    // value), so modulators can't crowd out the notes and clock on a slow
    // link (Bluetooth).
    void midiCc(int part, int cc, int value);

  private:
    Sound snd;
    std::recursive_mutex mutex;
    std::atomic<bool> playing{false};
    float tempo = 100.0f;
    int sampleRate = 48000;
    double samplesToNext = 0; // until the next micro-step
    uint64_t framePos = 0;
    int blockFrames = 0;      // the block being rendered, and where in it
    int blockAt = 0;          //   the engine is (for MIDI times)
    uint64_t blockNs = 0;     // when the block started
    uint32_t microSteps = 0;  // since Play, for the clock
    std::atomic<uint32_t> launchPos{0};
    std::atomic<uint32_t> playPos{0};
    bool sendClock = false;
    bool startPending = false;
    std::atomic<float> lastPeak{0};
    // Freeze's level: the mix's loudness while playing (a few seconds'
    // average), and while frozen, the gain that keeps it there.
    float playingPower = 0, frozenPower = 0, duck = 1;
    int octavesUp = 0;
    static constexpr int kCcGapMs = 25; // the least; more while the link is behind
    int ccGapMs = kCcGapMs;
    uint32_t clearBlocks = 0; // blocks since the link last fell behind
    // MIDI goes out from its own thread, each message at its time (not in
    // a burst per audio block: receivers judge tempo by the clock's gaps),
    // in order; one the device refuses waits and goes again. A ring: the
    // player's threads (holding its mutex) add, the MIDI thread takes.
    static constexpr int kQueue = 2048;
    struct Pending
    {
        uint64_t atNs;
        uint8_t bytes[3];
        uint8_t count;
    };
    Pending queue[kQueue];
    std::atomic<uint32_t> qHead{0}, qTail{0}; // taken, added
    std::atomic<bool> midiBehind{false};      // a send refused lately
    void sendOrKeep(const uint8_t* bytes, int count, uint64_t atNs);
    void midiThread();
  public:
    int midiBacklog() const { return static_cast<int>(qTail.load() - qHead.load()); }
    bool midiCatchingUp() const { return midiBehind.load(); }
  private:
    int16_t ccSent[16][128] = {};    // last value sent (-1: none; set in init)
    int16_t ccWaiting[16][128] = {}; // newer, not yet sent (-1: none)
    uint64_t ccAt[16][128] = {};     // when the last went
    bool ccAny = false;         // any waiting
    void flushCcs(bool all);
};
