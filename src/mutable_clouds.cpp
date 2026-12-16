// The modules' own code builds for a desktop with TEST defined (see
// external/mutable/README.md): it must be before their headers. One file a
// module: their resources.h define macros of the same names.
#ifndef TEST
#define TEST
#endif
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-local-typedefs"
#pragma GCC diagnostic ignored "-Wunused-local-typedef"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#include "clouds/dsp/granular_processor.h"
#pragma GCC diagnostic pop

#include "mutable.h"

#include <math.h>
#include <string.h>

namespace mi
{
namespace
{
float clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }

// 48 kHz <-> 32 kHz: both through 96 kHz (2 x 48, 3 x 32), with one
// low-pass under 16 kHz, as polyphase filters.
constexpr int kTaps = 96;
struct Fir
{
    float h[kTaps];
    Fir()
    {
        const double fs = 96000, fc = 14500;
        double sum = 0;
        for (int k = 0; k < kTaps; k++)
        {
            const double t = k - (kTaps - 1) / 2.0;
            const double x = 2 * fc / fs * t;
            const double sinc = t == 0 ? 1 : sin(M_PI * x) / (M_PI * x);
            const double w = 0.42 - 0.5 * cos(2 * M_PI * k / (kTaps - 1)) + 0.08 * cos(4 * M_PI * k / (kTaps - 1));
            h[k] = static_cast<float>(sinc * w);
            sum += h[k];
        }
        for (float& v : h)
            v = static_cast<float>(v / sum);
    }
};
const Fir& fir()
{
    static const Fir f;
    return f;
}

// Up by L, down by M, stereo. Push input frames; it calls emit with each
// output frame as soon as it can be made.
template <int L, int M>
struct Resampler
{
    static constexpr int kHistory = 128; // input frames kept (more than kTaps / L)
    float x[2][kHistory] = {};
    long in = 0;  // input frames pushed
    long out = 0; // output frames made
    template <typename Emit>
    void push(float l, float r, Emit emit)
    {
        x[0][in % kHistory] = l;
        x[1][in % kHistory] = r;
        in++;
        // Output n sits at M * n on the fast clock; input i at L * i. Make
        // every output whose newest tap has arrived.
        while (M * out <= L * (in - 1))
        {
            const long t = M * out;
            float y[2] = {0, 0};
            // Taps k with t - k on an input (a multiple of L).
            for (int k = static_cast<int>(t % L); k < kTaps; k += L)
            {
                const long i = (t - k) / L;
                if (i < 0)
                    break;
                if (i < in - kHistory)
                    break;
                const float hk = fir().h[k];
                y[0] += hk * x[0][i % kHistory];
                y[1] += hk * x[1][i % kHistory];
            }
            emit(y[0] * L, y[1] * L);
            out++;
        }
    }
};

// A frame queue.
struct Fifo
{
    static constexpr int kSize = 2048;
    float d[2 * kSize];
    int head = 0, count = 0;
    void push(float l, float r)
    {
        if (count == kSize)
            return;
        const int at = (head + count) % kSize;
        d[2 * at] = l;
        d[2 * at + 1] = r;
        count++;
    }
    bool pop(float& l, float& r)
    {
        if (!count)
            return false;
        l = d[2 * head];
        r = d[2 * head + 1];
        head = (head + 1) % kSize;
        count--;
        return true;
    }
};
} // namespace

const char* cloudsModeName(int m)
{
    static const char* const names[kCloudsModes] = {"Granular", "Stretch", "Looping dly", "Spectral"};
    return names[m < 0 || m >= kCloudsModes ? 0 : m];
}

struct Clouds::Impl
{
    clouds::GranularProcessor processor;
    uint8_t large[118784]; // the module's two buffers
    uint8_t small[65536 - 128];
    Resampler<2, 3> down;
    Resampler<3, 2> up;
    clouds::ShortFrame block[32];
    int blockCount = 0;
    Fifo output;
    int silent = 0; // frames of silence sent in
};

// Impl() zeroed first: the module keeps it as a global, so its code
// counts on what it doesn't set being 0.
Clouds::Clouds() : impl(new Impl())
{
    impl->processor.Init(impl->large, sizeof(impl->large), impl->small, sizeof(impl->small));
    impl->processor.set_quality(0); // stereo, 16-bit
    impl->processor.set_playback_mode(clouds::PLAYBACK_MODE_GRANULAR);
    impl->processor.Prepare();
    // Latency, so a block of 32 (48 frames out) is always ready in time.
    for (int i = 0; i < 96; i++)
        impl->output.push(0, 0);
}

Clouds::~Clouds() { delete impl; }

void Clouds::process(const CloudsPatch& p, const float* in, float* out, int frames, float level)
{
    Impl& m = *impl;
    // Nothing sent for 20 s and nothing frozen: its tails are done; rest.
    bool quiet = true;
    for (int i = 0; i < 2 * frames && quiet; i++)
        quiet = in[i] == 0;
    m.silent = quiet ? m.silent + frames : 0;
    if (m.silent > 20 * 48000 && !p.freeze)
        return;

    clouds::GranularProcessor& g = m.processor;
    const clouds::PlaybackMode mode =
        static_cast<clouds::PlaybackMode>(p.mode < 0 || p.mode >= kCloudsModes ? 0 : p.mode);
    if (g.playback_mode() != mode)
        g.set_playback_mode(mode);
    clouds::Parameters* q = g.mutable_parameters();
    q->position = clamp01(p.position);
    q->size = clamp01(p.size);
    q->pitch = p.pitch < -48 ? -48 : (p.pitch > 48 ? 48 : p.pitch);
    q->density = clamp01(p.density);
    q->texture = clamp01(p.texture);
    q->dry_wet = 1; // a send: wet only
    q->stereo_spread = clamp01(p.spread);
    q->feedback = clamp01(p.feedback);
    q->reverb = clamp01(p.reverb);
    q->freeze = p.freeze;
    q->trigger = false;
    q->gate = false;

    const auto toShort = [](float v) {
        const float s = v * 32767.0f;
        return static_cast<int16_t>(s > 32767 ? 32767 : (s < -32768 ? -32768 : s));
    };
    for (int i = 0; i < frames; i++)
    {
        m.down.push(in[2 * i], in[2 * i + 1], [&](float l, float r) {
            m.block[m.blockCount].l = toShort(l);
            m.block[m.blockCount].r = toShort(r);
            if (++m.blockCount < 32)
                return;
            m.blockCount = 0;
            clouds::ShortFrame wet[32];
            g.Process(m.block, wet, 32);
            g.Prepare();
            for (int k = 0; k < 32; k++)
                m.up.push(wet[k].l / 32768.0f, wet[k].r / 32768.0f, [&](float a, float b) { m.output.push(a, b); });
        });
        float l = 0, r = 0;
        if (m.output.pop(l, r))
        {
            out[2 * i] += l * level;
            out[2 * i + 1] += r * level;
        }
    }
}
} // namespace mi
