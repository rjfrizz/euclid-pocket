#include "sound.h"

#include "mutable.h"
#include "recorder.h"
#include "tsf.h"

#include <math.h>
#include <string.h>

namespace
{
constexpr float kTwoPi = 6.28318530718f;
constexpr int kVoicesPerStrip = 24; // TinySoundFont voices, each strip

const char* baseName(const char* path)
{
    const char* s = strrchr(path, '/');
    return s ? s + 1 : path;
}

// The settings a CC can hold, by index into Sound::held.
enum Held
{
    kHeldVolume,
    kHeldPan,
    kHeldCutoff,
    kHeldResonance,
    kHeldReverb,
    kHeldDelay,
};

int heldFor(int cc)
{
    switch (cc)
    {
        case 7: return kHeldVolume;
        case 10: return kHeldPan;
        case 74: return kHeldCutoff;
        case 71: return kHeldResonance;
        case 91: return kHeldReverb;
        case 93: return kHeldDelay;
        default: return -1;
    }
}
} // namespace

Sound::Sound()
{
    for (int& n : samplerNote)
        n = -1;
    for (int& s : partSample)
        s = -1;
    for (int& s : synthPreset)
        s = -1;
    for (int part = 0; part < kParts; part++)
        loadSynth(part, 0); // no SoundFont yet: the synth
    for (float& b : partBend)
        b = 1;
    for (auto& h : held)
        for (int& v : h)
            v = -1;
    clouds = new mi::Clouds;
    setSampleRate(sampleRate);
}

Sound::~Sound()
{
    delete clouds;
    for (tsf*& t : inst)
        if (t)
            tsf_close(t);
    if (font)
        tsf_close(font);
}

void Sound::setSampleRate(int rate)
{
    sampleRate = rate;
    synths.setSampleRate(rate);
    reverb.init(rate);
    delay.init(rate);
    limiter.init(rate);
    for (tsf* t : inst)
        if (t)
            tsf_set_output(t, TSF_STEREO_INTERLEAVED, sampleRate, -6.0f);
}

bool Sound::load(const char* path)
{
    tsf* next = path ? tsf_load_filename(path) : nullptr;
    for (tsf*& t : inst)
        if (t)
        {
            tsf_close(t);
            t = nullptr;
        }
    if (font)
        tsf_close(font);
    font = next;
    for (int& n : samplerNote)
        n = -1;
    if (!font)
    {
        // Parts that played the SoundFont play the synth (its first presets).
        name = "No SoundFont";
        for (int part = 0; part < kParts; part++)
            if (partSample[part] < 0 && synthPreset[part] < 0)
                loadSynth(part, fontPreset[part] < synth::presetCount() ? fontPreset[part] : 0);
        return false;
    }
    name = baseName(path);
    const int count = tsf_get_presetcount(font);
    for (int s = 0; s < kStrips; s++)
    {
        inst[s] = tsf_copy(font);
        if (!inst[s])
            continue;
        tsf_set_output(inst[s], TSF_STEREO_INTERLEAVED, sampleRate, -6.0f);
        tsf_set_max_voices(inst[s], kVoicesPerStrip);
        if (s < kParts)
        {
            if (fontPreset[s] < 0 || fontPreset[s] >= count)
                fontPreset[s] = 0;
            tsf_channel_set_presetindex(inst[s], 0, fontPreset[s]);
        }
        else
            tsf_channel_set_presetindex(inst[s], 0, 0);
    }
    return true;
}

void Sound::setSamples(std::vector<SampleInstrument>&& s)
{
    for (SampleVoice& v : svoices)
        v.on = false;
    // Keep each part on the same sample, by name.
    std::string names[kParts];
    for (int p = 0; p < kParts; p++)
        names[p] = partSampleName(p);
    samples = std::move(s);
    for (int p = 0; p < kParts; p++)
        if (partSample[p] >= 0 && !setPartSampleByName(p, names[p]))
        {
            partSample[p] = -1;
            loadSynth(p, 0);
        }
}

int Sound::fontCount() const { return font ? tsf_get_presetcount(font) : 0; }

int Sound::presetCount() const { return firstSample() + sampleCount(); }

const char* Sound::presetName(int index) const
{
    if (index >= firstSample())
    {
        const int s = index - firstSample();
        return s < sampleCount() ? samples[s].name.c_str() : "?";
    }
    if (index >= firstSynth())
        return synth::preset(index - firstSynth()).name;
    const char* n = font ? tsf_get_presetname(font, index) : nullptr;
    return n ? n : "?";
}

int Sound::partPreset(int part) const
{
    if (part < 0 || part >= kParts)
        return 0;
    if (partSample[part] >= 0)
        return firstSample() + partSample[part];
    if (synthPreset[part] >= 0)
        return firstSynth() + synthPreset[part];
    return fontPreset[part];
}

int Sound::monoSound(int i) const
{
    const int samplesN = sampleCount(), synthN = synth::presetCount();
    if (i < 0)
        i = 0;
    if (i < samplesN)
        return firstSample() + i;
    if (i < samplesN + synthN)
        return firstSynth() + i - samplesN;
    i -= samplesN + synthN;
    return fontCount() > 0 ? i % fontCount() : firstSynth();
}

void Sound::loadSynth(int s, int preset)
{
    synthPreset[s] = preset;
    // Another engine: the old one's notes can't go on with these settings.
    if (patches[s].v[synth::kEngine] != synth::preset(preset).v[synth::kEngine])
        synths.stop(&patches[s]);
    patches[s] = synth::preset(preset);
}

synth::Patch* Sound::stripPatch(int s)
{
    return s >= 0 && s < kStrips && synthPreset[s] >= 0 ? &patches[s] : nullptr;
}

bool Sound::patchEdited(int s) const
{
    if (s < 0 || s >= kStrips || synthPreset[s] < 0)
        return false;
    return memcmp(patches[s].v, synth::preset(synthPreset[s]).v, sizeof(patches[s].v)) != 0;
}

void Sound::resetPatch(int s)
{
    if (s >= 0 && s < kStrips && synthPreset[s] >= 0)
        loadSynth(s, synthPreset[s]);
}

void Sound::stopPatch(int s)
{
    if (s >= 0 && s < kStrips)
        synths.stop(&patches[s]);
}

void Sound::stopStrip(int s)
{
    if (inst[s])
        tsf_channel_note_off_all(inst[s], 0);
    synths.release(s);
    for (SampleVoice& v : svoices)
        if (v.on && v.strip == s)
            v.held = false, v.releasing = true;
}

void Sound::setPartPreset(int part, int index)
{
    if (part < 0 || part >= kParts)
        return;
    const int count = presetCount();
    index = index < 0 ? 0 : (index >= count ? count - 1 : index);
    stopStrip(part);
    if (index >= firstSample())
    {
        partSample[part] = index - firstSample();
        synthPreset[part] = -1;
        return;
    }
    partSample[part] = -1;
    if (index >= firstSynth())
    {
        loadSynth(part, index - firstSynth());
        return;
    }
    synthPreset[part] = -1;
    fontPreset[part] = index;
    if (inst[part])
        tsf_channel_set_presetindex(inst[part], 0, index);
}

std::string Sound::partSampleName(int part) const
{
    if (part < 0 || part >= kParts || partSample[part] < 0 || partSample[part] >= sampleCount())
        return "";
    return samples[partSample[part]].name;
}

bool Sound::setPartSampleByName(int part, const std::string& n)
{
    for (int i = 0; i < sampleCount(); i++)
        if (samples[i].name == n)
        {
            setPartPreset(part, firstSample() + i);
            return true;
        }
    return false;
}

int Sound::heldValue(int s, int cc) const
{
    const int h = heldFor(cc);
    if (s < 0 || s >= kStrips || h < 0 || held[s][h] < 0)
        return -1;
    return h == kHeldPan ? held[s][h] + 64 : held[s][h];
}

void Sound::mixEdited(int s)
{
    for (int& v : held[s])
        v = -1;
}

//------------------------------------------------------------------------------
// Notes

void Sound::noteOn(int part, int note, int velocity)
{
    if (part < 0 || part >= kParts)
        return;
    if (partSample[part] >= 0)
        sampleOn(part, partSample[part], note, velocity);
    else if (synthPreset[part] >= 0)
        synths.noteOn(part, &patches[part], note, velocity);
    else if (inst[part])
        tsf_channel_note_on(inst[part], 0, note, velocity / 127.0f);
}

void Sound::noteOff(int part, int note)
{
    if (part < 0 || part >= kParts)
        return;
    if (partSample[part] >= 0)
        sampleOff(part, note);
    else if (synthPreset[part] >= 0)
        synths.noteOff(part, note);
    else if (inst[part])
        tsf_channel_note_off(inst[part], 0, note);
}

void Sound::samplerOn(int ch, int presetIndex, int note, int velocity)
{
    if (ch < 0 || ch >= kSamplerParts)
        return;
    samplerOff(ch);
    const int s = kParts + ch;
    presetIndex = monoSound(presetIndex);
    if (presetIndex >= firstSample())
        sampleOn(s, presetIndex - firstSample(), note, velocity);
    else if (presetIndex >= firstSynth())
    {
        // The Mono output's patch: this preset's, unless it's already the one
        // (so an edit on the Synth page stays until another sound plays).
        if (synthPreset[s] != presetIndex - firstSynth())
            loadSynth(s, presetIndex - firstSynth());
        synths.noteOn(s, &patches[s], note, velocity);
    }
    else if (inst[s])
    {
        tsf_channel_set_presetindex(inst[s], 0, presetIndex);
        tsf_channel_note_on(inst[s], 0, note, velocity / 127.0f);
    }
    samplerNote[ch] = note;
}

void Sound::samplerOff(int ch)
{
    if (ch < 0 || ch >= kSamplerParts || samplerNote[ch] < 0)
        return;
    const int s = kParts + ch;
    if (inst[s])
        tsf_channel_note_off(inst[s], 0, samplerNote[ch]);
    synths.noteOff(s, samplerNote[ch]);
    sampleOff(s, samplerNote[ch]);
    samplerNote[ch] = -1;
}

void Sound::controlChange(int part, int cc, int value)
{
    if (part < 0 || part >= kParts)
        return;
    const int h = heldFor(cc);
    if (h >= 0)
    {
        held[part][h] = h == kHeldPan ? value - 64 : value;
        return;
    }
    if (inst[part])
        tsf_channel_midi_control(inst[part], 0, cc, value);
}

void Sound::pitchBend(int part, int value)
{
    if (part < 0 || part >= kParts)
        return;
    if (inst[part])
        tsf_channel_set_pitchwheel(inst[part], 0, value + 8192);
    partBend[part] = powf(2.0f, (value / 8192.0f) * 2.0f / 12.0f);
}

namespace
{
// The CCs a modulator reaches a target by: the strip's own (as a GM module
// has them, and Clouds' send on 92), then the synth's settings on CCs
// nothing else uses.
const int kMixCcs[Sound::kMixTargets] = {7, 10, 74, 71, 91, 93, 92};
const int kSynthCcs[] = {12,  13,  14,  15,  16,  17,  18,  19,  20,  21,  22,  23,  24,  25,  26,  27,  28,
                         29,  30,  31,  33,  34,  35,  36,  37,  39,  40,  41,  42,  43,  44,  45,  46,  47,
                         48,  49,  50,  51,  52,  53,  54,  55,  56,  57,  58,  59,  60,  61,  62,  63,  75,
                         76,  77,  78,  79,  80,  81,  82,  83,  84,  85,  86,  87,  88,  89,  90,  102, 103,
                         104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119};
static_assert(sizeof(kSynthCcs) / sizeof(kSynthCcs[0]) >= synth::kParamCount, "a CC for each synth setting");
} // namespace

int Sound::targetOfCc(int cc)
{
    for (int t = 0; t < kMixTargets; t++)
        if (kMixCcs[t] == cc)
            return t;
    for (int k = 0; k < synth::kParamCount; k++)
        if (kSynthCcs[k] == cc)
            return k == synth::kEngine ? -1 : kMixTargets + k;
    return -1;
}

int Sound::ccOfTarget(int t)
{
    if (t >= 0 && t < kMixTargets)
        return kMixCcs[t];
    if (t >= kMixTargets && t < kModTargets)
        return kSynthCcs[t - kMixTargets];
    return 1;
}

void Sound::clearModOffsets()
{
    for (int s = 0; s < kStrips; s++)
        if (modAny[s])
        {
            for (float& o : modOff[s])
                o = 0;
            modAny[s] = false;
        }
}

void Sound::addModOffset(int strip, int target, float offset)
{
    if (strip < 0 || strip >= kStrips || target < 0 || target >= kModTargets)
        return;
    modOff[strip][target] += offset;
    modAny[strip] = true;
}

namespace
{
// The effects the master modulators reach: the continuous ones.
struct FxTarget
{
    const char* name;
    int Sound::Fx::*m;
    int lo, hi;
};
const FxTarget kFxTargetList[Sound::kFxTargets] = {
    {"Reverb size", &Sound::Fx::reverbSize, 0, 127},       {"Reverb damp", &Sound::Fx::reverbDamp, 0, 127},
    {"Reverb level", &Sound::Fx::reverbLevel, 0, 127},     {"Delay feedback", &Sound::Fx::delayFeedback, 0, 127},
    {"Delay level", &Sound::Fx::delayLevel, 0, 127},       {"Clouds position", &Sound::Fx::cloudsPosition, 0, 127},
    {"Clouds size", &Sound::Fx::cloudsSize, 0, 127},       {"Clouds pitch", &Sound::Fx::cloudsPitch, -24, 24},
    {"Clouds density", &Sound::Fx::cloudsDensity, 0, 127}, {"Clouds texture", &Sound::Fx::cloudsTexture, 0, 127},
    {"Clouds feedback", &Sound::Fx::cloudsFeedback, 0, 127}, {"Clouds spread", &Sound::Fx::cloudsSpread, 0, 127},
    {"Clouds reverb", &Sound::Fx::cloudsReverb, 0, 127},   {"Clouds level", &Sound::Fx::cloudsLevel, 0, 127},
};

// A repeatable random -1..1 for (modulator, cycle).
float hashed(int i, int64_t n)
{
    uint64_t x = static_cast<uint64_t>(n) * 0x9E3779B97F4A7C15ull + static_cast<uint64_t>(i + 1) * 0xBF58476D1CE4E5B9ull;
    x ^= x >> 31;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 29;
    return static_cast<float>(x >> 40) / static_cast<float>(1ull << 23) - 1.0f;
}
} // namespace

const char* Sound::fxTargetName(int t) { return t >= 1 && t <= kFxTargets ? kFxTargetList[t - 1].name : "Off"; }

// A master modulator's shape at `cycles` (its phase in whole cycles).
float Sound::masterShape(int i, double cycles)
{
    const euclid::Mod& m = masters[i];
    const int64_t n = static_cast<int64_t>(floor(cycles));
    const float f = static_cast<float>(cycles - floor(cycles));
    using S = euclid::ModShape;
    switch (m.shape)
    {
        case S::triangle: return f < 0.5f ? 4 * f - 1 : 3 - 4 * f;
        case S::sawUp: return 2 * f - 1;
        case S::sawDown: return 1 - 2 * f;
        case S::square: return f < 0.5f ? 1.0f : -1.0f;
        case S::randomSteps: return hashed(i, n);
        case S::smoothRandom:
        {
            const float a = hashed(i, n), b = hashed(i, n + 1), e = f * f * (3 - 2 * f);
            return a + (b - a) * e;
        }
        case S::drift:
        {
            // Each cycle a small random step from the last, glided to.
            while (masterCycle[i] < n)
            {
                masterCycle[i]++;
                float l = masterLevel[i] + 0.35f * hashed(i, masterCycle[i]);
                masterLevel[i] = l > 1 ? 2 - l : (l < -1 ? -2 - l : l);
            }
            if (masterCycle[i] > n)
                masterCycle[i] = n;
            const float next = masterLevel[i] + 0.35f * hashed(i, n + 1);
            const float to = next > 1 ? 2 - next : (next < -1 ? -2 - next : next);
            const float e = f * f * (3 - 2 * f);
            return masterLevel[i] + (to - masterLevel[i]) * e;
        }
        default: return sinf(6.2831853f * f); // sine, and the Euclidean shapes (not offered)
    }
}

// The effects as the master modulators move them this block.
void Sound::masterFx(Fx& f, int frames)
{
    freeSamples += static_cast<uint64_t>(frames);
    for (int i = 0; i < kMasterMods; i++)
    {
        const euclid::Mod& m = masters[i];
        if (m.dest == euclid::ModDest::off || m.cc < 1 || m.cc > kFxTargets)
        {
            masterNow[i] = 0;
            continue;
        }
        double cycles;
        if (euclid::isFreeRate(m.rate))
            cycles = static_cast<double>(freeSamples) / sampleRate * euclid::modRateCentiHz(m.rate) / 100.0;
        else if (clockRunning)
            cycles = clockPos / euclid::modRateToMicroSteps(m.rate);
        else
            cycles = -1; // stopped: synced ones hold
        if (cycles >= 0)
            masterNow[i] = masterShape(i, cycles + m.phase / 100.0);
        const FxTarget& t = kFxTargetList[m.cc - 1];
        const int v = f.*t.m + static_cast<int>(lroundf(masterNow[i] * m.amount / 100.0f * (t.hi - t.lo)));
        f.*t.m = v < t.lo ? t.lo : (v > t.hi ? t.hi : v);
    }
}

void Sound::allOff()
{
    for (int s = 0; s < kStrips; s++)
        stopStrip(s);
    for (int& n : samplerNote)
        n = -1;
}

//------------------------------------------------------------------------------
// The mix

void Sound::render(float* out, int frames)
{
    while (frames > 0)
    {
        const int n = frames < kBlock ? frames : kBlock;
        renderBlock(out, n);
        out += 2 * n;
        frames -= n;
    }
}

void Sound::renderBlock(float* out, int frames)
{
    const size_t bytes = sizeof(float) * 2 * frames;
    memset(out, 0, bytes);
    memset(reverbIn, 0, bytes);
    memset(delayIn, 0, bytes);
    memset(cloudsIn, 0, bytes);
    // Dynamics: this block's level, a glide from the last.
    {
        const float target = powf(10.0f, dynTarget.load(std::memory_order_relaxed) / 20.0f);
        const float k = 1.0f - expf(-static_cast<float>(frames) / (0.04f * static_cast<float>(sampleRate)));
        const float from = dynGain, to = dynGain + (target - dynGain) * k;
        for (int i = 0; i < frames; i++)
            dynRamp[i] = from + (to - from) * static_cast<float>(i + 1) / static_cast<float>(frames);
        dynGain = to;
    }
    // Recording: each recorded strip's block (silence unless it plays).
    const bool recording = rec.recording();
    if (recording)
        for (int s : rec.strips)
            if (s >= 0 && s < kStrips)
                memset(recStrip[s], 0, bytes);

    bool busy[kStrips] = {};
    for (int s = 0; s < kStrips; s++)
        busy[s] = synths.busy(s);
    for (const SampleVoice& v : svoices)
        if (v.on)
            busy[v.strip] = true;

    const float meterFall = expf(-static_cast<float>(frames) / (0.3f * sampleRate));
    for (int s = 0; s < kStrips; s++)
    {
        if (!busy[s] && !(inst[s] && tsf_active_voice_count(inst[s]) > 0))
        {
            peaks[s] *= meterFall;
            continue;
        }
        memset(strip, 0, bytes);
        if (inst[s])
            tsf_render_float(inst[s], strip, frames, 1);
        // The synth settings modulators move: on for this block, then back.
        synth::Patch saved;
        const bool modded = modAny[s] && synthPreset[s] >= 0;
        if (modded)
        {
            saved = patches[s];
            for (int k = 0; k < synth::kParamCount; k++)
            {
                const float o = modOff[s][kMixTargets + k];
                if (o == 0 || k == synth::kEngine)
                    continue;
                const synth::ParamInfo& info = synth::paramInfo(k);
                const int v = patches[s].v[k] + static_cast<int>(lroundf(o * (info.hi - info.lo)));
                patches[s].v[k] = static_cast<int16_t>(v < info.lo ? info.lo : (v > info.hi ? info.hi : v));
            }
        }
        synths.render(s, strip, frames, partBend[s]);
        if (modded)
            patches[s] = saved;
        sampleRender(s, strip, frames);

        const Mix& m = mixes[s];
        const int* h = held[s];
        // A setting: a MIDI CC holding it, else the strip's, then moved by
        // its modulators (target t, over lo..hi).
        const float* mo = modOff[s];
        auto value = [&](int which, int base) { return h[which] >= 0 ? h[which] : base; };
        auto moved = [&](int v, int t, int lo, int hi) {
            if (!modAny[s] || mo[t] == 0)
                return v;
            v += static_cast<int>(lroundf(mo[t] * (hi - lo)));
            return v < lo ? lo : (v > hi ? hi : v);
        };
        filters[s].set(moved(value(kHeldCutoff, m.cutoff), 2, 0, 127), moved(value(kHeldResonance, m.resonance), 3, 0, 127),
                       sampleRate);
        filters[s].process(strip, frames);

        // Volume: 100 is as played, 127 about +4 dB. Pan: equal power.
        const float v = moved(value(kHeldVolume, m.volume), 0, 0, 127) / 100.0f;
        const float gain = v * v;
        const float angle = (moved(value(kHeldPan, m.pan), 1, -64, 63) + 64) / 127.0f * (kTwoPi / 4);
        const float gl = gain * cosf(angle) * 1.41421356f, gr = gain * sinf(angle) * 1.41421356f;
        const float rs = moved(value(kHeldReverb, m.reverb), 4, 0, 127) / 127.0f,
                    ds = moved(value(kHeldDelay, m.delay), 5, 0, 127) / 127.0f;
        const float cs = moved(m.clouds, 6, 0, 127) / 127.0f;
        float peak = peaks[s] * meterFall;
        for (int i = 0; i < frames; i++)
        {
            const float l = strip[2 * i] * gl * dynRamp[i], r = strip[2 * i + 1] * gr * dynRamp[i];
            out[2 * i] += l;
            out[2 * i + 1] += r;
            reverbIn[2 * i] += l * rs;
            reverbIn[2 * i + 1] += r * rs;
            delayIn[2 * i] += l * ds;
            delayIn[2 * i + 1] += r * ds;
            if (recording)
            {
                recStrip[s][2 * i] = l;
                recStrip[s][2 * i + 1] = r;
            }
            cloudsIn[2 * i] += l * cs;
            cloudsIn[2 * i + 1] += r * cs;
            const float a = fmaxf(fabsf(l), fabsf(r));
            if (a > peak)
                peak = a;
        }
        peaks[s] = peak;
    }

    // The effects run on even when nothing's sent, so their tails ring out.
    Fx f = effects;
    masterFx(f, frames); // the master modulators move them, this block
    reverb.set(f.reverbSize, f.reverbDamp);
    reverb.process(reverbIn, out, frames, f.reverbLevel / 127.0f);
    delay.set(f.delayTime, f.delayFeedback, f.delayPingPong != 0, tempo);
    delay.process(delayIn, out, frames, f.delayLevel / 127.0f);
    mi::CloudsPatch cp;
    cp.mode = f.cloudsMode;
    cp.position = f.cloudsPosition / 127.0f;
    cp.size = f.cloudsSize / 127.0f;
    cp.pitch = static_cast<float>(f.cloudsPitch + (f.cloudsPitchFrom ? cloudsNote : 0));
    cp.density = f.cloudsDensity / 127.0f;
    cp.texture = f.cloudsTexture / 127.0f;
    cp.feedback = f.cloudsFeedback / 127.0f;
    cp.spread = f.cloudsSpread / 127.0f;
    cp.reverb = f.cloudsReverb / 127.0f;
    cp.freeze = f.cloudsFreeze != 0;
    clouds->process(cp, cloudsIn, out, frames, f.cloudsLevel / 127.0f);

    const float mv = f.master / 100.0f;
    const float master = mv * mv;
    for (int i = 0; i < 2 * frames; i++)
        out[i] *= master;
    limiter.process(out, frames);

    if (recording)
    {
        for (size_t k = 0; k < rec.strips.size(); k++)
        {
            const int s = rec.strips[k];
            if (s >= 0 && s < kStrips)
                rec.push(static_cast<int>(k) + 1, recStrip[s], frames);
        }
        rec.push(0, out, frames); // the mix last: it counts the tail down
    }
}

//------------------------------------------------------------------------------
// Samples

void Sound::sampleOn(int s, int instrument, int note, int velocity)
{
    if (instrument < 0 || instrument >= sampleCount())
        return;
    const SampleInstrument& in = samples[instrument];
    const SampleData* d = in.zoneFor(note);
    if (!d || d->frames < 2)
        return;

    // A one-shot cuts itself off (a hat doesn't pile up on itself).
    if (!in.pitched)
        for (SampleVoice& v : svoices)
            if (v.on && v.strip == s && v.data == d)
                v.releasing = true, v.release = expf(-1.0f / (0.005f * sampleRate));

    SampleVoice* v = nullptr;
    for (SampleVoice& c : svoices)
        if (!c.on)
        {
            v = &c;
            break;
        }
    if (!v) // steal the quietest
    {
        v = &svoices[0];
        for (SampleVoice& c : svoices)
            if (c.env * c.gain < v->env * v->gain)
                v = &c;
    }
    *v = SampleVoice();
    v->on = true;
    v->held = true;
    v->oneShot = !in.pitched;
    v->data = d;
    v->strip = s;
    v->note = note;
    v->pos = 0;
    v->inc = static_cast<double>(d->rate) / sampleRate *
             (in.pitched ? pow(2.0, (note - d->root) / 12.0) : 1.0);
    const float vel = velocity / 127.0f;
    v->gain = 0.15f + 0.85f * vel * vel;
    v->env = 0;
    v->attack = 1.0f / (0.001f * sampleRate);
    v->release = expf(-1.0f / (0.15f * sampleRate));
}

void Sound::sampleOff(int s, int note)
{
    for (SampleVoice& v : svoices)
        if (v.on && v.strip == s && v.note == note && v.held)
        {
            v.held = false;
            if (!v.oneShot)
                v.releasing = true;
        }
}

void Sound::sampleRender(int s, float* out, int frames)
{
    const float bend = partBend[s];
    for (SampleVoice& v : svoices)
    {
        if (!v.on || v.strip != s)
            continue;
        const SampleData& d = *v.data;
        const float* pcm = d.pcm.data();
        const int ch = d.channels;
        const bool loops = !v.oneShot && v.held && d.loopEnd > 0;
        const double inc = v.inc * bend;
        for (int i = 0; i < frames; i++)
        {
            if (loops && v.pos >= d.loopEnd)
                v.pos -= d.loopEnd - d.loopStart;
            const int p = static_cast<int>(v.pos);
            if (p >= d.frames - 1)
            {
                v.on = false;
                break;
            }
            // Cubic (Hermite) between the samples around the position.
            const float t = static_cast<float>(v.pos - p);
            float y[2];
            for (int c = 0; c < 2; c++)
            {
                const int cc = c < ch ? c : 0;
                auto at = [&](int k) {
                    k = k < 0 ? 0 : (k >= d.frames ? d.frames - 1 : k);
                    return pcm[k * ch + cc];
                };
                const float xm = at(p - 1), x0 = at(p), x1 = at(p + 1), x2 = at(p + 2);
                const float c1 = 0.5f * (x1 - xm);
                const float c2 = xm - 2.5f * x0 + 2 * x1 - 0.5f * x2;
                const float c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
                y[c] = ((c3 * t + c2) * t + c1) * t + x0;
            }
            if (v.releasing)
            {
                v.env *= v.release;
                if (v.env < 0.0005f)
                {
                    v.on = false;
                    break;
                }
            }
            else if (v.env < 1)
                v.env = fminf(1, v.env + v.attack);
            const float g = v.env * v.gain;
            out[2 * i] += y[0] * g;
            out[2 * i + 1] += y[1] * g;
            v.pos += inc;
        }
    }
}
