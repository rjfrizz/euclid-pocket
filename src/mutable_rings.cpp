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
#include "rings/dsp/part.h"
#pragma GCC diagnostic pop

#include "mutable.h"

#include <math.h>
#include <string.h>

namespace mi
{
namespace
{
// Rings' pitches assume 48 kHz.
float ringsTune(int sampleRate) { return 12.0f * log2f(rings::kSampleRate / sampleRate); }
float clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
} // namespace

//------------------------------------------------------------------------------
// Rings

struct Rings::Impl
{
    rings::Part part;
    uint16_t reverb[32768]; // the module's reverb buffer
    float in[rings::kMaxBlockSize] = {}, out[rings::kMaxBlockSize], aux[rings::kMaxBlockSize];
    float lr[2 * rings::kMaxBlockSize] = {};
    int pos = rings::kMaxBlockSize;
    float queue[8];
    int queued = 0;
    float note = 60;
    int polyphony = -1;
    int quiet = 1 << 20; // blocks it's been silent
    void init()
    {
        memset(reverb, 0, sizeof(reverb));
        part.Init(reverb);
        polyphony = -1;
        quiet = 1 << 20;
        queued = 0;
        pos = rings::kMaxBlockSize;
    }
};

// Impl() zeroed first: the module keeps it as a global, so its code
// counts on what it doesn't set being 0.
Rings::Rings() : impl(new Impl()) { impl->init(); }
Rings::~Rings() { delete impl; }

void Rings::strum(float note)
{
    Impl& m = *impl;
    if (m.queued < 8)
        m.queue[m.queued++] = note;
    m.quiet = 0;
}

void Rings::clear() { impl->init(); }

bool Rings::ringing() const { return impl->queued > 0 || impl->quiet < 100; } // ~50 ms of silence

void Rings::render(const RingsPatch& p, float transpose, float gain, float* out, int frames, int sampleRate)
{
    Impl& m = *impl;
    const int n = static_cast<int>(rings::kMaxBlockSize);
    for (int i = 0; i < frames; i++)
    {
        if (m.pos == n)
        {
            const int poly = p.polyphony < 1 ? 1 : (p.polyphony > 4 ? 4 : p.polyphony);
            if (poly != m.polyphony)
            {
                m.part.set_polyphony(poly);
                m.polyphony = poly;
            }
            m.part.set_model(static_cast<rings::ResonatorModel>(p.model < 0 || p.model >= kRingsModels ? 0 : p.model));

            rings::PerformanceState ps = {};
            ps.internal_exciter = true;
            ps.internal_strum = false;
            ps.internal_note = false;
            ps.strum = m.queued > 0;
            if (ps.strum)
            {
                m.note = m.queue[0];
                memmove(m.queue, m.queue + 1, sizeof(float) * --m.queued);
            }
            ps.note = m.note;
            ps.tonic = transpose + ringsTune(sampleRate);
            ps.fm = 0;
            int chord = static_cast<int>(clamp01(p.structure) * (rings::kNumChords - 1) + 0.5f);
            ps.chord = chord;

            rings::Patch patch;
            patch.structure = clamp01(p.structure);
            patch.brightness = clamp01(p.brightness);
            patch.damping = clamp01(p.damping);
            patch.position = clamp01(p.position);
            m.part.Process(ps, patch, m.in, m.out, m.aux, n);
            float peak = 0;
            for (int k = 0; k < n; k++)
            {
                m.lr[2 * k] = m.out[k];
                m.lr[2 * k + 1] = m.aux[k];
                peak = fmaxf(peak, fmaxf(fabsf(m.out[k]), fabsf(m.aux[k])));
            }
            m.quiet = peak < 3e-5f ? m.quiet + 1 : 0;
            m.pos = 0;
        }
        out[2 * i] += m.lr[2 * m.pos] * gain;
        out[2 * i + 1] += m.lr[2 * m.pos + 1] * gain;
        m.pos++;
    }
}
} // namespace mi
