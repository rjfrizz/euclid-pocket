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
#include "plaits/dsp/voice.h"
#pragma GCC diagnostic pop

#include "mutable.h"

#include <math.h>
#include <string.h>

namespace mi
{
namespace
{
// Plaits' oscillators assume the module's clock (47872 Hz).
float plaitsTune(int sampleRate) { return 12.0f * log2f(plaits::kCorrectedSampleRate / sampleRate); }
float clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
} // namespace

const char* plaitsModelName(int m)
{
    // Plaits 1.2's order: the eight added in 1.2 (the left bank, green),
    // then the sixteen of the original (the two right banks).
    static const char* const names[kPlaitsModels] = {
        "VA VCF",   "Phase dist", "Six-op 1",  "Six-op 2", "Six-op 3", "Wave terrain", "String mach", "Chiptune",
        "VA",       "Waveshaper", "Two-op FM", "Grain",    "Additive", "Wavetable",    "Chords",      "Speech",
        "Swarm",    "Noise",      "Particles", "String",   "Modal",    "Bass drum",    "Snare drum",  "Hi-hat",
    };
    return names[m < 0 || m >= kPlaitsModels ? 0 : m];
}

const char* ringsModelName(int m)
{
    static const char* const names[kRingsModels] = {"Modal", "Sympathetic", "String", "FM", "Symp. chords",
                                                   "String+verb"};
    return names[m < 0 || m >= kRingsModels ? 0 : m];
}

//------------------------------------------------------------------------------
// Plaits

struct PlaitsVoice::Impl
{
    plaits::Voice voice;
    char memory[16384]; // the module's shared buffer
    float block[plaits::kBlockSize];
    int pos = plaits::kBlockSize;
    int low = 0; // blocks of the trigger held low (a voice taken while its gate was high)
    float peak = 0;
};

// Impl() zeroed first: the module keeps it as a global, so its code
// counts on what it doesn't set being 0.
PlaitsVoice::PlaitsVoice() : impl(new Impl())
{
    stmlib::BufferAllocator allocator(impl->memory, sizeof(impl->memory));
    impl->voice.Init(&allocator);
}

PlaitsVoice::~PlaitsVoice() { delete impl; }

void PlaitsVoice::start()
{
    impl->low = 1;
    impl->peak = 1; // not rung out before it's started
}

float PlaitsVoice::peak() const { return impl->peak; }

void PlaitsVoice::render(const PlaitsPatch& p, float note, bool gate, float level, float* out, int frames,
                         int sampleRate)
{
    Impl& m = *impl;
    for (int i = 0; i < frames; i++)
    {
        if (m.pos == static_cast<int>(plaits::kBlockSize))
        {
            plaits::Patch patch = {};
            patch.note = note + plaitsTune(sampleRate);
            patch.harmonics = clamp01(p.harmonics);
            patch.timbre = clamp01(p.timbre);
            patch.morph = clamp01(p.morph);
            patch.frequency_modulation_amount = p.fmEnv;
            patch.timbre_modulation_amount = p.timbreEnv;
            patch.morph_modulation_amount = p.morphEnv;
            patch.engine = p.model < 0 ? 0 : (p.model >= kPlaitsModels ? kPlaitsModels - 1 : p.model);
            patch.decay = clamp01(p.decay);
            patch.lpg_colour = clamp01(p.colour);

            plaits::Modulations mod = {};
            mod.trigger_patched = true;
            mod.trigger = gate && m.low == 0 ? 1.0f : 0.0f;
            if (m.low > 0)
                m.low--;
            mod.level_patched = p.envLevel;
            mod.level = clamp01(level);

            plaits::Voice::Frame f[plaits::kBlockSize];
            m.voice.Render(patch, mod, f, plaits::kBlockSize);
            const float a = clamp01(p.aux);
            float peak = 0;
            for (size_t k = 0; k < plaits::kBlockSize; k++)
            {
                const float s = ((1 - a) * f[k].out + a * f[k].aux) / 32768.0f;
                m.block[k] = s;
                peak = fmaxf(peak, fabsf(s));
            }
            m.peak = peak;
            m.pos = 0;
        }
        out[i] += m.block[m.pos++];
    }
}
} // namespace mi
