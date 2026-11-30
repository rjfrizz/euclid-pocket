#include "sound.h"

#include "tsf.h"

#include <math.h>
#include <string.h>

namespace
{
constexpr float kTwoPi = 6.28318530718f;

float noteFreq(int note) { return 440.0f * powf(2.0f, (note - 69) / 12.0f); }

const char* baseName(const char* path)
{
    const char* s = strrchr(path, '/');
    return s ? s + 1 : path;
}
} // namespace

Sound::Sound()
{
    for (int& n : samplerNote)
        n = -1;
    for (float& b : partBend)
        b = 1;
}

Sound::~Sound()
{
    if (font)
        tsf_close(font);
}

void Sound::setSampleRate(int rate)
{
    sampleRate = rate;
    if (font)
        tsf_set_output(font, TSF_STEREO_INTERLEAVED, sampleRate, -6.0f);
}

bool Sound::load(const char* path)
{
    tsf* next = path ? tsf_load_filename(path) : nullptr;
    if (font)
        tsf_close(font);
    font = next;
    for (Voice& v : voices)
        v.on = false;
    if (!font)
    {
        name = "Built-in FM";
        return false;
    }
    name = baseName(path);
    tsf_set_output(font, TSF_STEREO_INTERLEAVED, sampleRate, -6.0f);
    tsf_set_max_voices(font, 96);
    const int count = tsf_get_presetcount(font);
    for (int p = 0; p < kParts; p++)
    {
        if (preset[p] < 0 || preset[p] >= count)
            preset[p] = 0;
        tsf_channel_set_presetindex(font, p, preset[p]);
    }
    for (int s = 0; s < kSamplerParts; s++)
    {
        tsf_channel_set_presetindex(font, kParts + s, 0);
        samplerNote[s] = -1;
    }
    return true;
}

int Sound::presetCount() const { return font ? tsf_get_presetcount(font) : 0; }

const char* Sound::presetName(int index) const
{
    if (!font)
        return "FM piano";
    const char* n = tsf_get_presetname(font, index);
    return n ? n : "?";
}

void Sound::setPartPreset(int part, int index)
{
    if (part < 0 || part >= kParts)
        return;
    const int count = presetCount();
    if (count == 0)
        return;
    index = index < 0 ? 0 : (index >= count ? count - 1 : index);
    preset[part] = index;
    tsf_channel_note_off_all(font, part);
    tsf_channel_set_presetindex(font, part, index);
}

void Sound::noteOn(int part, int note, int velocity)
{
    if (part < 0 || part >= kParts)
        return;
    if (font)
        tsf_channel_note_on(font, part, note, velocity / 127.0f);
    else
        fmOn(part, note, velocity);
}

void Sound::noteOff(int part, int note)
{
    if (part < 0 || part >= kParts)
        return;
    if (font)
        tsf_channel_note_off(font, part, note);
    else
        fmOff(part, note);
}

void Sound::samplerOn(int ch, int presetIndex, int note, int velocity)
{
    if (ch < 0 || ch >= kSamplerParts)
        return;
    samplerOff(ch);
    const int part = kParts + ch;
    if (font)
    {
        const int count = tsf_get_presetcount(font);
        if (count == 0)
            return;
        tsf_channel_set_presetindex(font, part, presetIndex % count);
        tsf_channel_note_on(font, part, note, velocity / 127.0f);
    }
    else
        fmOn(part, note, velocity);
    samplerNote[ch] = note;
}

void Sound::samplerOff(int ch)
{
    if (ch < 0 || ch >= kSamplerParts || samplerNote[ch] < 0)
        return;
    const int part = kParts + ch;
    if (font)
        tsf_channel_note_off(font, part, samplerNote[ch]);
    else
        fmOff(part, samplerNote[ch]);
    samplerNote[ch] = -1;
}

void Sound::controlChange(int part, int cc, int value)
{
    if (font && part >= 0 && part < kParts)
        tsf_channel_midi_control(font, part, cc, value);
}

void Sound::pitchBend(int part, int value)
{
    if (part < 0 || part >= kParts)
        return;
    if (font)
        tsf_channel_set_pitchwheel(font, part, value + 8192);
    partBend[part] = powf(2.0f, (value / 8192.0f) * 2.0f / 12.0f);
}

void Sound::allOff()
{
    if (font)
        tsf_note_off_all(font);
    for (Voice& v : voices)
        v.held = false;
    for (int& n : samplerNote)
        n = -1;
}

void Sound::render(float* out, int frames)
{
    if (font)
        tsf_render_float(font, out, frames, 0);
    else
        fmRender(out, frames);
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

void Sound::fmRender(float* out, int frames)
{
    memset(out, 0, sizeof(float) * 2 * frames);
    const float dt = 1.0f / sampleRate;
    const float attack = dt / 0.002f;
    const float decay = expf(-dt / 1.6f);   // held: a long fall, like a struck string
    const float release = expf(-dt / 0.12f);
    const float bright = expf(-dt / 0.35f);
    for (Voice& v : voices)
    {
        if (!v.on)
            continue;
        const float bend = partBend[v.part];
        const float inc = kTwoPi * v.freq * bend * dt;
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
