#include "recorder.h"

#include <chrono>
#include <filesystem>
#include <stdio.h>
#include <string.h>

namespace fs = std::filesystem;

namespace
{
constexpr size_t kRingFrames = 4 * 48000; // 4 s a stream before the writer must catch up

void put16(FILE* f, uint32_t v)
{
    const uint8_t b[2] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)};
    fwrite(b, 1, 2, f);
}
void put32(FILE* f, uint32_t v)
{
    const uint8_t b[4] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v >> 16),
                          static_cast<uint8_t>(v >> 24)};
    fwrite(b, 1, 4, f);
}

// A 24-bit stereo WAV header for `frames` frames (written with 0 first,
// again with the count when it's closed).
void header(FILE* f, int rate, long frames)
{
    const uint32_t data = static_cast<uint32_t>(frames * 6);
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f);
    put32(f, 36 + data);
    fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16);
    put16(f, 1); // PCM
    put16(f, 2);
    put32(f, static_cast<uint32_t>(rate));
    put32(f, static_cast<uint32_t>(rate * 6));
    put16(f, 6);
    put16(f, 24);
    fwrite("data", 1, 4, f);
    put32(f, data);
}
} // namespace

Recorder::~Recorder()
{
    active.store(false);
    stopping.store(true);
    if (writer.joinable())
        writer.join();
    close();
}

bool Recorder::start(const std::string& folder, const std::vector<std::string>& names, int sampleRate)
{
    if (active.load() || writer.joinable())
        return false;
    dir = folder;
    rate = sampleRate;
    std::error_code ec;
    fs::create_directories(folder, ec);
    streams.clear();
    for (const std::string& n : names)
    {
        auto s = std::make_unique<Stream>();
        s->file = fopen((fs::path(folder) / (n + ".wav")).string().c_str(), "wb");
        if (!s->file)
        {
            close(); // the ones opened
            streams.clear();
            return false;
        }
        header(s->file, rate, 0);
        s->ring.assign(2 * kRingFrames, 0.0f);
        streams.push_back(std::move(s));
    }
    framesDone.store(0);
    tailLeft.store(0);
    stopping.store(false);
    done.store(false);
    active.store(true, std::memory_order_release);
    writer = std::thread([this] { run(); });
    return true;
}

void Recorder::finish(float tail)
{
    if (!active.load() || stopping.load())
        return;
    tailLeft.store(static_cast<long>(tail * rate));
    stopping.store(true, std::memory_order_release);
}

void Recorder::push(int stream, const float* lr, int frames)
{
    if (!active.load(std::memory_order_acquire) || stream < 0 || stream >= static_cast<int>(streams.size()))
        return;
    Stream& s = *streams[stream];
    const size_t cap = s.ring.size() / 2;
    size_t w = s.writeAt.load(std::memory_order_relaxed);
    const size_t r = s.readAt.load(std::memory_order_acquire);
    // Full: the writer's fallen behind by seconds; drop the block.
    if (w - r + frames > cap)
        return;
    for (int i = 0; i < frames; i++, w++)
    {
        const size_t at = 2 * (w % cap);
        s.ring[at] = lr[2 * i];
        s.ring[at + 1] = lr[2 * i + 1];
    }
    s.writeAt.store(w, std::memory_order_release);
    if (stream == 0)
    {
        framesDone.fetch_add(frames);
        if (stopping.load(std::memory_order_acquire) && tailLeft.fetch_sub(frames) <= frames)
            active.store(false, std::memory_order_release); // the tail's done: no more blocks
    }
}

bool Recorder::drain(Stream& s)
{
    const size_t cap = s.ring.size() / 2;
    size_t r = s.readAt.load(std::memory_order_relaxed);
    const size_t w = s.writeAt.load(std::memory_order_acquire);
    if (r == w)
        return false;
    uint8_t out[6 * 1024];
    while (r < w)
    {
        int n = 0;
        for (; n < 1024 && r < w; n++, r++)
        {
            for (int c = 0; c < 2; c++)
            {
                float v = s.ring[2 * (r % cap) + c];
                v = v > 1 ? 1 : (v < -1 ? -1 : v);
                const int32_t q = static_cast<int32_t>(v * 8388607.0f);
                out[6 * n + 3 * c] = static_cast<uint8_t>(q);
                out[6 * n + 3 * c + 1] = static_cast<uint8_t>(q >> 8);
                out[6 * n + 3 * c + 2] = static_cast<uint8_t>(q >> 16);
            }
        }
        fwrite(out, 6, static_cast<size_t>(n), s.file);
        s.frames += n;
    }
    s.readAt.store(r, std::memory_order_release);
    return true;
}

void Recorder::run()
{
    for (;;)
    {
        bool any = false;
        for (auto& s : streams)
            any |= drain(*s);
        if (!active.load(std::memory_order_acquire) && !any)
        {
            for (auto& s : streams) // anything pushed since
                drain(*s);
            break;
        }
        if (!any)
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
    close();
    done.store(true, std::memory_order_release);
}

void Recorder::close()
{
    for (auto& s : streams)
        if (s->file)
        {
            header(s->file, rate, s->frames);
            fclose(s->file);
            s->file = nullptr;
        }
}

bool Recorder::poll()
{
    if (!done.load(std::memory_order_acquire))
        return false;
    if (writer.joinable())
        writer.join();
    done.store(false);
    return true;
}
