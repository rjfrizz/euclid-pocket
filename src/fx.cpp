#include "fx.h"

#include <math.h>
#include <string.h>

namespace
{
constexpr float kPi = 3.14159265f;
}

//------------------------------------------------------------------------------
// Filter

void Filter::set(int cutoff, int resonance, int sampleRate)
{
    bypass = cutoff >= 127 && resonance <= 0;
    if (bypass)
        return;
    // 20 Hz to 20 kHz, evenly by octave; below Nyquist.
    float hz = 20.0f * powf(1000.0f, cutoff / 127.0f);
    if (hz > sampleRate * 0.45f)
        hz = sampleRate * 0.45f;
    const float g = tanf(kPi * hz / sampleRate);
    k = 2.0f - 1.9f * (resonance / 127.0f);
    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

void Filter::reset()
{
    ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0;
}

void Filter::process(float* lr, int frames)
{
    if (bypass)
        return;
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < 2; c++)
        {
            const float v0 = lr[2 * i + c];
            const float v3 = v0 - ic2[c];
            const float v1 = a1 * ic1[c] + a2 * v3;
            const float v2 = ic2[c] + a2 * ic1[c] + a3 * v3;
            ic1[c] = 2 * v1 - ic1[c];
            ic2[c] = 2 * v2 - ic2[c];
            lr[2 * i + c] = v2;
        }
}

//------------------------------------------------------------------------------
// Reverb

void Reverb::init(int sampleRate)
{
    static const int combs[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static const int allpasses[4] = {556, 441, 341, 225};
    const float scale = sampleRate / 44100.0f;
    for (int s = 0; s < 2; s++)
    {
        const int spread = s ? 23 : 0;
        for (int i = 0; i < 8; i++)
        {
            comb[s][i].buf.assign(static_cast<size_t>((combs[i] + spread) * scale), 0.0f);
            comb[s][i].pos = 0;
            comb[s][i].store = 0;
        }
        for (int i = 0; i < 4; i++)
        {
            allpass[s][i].buf.assign(static_cast<size_t>((allpasses[i] + spread) * scale), 0.0f);
            allpass[s][i].pos = 0;
        }
    }
}

void Reverb::set(int size, int dampening)
{
    feedback = 0.7f + 0.28f * size / 127.0f;
    damp = 0.4f * dampening / 127.0f;
}

void Reverb::process(const float* in, float* out, int frames, float level)
{
    if (comb[0][0].buf.empty())
        return;
    const float wet = level * 3.0f; // Freeverb's wet scale
    for (int i = 0; i < frames; i++)
    {
        const float input = (in[2 * i] + in[2 * i + 1]) * 0.015f;
        for (int s = 0; s < 2; s++)
        {
            float acc = 0;
            for (Comb& c : comb[s])
            {
                const float y = c.buf[c.pos];
                c.store = y * (1 - damp) + c.store * damp;
                c.buf[c.pos] = input + c.store * feedback;
                if (++c.pos >= static_cast<int>(c.buf.size()))
                    c.pos = 0;
                acc += y;
            }
            for (Allpass& a : allpass[s])
            {
                const float b = a.buf[a.pos];
                a.buf[a.pos] = acc + b * 0.5f;
                if (++a.pos >= static_cast<int>(a.buf.size()))
                    a.pos = 0;
                acc = b - acc;
            }
            out[2 * i + s] += acc * wet;
        }
    }
}

//------------------------------------------------------------------------------
// Delay

namespace
{
// In beats.
const float kDelayBeats[Delay::kTimes] = {0.125f, 0.25f, 0.375f, 1.0f / 3, 0.5f, 0.75f, 2.0f / 3, 1.0f, 1.5f, 2.0f};
const char* const kDelayNames[Delay::kTimes] = {"1/32", "1/16", "1/16 dot", "1/8 trip", "1/8",
                                                "1/8 dot", "1/4 trip", "1/4", "1/4 dot", "1/2"};
constexpr float kMaxDelaySeconds = 6.0f; // a 1/2 at 20 BPM
} // namespace

const char* Delay::timeName(int t) { return t >= 0 && t < kTimes ? kDelayNames[t] : "?"; }

void Delay::init(int sampleRate)
{
    rate = sampleRate;
    const size_t n = static_cast<size_t>(sampleRate * kMaxDelaySeconds) + 4;
    buf[0].assign(n, 0.0f);
    buf[1].assign(n, 0.0f);
    pos = 0;
}

void Delay::set(int time, int feedback, bool pingPong, float bpm)
{
    if (time < 0 || time >= kTimes)
        time = 4;
    if (bpm < 20)
        bpm = 20;
    target = kDelayBeats[time] * 60.0f / bpm * rate;
    const float most = static_cast<float>(buf[0].size()) - 4;
    if (target > most)
        target = most;
    if (current <= 0)
        current = target;
    fb = 0.92f * feedback / 127.0f;
    pong = pingPong;
}

void Delay::process(const float* in, float* out, int frames, float level)
{
    const int n = static_cast<int>(buf[0].size());
    if (n == 0)
        return;
    const float lpk = 1 - expf(-2 * kPi * 5000.0f / rate); // repeats lose their top
    for (int i = 0; i < frames; i++)
    {
        current += (target - current) * 0.0005f; // glide, no clicks on a tempo change
        float rp = pos - current;
        while (rp < 0)
            rp += n;
        const int r0 = static_cast<int>(rp);
        const float f = rp - r0;
        const int r1 = r0 + 1 >= n ? 0 : r0 + 1;
        float y[2];
        for (int c = 0; c < 2; c++)
        {
            y[c] = buf[c][r0] + (buf[c][r1] - buf[c][r0]) * f;
            lp[c] += (y[c] - lp[c]) * lpk;
        }
        const float inL = in[2 * i], inR = in[2 * i + 1];
        if (pong) // the input starts on the left (mono), the repeats cross sides
        {
            buf[0][pos] = (inL + inR) * 0.5f + lp[1] * fb;
            buf[1][pos] = lp[0] * fb;
        }
        else
        {
            buf[0][pos] = inL + lp[0] * fb;
            buf[1][pos] = inR + lp[1] * fb;
        }
        out[2 * i] += y[0] * level;
        out[2 * i + 1] += y[1] * level;
        if (++pos >= n)
            pos = 0;
    }
}

//------------------------------------------------------------------------------
// Limiter

void Limiter::init(int sampleRate) { release = expf(-1.0f / (0.15f * sampleRate)); }

void Limiter::process(float* lr, int frames)
{
    constexpr float ceiling = 0.95f;
    for (int i = 0; i < frames; i++)
    {
        const float peak = fmaxf(fabsf(lr[2 * i]), fabsf(lr[2 * i + 1]));
        const float want = peak * gain > ceiling ? ceiling / peak : 1.0f;
        gain = want < gain ? want : 1 - (1 - gain) * release;
        lr[2 * i] *= gain;
        lr[2 * i + 1] *= gain;
    }
}
