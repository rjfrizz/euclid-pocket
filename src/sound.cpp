#include "sound.h"

#include "tsf.h"

#include <math.h>
#include <string.h>

namespace
{
constexpr float kTwoPi = 6.28318530718f;
constexpr int kVoicesPerStrip = 24; // TinySoundFont voices, each strip

float noteFreq(int note) { return 440.0f * powf(2.0f, (note - 69) / 12.0f); }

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
    for (float& b : partBend)
        b = 1;
    for (auto& h : held)
        for (int& v : h)
            v = -1;
    setSampleRate(sampleRate);
}

Sound::~Sound()
{
    for (tsf*& t : inst)
        if (t)
            tsf_close(t);
    if (font)
        tsf_close(font);
}

void Sound::setSampleRate(int rate)
{
    sampleRate = rate;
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
    for (Voice& v : voices)
        v.on = false;
    for (int& n : samplerNote)
        n = -1;
    if (!font)
    {
        name = "Built-in FM";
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
            partSample[p] = -1;
}

int Sound::fontCount() const { return font ? tsf_get_presetcount(font) : 1; }

int Sound::presetCount() const { return fontCount() + sampleCount(); }

const char* Sound::presetName(int index) const
{
    if (index >= fontCount())
    {
        const int s = index - fontCount();
        return s < sampleCount() ? samples[s].name.c_str() : "?";
    }
    if (!font)
        return "FM piano";
    const char* n = tsf_get_presetname(font, index);
    return n ? n : "?";
}

int Sound::partPreset(int part) const
{
    if (part < 0 || part >= kParts)
        return 0;
    return partSample[part] >= 0 ? fontCount() + partSample[part] : fontPreset[part];
}

void Sound::stopStrip(int s)
{
    if (inst[s])
        tsf_channel_note_off_all(inst[s], 0);
    for (Voice& v : voices)
        if (v.on && v.part == s)
            v.held = false;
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
    if (index >= fontCount())
    {
        partSample[part] = index - fontCount();
        return;
    }
    partSample[part] = -1;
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
            setPartPreset(part, fontCount() + i);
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
    else if (inst[part])
        tsf_channel_note_on(inst[part], 0, note, velocity / 127.0f);
    else
        fmOn(part, note, velocity);
}

void Sound::noteOff(int part, int note)
{
    if (part < 0 || part >= kParts)
        return;
    if (partSample[part] >= 0)
        sampleOff(part, note);
    else if (inst[part])
        tsf_channel_note_off(inst[part], 0, note);
    else
        fmOff(part, note);
}

void Sound::samplerOn(int ch, int presetIndex, int note, int velocity)
{
    if (ch < 0 || ch >= kSamplerParts)
        return;
    samplerOff(ch);
    const int s = kParts + ch;
    const int count = presetCount();
    if (count <= 0)
        return;
    presetIndex %= count;
    if (presetIsSample(presetIndex))
        sampleOn(s, presetIndex - fontCount(), note, velocity);
    else if (inst[s])
    {
        tsf_channel_set_presetindex(inst[s], 0, presetIndex);
        tsf_channel_note_on(inst[s], 0, note, velocity / 127.0f);
    }
    else
        fmOn(s, note, velocity);
    samplerNote[ch] = note;
}

void Sound::samplerOff(int ch)
{
    if (ch < 0 || ch >= kSamplerParts || samplerNote[ch] < 0)
        return;
    const int s = kParts + ch;
    if (inst[s])
        tsf_channel_note_off(inst[s], 0, samplerNote[ch]);
    fmOff(s, samplerNote[ch]);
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

    bool busy[kStrips] = {};
    for (const Voice& v : voices)
        if (v.on)
            busy[v.part] = true;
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
        fmRender(s, strip, frames);
        sampleRender(s, strip, frames);

        const Mix& m = mixes[s];
        const int* h = held[s];
        auto value = [&](int which, int base) { return h[which] >= 0 ? h[which] : base; };
        filters[s].set(value(kHeldCutoff, m.cutoff), value(kHeldResonance, m.resonance), sampleRate);
        filters[s].process(strip, frames);

        // Volume: 100 is as played, 127 about +4 dB. Pan: equal power.
        const float v = value(kHeldVolume, m.volume) / 100.0f;
        const float gain = v * v;
        const float angle = (value(kHeldPan, m.pan) + 64) / 127.0f * (kTwoPi / 4);
        const float gl = gain * cosf(angle) * 1.41421356f, gr = gain * sinf(angle) * 1.41421356f;
        const float rs = value(kHeldReverb, m.reverb) / 127.0f, ds = value(kHeldDelay, m.delay) / 127.0f;
        float peak = peaks[s] * meterFall;
        for (int i = 0; i < frames; i++)
        {
            const float l = strip[2 * i] * gl, r = strip[2 * i + 1] * gr;
            out[2 * i] += l;
            out[2 * i + 1] += r;
            reverbIn[2 * i] += l * rs;
            reverbIn[2 * i + 1] += r * rs;
            delayIn[2 * i] += l * ds;
            delayIn[2 * i + 1] += r * ds;
            const float a = fmaxf(fabsf(l), fabsf(r));
            if (a > peak)
                peak = a;
        }
        peaks[s] = peak;
    }

    // The effects run on even when nothing's sent, so their tails ring out.
    const Fx& f = effects;
    reverb.set(f.reverbSize, f.reverbDamp);
    reverb.process(reverbIn, out, frames, f.reverbLevel / 127.0f);
    delay.set(f.delayTime, f.delayFeedback, f.delayPingPong != 0, tempo);
    delay.process(delayIn, out, frames, f.delayLevel / 127.0f);

    const float mv = f.master / 100.0f;
    const float master = mv * mv;
    for (int i = 0; i < 2 * frames; i++)
        out[i] *= master;
    limiter.process(out, frames);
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

//------------------------------------------------------------------------------
// Built-in FM piano: a sine carrier with a sine modulator at the same
// frequency, the brightness falling away after the strike, like a Rhodes.

void Sound::fmOn(int part, int note, int velocity)
{
    Voice* v = nullptr;
    for (Voice& c : voices)
        if (!c.on)
        {
            v = &c;
            break;
        }
    if (!v) // steal the quietest
    {
        v = &voices[0];
        for (Voice& c : voices)
            if (c.level < v->level)
                v = &c;
    }
    v->on = true;
    v->held = true;
    v->part = part;
    v->note = note;
    v->freq = noteFreq(note);
    v->phase = 0;
    v->modPhase = 0;
    v->amp = (velocity / 127.0f) * 0.25f;
    v->level = 0;
    v->index = 0.6f + 2.2f * velocity / 127.0f;
    v->age = 0;
}

void Sound::fmOff(int part, int note)
{
    for (Voice& v : voices)
        if (v.on && v.held && v.part == part && v.note == note)
            v.held = false;
}

void Sound::fmRender(int part, float* out, int frames)
{
    const float dt = 1.0f / sampleRate;
    const float attack = dt / 0.002f;
    const float decay = expf(-dt / 1.6f); // held: a long fall, like a struck string
    const float release = expf(-dt / 0.12f);
    const float bright = expf(-dt / 0.35f);
    for (Voice& v : voices)
    {
        if (!v.on || v.part != part)
            continue;
        const float inc = kTwoPi * v.freq * partBend[v.part] * dt;
        // Higher notes fade sooner, as on a piano.
        const float keyDecay = powf(decay, 1.0f + (v.note - 48) / 36.0f);
        for (int i = 0; i < frames; i++)
        {
            if (v.age < 0.002f)
                v.level += attack;
            else
                v.level *= v.held ? keyDecay : release;
            v.index *= bright;
            v.age += dt;
            const float m = sinf(v.modPhase) * v.index;
            const float s = sinf(v.phase + m) * v.level * v.amp;
            v.phase += inc;
            v.modPhase += inc;
            if (v.phase > kTwoPi)
                v.phase -= kTwoPi;
            if (v.modPhase > kTwoPi)
                v.modPhase -= kTwoPi;
            out[2 * i] += s;
            out[2 * i + 1] += s;
        }
        if (v.level < 0.0005f && v.age > 0.01f)
            v.on = false;
    }
}
