#include "synth.h"

#include "mutable.h"

#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <utility>
#include <vector>

namespace synth
{
namespace
{
constexpr float kPi = 3.14159265f;
constexpr int kControl = 16; // samples between control updates

const ParamInfo kParams[kParamCount] = {
    {"Wave A", 0, 3, 1, 2, kWave},
    {"Level A", 0, 127, 10, 100, kNumber},
    {"Wave B", 0, 3, 1, 2, kWave},
    {"Pitch B", -24, 48, 12, 0, kSemitones},
    {"Fine B", -50, 50, 10, 0, kCents},
    {"Level B", 0, 127, 10, 0, kNumber},
    {"FM", 0, 127, 10, 0, kNumber},
    {"FM env", 0, 127, 10, 0, kNumber},
    {"Noise", 0, 127, 10, 0, kNumber},
    {"Detune", 0, 127, 10, 0, kNumber},
    {"Width", 0, 127, 10, 0, kNumber},
    {"Tune", -24, 24, 12, 0, kSemitones},
    {"Keys", 0, 1, 1, 1, kKeysFormat},
    {"Pitch env", -48, 48, 12, 0, kSemitones},
    {"Pitch dec", 0, 127, 8, 40, kTime},
    {"Filter", 0, 2, 1, 0, kFilterFormat},
    {"Cutoff", 0, 127, 8, 90, kNumber},
    {"Resonance", 0, 127, 8, 10, kNumber},
    {"Filter env", -64, 63, 8, 0, kSigned},
    {"Key track", 0, 127, 16, 64, kNumber},
    {"Attack", 0, 127, 8, 0, kTime},
    {"Decay", 0, 127, 8, 64, kTime},
    {"Sustain", 0, 127, 10, 100, kNumber},
    {"Release", 0, 127, 8, 50, kTime},
    {"Attack 2", 0, 127, 8, 0, kTime},
    {"Decay 2", 0, 127, 8, 60, kTime},
    {"Sustain 2", 0, 127, 10, 0, kNumber},
    {"Release 2", 0, 127, 8, 50, kTime},
    {"LFO rate", 0, 127, 8, 60, kRate},
    {"Vibrato", 0, 127, 8, 0, kNumber},
    {"LFO filter", 0, 127, 8, 0, kNumber},
    {"Level", 0, 127, 10, 100, kNumber},
    {"Velocity", 0, 127, 10, 100, kNumber},
    {"Engine", 0, kEngineCount - 1, 1, 0, kEngineFormat},
    {"Model", 0, mi::kPlaitsModels - 1, 8, 8, kPlaitsFormat},
    {"Harmonics", 0, 127, 8, 64, kNumber},
    {"Timbre", 0, 127, 8, 64, kNumber},
    {"Morph", 0, 127, 8, 64, kNumber},
    {"LPG decay", 0, 127, 8, 64, kNumber},
    {"LPG colour", 0, 127, 8, 64, kNumber},
    {"Out / Aux", 0, 127, 16, 0, kAuxFormat},
    {"LPG", 0, 1, 1, 0, kLpgFormat},
    {"Env > pitch", -64, 63, 8, 0, kSigned},
    {"Env > timbre", -64, 63, 8, 0, kSigned},
    {"Env > morph", -64, 63, 8, 0, kSigned},
    {"Resonator", 0, mi::kRingsModels - 1, 1, 0, kRingsFormat},
    {"Polyphony", 1, 4, 1, 2, kNumber},
    {"Structure", 0, 127, 8, 64, kNumber},
    {"Brightness", 0, 127, 8, 64, kNumber},
    {"Damping", 0, 127, 8, 64, kNumber},
    {"Position", 0, 127, 8, 64, kNumber},
};
static_assert(sizeof(kParams) / sizeof(kParams[0]) == kParamCount, "a ParamInfo for every Param");

// 0: 1 ms .. 127: 10 s, evenly by ratio (64 is about 100 ms).
float seconds(int v) { return 0.001f * powf(10000.0f, v / 127.0f); }
// 0: 0.05 Hz .. 127: 20 Hz.
float hertz(int v) { return 0.05f * powf(400.0f, v / 127.0f); }

std::vector<Patch>& presets()
{
    static std::vector<Patch> list;
    if (!list.empty())
        return list;
    auto add = [&](const char* name, std::initializer_list<std::pair<Param, int>> set) {
        Patch p;
        snprintf(p.name, sizeof(p.name), "%s", name);
        for (int i = 0; i < kParamCount; i++)
            p.v[i] = static_cast<int16_t>(kParams[i].def);
        for (const auto& s : set)
            p.v[s.first] = static_cast<int16_t>(s.second);
        list.push_back(p);
    };
    // Waves: 0 sine, 1 triangle, 2 saw, 3 square.
    // Keys and mallets (FM).
    add("FM Piano", {{kWaveA, 0}, {kWaveB, 0}, {kFm, 8}, {kFmEnv, 62}, {kDecay2, 72}, {kSustain2, 8},
                     {kCutoff, 112}, {kResonance, 0}, {kKeyTrack, 100}, {kAttack, 14}, {kDecay, 102}, {kSustain, 0},
                     {kRelease, 58}});
    add("E-Piano", {{kWaveA, 0}, {kWaveB, 0}, {kFm, 10}, {kFmEnv, 34}, {kDecay2, 64}, {kCutoff, 92},
                    {kResonance, 0}, {kKeyTrack, 110}, {kDetune, 6}, {kAttack, 18}, {kDecay, 110}, {kSustain, 35},
                    {kRelease, 62}, {kLfoFilter, 6}, {kLfoRate, 70}});
    add("Bell", {{kWaveA, 0}, {kWaveB, 0}, {kPitchB, 22}, {kFineB, -17}, {kFm, 28}, {kFmEnv, 60}, {kCutoff, 127},
                 {kResonance, 0}, {kDecay, 116}, {kSustain, 0}, {kRelease, 96}, {kDecay2, 100}});
    add("Glass", {{kWaveA, 0}, {kWaveB, 0}, {kPitchB, 31}, {kFm, 14}, {kFmEnv, 40}, {kCutoff, 127}, {kResonance, 0},
                  {kDecay, 110}, {kSustain, 0}, {kRelease, 100}, {kDecay2, 90}});
    add("Marimba", {{kWaveA, 0}, {kWaveB, 0}, {kPitchB, 24}, {kFmEnv, 70}, {kCutoff, 127}, {kResonance, 0},
                    {kDecay, 86}, {kSustain, 0}, {kRelease, 62}, {kDecay2, 45}});
    add("Kalimba", {{kWaveA, 0}, {kWaveB, 0}, {kPitchB, 29}, {kFmEnv, 60}, {kCutoff, 127}, {kResonance, 0},
                    {kDecay, 90}, {kSustain, 0}, {kRelease, 66}, {kDecay2, 40}});
    add("Clav", {{kWaveA, 3}, {kWidth, 90}, {kCutoff, 60}, {kResonance, 30}, {kFilterEnv, 50}, {kDecay2, 60},
                 {kDecay, 76}, {kSustain, 0}, {kRelease, 30}});
    add("Organ", {{kWaveA, 0}, {kWaveB, 0}, {kPitchB, 12}, {kLevelB, 90}, {kCutoff, 127}, {kResonance, 0},
                  {kDecay, 0}, {kSustain, 127}, {kRelease, 30}, {kVibrato, 10}, {kLfoRate, 76}});
    // Plucks.
    add("Pluck", {{kWaveA, 2}, {kCutoff, 40}, {kResonance, 20}, {kFilterEnv, 60}, {kDecay2, 62}, {kDecay, 80},
                  {kSustain, 0}, {kRelease, 56}});
    add("Bright Pluck", {{kWaveA, 3}, {kDetune, 20}, {kCutoff, 55}, {kResonance, 15}, {kFilterEnv, 55},
                         {kDecay2, 56}, {kDecay, 76}, {kSustain, 0}, {kRelease, 56}});
    // Basses.
    add("Sub Bass", {{kWaveA, 0}, {kWaveB, 1}, {kPitchB, 12}, {kLevelB, 30}, {kCutoff, 127}, {kResonance, 0},
                     {kKeyTrack, 0}, {kAttack, 5}, {kSustain, 127}, {kRelease, 30}});
    add("Saw Bass", {{kWaveA, 2}, {kWaveB, 2}, {kPitchB, -12}, {kLevelB, 80}, {kCutoff, 50}, {kResonance, 25},
                     {kFilterEnv, 40}, {kDecay2, 70}, {kSustain2, 30}, {kSustain, 110}, {kRelease, 26}});
    add("Acid", {{kWaveA, 2}, {kCutoff, 34}, {kResonance, 110}, {kFilterEnv, 60}, {kDecay2, 62}, {kSustain2, 10},
                 {kDecay, 80}, {kSustain, 90}, {kRelease, 20}});
    add("Reese", {{kWaveA, 2}, {kDetune, 60}, {kCutoff, 55}, {kResonance, 20}, {kSustain, 127}, {kRelease, 36},
                  {kLfoFilter, 20}, {kLfoRate, 30}, {kLevel, 127}});
    add("FM Bass", {{kWaveA, 0}, {kWaveB, 0}, {kFm, 25}, {kFmEnv, 70}, {kDecay2, 60}, {kCutoff, 127}, {kResonance, 0},
                    {kDecay, 90}, {kSustain, 70}, {kRelease, 26}});
    // Leads.
    add("Saw Lead", {{kWaveA, 2}, {kDetune, 25}, {kCutoff, 85}, {kResonance, 20}, {kFilterEnv, 20}, {kDecay2, 70},
                     {kSustain, 120}, {kRelease, 46}, {kVibrato, 12}, {kLfoRate, 70}});
    add("Square Lead", {{kWaveA, 3}, {kWidth, 30}, {kCutoff, 80}, {kSustain, 120}, {kRelease, 46}, {kVibrato, 10},
                        {kLfoRate, 72}});
    add("FM Lead", {{kWaveA, 0}, {kWaveB, 2}, {kPitchB, 12}, {kFm, 30}, {kFmEnv, 20}, {kDecay2, 80}, {kCutoff, 127},
                    {kResonance, 0}, {kSustain, 120}, {kRelease, 46}, {kVibrato, 12}, {kLfoRate, 72}});
    add("Whistle", {{kWaveA, 0}, {kNoise, 6}, {kCutoff, 127}, {kResonance, 0}, {kAttack, 50}, {kSustain, 127},
                    {kRelease, 62}, {kVibrato, 22}, {kLfoRate, 72}});
    // Pads and drones.
    add("Warm Pad", {{kWaveA, 2}, {kDetune, 55}, {kCutoff, 55}, {kResonance, 10}, {kFilterEnv, 20}, {kAttack2, 95},
                     {kDecay2, 105}, {kSustain2, 60}, {kAttack, 95}, {kDecay, 100}, {kSustain, 110}, {kRelease, 100},
                     {kLfoFilter, 15}, {kLfoRate, 40}, {kLevel, 127}});
    add("String Pad", {{kWaveA, 2}, {kDetune, 40}, {kWaveB, 3}, {kPitchB, 12}, {kLevelB, 40}, {kCutoff, 70},
                       {kAttack, 86}, {kSustain, 120}, {kRelease, 96}, {kVibrato, 6}, {kLfoRate, 70}, {kLevel, 120}});
    add("Glass Pad", {{kWaveA, 0}, {kWaveB, 0}, {kPitchB, 12}, {kFm, 20}, {kNoise, 5}, {kCutoff, 127},
                      {kResonance, 0}, {kAttack, 90}, {kSustain, 120}, {kRelease, 106}, {kVibrato, 5}, {kLfoRate, 60}});
    add("Air Pad", {{kWaveA, 2}, {kDetune, 50}, {kNoise, 30}, {kFilterType, 1}, {kCutoff, 80}, {kResonance, 50},
                    {kAttack, 100}, {kSustain, 120}, {kRelease, 110}, {kLfoFilter, 30}, {kLfoRate, 35}, {kLevel, 127}});
    add("Drone", {{kWaveA, 2}, {kDetune, 70}, {kWaveB, 2}, {kPitchB, -12}, {kLevelB, 90}, {kCutoff, 45},
                  {kResonance, 40}, {kAttack, 104}, {kSustain, 127}, {kRelease, 114}, {kLfoFilter, 40}, {kLfoRate, 20}, {kLevel, 127}});
    // Drums: the same pitch whatever the note.
    add("Kick", {{kWaveA, 0}, {kKeys, 0}, {kTune, -24}, {kPitchEnv, 40}, {kPitchDecay, 45}, {kCutoff, 127},
                 {kResonance, 0}, {kDecay, 86}, {kSustain, 0}, {kRelease, 60}, {kLevel, 120}});
    add("Snare", {{kWaveA, 1}, {kKeys, 0}, {kTune, -5}, {kPitchEnv, 12}, {kPitchDecay, 40}, {kNoise, 100},
                  {kCutoff, 112}, {kResonance, 0}, {kDecay, 72}, {kSustain, 0}, {kRelease, 60}});
    add("Closed Hat", {{kLevelA, 0}, {kKeys, 0}, {kNoise, 127}, {kFilterType, 2}, {kCutoff, 106}, {kResonance, 20},
                       {kDecay, 52}, {kSustain, 0}, {kRelease, 50}, {kLevel, 110}});
    add("Open Hat", {{kLevelA, 0}, {kKeys, 0}, {kNoise, 127}, {kFilterType, 2}, {kCutoff, 104}, {kResonance, 20},
                     {kDecay, 80}, {kSustain, 0}, {kRelease, 70}, {kLevel, 85}});
    add("Clap", {{kLevelA, 0}, {kKeys, 0}, {kNoise, 127}, {kFilterType, 1}, {kCutoff, 92}, {kResonance, 40},
                 {kDecay, 66}, {kSustain, 0}, {kRelease, 56}, {kLevel, 127}});
    add("Tom", {{kWaveA, 0}, {kKeys, 0}, {kTune, -12}, {kPitchEnv, 12}, {kPitchDecay, 60}, {kCutoff, 127},
                {kResonance, 0}, {kDecay, 82}, {kSustain, 0}, {kRelease, 60}});
    add("Rim", {{kWaveA, 1}, {kWaveB, 0}, {kPitchB, 19}, {kFm, 40}, {kKeys, 0}, {kTune, 7}, {kFilterType, 2},
                {kCutoff, 70}, {kResonance, 0}, {kDecay, 45}, {kSustain, 0}, {kRelease, 40}, {kLevel, 120}});
    add("Zap", {{kWaveA, 0}, {kPitchEnv, 48}, {kPitchDecay, 55}, {kCutoff, 127}, {kResonance, 0}, {kDecay, 70},
                {kSustain, 0}, {kRelease, 50}});

    // Plaits (after the rest, so a Mono channel's sound numbers stay as
    // they were). Models: 0 VA VCF, 1 phase distortion, 2-4 six-op FM
    // banks, 5 wave terrain, 6 string machine, 7 chiptune, 8 VA,
    // 9 waveshaper, 10 two-op FM, 11 grain, 12 additive, 13 wavetable,
    // 14 chords, 15 speech, 16 swarm, 17 noise, 18 particles, 19 string,
    // 20 modal, 21 bass drum, 22 snare, 23 hi-hat. Env 1 (Attack..Release)
    // matters only with LPG Envelope.
    const auto plaitsAdd = [&](const char* name, std::initializer_list<std::pair<Param, int>> set) {
        std::vector<std::pair<Param, int>> all = {{kEngine, kPlaits}, {kSustain, 127}, {kRelease, 50},
                                                  {kCutoff, 127}, {kResonance, 0}};
        all.insert(all.end(), set.begin(), set.end());
        Patch p;
        snprintf(p.name, sizeof(p.name), "%s", name);
        for (int i = 0; i < kParamCount; i++)
            p.v[i] = static_cast<int16_t>(kParams[i].def);
        for (const auto& s : all)
            p.v[s.first] = static_cast<int16_t>(s.second);
        list.push_back(p);
    };
    plaitsAdd("Prism Pluck", {{kModel, 8}, {kHarmonics, 40}, {kTimbre, 56}, {kMorph, 40}, {kLpgDecay, 50},
                               {kLpgColour, 70}, {kTimbreMod, 20}});
    plaitsAdd("Prism VCF Bass", {{kModel, 0}, {kHarmonics, 50}, {kTimbre, 40}, {kMorph, 30}, {kLpgDecay, 58},
                                  {kLpgColour, 40}, {kTimbreMod, 30}, {kLevel, 127}});
    plaitsAdd("Prism PD Lead", {{kModel, 1}, {kHarmonics, 70}, {kTimbre, 60}, {kMorph, 50}, {kLpg, 1},
                                 {kAttack, 10}, {kRelease, 50}, {kVibrato, 10}, {kLfoRate, 72}});
    plaitsAdd("Prism DX Keys", {{kModel, 2}, {kHarmonics, 0}, {kTimbre, 64}, {kMorph, 64}, {kLpgDecay, 84},
                                 {kLpgColour, 90}});
    plaitsAdd("Prism DX Bass", {{kModel, 3}, {kHarmonics, 20}, {kTimbre, 64}, {kMorph, 64}, {kLpgDecay, 64},
                                 {kLpgColour, 80}});
    plaitsAdd("Prism Terrain", {{kModel, 5}, {kHarmonics, 50}, {kTimbre, 50}, {kMorph, 70}, {kLpg, 1},
                                 {kAttack, 40}, {kRelease, 80}, {kTimbreMod, 10}});
    plaitsAdd("Prism Strings", {{kModel, 6}, {kHarmonics, 30}, {kTimbre, 64}, {kMorph, 64}, {kLpg, 1},
                                 {kAttack, 80}, {kRelease, 96}});
    plaitsAdd("Prism Chip", {{kModel, 7}, {kHarmonics, 20}, {kTimbre, 64}, {kMorph, 40}, {kLpgDecay, 60},
                              {kTimbreMod, 40}});
    plaitsAdd("Prism Fold", {{kModel, 9}, {kHarmonics, 40}, {kTimbre, 40}, {kMorph, 60}, {kLpgDecay, 60},
                              {kTimbreMod, 30}});
    plaitsAdd("Prism FM Bell", {{kModel, 10}, {kHarmonics, 80}, {kTimbre, 60}, {kMorph, 30}, {kLpgDecay, 94},
                                 {kLpgColour, 100}, {kTimbreMod, 30}});
    plaitsAdd("Prism Grain", {{kModel, 11}, {kHarmonics, 60}, {kTimbre, 64}, {kMorph, 40}, {kLpg, 1},
                               {kAttack, 30}, {kRelease, 70}});
    plaitsAdd("Prism Organ", {{kModel, 12}, {kHarmonics, 40}, {kTimbre, 50}, {kMorph, 64}, {kLpg, 1},
                               {kAttack, 4}, {kRelease, 40}});
    plaitsAdd("Prism Wavetbl", {{kModel, 13}, {kHarmonics, 30}, {kTimbre, 60}, {kMorph, 64}, {kLpg, 1},
                                 {kAttack, 20}, {kSustain, 110}, {kRelease, 70}});
    plaitsAdd("Prism Chords", {{kModel, 14}, {kHarmonics, 40}, {kTimbre, 64}, {kMorph, 50}, {kLpg, 1},
                                {kAttack, 30}, {kRelease, 90}});
    plaitsAdd("Prism Speech", {{kModel, 15}, {kHarmonics, 90}, {kTimbre, 64}, {kMorph, 40}, {kLpgDecay, 70}});
    plaitsAdd("Prism Swarm", {{kModel, 16}, {kHarmonics, 50}, {kTimbre, 64}, {kMorph, 70}, {kLpg, 1},
                               {kAttack, 80}, {kRelease, 100}});
    plaitsAdd("Prism Noise", {{kModel, 17}, {kHarmonics, 50}, {kTimbre, 80}, {kMorph, 90}, {kLpgDecay, 56}});
    plaitsAdd("Prism Drops", {{kModel, 18}, {kHarmonics, 50}, {kTimbre, 64}, {kMorph, 70}, {kLpgDecay, 90}});
    plaitsAdd("Prism String", {{kModel, 19}, {kHarmonics, 40}, {kTimbre, 60}, {kMorph, 50}, {kLevel, 127}});
    plaitsAdd("Prism Modal", {{kModel, 20}, {kHarmonics, 50}, {kTimbre, 70}, {kMorph, 60}});
    plaitsAdd("Prism Kick", {{kModel, 21}, {kKeys, 0}, {kTune, -24}, {kHarmonics, 40}, {kTimbre, 50}, {kMorph, 60}});
    plaitsAdd("Prism Snare", {{kModel, 22}, {kKeys, 0}, {kTune, -10}, {kHarmonics, 50}, {kTimbre, 60}, {kMorph, 40}});
    plaitsAdd("Prism Hat", {{kModel, 23}, {kKeys, 0}, {kTune, 12}, {kHarmonics, 50}, {kTimbre, 80}, {kMorph, 30}});

    // Rings. Resonators: 0 modal, 1 sympathetic strings, 2 string, 3 FM,
    // 4 sympathetic strings in chords (Structure picks the chord), 5 string
    // and reverb.
    const auto ringsAdd = [&](const char* name, std::initializer_list<std::pair<Param, int>> set) {
        Patch p;
        snprintf(p.name, sizeof(p.name), "%s", name);
        for (int i = 0; i < kParamCount; i++)
            p.v[i] = static_cast<int16_t>(kParams[i].def);
        p.v[kEngine] = kRings;
        for (const auto& s : set)
            p.v[s.first] = static_cast<int16_t>(s.second);
        list.push_back(p);
    };
    ringsAdd("Strike Modal", {{kResonator, 0}, {kPolyphony, 2}, {kStructure, 40}, {kBrightness, 70}, {kDamping, 70},
                             {kPosition, 30}});
    ringsAdd("Strike Mallet", {{kResonator, 0}, {kPolyphony, 4}, {kStructure, 80}, {kBrightness, 50}, {kDamping, 50},
                              {kPosition, 60}, {kLevel, 127}});
    ringsAdd("Strike Sympath", {{kResonator, 1}, {kPolyphony, 2}, {kStructure, 60}, {kBrightness, 60}, {kDamping, 80},
                               {kPosition, 50}});
    ringsAdd("Strike Pluck", {{kResonator, 2}, {kPolyphony, 4}, {kStructure, 30}, {kBrightness, 60}, {kDamping, 60},
                             {kPosition, 30}, {kLevel, 127}});
    ringsAdd("Strike FM", {{kResonator, 3}, {kPolyphony, 2}, {kStructure, 50}, {kBrightness, 70}, {kDamping, 60},
                          {kPosition, 40}});
    ringsAdd("Strike Chords", {{kResonator, 4}, {kPolyphony, 1}, {kStructure, 40}, {kBrightness, 60}, {kDamping, 76},
                              {kPosition, 50}});
    ringsAdd("Strike Verb", {{kResonator, 5}, {kPolyphony, 2}, {kStructure, 50}, {kBrightness, 60}, {kDamping, 90},
                            {kPosition, 70}});
    return list;
}

float polyBlep(float t, float dt)
{
    if (t < dt)
    {
        t /= dt;
        return t + t - t * t - 1;
    }
    if (t > 1 - dt)
    {
        t = (t - 1) / dt;
        return t * t + t + t + 1;
    }
    return 0;
}

// One cycle position t (0..1) of a wave, dt the step a sample.
float wave(int w, float t, float dt, float width)
{
    switch (w)
    {
        case 0: return sinf(2 * kPi * t);
        case 1: return t < 0.5f ? 4 * t - 1 : 3 - 4 * t;
        case 2: return 2 * t - 1 - polyBlep(t, dt);
        default:
        {
            float s = t < width ? 1.0f : -1.0f;
            s += polyBlep(t, dt);
            float u = t - width;
            if (u < 0)
                u += 1;
            s -= polyBlep(u, dt);
            return s;
        }
    }
}

float frac(double x) { return static_cast<float>(x - floor(x)); }

// One sample of an ADSR.
float envStep(int& stage, float& level, float attack, float decay, float sustain, float release)
{
    switch (stage)
    {
        case 1:
            level += attack;
            if (level >= 1)
            {
                level = 1;
                stage = 2;
            }
            break;
        case 2:
            level = sustain + (level - sustain) * decay;
            break;
        case 3:
            level *= release;
            if (level < 0.0001f)
            {
                level = 0;
                stage = 0;
            }
            break;
        default:
            level = 0;
    }
    return level;
}
} // namespace

const ParamInfo& paramInfo(int p) { return kParams[p < 0 || p >= kParamCount ? 0 : p]; }

void formatParam(int p, int v, char* out, int len)
{
    static const char* const waves[] = {"Sine", "Triangle", "Saw", "Square"};
    static const char* const filters[] = {"Low pass", "Band pass", "High pass"};
    switch (paramInfo(p).format)
    {
        case kWave: snprintf(out, len, "%s", waves[v & 3]); break;
        case kSemitones: snprintf(out, len, v ? "%+d st" : "0", v); break;
        case kCents: snprintf(out, len, v ? "%+d ct" : "0", v); break;
        case kKeysFormat: snprintf(out, len, "%s", v ? "Follow" : "Fixed"); break;
        case kFilterFormat: snprintf(out, len, "%s", filters[v < 0 || v > 2 ? 0 : v]); break;
        case kSigned: snprintf(out, len, "%+d", v); break;
        case kTime:
        {
            const float s = seconds(v);
            if (s < 1)
                snprintf(out, len, "%d ms", static_cast<int>(s * 1000 + 0.5f));
            else
                snprintf(out, len, "%.1f s", s);
            break;
        }
        case kRate:
        {
            const float h = hertz(v);
            snprintf(out, len, h < 1 ? "%.2f Hz" : "%.1f Hz", h);
            break;
        }
        case kEngineFormat:
        {
            static const char* const engines[kEngineCount] = {"Classic", "Prism", "Strike"};
            snprintf(out, len, "%s", engines[v < 0 || v >= kEngineCount ? 0 : v]);
            break;
        }
        case kPlaitsFormat: snprintf(out, len, "%s", mi::plaitsModelName(v)); break;
        case kRingsFormat: snprintf(out, len, "%s", mi::ringsModelName(v)); break;
        case kLpgFormat: snprintf(out, len, "%s", v ? "Envelope" : "Pings"); break;
        case kAuxFormat:
            if (v == 0)
                snprintf(out, len, "Out");
            else if (v == 127)
                snprintf(out, len, "Aux");
            else
                snprintf(out, len, "%d", v);
            break;
        default: snprintf(out, len, "%d", v);
    }
}

int presetCount() { return static_cast<int>(presets().size()); }
const Patch& preset(int i)
{
    const auto& p = presets();
    return p[i < 0 || i >= static_cast<int>(p.size()) ? 0 : i];
}
std::string currentName(const std::string& name)
{
    if (name.rfind("Plaits ", 0) == 0)
        return "Prism " + name.substr(7);
    if (name.rfind("Rings ", 0) == 0)
        return "Strike " + name.substr(6);
    return name;
}

int presetByName(const char* name)
{
    const std::string n = currentName(name);
    for (int i = 0; i < presetCount(); i++)
        if (n == preset(i).name)
            return i;
    return -1;
}

//------------------------------------------------------------------------------
// Voices

Engine::Engine()
{
    for (PlaitsVoice& v : plaits)
        v.dsp = new mi::PlaitsVoice;
}

Engine::~Engine()
{
    for (PlaitsVoice& v : plaits)
        delete v.dsp;
    for (mi::Rings* r : rings)
        delete r;
}

namespace
{
// Velocity: at 0 every note the same; at 127 soft notes quiet.
float velocityGain(const Patch* patch, int velocity)
{
    const float vel = velocity / 127.0f;
    const float sens = patch->v[kVelocity] / 127.0f;
    return (1 - sens) + sens * (0.1f + 0.9f * vel * vel);
}
// The note a patch plays, before the LFO and the bend.
float keyNote(const int16_t* p, int note) { return (p[kKeys] ? note : 60) + p[kTune]; }
float bendSemitones(float bend) { return 12.0f * log2f(bend); }
} // namespace

void Engine::noteOn(int strip, const Patch* patch, int note, int velocity)
{
    if (!patch)
        return;
    if (patch->v[kEngine] == kPlaits)
    {
        plaitsOn(strip, patch, note, velocity);
        return;
    }
    if (patch->v[kEngine] == kRings)
    {
        if (strip < 0 || strip >= kStrips)
            return;
        if (!rings[strip])
            rings[strip] = new mi::Rings;
        ringsPatch[strip] = patch;
        rings[strip]->strum(static_cast<float>(keyNote(patch->v, note) - patch->v[kTune]));
        return;
    }
    Voice* v = nullptr;
    for (Voice& c : voices)
        if (!c.on)
        {
            v = &c;
            break;
        }
    if (!v) // steal the oldest released, else the oldest
    {
        for (Voice& c : voices)
            if (!c.held && (!v || c.age < v->age))
                v = &c;
        if (!v)
            for (Voice& c : voices)
                if (!v || c.age < v->age)
                    v = &c;
    }
    *v = Voice();
    v->on = true;
    v->held = true;
    v->strip = strip;
    v->note = note;
    v->patch = patch;
    // Velocity: at 0 every note the same; at 127 soft notes quiet and dark,
    // hard ones loud and bright (the FM and filter opening with it).
    const float vel = velocity / 127.0f;
    const float sens = patch->v[kVelocity] / 127.0f;
    v->velocity = (1 - sens) + sens * (0.1f + 0.9f * vel * vel);
    v->touch = (1 - sens) + sens * vel;
    v->pitchEnv = 1;
    v->env1.stage = 1;
    v->env2.stage = 1;
    noise = noise * 1664525u + 1013904223u;
    v->lfoPhase = (noise >> 8) / 16777216.0f; // each voice's vibrato its own
    v->age = ++ages;
}

void Engine::noteOff(int strip, int note)
{
    for (Voice& v : voices)
        if (v.on && v.held && v.strip == strip && v.note == note)
        {
            v.held = false;
            v.env1.stage = v.env1.stage ? 3 : 0;
            v.env2.stage = v.env2.stage ? 3 : 0;
        }
    for (PlaitsVoice& v : plaits)
        if (v.on && v.held && v.strip == strip && v.note == note)
        {
            v.held = false;
            v.env1.stage = v.env1.stage ? 3 : 0;
        }
    // Rings rings on: its notes end as Damping has them.
}

void Engine::release(int strip)
{
    for (Voice& v : voices)
        if (v.on && v.strip == strip)
        {
            v.held = false;
            v.env1.stage = v.env1.stage ? 3 : 0;
            v.env2.stage = v.env2.stage ? 3 : 0;
        }
    for (PlaitsVoice& v : plaits)
        if (v.on && v.strip == strip)
        {
            v.held = false;
            v.env1.stage = v.env1.stage ? 3 : 0;
        }
}

void Engine::stop(const Patch* patch)
{
    for (Voice& v : voices)
        if (v.on && v.patch == patch)
            v.on = false;
    for (PlaitsVoice& v : plaits)
        if (v.on && v.patch == patch)
            v.on = false;
    for (int s = 0; s < kStrips; s++)
        if (rings[s] && ringsPatch[s] == patch)
        {
            rings[s]->clear();
            ringsPatch[s] = nullptr;
        }
}

bool Engine::busy(int strip) const
{
    for (const Voice& v : voices)
        if (v.on && v.strip == strip)
            return true;
    for (const PlaitsVoice& v : plaits)
        if (v.on && v.strip == strip)
            return true;
    return strip >= 0 && strip < kStrips && rings[strip] && ringsPatch[strip] && rings[strip]->ringing();
}

void Engine::plaitsOn(int strip, const Patch* patch, int note, int velocity)
{
    PlaitsVoice* v = nullptr;
    for (PlaitsVoice& c : plaits)
        if (!c.on)
        {
            v = &c;
            break;
        }
    if (!v) // steal the oldest released, else the oldest
    {
        for (PlaitsVoice& c : plaits)
            if (!c.held && (!v || c.age < v->age))
                v = &c;
        if (!v)
            for (PlaitsVoice& c : plaits)
                if (!v || c.age < v->age)
                    v = &c;
    }
    mi::PlaitsVoice* dsp = v->dsp;
    *v = PlaitsVoice();
    v->dsp = dsp;
    v->dsp->start();
    v->on = true;
    v->held = true;
    v->strip = strip;
    v->note = note;
    v->patch = patch;
    v->velocity = velocityGain(patch, velocity);
    v->env1.stage = 1;
    noise = noise * 1664525u + 1013904223u;
    v->lfoPhase = (noise >> 8) / 16777216.0f;
    v->age = ++ages;
}

void Engine::plaitsRender(PlaitsVoice& v, float* out, int frames, float bend)
{
    const int16_t* p = v.patch->v;
    const float sr = static_cast<float>(sampleRate);
    mi::PlaitsPatch pp;
    pp.model = p[kModel];
    pp.harmonics = p[kHarmonics] / 127.0f;
    pp.timbre = p[kTimbre] / 127.0f;
    pp.morph = p[kMorph] / 127.0f;
    pp.decay = p[kLpgDecay] / 127.0f;
    pp.colour = p[kLpgColour] / 127.0f;
    pp.aux = p[kAux] / 127.0f;
    pp.fmEnv = p[kPitchMod] / 64.0f;
    pp.timbreEnv = p[kTimbreMod] / 64.0f;
    pp.morphEnv = p[kMorphMod] / 64.0f;
    pp.envLevel = p[kLpg] != 0;

    const auto coef = [&](int t) { return expf(-6.9f / (seconds(t) * sr)); };
    const float a1 = 1.0f / (seconds(p[kAttack]) * sr), d1 = coef(p[kDecay]), r1 = coef(p[kRelease]);
    const float s1 = p[kSustain] / 127.0f;
    const float lfoInc = hertz(p[kLfoRate]) / sr;
    const float gain = p[kLevel] / 127.0f * 0.3f * v.velocity;

    float mono[kControl];
    for (int done = 0; done < frames; done += kControl)
    {
        const int n = frames - done < kControl ? frames - done : kControl;
        // Env 1 and the LFO move a control block at a time, as Plaits' own
        // parameters do (its blocks are 12 samples).
        float level = 0;
        for (int i = 0; i < n; i++)
            level = envStep(v.env1.stage, v.env1.level, a1, d1, s1, r1);
        v.lfoPhase += lfoInc * n;
        v.lfoPhase -= floorf(v.lfoPhase);
        const float note = keyNote(p, v.note) + sinf(2 * kPi * v.lfoPhase) * p[kVibrato] / 127.0f * 0.5f +
                           bendSemitones(bend);
        memset(mono, 0, sizeof(mono));
        v.dsp->render(pp, note, v.held, level, mono, n, sampleRate);
        for (int i = 0; i < n; i++)
        {
            out[2 * (done + i)] += mono[i] * gain;
            out[2 * (done + i) + 1] += mono[i] * gain;
        }
        // Done when it's let go, its envelope has closed (if the envelope
        // opens the LPG) and it's been quiet for 50 ms.
        v.quiet = v.dsp->peak() < 2e-4f ? v.quiet + n : 0;
        if (!v.held && (!pp.envLevel || v.env1.stage == 0) && v.quiet > sampleRate / 20)
        {
            v.on = false;
            return;
        }
    }
}

void Engine::ringsRender(int strip, float* out, int frames, float bend)
{
    const int16_t* p = ringsPatch[strip]->v;
    mi::RingsPatch rp;
    rp.model = p[kResonator];
    rp.polyphony = p[kPolyphony];
    rp.structure = p[kStructure] / 127.0f;
    rp.brightness = p[kBrightness] / 127.0f;
    rp.damping = p[kDamping] / 127.0f;
    rp.position = p[kPosition] / 127.0f;
    float& lfo = ringsLfo[strip];
    lfo += hertz(p[kLfoRate]) / sampleRate * frames;
    lfo -= floorf(lfo);
    // The tune, vibrato and bend move every string at once (Rings' tonic).
    const float transpose = p[kTune] + sinf(2 * kPi * lfo) * p[kVibrato] / 127.0f * 0.5f + bendSemitones(bend);
    rings[strip]->render(rp, transpose, p[kLevel] / 127.0f * 0.5f, out, frames, sampleRate);
}

void Engine::control(Voice& v, float bend)
{
    const int16_t* p = v.patch->v;
    const float sr = static_cast<float>(sampleRate);
    const float lfo = sinf(2 * kPi * v.lfoPhase);
    const float base = (p[kKeys] ? v.note : 60) + p[kTune] + p[kPitchEnv] * v.pitchEnv +
                       lfo * p[kVibrato] / 127.0f * 0.5f; // up to half a semitone
    const float hzA = 440.0f * powf(2.0f, (base - 69) / 12.0f) * bend;
    const float detune = p[kDetune] / 127.0f * 0.5f; // up to half a semitone apart
    v.incA = hzA * powf(2.0f, -detune / 24.0f) / sr;
    v.incA2 = hzA * powf(2.0f, detune / 24.0f) / sr;
    v.incB = hzA * powf(2.0f, (p[kPitchB] + p[kFineB] / 100.0f) / 12.0f) / sr;
    // How far B moves A's phase, in cycles: FM up to 3/4 of one, FM env up to
    // 1 1/4 more at the start of a hard note (softer notes, less: brighter as
    // they're hit harder, as an electric piano barks).
    v.fm = (p[kFm] / 127.0f * 0.75f + p[kFmEnv] / 127.0f * 1.25f * v.env2.level) * (0.15f + 0.85f * v.touch * v.touch);

    // The cutoff, in semitones above 20 Hz: the knob, Env 2, the key, the LFO.
    float semis = p[kCutoff] / 127.0f * 120.0f;
    semis += p[kFilterEnv] / 64.0f * 96.0f * v.env2.level * (0.3f + 0.7f * v.touch);
    semis -= (1 - v.touch) * 24.0f * p[kVelocity] / 127.0f; // soft notes a little darker
    semis += (v.note - 60) * p[kKeyTrack] / 127.0f;
    semis += lfo * p[kLfoFilter] / 127.0f * 36.0f;
    float hz = 20.0f * powf(2.0f, semis / 12.0f);
    if (hz > sr * 0.45f)
        hz = sr * 0.45f;
    if (hz < 20)
        hz = 20;
    v.g = tanf(kPi * hz / sr);
    v.k = 2.0f - 1.95f * p[kResonance] / 127.0f;
    v.a1 = 1.0f / (1.0f + v.g * (v.g + v.k));
    v.a2 = v.g * v.a1;
    v.a3 = v.g * v.a2;
}

void Engine::render(int strip, float* out, int frames, float bend)
{
    for (PlaitsVoice& v : plaits)
        if (v.on && v.strip == strip)
            plaitsRender(v, out, frames, bend);
    if (strip >= 0 && strip < kStrips && rings[strip] && ringsPatch[strip] && rings[strip]->ringing())
        ringsRender(strip, out, frames, bend);

    const float sr = static_cast<float>(sampleRate);
    for (Voice& v : voices)
    {
        if (!v.on || v.strip != strip)
            continue;
        const int16_t* p = v.patch->v;
        // Envelope rates (per sample).
        const auto coef = [&](int t) { return expf(-6.9f / (seconds(t) * sr)); };
        const float a1 = 1.0f / (seconds(p[kAttack]) * sr), d1 = coef(p[kDecay]), r1 = coef(p[kRelease]);
        const float a2 = 1.0f / (seconds(p[kAttack2]) * sr), d2 = coef(p[kDecay2]), r2 = coef(p[kRelease2]);
        const float s1 = p[kSustain] / 127.0f, s2 = p[kSustain2] / 127.0f;
        const float pitchFall = coef(p[kPitchDecay]);
        const float lfoInc = hertz(p[kLfoRate]) / sr;
        const float width = 0.5f - 0.45f * p[kWidth] / 127.0f;
        const float levelA = p[kLevelA] / 127.0f, levelB = p[kLevelB] / 127.0f, noiseLevel = p[kNoise] / 127.0f;
        const bool twin = p[kDetune] > 0;
        const float gain = p[kLevel] / 127.0f * 0.3f * v.velocity;
        const int type = p[kFilterType];

        for (int i = 0; i < frames; i++)
        {
            if (i % kControl == 0)
                control(v, bend);
            const float e1 = envStep(v.env1.stage, v.env1.level, a1, d1, s1, r1);
            envStep(v.env2.stage, v.env2.level, a2, d2, s2, r2);
            v.pitchEnv *= pitchFall;
            v.lfoPhase += lfoInc;
            if (v.lfoPhase >= 1)
                v.lfoPhase -= 1;

            const float b = wave(p[kWaveB], frac(v.phaseB), v.incB, width);
            const float pm = v.fm * b;
            float a = wave(p[kWaveA], frac(v.phaseA + pm), v.incA, width);
            if (twin)
                a = 0.5f * (a + wave(p[kWaveA], frac(v.phaseA2 + pm), v.incA2, width));
            noise ^= noise << 13;
            noise ^= noise >> 17;
            noise ^= noise << 5;
            const float n = static_cast<int32_t>(noise) / 2147483648.0f;
            const float x = a * levelA + b * levelB + n * noiseLevel;

            // The filter (Simper's state-variable filter).
            const float v3 = x - v.ic2;
            const float v1 = v.a1 * v.ic1 + v.a2 * v3;
            const float v2 = v.ic2 + v.a2 * v.ic1 + v.a3 * v3;
            v.ic1 = 2 * v1 - v.ic1;
            v.ic2 = 2 * v2 - v.ic2;
            const float y = type == 0 ? v2 : (type == 1 ? v1 : x - v.k * v1 - v2);

            const float s = y * e1 * gain;
            out[2 * i] += s;
            out[2 * i + 1] += s;

            v.phaseA += v.incA;
            v.phaseA2 += v.incA2;
            v.phaseB += v.incB;
            if (v.phaseA > 1e6)
                v.phaseA -= floor(v.phaseA), v.phaseA2 -= floor(v.phaseA2), v.phaseB -= floor(v.phaseB);
            if (v.env1.stage == 0)
            {
                v.on = false;
                break;
            }
        }
    }
}
} // namespace synth
