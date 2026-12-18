#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

// Recording: the stereo mix and any strips, each to its own WAV (24-bit,
// the mix's rate), written by a thread of its own so the audio thread only
// copies into ring buffers.
//
//   start()  (screen thread) opens the files and begins taking blocks
//   push()   (audio thread) a block of a stream, interleaved stereo
//   finish() (screen thread) lets it run on `tail` seconds (the reverb's
//            ring), then the files are closed
//   poll()   (screen thread) true once, when the files are done
class Recorder
{
  public:
    ~Recorder();

    // Stream 0 is the mix; the rest are named files beside it. False if a
    // file can't be opened (nothing is recorded then).
    bool start(const std::string& folder, const std::vector<std::string>& names, int sampleRate);
    void finish(float tail);
    bool poll();

    bool recording() const { return active.load(std::memory_order_acquire); }
    // Still writing the last take (its tail), until poll() says it's done.
    bool busy() const { return writer.joinable(); }
    // Audio thread. Stream 0 (the mix) counts the tail down, so push it last.
    void push(int stream, const float* lr, int frames);
    // Which strip each stream after the mix records (set before start).
    std::vector<int> strips;
    const std::string& folder() const { return dir; }
    float seconds() const { return static_cast<float>(framesDone.load()) / (rate ? rate : 1); }

  private:
    struct Stream
    {
        FILE* file = nullptr;
        std::vector<float> ring; // interleaved stereo
        std::atomic<size_t> writeAt{0}, readAt{0};
        long frames = 0; // written to the file
    };
    std::vector<std::unique_ptr<Stream>> streams;
    std::thread writer;
    std::atomic<bool> active{false};
    std::atomic<bool> stopping{false};
    std::atomic<long> tailLeft{0};
    std::atomic<long> framesDone{0};
    std::atomic<bool> done{false};
    std::string dir;
    int rate = 48000;

    void run();
    bool drain(Stream& s);
    void close();
};
