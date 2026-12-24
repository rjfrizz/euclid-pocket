#include "ui.h"

#include "euclid/euclidSets.h"
#include "library.h"
#include "midi.h"
#include "mutable.h"
#include "player.h"
#include "scales.h"
#include "synth.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdio.h>
#include <string.h>
#include <type_traits>

using namespace euclid;
namespace fs = std::filesystem;

namespace
{
Engine& E() { return euclidEngine; }
Player& P() { return Player::get(); }

constexpr uint32_t kBg = 0x0A0C10;
constexpr uint32_t kCard = 0x14181E;
constexpr uint32_t kText = 0xE8ECF0;
constexpr uint32_t kSoft = 0xA4ADB8;
constexpr uint32_t kDim = 0x66707C;
constexpr uint32_t kFaint = 0x252B33;
constexpr uint32_t kStep = 0x20262E;
constexpr uint32_t kStepHead = 0x4A535E;
constexpr uint32_t kAccent = 0x2EC4B6;
constexpr uint32_t kPulse = 0xF0C35E;
constexpr uint32_t kHead = 0xFFFFFF;
constexpr uint32_t kMuted = 0xC4615C;

const char* const kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

// Tracker numbering: note 36 is C3.
void noteName(int n, char* out, size_t len) { snprintf(out, len, "%s%d", kNoteNames[n % 12], n / 12); }

int channelPart(int ch) { return E().getExpression(ch).midiChannel - 1; }

// A channel is shown by its sound's name (names from the Tracker aren't
// shown: there's no Name setting).
const char* soundName(int ch)
{
    const Expression x = E().getExpression(ch);
    Sound& snd = P().sound();
    return x.output == ChannelOutput::sampler ? snd.presetName(snd.monoSound(x.instrument))
                                              : snd.presetName(snd.partPreset(ch));
}

void copyText(char* out, size_t n, const char* s) { snprintf(out, n, "%s", s); }
} // namespace

// One line of settings: its value as an int, how to show it, its range.
struct Ui::Row
{
    const char* label;
    int (*get)(Ui&);
    void (*set)(Ui&, int);
    void (*fmt)(Ui&, int, char*, size_t);
    int lo, hi;
    int coarse;
    int (*hiFn)(Ui&) = nullptr; // a range that depends on other settings
    bool onRelease = false;     // applied when A is let go (loads files)
    bool (*shown)(Ui&) = nullptr; // hidden when it returns false (doesn't apply)
};

namespace
{
using Row = Ui::Row;

#define EXPR_ROW(label, field, lo, hi, coarse, fmt)                                                  \
    Row                                                                                            \
    {                                                                                              \
        label, [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).field); }, \
            [](Ui& u, int v) {                                                                     \
                Expression x = E().getExpression(u.selectedChannel());                             \
                x.field = static_cast<decltype(x.field)>(v);                                       \
                E().setExpression(u.selectedChannel(), x);                                         \
            },                                                                                     \
            fmt, lo, hi, coarse                                                                    \
    }

const char* const kRoleNames[5] = {"None", "Bed", "Bass", "Melody", "Drums"};
const char* const kScopeNames[6] = {"All", "Bed", "Bass", "Melody", "Drums", "Bed + Melody"};

void fmtInt(Ui&, int v, char* o, size_t n) { snprintf(o, n, "%d", v); }
void fmtSigned(Ui&, int v, char* o, size_t n) { snprintf(o, n, "%+d", v); }
void fmtPercent(Ui&, int v, char* o, size_t n) { snprintf(o, n, "%d%%", v); }
void fmtOnOff(Ui&, int v, char* o, size_t n) { copyText(o, n, v ? "On" : "Off"); }


// The Mode row's choices: every mode, then the scale patterns (Scale in
// 3s, 4s, 5s, Arp 4ths, 5ths) coming down, which are the pattern with Order
// set to Back. Picking a pattern going up sets Order back to Fwd.
// The scale patterns, in order (Walking bass, among them in the list, isn't one).
const std::vector<NoteMode>& modePatterns()
{
    static const std::vector<NoteMode> v = [] {
        std::vector<NoteMode> out;
        for (int m = 0; m < static_cast<int>(NoteMode::count); m++)
            if (isScalePattern(static_cast<NoteMode>(m)))
                out.push_back(static_cast<NoteMode>(m));
        return out;
    }();
    return v;
}
const int kModePatterns = static_cast<int>(modePatterns().size());
const int kModeChoices = static_cast<int>(NoteMode::count) + kModePatterns;
int modeChoice(const Rhythm& r)
{
    if (isScalePattern(r.mode) && r.direction == NoteDirection::backward)
        for (int i = 0; i < kModePatterns; i++)
            if (modePatterns()[i] == r.mode)
                return static_cast<int>(NoteMode::count) + i;
    return static_cast<int>(r.mode);
}
void setModeChoice(int ch, int v)
{
    const int count = static_cast<int>(NoteMode::count);
    if (v >= count)
    {
        E().setMode(ch, modePatterns()[(v - count) % kModePatterns]);
        E().setDirection(ch, NoteDirection::backward);
        return;
    }
    const NoteMode m = static_cast<NoteMode>(v);
    E().setMode(ch, m);
    if (isScalePattern(m) && E().getRhythm(ch).direction == NoteDirection::backward)
        E().setDirection(ch, NoteDirection::forward);
}
void modeChoiceName(int v, char* o, size_t n)
{
    const int count = static_cast<int>(NoteMode::count);
    if (v >= count)
        snprintf(o, n, "%s down", noteModeName(modePatterns()[(v - count) % kModePatterns]));
    else
        copyText(o, n, noteModeName(static_cast<NoteMode>(v)));
}

const Row kChannelRows[] = {
    EXPR_ROW("On", enabled, 0, 1, 1, fmtOnOff),
    // What the channel is for; A + B on this row sets it up as that.
    {"Role", [](Ui& u) { return static_cast<int>(u.role(u.selectedChannel())); },
     [](Ui& u, int v) { u.role(u.selectedChannel()) = static_cast<uint8_t>(v); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, kRoleNames[v < 0 || v > 4 ? 0 : v]); }, 0, 4, 1},
    {"Sound",
     [](Ui& u) {
         const Expression x = E().getExpression(u.selectedChannel());
         return x.output == ChannelOutput::sampler ? x.instrument : P().sound().partPreset(x.midiChannel - 1);
     },
     [](Ui& u, int v) {
         Expression x = E().getExpression(u.selectedChannel());
         if (x.output == ChannelOutput::sampler)
         {
             x.instrument = static_cast<uint8_t>(v);
             E().setExpression(u.selectedChannel(), x);
             return;
         }
         P().lock();
         P().sound().setPartPreset(x.midiChannel - 1, v);
         P().unlock();
     },
     [](Ui& u, int v, char* o, size_t n) {
         const bool mono = E().getExpression(u.selectedChannel()).output == ChannelOutput::sampler;
         copyText(o, n, P().sound().presetName(mono ? P().sound().monoSound(v) : v));
     },
     0, 0, 10,
     [](Ui& u) {
         const int count = P().sound().presetCount();
         const bool sampler = E().getExpression(u.selectedChannel()).output == ChannelOutput::sampler;
         const int hi = count > 0 ? count - 1 : 0;
         return sampler && hi > kSampleInstruments - 1 ? kSampleInstruments - 1 : hi;
     }},
    {"Output",
     [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).output); },
     [](Ui& u, int v) {
         Expression x = E().getExpression(u.selectedChannel());
         x.output = static_cast<ChannelOutput>(v);
         E().setExpression(u.selectedChannel(), x);
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, v ? "Mono" : "Part"); }, 0, 1, 1},
    // The modes, then the scale patterns coming down (Scale in 3s down...:
    // the pattern with Order Back, which turns it round).
    {"Mode", [](Ui& u) { return modeChoice(E().getRhythm(u.selectedChannel())); },
     [](Ui& u, int v) { setModeChoice(u.selectedChannel(), v); },
     [](Ui&, int v, char* o, size_t n) { modeChoiceName(v, o, n); }, 0, kModeChoices - 1, 1},
    {"Steps", [](Ui& u) { return static_cast<int>(E().getRhythm(u.selectedChannel()).steps); },
     [](Ui& u, int v) { E().setSteps(u.selectedChannel(), static_cast<uint8_t>(v)); }, fmtInt, 1, kMaxSteps, 4},
    {"Pulses", [](Ui& u) { return static_cast<int>(E().getRhythm(u.selectedChannel()).pulses); },
     [](Ui& u, int v) { E().setPulses(u.selectedChannel(), static_cast<uint8_t>(v)); }, fmtInt, 0, 0, 4,
     [](Ui& u) { return static_cast<int>(E().getRhythm(u.selectedChannel()).steps); }},
    {"Rotate", [](Ui& u) { return static_cast<int>(E().getRhythm(u.selectedChannel()).rotation); },
     [](Ui& u, int v) { E().setRotation(u.selectedChannel(), static_cast<uint8_t>(v)); }, fmtInt, 0, 0, 4,
     [](Ui& u) { return E().getRhythm(u.selectedChannel()).steps - 1; }},
    {"Division", [](Ui& u) { return static_cast<int>(E().getRhythm(u.selectedChannel()).division); },
     [](Ui& u, int v) { E().setDivision(u.selectedChannel(), static_cast<Division>(v)); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, divisionName(static_cast<Division>(v))); }, 0,
     static_cast<int>(Division::count) - 1, 1},
    // Groove (the engine's): every second step later (Swing), every step a
    // little late (Lay back), soft notes on the rests (Ghosts), resting
    // where another channel plays (Avoid: a bass under a kick).
    EXPR_ROW("Swing", swing, 0, 7, 1, [](Ui&, int v, char* o, size_t n) {
        if (v == 0)
            copyText(o, n, "Straight");
        else
            snprintf(o, n, "%d%%", 50 + v * 25 / 7);
    }),
    EXPR_ROW("Lay back", layBack, 0, 7, 1, [](Ui&, int v, char* o, size_t n) {
        if (v == 0)
            copyText(o, n, "On the beat");
        else
            snprintf(o, n, "+%d", v);
    }),
    EXPR_ROW("Ghosts", ghostPulses, 0, 31, 4, [](Ui&, int v, char* o, size_t n) {
        if (v == 0)
            copyText(o, n, "Off");
        else
            snprintf(o, n, "%d", v);
    }),
    {"Avoid", [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).avoid); },
     [](Ui& u, int v) {
         Expression x = E().getExpression(u.selectedChannel());
         x.avoid = static_cast<uint8_t>(v);
         E().setExpression(u.selectedChannel(), x);
     },
     [](Ui&, int v, char* o, size_t n) {
         if (v == 0)
             copyText(o, n, "Nothing");
         else
         {
             const char* name = soundName(v - 1);
             snprintf(o, n, "Channel %d%s%s", v, name ? " " : "", name ? name : "");
         }
     },
     0, kChannels, 1},
    {"Chord", [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).chord); },
     [](Ui& u, int v) {
         Expression x = E().getExpression(u.selectedChannel());
         x.chord = static_cast<ChordType>(v);
         E().setExpression(u.selectedChannel(), x);
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, chordTypeName(static_cast<ChordType>(v))); }, 0,
     static_cast<int>(ChordType::count) - 1, 1},
    {"Spread", [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).chordSpread); },
     [](Ui& u, int v) {
         Expression x = E().getExpression(u.selectedChannel());
         x.chordSpread = static_cast<uint8_t>(v);
         E().setExpression(u.selectedChannel(), x);
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, chordSpreadName(static_cast<uint8_t>(v))); }, 0,
     kSpreadCount - 1, 1},
    // Each chord voiced nearest the last (the engine's voiceLeadChord): the
    // bass stays the channel's, the upper voices move the least they can.
    EXPR_ROW("Voice lead", voiceLead, 0, 1, 1, fmtOnOff),
    EXPR_ROW("Chord %", chordChance, 0, 100, 10, fmtPercent),
    // Jazz phrasing (the engine's): single notes as guide tones (the 3rd or
    // 7th on each beat) or bebop (chord tones on the beat, chromatic notes
    // leading into them), and play-then-rest bars.
    {"Language", [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).language); },
     [](Ui& u, int v) {
         Expression x = E().getExpression(u.selectedChannel());
         x.language = static_cast<Language>(v);
         E().setExpression(u.selectedChannel(), x);
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, languageName(static_cast<Language>(v))); }, 0,
     static_cast<int>(Language::count) - 1, 1},
    {"Phrase", [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).phrase); },
     [](Ui& u, int v) {
         Expression x = E().getExpression(u.selectedChannel());
         x.phrase = static_cast<uint8_t>(v);
         E().setExpression(u.selectedChannel(), x);
     },
     [](Ui&, int v, char* o, size_t n) {
         if (v == 0)
             copyText(o, n, "Off");
         else
             snprintf(o, n, "Play %d, rest %d", phrasePlayBars(static_cast<uint8_t>(v)),
                      phraseRestBars(static_cast<uint8_t>(v)));
     },
     0, kPhraseCount - 1, 1},
    {"Octave", [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).octave); },
     [](Ui& u, int v) {
         Expression x = E().getExpression(u.selectedChannel());
         x.octave = static_cast<uint8_t>(v);
         E().setExpression(u.selectedChannel(), x);
     },
     [](Ui&, int v, char* o, size_t n) { snprintf(o, n, "C%d", v); }, 0, 8, 1},
    EXPR_ROW("Range", range, 1, 4, 1, [](Ui&, int v, char* o, size_t n) { snprintf(o, n, "%d oct", v); }),
    EXPR_ROW("Transp", transpose, -kMaxTranspose, kMaxTranspose, 12, fmtSigned),
    EXPR_ROW("Velocity", velocity, 1, 127, 10, fmtInt),
    {"Gate", [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).gate); },
     [](Ui& u, int v) { E().setGate(u.selectedChannel(), static_cast<uint8_t>(v)); },
     [](Ui&, int v, char* o, size_t n) {
         if (v >= kGateLegato)
             copyText(o, n, "Legato");
         else
             snprintf(o, n, "%d%%", gatePercentOf(static_cast<uint8_t>(v)));
     },
     1, kGateLegato, 10},
    EXPR_ROW("Chance", probability, 0, 100, 10, fmtPercent),
};

// Key changes: progressions that play once, then stay in the key they end
// on (Ui::update lands them), so the music has moved somewhere new. Listed
// in Prog after the engine's own, which go round and round. Roots are
// semitones above the key they start in; the last chord is the new key.
//
// In the manner of Keith Jarrett's solo concerts: long vamps (a bar or two
// a chord), modal colour (Dorian, Mixolydian, Lydian) more than plain major
// and minor, gospel plagal motion (I-IV, I-bVII-IV), and moves made through
// a shared pedal or scale rather than a dominant's push: a vamp's bVII
// becoming home, Lydian's #4 opening onto the fifth, a side-slip by a half
// step.
constexpr uint8_t kMin = 1, kMaj = 2, kDor = 3, kLyd = 4, kPhr = 7, kMix = 9;
struct OneShot
{
    const char* name;
    uint8_t count;
    uint8_t slots[8][3]; // root, scale, beats
};
const OneShot kOneShots[] = {
    // A minor Dorian vamp leaning on its bVII until the bVII is home (Koln).
    {"Key: Koln to bVII", 4, {{0, kDor, 8}, {10, kMix, 8}, {0, kDor, 4}, {10, kMix, 4}}},
    // Gospel: rocking I and IV a while, the I turning dominant, then the IV
    // is home.
    {"Key: gospel to IV", 5, {{0, kMaj, 8}, {5, kMaj, 8}, {0, kMaj, 4}, {0, kMix, 4}, {5, kMaj, 4}}},
    // The Mixolydian rock of I, bVII and IV, settling on bVII.
    {"Key: bVII home", 4, {{0, kMaj, 8}, {10, kMaj, 8}, {5, kMaj, 4}, {10, kMaj, 4}}},
    // The tonic brightened to Lydian (its #4 the fifth's leading note).
    {"Key: Lydian to V", 4, {{0, kMaj, 8}, {0, kLyd, 8}, {2, kMix, 4}, {7, kMaj, 4}}},
    // Folk drift down to the relative minor, Dorian.
    {"Key: drift to vi", 4, {{0, kMaj, 8}, {5, kMaj, 4}, {4, kPhr, 4}, {9, kDor, 4}}},
    // Minor opening out to its relative major, in Lydian light.
    {"Key: minor to III", 4, {{0, kDor, 8}, {8, kLyd, 4}, {10, kMix, 4}, {3, kLyd, 4}}},
    // The vamp sliding up a half step through its new dominant.
    {"Key: half-step slip", 4, {{0, kMaj, 8}, {0, kMix, 4}, {8, kMix, 4}, {1, kLyd, 4}}},
    // Mixolydian darkening to minor through bVI and bVII.
    {"Key: darken", 4, {{0, kMix, 8}, {8, kLyd, 4}, {10, kMix, 4}, {0, kMin, 4}}},
    // Up a step: a suspended V, then the new key's own V.
    {"Key: up a step, sus", 4, {{0, kMaj, 8}, {7, kMix, 4}, {9, kMix, 4}, {2, kMaj, 4}}},
    // A common-tone lift up a major third.
    {"Key: up a 3rd", 3, {{0, kMaj, 8}, {0, kLyd, 4}, {4, kMaj, 4}}},
};
constexpr int kOneShotCount = sizeof(kOneShots) / sizeof(kOneShots[0]);

int progCount() { return progressionPresetCount() + kOneShotCount; }
bool isOneShot(int i) { return i >= progressionPresetCount(); }
const Progression& progAt(int i)
{
    if (!isOneShot(i))
        return progressionPreset(static_cast<uint8_t>(i < 0 ? 0 : i));
    static Progression built[kOneShotCount];
    const int k = (i - progressionPresetCount()) % kOneShotCount;
    Progression& p = built[k];
    if (p.count == 0)
    {
        const OneShot& o = kOneShots[k];
        snprintf(p.name, sizeof(p.name), "%s", o.name + 5); // the name less "Key: "
        p.count = o.count;
        for (int s = 0; s < o.count; s++)
            p.slot[s] = {o.slots[s][0], o.slots[s][1], o.slots[s][2]};
    }
    return p;
}
// A one-shot playing, by its name.
bool playingOneShot()
{
    if (!E().isProgressing())
        return false;
    for (int k = 0; k < kOneShotCount; k++)
        if (strcmp(E().getProgression().name, kOneShots[k].name + 5) == 0)
            return true;
    return false;
}

// How a progression sits in the key (the engine's progressionFit: fits,
// borrows a few notes, or starts elsewhere).
// The progressions in the order the Prog row offers them, for the key now:
// the ones that fit it, then ones that borrow (fewest notes first), then
// ones that start elsewhere; the key changes after, as they were.
std::vector<int> progOrder()
{
    const Key home = E().getGlobalKey();
    std::vector<std::pair<int, int>> ranked;
    for (int i = 0; i < progressionPresetCount(); i++)
    {
        const ProgFit f = progressionFit(progAt(i), home);
        ranked.push_back({static_cast<int>(f.kind) * 100 + __builtin_popcount(f.outside), i});
    }
    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const std::pair<int, int>& a, const std::pair<int, int>& b) { return a.first < b.first; });
    std::vector<int> order;
    for (const auto& r : ranked)
        order.push_back(r.second);
    for (int i = progressionPresetCount(); i < progCount(); i++)
        order.push_back(i);
    return order;
}
int progPosition(int index)
{
    const std::vector<int> order = progOrder();
    for (size_t k = 0; k < order.size(); k++)
        if (order[k] == index)
            return static_cast<int>(k);
    return 0;
}
int progAtPosition(int pos)
{
    const std::vector<int> order = progOrder();
    return order[pos < 0 ? 0 : (pos >= static_cast<int>(order.size()) ? static_cast<int>(order.size()) - 1 : pos)];
}
// "Eb Ab Bb", spelt from the key's root (the engine's spellNotes).
std::string noteNames(uint16_t mask, uint8_t root)
{
    char buf[64];
    spellNotes(mask, root, buf, sizeof(buf));
    return buf;
}

const char* voicingName(int v)
{
    switch (v)
    {
        case 0: return "Transpose";
        case 1: return "Smooth";
        default: return "Chord tns";
    }
}

const Row kGlobalRows[] = {
    {"Tempo", [](Ui&) { return static_cast<int>(P().getTempo() + 0.5f); }, [](Ui&, int v) { P().setTempo(v); },
     fmtInt, 20, 300, 10},
    {"Key", [](Ui&) { return static_cast<int>(E().getGlobalKey().root); },
     [](Ui&, int v) {
         Key k = E().getGlobalKey();
         k.root = static_cast<uint8_t>(v);
         E().setGlobalKey(k);
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, rootName(static_cast<uint8_t>(v))); }, 0, 11, 5},
    {"Scale", [](Ui&) { return static_cast<int>(E().getGlobalKey().scale); },
     [](Ui&, int v) {
         Key k = E().getGlobalKey();
         k.scale = static_cast<uint8_t>(v);
         E().setGlobalKey(k);
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, scaleName(static_cast<uint8_t>(v))); }, 0, MAX_SCALE, 5},
    // Listed by how they fit the key (progOrder): the row's values are
    // places in that order, not the progressions' own numbers.
    {"Prog", [](Ui& u) { return progPosition(u.progressionIndex()); },
     [](Ui& u, int pos) {
         const int v = progAtPosition(pos);
         u.progressionIndex() = v;
         if (E().isProgressing() && !u.stackDefer("progression", [v] { E().queueProgression(&progAt(v)); }))
             E().queueProgression(&progAt(v));
     },
     [](Ui&, int pos, char* o, size_t n) {
         const int v = progAtPosition(pos);
         if (isOneShot(v))
             copyText(o, n, kOneShots[(v - progressionPresetCount()) % kOneShotCount].name);
         else
             copyText(o, n, progAt(v).name);
     },
     0, 0, 5, [](Ui&) { return progCount() - 1; }},
    {"Voicing", [](Ui&) { return static_cast<int>(E().getProgressionVoicing()); },
     [](Ui&, int v) { E().setProgressionVoicing(static_cast<ProgVoicing>(v)); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, voicingName(v)); }, 0,
     static_cast<int>(ProgVoicing::count) - 1, 1},
    // The Tracker's Perform > Progression "Pitch lanes": the channels' pitch
    // (Shift) lanes off while a progression plays, so they don't fight its
    // chords. Saved in the set.
    {"Pitch lanes", [](Ui&) { return E().getProgressionMutesLanes() ? 1 : 0; },
     [](Ui&, int v) { E().setProgressionMutesLanes(v != 0); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, v ? "Off in prog" : "Play"); }, 0, 1, 1},
    // Notes still sounding when the key changes (a progression's chord, a
    // key change landing): the engine releases the ones out of the new key
    // (common tones and pedals ring on), all of them, or none.
    {"Held notes", [](Ui&) { return static_cast<int>(E().getHeldNotes()); },
     [](Ui&, int v) { E().setHeldNotes(static_cast<HeldNotes>(v)); },
     [](Ui&, int v, char* o, size_t n) {
         copyText(o, n, v == 1 ? "Keep" : (v == 2 ? "Cut all" : "Cut clashing"));
     },
     0, static_cast<int>(HeldNotes::count) - 1, 1},
    {"Launch", [](Ui&) { return static_cast<int>(E().getLaunch()); },
     [](Ui&, int v) { E().setLaunch(static_cast<Launch>(v)); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, launchName(static_cast<Launch>(v))); }, 0,
     static_cast<int>(Launch::count) - 1, 1},
    {"Set", [](Ui& u) { return u.setFile(); }, [](Ui& u, int v) { u.chooseSet(v); },
     [](Ui& u, int v, char* o, size_t n) {
         if (v < 0 || v >= u.setCount())
             copyText(o, n, "-");
         else
             copyText(o, n, fs::path(u.setName(v)).stem().string().c_str());
     },
     0, 0, 5, [](Ui& u) { return u.setCount() - 1; }, true},
    // MIDI out: Off, a device, or (Android) a Bluetooth scan; applied when
    // A is let go.
    {"MIDI out",
     [](Ui& u) {
         const std::string now = MidiOut::get().current();
         const auto& list = u.midiChoices();
         for (size_t i = 1; i < list.size(); i++)
             if (list[i] == now)
                 return static_cast<int>(i);
         return 0;
     },
     [](Ui& u, int v) {
         const auto& list = u.midiChoices();
         if (v <= 0 || v >= static_cast<int>(list.size()))
         {
             MidiOut::get().open("");
             u.tell("MIDI out off");
         }
         else if (MidiOut::get().canScanBluetooth() && v == static_cast<int>(list.size()) - 1)
             u.tell(MidiOut::get().scanBluetooth());
         else
         {
             const std::string name = list[v];
             MidiOut::get().open(name);
             u.tell((MidiOut::get().isOpen() ? "MIDI out: " : "Connecting to ") + name);
         }
         u.refreshMidi();
     },
     [](Ui& u, int v, char* o, size_t n) {
         const auto& list = u.midiChoices();
         const bool device = v > 0 && v < static_cast<int>(list.size()) &&
                             !(MidiOut::get().canScanBluetooth() && v == static_cast<int>(list.size()) - 1);
         copyText(o, n, device ? u.midiLabel(list[v]).c_str()
                               : v >= 0 && v < static_cast<int>(list.size()) ? list[v].c_str() : "?");
     },
     0, 0, 1, [](Ui& u) { return static_cast<int>(u.midiChoices().size()) - 1; }, true},
    {"Clock out", [](Ui&) { return P().clockOut() ? 1 : 0; }, [](Ui&, int v) { P().setClockOut(v != 0); },
     fmtOnOff, 0, 1, 1},
    // Record: armed, Start records the mix and each playing channel until
    // it's stopped (recordings/, Ui::startRecording).
    // Which SoundFont in sounds/ is loaded; shown only with two or more there.
    {"SoundFont", [](Ui& u) { return u.fontFile(); }, [](Ui& u, int v) { u.chooseFont(v); },
     [](Ui& u, int v, char* o, size_t n) {
         copyText(o, n, v > 0 && v < u.fontCount() ? fs::path(u.fontName(v)).stem().string().c_str() : "None");
     },
     1, 1, 1, [](Ui& u) { return u.fontCount() - 1; }},
    {"Record", [](Ui& u) { return u.recordArmed ? 1 : 0; }, [](Ui& u, int v) { u.recordArmed = v != 0; },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, v ? "With Start" : "Off"); }, 0, 1, 1},
    // Heat's harmony: as it builds, richer chords, guide tones then bebop,
    // a chromatic walking bass and tritone subs (Engine::setHeatHarmony).
    {"Heat harmony", [](Ui&) { return E().getHeatHarmony() ? 1 : 0; }, [](Ui&, int v) { E().setHeatHarmony(v != 0); },
     fmtOnOff, 0, 1, 1},
    // What X, Y and Z play while held (the right stick is Z on the Nova).
    {"X button", [](Ui& u) { return u.performAction(0); }, [](Ui& u, int v) { u.setPerformAction(0, v); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, performActionName(v)); }, 0, kPerformActions - 1, 1},
    {"Y button", [](Ui& u) { return u.performAction(1); }, [](Ui& u, int v) { u.setPerformAction(1, v); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, performActionName(v)); }, 0, kPerformActions - 1, 1},
    {"Z button", [](Ui& u) { return u.performAction(2); }, [](Ui& u, int v) { u.setPerformAction(2, v); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, performActionName(v)); }, 0, kPerformActions - 1, 1},
    // Face buttons: by position (the bottom one is A, as on the Classic),
    // or by label (A / B and X / Y swapped, for the Nova's labels). Changes
    // at once, so the A held to change it may now be B: letting go still
    // works.
    {"Buttons", [](Ui& u) { return u.faceSwap() > 0 ? 1 : 0; }, [](Ui& u, int v) { u.setFaceSwap(v != 0); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, v ? "By label" : "By position"); }, 0, 1, 1},
    // Save: A + right picks how, letting go saves.
    // Mutate scenes (DeSantis, "Creating Variation 1 and 2"): scene A what's
    // playing, B C D each one meaningful change away, from A (clones) or
    // from the one before (generations). A + right picks, letting go makes.
    {"Mutate scenes", [](Ui&) { return 0; }, [](Ui& u, int v) { u.mutateScenes(v == 2); },
     [](Ui&, int v, char* o, size_t n) {
         copyText(o, n, v == 1 ? "Clones into B C D" : (v == 2 ? "Generations: B C D" : "A + right"));
     },
     0, 2, 1, nullptr, true},
    // Projects (projects/NAME/Euclid, as the Tracker keeps one): pick one
    // and let go of A to open it, or New (empty) for a clean slate.
    {"Project",
     [](Ui& u) {
         const auto& list = u.projectList();
         for (size_t i = 0; i < list.size(); i++)
             if (list[i] == u.projectName())
                 return static_cast<int>(i);
         return static_cast<int>(list.size()); // none open: New (empty)
     },
     [](Ui& u, int v) { u.askProject(v); }, // C confirms (in press)
     [](Ui& u, int v, char* o, size_t n) {
         const auto& list = u.projectList();
         if (v < static_cast<int>(list.size()))
             copyText(o, n, list[v].c_str());
         else
             copyText(o, n, u.projectName().empty() ? "Unsaved" : "New (empty)");
     },
     0, 0, 1, [](Ui& u) { return static_cast<int>(u.projectList().size()); }, true},
    // Delete project: A + right picks one, letting go asks (C deletes it).
    {"Delete project", [](Ui&) { return 0; }, [](Ui& u, int v) { u.askDelete(v); },
     [](Ui& u, int v, char* o, size_t n) {
         const auto& list = u.projectList();
         if (v >= 1 && v <= static_cast<int>(list.size()))
             copyText(o, n, list[v - 1].c_str());
         else
             copyText(o, n, list.empty() ? "None saved" : "A + right");
     },
     0, 0, 1, [](Ui& u) { return static_cast<int>(u.projectList().size()); }, true},
    // Save project: A + right picks how, letting go saves.
    {"Save project", [](Ui&) { return 0; }, [](Ui& u, int v) { u.saveProject(v == 1); },
     [](Ui& u, int v, char* o, size_t n) {
         if (v == 1)
             copyText(o, n, "As a new project");
         else if (v == 2)
             snprintf(o, n, "Over %s", u.projectName().c_str());
         else
             copyText(o, n, "A + right");
     },
     0, 0, 1, [](Ui& u) { return u.projectName().empty() ? 1 : 2; }, true},
    // The other way to quit (Select + Start): saves, then closes the app.
    {"Quit", [](Ui&) { return 0; }, [](Ui& u, int v) { if (v == 1) u.requestQuit(); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, v == 1 ? "Save and quit" : "A + right"); }, 0, 1, 1, nullptr,
     true},
};

constexpr int kChannelRowCount = sizeof(kChannelRows) / sizeof(kChannelRows[0]);
constexpr int kGlobalRowCount = sizeof(kGlobalRows) / sizeof(kGlobalRows[0]);

// The modulators page: the selected channel's modulator `selectedMod()`.
// The modulator picked: the channel's, or (right past D) a master one.
Mod getMod(Ui& u)
{
    if (u.inMasterMods())
        return P().sound().masterMod(u.selectedMod());
    return E().getExpression(u.selectedChannel()).mod[u.selectedMod()];
}
void putMod(Ui& u, const Mod& m)
{
    if (u.inMasterMods())
    {
        P().lock();
        P().sound().masterMod(u.selectedMod()) = m;
        P().unlock();
        return;
    }
    Expression x = E().getExpression(u.selectedChannel());
    x.mod[u.selectedMod()] = m;
    E().setExpression(u.selectedChannel(), x);
}

// What a channel's modulator can reach past the engine's own destinations:
// its strip, then its synth patch's settings (its engine's, as the Synth
// page has them). Sound targets (Sound::kModTargets).
std::vector<int> channelTargets(Ui& u);
const char* targetName(int t);
// A channel modulator's Dest row: the engine's destinations, then the
// channel's targets (as a CC, the target's).
int destChoice(Ui& u, const Mod& m)
{
    if (m.dest == ModDest::cc)
    {
        const int t = Sound::targetOfCc(m.cc);
        const std::vector<int> ts = channelTargets(u);
        for (size_t i = 0; i < ts.size(); i++)
            if (ts[i] == t)
                return static_cast<int>(ModDest::count) + static_cast<int>(i);
    }
    return static_cast<int>(m.dest);
}
bool modRawCc(Ui& u)
{
    const Mod m = getMod(u);
    return m.dest == ModDest::cc && destChoice(u, m) < static_cast<int>(ModDest::count);
}

bool modEuclid(Ui& u) { return isEuclidShape(getMod(u).shape); }
bool modSmooth(Ui& u) { return !modEuclid(u); }
bool modEnvelope(Ui& u) { return getMod(u).shape == ModShape::euclidEnvelope; }
bool modTargets(Ui& u)
{
    const ModDest d = getMod(u).dest;
    return d == ModDest::modAmount || d == ModDest::modRate;
}
bool modCc(Ui& u) { return getMod(u).dest == ModDest::cc; }
bool modTimed(Ui& u) { return getMod(u).dest == ModDest::cc || getMod(u).dest == ModDest::finePitch; }

void fmtModTime(Ui&, int v, char* o, size_t n)
{
    const int ms = modTimeMs(static_cast<uint8_t>(v));
    if (ms == 0)
        copyText(o, n, "None");
    else if (ms < 1000)
        snprintf(o, n, "%d ms", ms);
    else
        snprintf(o, n, "%d.%d s", ms / 1000, ms % 1000 / 100);
}

constexpr uint8_t kAutoRotate[] = {0, 1, 2, 4, 8};

#define MOD_ROW(label, field, lo, hi, coarse, fmt, hiFn, shown)                         \
    Row                                                                                 \
    {                                                                                   \
        label, [](Ui& u) { return static_cast<int>(getMod(u).field); },                 \
            [](Ui& u, int v) {                                                          \
                Mod m = getMod(u);                                                      \
                m.field = static_cast<decltype(m.field)>(v);                            \
                putMod(u, m);                                                           \
            },                                                                          \
            fmt, lo, hi, coarse, hiFn, false, shown                                     \
    }

const Row kModRows[] = {
    {"Dest", [](Ui& u) { return destChoice(u, getMod(u)); },
     [](Ui& u, int v) {
         Mod m = getMod(u);
         const int count = static_cast<int>(ModDest::count);
         if (v < count)
         {
             m.dest = static_cast<ModDest>(v);
             if (m.dest == ModDest::cc && Sound::targetOfCc(m.cc) >= 0)
                 m.cc = 1; // MIDI CC: a plain one (the mod wheel), not a target's
         }
         else
         {
             const std::vector<int> ts = channelTargets(u);
             m.dest = ModDest::cc;
             m.cc = static_cast<uint8_t>(Sound::ccOfTarget(ts[static_cast<size_t>(v - count) % ts.size()]));
         }
         putMod(u, m);
     },
     [](Ui& u, int v, char* o, size_t n) {
         const int count = static_cast<int>(ModDest::count);
         if (v < count)
             copyText(o, n, modDestName(static_cast<ModDest>(v)));
         else
         {
             const std::vector<int> ts = channelTargets(u);
             copyText(o, n, targetName(ts[static_cast<size_t>(v - count) % ts.size()]));
         }
     },
     0, 0, 1, [](Ui& u) { return static_cast<int>(ModDest::count) + static_cast<int>(channelTargets(u).size()) - 1; },
     false, nullptr},
    MOD_ROW("Shape", shape, 0, static_cast<int>(ModShape::count) - 1, 1,
            [](Ui&, int v, char* o, size_t n) { copyText(o, n, modShapeName(static_cast<ModShape>(v))); }, nullptr,
            nullptr),
    MOD_ROW("Amount", amount, -100, 100, 10, [](Ui&, int v, char* o, size_t n) { snprintf(o, n, "%+d%%", v); },
            nullptr, nullptr),
    MOD_ROW("Rate", rate, 0, static_cast<int>(ModRate::count) - 1, 1,
            [](Ui&, int v, char* o, size_t n) { copyText(o, n, modRateName(static_cast<ModRate>(v))); }, nullptr,
            modSmooth),
    MOD_ROW("Phase", phase, 0, 99, 10, fmtPercent, nullptr, modSmooth),
    MOD_ROW("Division", division, 0, static_cast<int>(Division::count) - 1, 1,
            [](Ui&, int v, char* o, size_t n) { copyText(o, n, divisionName(static_cast<Division>(v))); }, nullptr,
            modEuclid),
    MOD_ROW("Steps", steps, 1, kMaxSteps, 4, fmtInt, nullptr, modEuclid),
    MOD_ROW("Pulses", pulses, 0, 0, 4, fmtInt, [](Ui& u) { return static_cast<int>(getMod(u).steps); }, modEuclid),
    MOD_ROW("Rotate", rotation, 0, 0, 4, fmtInt, [](Ui& u) { return getMod(u).steps - 1; }, modEuclid),
    {"Auto rot",
     [](Ui& u) {
         for (int i = 0; i < 5; i++)
             if (kAutoRotate[i] == getMod(u).autoRotate)
                 return i;
         return 0;
     },
     [](Ui& u, int v) {
         Mod m = getMod(u);
         m.autoRotate = kAutoRotate[v];
         putMod(u, m);
     },
     [](Ui&, int v, char* o, size_t n) {
         if (v == 0)
             copyText(o, n, "Off");
         else
             snprintf(o, n, "%d bar%s", kAutoRotate[v], v == 1 ? "" : "s");
     },
     0, 4, 1, nullptr, false, modEuclid},
    MOD_ROW("Length", length, 1, kMaxSteps, 4, fmtInt, nullptr, modEnvelope),
    MOD_ROW("Target", target, 0, kModsPerChannel - 1, 1,
            [](Ui&, int v, char* o, size_t n) { snprintf(o, n, "Mod %c", 'A' + v); }, nullptr, modTargets),
    MOD_ROW("CC", cc, 0, 127, 10, fmtInt, nullptr, modRawCc),
    MOD_ROW("Delay", delay, 0, kModTimeCount - 1, 4, fmtModTime, nullptr, modTimed),
    MOD_ROW("Fade", fade, 0, kModTimeCount - 1, 4, fmtModTime, nullptr, modTimed),
};
constexpr int kModRowCount = sizeof(kModRows) / sizeof(kModRows[0]);

// The master modulators' settings: an effect, a smooth shape, and the rest.
constexpr ModShape kMasterShapes[] = {ModShape::sine,  ModShape::triangle,     ModShape::square, ModShape::sawUp,
                                      ModShape::sawDown, ModShape::randomSteps, ModShape::smoothRandom, ModShape::drift};
constexpr int kMasterShapeCount = sizeof(kMasterShapes) / sizeof(kMasterShapes[0]);
const Row kMasterRows[] = {
    {"Dest", [](Ui& u) { const Mod m = getMod(u); return m.dest == ModDest::off ? 0 : static_cast<int>(m.cc); },
     [](Ui& u, int v) {
         Mod m = getMod(u);
         m.dest = v ? ModDest::cc : ModDest::off;
         m.cc = static_cast<uint8_t>(v);
         putMod(u, m);
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, Sound::fxTargetName(v)); }, 0, Sound::kFxTargets, 1, nullptr,
     false, nullptr},
    {"Shape",
     [](Ui& u) {
         const Mod m = getMod(u);
         for (int i = 0; i < kMasterShapeCount; i++)
             if (kMasterShapes[i] == m.shape)
                 return i;
         return 0;
     },
     [](Ui& u, int v) {
         Mod m = getMod(u);
         m.shape = kMasterShapes[v];
         putMod(u, m);
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, modShapeName(kMasterShapes[v])); }, 0, kMasterShapeCount - 1, 1,
     nullptr, false, nullptr},
    MOD_ROW("Amount", amount, -100, 100, 10, [](Ui&, int v, char* o, size_t n) { snprintf(o, n, "%+d%%", v); },
            nullptr, nullptr),
    MOD_ROW("Rate", rate, 0, static_cast<int>(ModRate::count) - 1, 1,
            [](Ui&, int v, char* o, size_t n) { copyText(o, n, modRateName(static_cast<ModRate>(v))); }, nullptr,
            nullptr),
    MOD_ROW("Phase", phase, 0, 99, 10, fmtPercent, nullptr, nullptr),
};
constexpr int kMasterRowCount = sizeof(kMasterRows) / sizeof(kMasterRows[0]);
const Row* modRows(Ui& u) { return u.inMasterMods() ? kMasterRows : kModRows; }
int modRowCount(Ui& u) { return u.inMasterMods() ? kMasterRowCount : kModRowCount; }
bool rowShown(Ui& u, const Row& r) { return !r.shown || r.shown(u); }

// The Lanes page: lane 0 is the Shift pitch lane, 1-7 the engine's
// LaneKinds. Both have on, length, advance and 32 steps.
constexpr int kLaneCount = 1 + kLaneKinds;
constexpr int kLaneColumns = 16; // steps on a grid row

const char* const kLaneNames[kLaneCount] = {"Pitch",  "Mode",   "Division", "Order",    "Chord",
                                            "Sample", "Pulses", "Grace",    "Transpose"};
const char* const kLaneAbout[kLaneCount] = {
    "Moves the notes up or down",           "Each step's note mode",
    "Step length, a cycle at a time",       "Note order: SEQ, scales, arps",
    "The chord each step plays",            "The sound each step plays (Mono output)",
    "Pulses, a cycle at a time",            "Grace notes into the note (Advance Pulse: every Nth note)",
    "Up or down a 4th, a 5th or an octave",
};

struct LaneRef
{
    bool* on;
    uint8_t* length;
    ShiftAdvance* advance;
    int8_t* step;
};

LaneRef laneRef(Expression& x, int l)
{
    if (l == 0)
        return {&x.shift.on, &x.shift.length, &x.shift.advance, x.shift.step};
    Lane& n = x.lanes[l - 1];
    return {&n.on, &n.length, &n.advance, n.step};
}

// A step's range: semitones or scale steps either way for pitch, else
// none (-1) or one of the kind's values.
int laneLo(int l) { return l == 0 ? -kMaxShift : kLaneNone; }
int laneHi(int l) { return l == 0 ? kMaxShift : laneValueCount(static_cast<LaneKind>(l - 1)) - 1; }
// Division and pulses lanes always move on once a cycle.
bool laneFixedAdvance(int l)
{
    return l == 1 + static_cast<int>(LaneKind::division) || l == 1 + static_cast<int>(LaneKind::pulses);
}
int lanePlaying(int ch, int l)
{
    return l == 0 ? E().getShiftStep(ch) : E().getLaneStep(ch, static_cast<LaneKind>(l - 1));
}
void laneStepName(int l, int v, char* o, size_t n)
{
    if (l == 0)
        snprintf(o, n, v ? "%+d" : "0", v);
    else if (l == 1 + static_cast<int>(LaneKind::sample) && v >= 0)
        copyText(o, n, P().sound().presetName(P().sound().monoSound(v))); // its sound, by name
    else
        copyText(o, n, laneValueName(static_cast<LaneKind>(l - 1), static_cast<int8_t>(v)));
}

const char* advanceName(int v)
{
    switch (static_cast<ShiftAdvance>(v))
    {
        case ShiftAdvance::perStep: return "Step";
        case ShiftAdvance::perPulse: return "Pulse";
        default: return "Cycle";
    }
}

#define LANE_ROW(label, expr, lo, hi, coarse, fmt, shown)                                                   \
    Row                                                                                                     \
    {                                                                                                       \
        label,                                                                                              \
            [](Ui& u) {                                                                                     \
                Expression x = E().getExpression(u.selectedChannel());                                      \
                const LaneRef r = laneRef(x, u.selectedLane());                                             \
                return static_cast<int>(expr);                                                              \
            },                                                                                              \
            [](Ui& u, int v) {                                                                              \
                Expression x = E().getExpression(u.selectedChannel());                                      \
                const LaneRef r = laneRef(x, u.selectedLane());                                             \
                expr = static_cast<std::remove_reference<decltype(expr)>::type>(v);                         \
                E().setExpression(u.selectedChannel(), x);                                                  \
            },                                                                                              \
            fmt, lo, hi, coarse, nullptr, false, shown                                                      \
    }

// The editor's top row.
const Row kLaneRows[] = {
    LANE_ROW("On", *r.on, 0, 1, 1, fmtOnOff, nullptr),
    LANE_ROW("Length", *r.length, 1, kShiftSteps, 4, fmtInt, nullptr),
    LANE_ROW("Advance", *r.advance, 0, static_cast<int>(ShiftAdvance::count) - 1, 1,
             [](Ui&, int v, char* o, size_t n) { copyText(o, n, advanceName(v)); }, nullptr),
    {"Units", [](Ui& u) { return static_cast<int>(E().getExpression(u.selectedChannel()).shift.units); },
     [](Ui& u, int v) {
         Expression x = E().getExpression(u.selectedChannel());
         x.shift.units = static_cast<ShiftUnits>(v);
         E().setExpression(u.selectedChannel(), x);
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, v ? "Scale steps" : "Semitones"); }, 0,
     static_cast<int>(ShiftUnits::count) - 1, 1, nullptr, false, [](Ui& u) { return u.selectedLane() == 0; }},
};
// The SEQ notes, in the Lanes page's list above the lanes (at the top of
// it, though its index is after them): the list SEQ mode plays, one entry a
// pulse, tied notes making a chord.
constexpr int kNotesLane = kLaneCount;
constexpr int kLaneListCount = kLaneCount + 1;
int laneAt(int pos) { return pos == 0 ? kNotesLane : pos - 1; } // list position -> lane
int lanePos(int lane) { return lane == kNotesLane ? 0 : lane + 1; }

// Note transformations on a SEQ list (DeSantis, "Creating Variation 3"),
// a whole entry (a note, or tied notes: a chord) at a time, its shape kept:
// invert (upside down round the middle of its range), reverse, rotate (each
// pulse takes the entry before's notes; the rhythm stays), a scale step up
// or down. Works on any engine (Mutate uses a scratch one).
const char* const kTransformNames[5] = {"Invert", "Reverse", "Rotate", "Up a step", "Down a step"};

bool inKey(int note, const Key& k) { return ((scaleDef[k.scale <= MAX_SCALE ? k.scale : 0] | 1u) >> ((note - k.root + 120) % 12)) & 1u; }
int snapInKey(int note, const Key& k)
{
    for (int d = 0; d < 6; d++)
    {
        if (inKey(note - d, k))
            return note - d;
        if (inKey(note + d, k))
            return note + d;
    }
    return note;
}
int stepInKey(int note, int dir, const Key& k)
{
    note = snapInKey(note, k);
    do
        note += dir;
    while (note > 0 && note < 127 && !inKey(note, k));
    return note;
}

bool transformNotes(Engine& e, int ch, int op)
{
    const Rhythm r = e.getRhythm(ch);
    const Key key = e.getGlobalKey();
    std::vector<std::vector<int>> entries;
    for (int i = 0; i < r.noteCount; i++)
    {
        if (i == 0 || !(r.tieMask & (1u << i)))
            entries.push_back({});
        entries.back().push_back(r.notes[i]);
    }
    if (entries.empty())
        return false;
    switch (op)
    {
        case 0:
        {
            int lo = 127, hi = 0;
            for (auto& en : entries)
            {
                lo = en[0] < lo ? en[0] : lo;
                hi = en[0] > hi ? en[0] : hi;
            }
            for (auto& en : entries)
            {
                const int root = snapInKey(lo + hi - en[0], key);
                const int shift = root - en[0];
                for (int& n : en)
                    n += shift;
            }
            break;
        }
        case 1: std::reverse(entries.begin(), entries.end()); break;
        case 2: std::rotate(entries.rbegin(), entries.rbegin() + 1, entries.rend()); break;
        default:
            for (auto& en : entries)
                for (int& n : en)
                    n = stepInKey(n, op == 3 ? 1 : -1, key);
    }
    uint8_t notes[kMaxNotes];
    uint16_t ties = 0;
    int count = 0;
    for (auto& en : entries)
        for (size_t j = 0; j < en.size() && count < kMaxNotes; j++)
        {
            if (j > 0)
                ties = static_cast<uint16_t>(ties | (1u << count));
            notes[count++] = static_cast<uint8_t>(en[j] < 0 ? 0 : (en[j] > 127 ? 127 : en[j]));
        }
    e.setNotes(ch, notes, static_cast<uint8_t>(count), ties);
    return true;
}

void setNoteList(int ch, const Rhythm& r, int count, uint16_t ties)
{
    count = count < 1 ? 1 : (count > kMaxNotes ? kMaxNotes : count);
    E().setNotes(ch, r.notes, static_cast<uint8_t>(count), static_cast<uint16_t>(ties & ((1u << count) - 1) & ~1u));
}

const Row kNoteRows[] = {
    {"Notes", [](Ui& u) { return static_cast<int>(E().getRhythm(u.selectedChannel()).noteCount); },
     [](Ui& u, int v) {
         const Rhythm r = E().getRhythm(u.selectedChannel());
         setNoteList(u.selectedChannel(), r, v, r.tieMask);
     },
     fmtInt, 1, kMaxNotes, 4},
    {"Order", [](Ui& u) { return static_cast<int>(E().getRhythm(u.selectedChannel()).direction); },
     [](Ui& u, int v) { E().setDirection(u.selectedChannel(), static_cast<NoteDirection>(v)); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, laneValueName(LaneKind::order, static_cast<int8_t>(v))); }, 0,
     static_cast<int>(NoteDirection::count) - 1, 1},
    {"Mode", [](Ui& u) { return static_cast<int>(E().getRhythm(u.selectedChannel()).mode); },
     [](Ui& u, int v) { E().setMode(u.selectedChannel(), static_cast<NoteMode>(v)); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, noteModeName(static_cast<NoteMode>(v))); }, 0,
     static_cast<int>(NoteMode::count) - 1, 1},
    // Pick with A + left / right; A + B applies it.
    {"Transform", [](Ui& u) { return u.transformPick(); }, [](Ui& u, int v) { u.transformPick() = v; },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, kTransformNames[v < 0 || v > 4 ? 0 : v]); }, 0, 4, 1},
};

int laneRowCount(Ui& u) { return u.selectedLane() == kNotesLane ? 4 : (u.selectedLane() == 0 ? 4 : 3); }
const Row* laneRows(Ui& u) { return u.selectedLane() == kNotesLane ? kNoteRows : kLaneRows; }

// The Mixer page: the strip a channel plays through (its part, or its
// Mono output's), and the effects.
int stripOf(int ch)
{
    const Expression x = E().getExpression(ch);
    return x.output == ChannelOutput::sampler ? Sound::kParts + ch : x.midiChannel - 1;
}

// A row's move field (Moves, below), for holding its edits in a stack.
int fxRowField(int Sound::Fx::*m);
int mixRowField(int Sound::Mix::*m);
int synthRowField(int param);

#define MIX_ROW(label, field, lo, hi, coarse, fmt, shown)                         \
    Row                                                                           \
    {                                                                             \
        label, [](Ui& u) { return u.stackValue(u.selectedChannel(), mixRowField(&Sound::Mix::field), \
                                               P().sound().mix(stripOf(u.selectedChannel())).field); }, \
            [](Ui& u, int v) {                                                    \
                if (u.stackSet(u.selectedChannel(), mixRowField(&Sound::Mix::field), v)) \
                    return;                                                       \
                const int s = stripOf(u.selectedChannel());                      \
                P().lock();                                                       \
                P().sound().mix(s).field = v;                                     \
                P().sound().mixEdited(s);                                         \
                P().unlock();                                                     \
            },                                                                    \
            fmt, lo, hi, coarse, nullptr, false, shown                            \
    }

void fmtPan(Ui&, int v, char* o, size_t n)
{
    if (v == 0)
        copyText(o, n, "C");
    else
        snprintf(o, n, "%c%d", v < 0 ? 'L' : 'R', v < 0 ? -v : v);
}

const Row kMixRows[] = {
    MIX_ROW("Volume", volume, 0, 127, 10, fmtInt, nullptr),
    MIX_ROW("Pan", pan, -64, 63, 8, fmtPan, nullptr),
    MIX_ROW("Cutoff", cutoff, 0, 127, 8, fmtInt, nullptr),
    MIX_ROW("Reso", resonance, 0, 127, 8, fmtInt, nullptr),
    MIX_ROW("Reverb", reverb, 0, 127, 10, fmtInt, nullptr),
    MIX_ROW("Delay", delay, 0, 127, 10, fmtInt, nullptr),
    MIX_ROW("Haze", clouds, 0, 127, 10, fmtInt, nullptr),
    MIX_ROW("Out", out, 0, 2, 1,
            [](Ui&, int v, char* o, size_t n) { copyText(o, n, v == 1 ? "MIDI" : (v == 2 ? "Both" : "Here")); },
            [](Ui& u) { return stripOf(u.selectedChannel()) < Sound::kParts; }),
};
constexpr int kMixRowCount = sizeof(kMixRows) / sizeof(kMixRows[0]);
// The CC that can hold each row's setting (Sound::controlChange).
const int kMixCc[kMixRowCount] = {7, 10, 74, 71, 91, 93, -1, -1};

#define FX_ROW(label, field, lo, hi, coarse, fmt)                                  \
    Row                                                                           \
    {                                                                             \
        label, [](Ui& u) { return u.stackValue(0, fxRowField(&Sound::Fx::field), P().sound().fx().field); }, \
            [](Ui& u, int v) {                                                    \
                if (u.stackSet(0, fxRowField(&Sound::Fx::field), v))              \
                    return;                                                       \
                P().lock();                                                       \
                P().sound().fx().field = v;                                       \
                P().unlock();                                                     \
            },                                                                    \
            fmt, lo, hi, coarse                                                   \
    }

const Row kFxRows[] = {
    FX_ROW("Reverb size", reverbSize, 0, 127, 10, fmtInt),
    FX_ROW("Reverb damp", reverbDamp, 0, 127, 10, fmtInt),
    FX_ROW("Reverb level", reverbLevel, 0, 127, 10, fmtInt),
    FX_ROW("Delay time", delayTime, 0, Delay::kTimes - 1, 1,
           [](Ui&, int v, char* o, size_t n) { copyText(o, n, Delay::timeName(v)); }),
    FX_ROW("Feedback", delayFeedback, 0, 127, 10, fmtInt),
    FX_ROW("Ping-pong", delayPingPong, 0, 1, 1, fmtOnOff),
    FX_ROW("Delay level", delayLevel, 0, 127, 10, fmtInt),
    FX_ROW("Master", master, 0, 127, 10, fmtInt),
};
constexpr int kFxRowCount = sizeof(kFxRows) / sizeof(kFxRows[0]);
// The Effects card's second view: Clouds (right from the effects).
const Row kCloudsRows[] = {
    FX_ROW("Mode", cloudsMode, 0, mi::kCloudsModes - 1, 1,
           [](Ui&, int v, char* o, size_t n) { copyText(o, n, mi::cloudsModeName(v)); }),
    FX_ROW("Position", cloudsPosition, 0, 127, 8, fmtInt),
    FX_ROW("Size", cloudsSize, 0, 127, 8, fmtInt),
    FX_ROW("Pitch", cloudsPitch, -24, 24, 12,
           [](Ui&, int v, char* o, size_t n) {
               if (v)
                   snprintf(o, n, "%+d st", v);
               else
                   copyText(o, n, "0");
           }),
    // Pitch from: a channel's notes move the pitch (from the key's root).
    FX_ROW("Pitch from", cloudsPitchFrom, 0, kChannels, 1,
           [](Ui&, int v, char* o, size_t n) {
               if (v)
                   snprintf(o, n, "Ch %d's notes", v);
               else
                   copyText(o, n, "Off");
           }),
    FX_ROW("Density", cloudsDensity, 0, 127, 8, fmtInt),
    FX_ROW("Texture", cloudsTexture, 0, 127, 8, fmtInt),
    FX_ROW("Feedback", cloudsFeedback, 0, 127, 8, fmtInt),
    FX_ROW("Spread", cloudsSpread, 0, 127, 8, fmtInt),
    FX_ROW("Reverb", cloudsReverb, 0, 127, 8, fmtInt),
    FX_ROW("Freeze", cloudsFreeze, 0, 1, 1, fmtOnOff),
    FX_ROW("Level", cloudsLevel, 0, 127, 10, fmtInt),
};
constexpr int kCloudsRowCount = sizeof(kCloudsRows) / sizeof(kCloudsRows[0]);

// The Synth page's columns of the patch's settings (synth.h), by engine.
// Engine is first in each, so changing it leaves the cursor where it is.
struct SynthColumn
{
    const char* title;
    int count;
    int params[12];
};
const SynthColumn kSynthColumns[] = {
    {"Oscillators",
     12,
     {synth::kEngine, synth::kWaveA, synth::kLevelA, synth::kWaveB, synth::kPitchB, synth::kFineB, synth::kLevelB, synth::kFm,
      synth::kFmEnv, synth::kNoise, synth::kDetune, synth::kWidth}},
    {"Pitch and filter",
     9,
     {synth::kTune, synth::kKeys, synth::kPitchEnv, synth::kPitchDecay, synth::kFilterType, synth::kCutoff,
      synth::kResonance, synth::kFilterEnv, synth::kKeyTrack}},
    {"Envelopes",
     8,
     {synth::kAttack, synth::kDecay, synth::kSustain, synth::kRelease, synth::kAttack2, synth::kDecay2,
      synth::kSustain2, synth::kRelease2}},
    {"LFO and level", 5, {synth::kLfoRate, synth::kVibrato, synth::kLfoFilter, synth::kLevel, synth::kVelocity}},
};
constexpr int kSynthColumnCount = sizeof(kSynthColumns) / sizeof(kSynthColumns[0]); // the most, and the page's slots
const SynthColumn kPlaitsColumns[] = {
    {"Prism",
     6,
     {synth::kEngine, synth::kModel, synth::kHarmonics, synth::kTimbre, synth::kMorph, synth::kAux}},
    {"Gate and envelope",
     6,
     {synth::kLpg, synth::kLpgDecay, synth::kLpgColour, synth::kPitchMod, synth::kTimbreMod, synth::kMorphMod}},
    {"Env 1", 4, {synth::kAttack, synth::kDecay, synth::kSustain, synth::kRelease}},
    {"Pitch and level",
     6,
     {synth::kTune, synth::kKeys, synth::kLfoRate, synth::kVibrato, synth::kLevel, synth::kVelocity}},
};
const SynthColumn kRingsColumns[] = {
    {"Strike",
     7,
     {synth::kEngine, synth::kResonator, synth::kPolyphony, synth::kStructure, synth::kBrightness, synth::kDamping,
      synth::kPosition}},
    {"Pitch and level", 5, {synth::kTune, synth::kKeys, synth::kLfoRate, synth::kVibrato, synth::kLevel}},
};
struct SynthLayout
{
    const SynthColumn* columns;
    int count;
};
SynthLayout synthLayout(const synth::Patch* patch)
{
    const int engine = patch ? patch->v[synth::kEngine] : synth::kClassic;
    if (engine == synth::kPlaits)
        return {kPlaitsColumns, static_cast<int>(sizeof(kPlaitsColumns) / sizeof(kPlaitsColumns[0]))};
    if (engine == synth::kRings)
        return {kRingsColumns, static_cast<int>(sizeof(kRingsColumns) / sizeof(kRingsColumns[0]))};
    return {kSynthColumns, kSynthColumnCount};
}

std::vector<int> channelTargets(Ui& u)
{
    std::vector<int> ts;
    for (int t = 0; t < Sound::kMixTargets; t++)
        ts.push_back(t);
    const int ch = u.selectedChannel();
    const Expression x = E().getExpression(ch);
    const synth::Patch* patch = P().sound().stripPatch(x.output == ChannelOutput::sampler ? Sound::kParts + ch : ch);
    if (patch)
    {
        const SynthLayout l = synthLayout(patch);
        for (int c = 0; c < l.count; c++)
            for (int r = 0; r < l.columns[c].count; r++)
                if (l.columns[c].params[r] != synth::kEngine)
                    ts.push_back(Sound::kMixTargets + l.columns[c].params[r]);
    }
    return ts;
}

const char* targetName(int t)
{
    static const char* const mix[Sound::kMixTargets] = {"Volume",      "Pan",        "Strip cutoff", "Strip reso",
                                                        "Reverb send", "Delay send", "Haze send"};
    if (t >= 0 && t < Sound::kMixTargets)
        return mix[t];
    if (t >= Sound::kMixTargets && t < Sound::kModTargets)
        return synth::paramInfo(t - Sound::kMixTargets).label;
    return "?";
}

// The SoundFont row is there only with two or more SoundFonts in sounds/
// (fonts[0] is "none"); without it the rows after it move up one.
bool gSoundFontRow = false;
int soundFontRowIndex()
{
    static const int i = [] {
        for (int k = 0; k < kGlobalRowCount; k++)
            if (std::string(kGlobalRows[k].label) == "SoundFont")
                return k;
        return kGlobalRowCount;
    }();
    return i;
}
const Row& rowAt(int column, int index)
{
    if (column == 0)
        return kChannelRows[index];
    if (!gSoundFontRow && index >= soundFontRowIndex())
        index++;
    return kGlobalRows[index];
}
int rowCount(int column) { return column == 0 ? kChannelRowCount : kGlobalRowCount - (gSoundFontRow ? 0 : 1); }
int rowHi(Ui& u, const Row& r) { return r.hiFn ? r.hiFn(u) : r.hi; }

// Layout, in the 1240 x 1080 screen.
constexpr int kMargin = 16;
constexpr int kHeaderY = 12;
constexpr int kHeaderH = 64;
constexpr int kChannelsY = 88;
constexpr int kChannelLine = 42;
constexpr int kPanelY = kChannelsY + 8 * kChannelLine + 12;
constexpr int kPanelPad = 8;
constexpr int kPanelLine = 29;
constexpr int kPanelRows = 20; // rows a card shows; the channel settings scroll past that
constexpr int kLeftX = kMargin;
constexpr int kLeftW = 716;
constexpr int kRightX = kLeftX + kLeftW + 12;
constexpr int kRightW = Ui::kWidth - kMargin - kRightX;
constexpr int kStripX = 296;
constexpr int kStripW = 704;
constexpr int kFooterMid = Ui::kHeight - 26;

// Type sizes, pixels to the em.
constexpr int kTitle = 32;
constexpr int kBody = 26;
constexpr int kRowText = 23;
constexpr int kSmall = 18;

enum class Align
{
    left,
    right,
    center
};

// Text with its capitals centred on cy (Inter's cap height is 0.727 em).
// Returns its width.
int label(Canvas& c, int x, int cy, const char* s, uint32_t rgb, int size, Weight w = Weight::regular,
          Align a = Align::left)
{
    const int base = cy + (size * 364 + 500) / 1000;
    if (a != Align::left)
    {
        const int tw = c.textWidth(s, size, w);
        x -= a == Align::right ? tw : tw / 2;
    }
    return c.text(x, base, s, rgb, size, w);
}

// Cut s short until it fits in maxW.
void fit(Canvas& c, char* s, int maxW, int size, Weight w = Weight::regular)
{
    for (size_t n = strlen(s); n > 0 && c.textWidth(s, size, w) > maxW; n--)
        s[n - 1] = 0;
}
} // namespace

//------------------------------------------------------------------------------

namespace
{
// What pocket.cfg or a set's .pocket file holds (see Ui::saveState).
struct Config
{
    float tempo = -1;
    bool hasFont = false;
    std::string font = "-";
    int prog = -1;
    int parts[Sound::kParts];
    std::string partSamples[Sound::kParts];
    std::string synthNames[Sound::kParts]; // a synth preset, and its settings
    std::vector<int> synthValues[Sound::kParts];
    bool hasMix[Sound::kStrips] = {};
    Sound::Mix mix[Sound::kStrips];
    bool hasFx = false;
    Sound::Fx fx;
    bool hasMaster = false; // the master modulators
    Mod master[Sound::kMasterMods];
    std::string midi;
    int clock = -1;
    int voicing = -1, pitchLanes = -1, held = -1; // the harmony settings
    int fill = -1;
    int buttons = -1; // face buttons: 0 by position, 1 by label
    int heatHarmony = -1;
    int keys[3] = {-1, -1, -1};
    int picks[6] = {0, 1, 0, 0, 1, 1};
    std::string project;
    int roles[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    int scope = -1;
    bool hasMoves = false; // a project's (pocket.cfg, current.pocket); not a slot's
    Move moves[kMoves];
    Config()
    {
        for (int& p : parts)
            p = -1;
    }
};

std::string restOf(std::istringstream& l)
{
    std::string r;
    std::getline(l >> std::ws, r);
    return r;
}

Move parseMove(std::istringstream& l);
std::string formatMove(const Move& m);

Config readConfigFrom(std::istream& in);
Config readConfig(const fs::path& path)
{
    std::ifstream in(path);
    return readConfigFrom(in);
}

Config readConfigFrom(std::istream& in)
{
    Config c;
    std::string line;
    while (std::getline(in, line))
    {
        std::istringstream l(line);
        std::string k;
        l >> k;
        if (k == "tempo")
            l >> c.tempo;
        else if (k == "font")
        {
            c.font = restOf(l);
            c.hasFont = true;
        }
        else if (k == "prog")
            l >> c.prog;
        else if (k == "part" || k == "partsample")
        {
            int p = -1;
            l >> p;
            if (p < 0 || p >= Sound::kParts)
                continue;
            if (k == "part")
                l >> c.parts[p];
            else
                c.partSamples[p] = restOf(l);
        }
        else if (k == "synth")
        {
            int p = -1, n = 0;
            l >> p >> n;
            if (p < 0 || p >= Sound::kParts || n < 0 || n > 256)
                continue;
            std::vector<int> v(n);
            for (int& x : v)
                l >> x;
            if (!l)
                continue;
            c.synthValues[p] = v;
            c.synthNames[p] = synth::currentName(restOf(l));
        }
        else if (k == "mix")
        {
            int s = -1;
            Sound::Mix m;
            l >> s >> m.volume >> m.pan >> m.cutoff >> m.resonance >> m.reverb >> m.delay >> m.out;
            if (l && s >= 0 && s < Sound::kStrips)
            {
                int send = 0;
                if (l >> send) // added later: older files leave it out
                    m.clouds = send;
                c.mix[s] = m;
                c.hasMix[s] = true;
            }
        }
        else if (k == "fx")
        {
            Sound::Fx f;
            l >> f.reverbSize >> f.reverbDamp >> f.reverbLevel >> f.delayTime >> f.delayFeedback >> f.delayPingPong >>
                f.delayLevel >> f.master;
            if (l)
            {
                // Clouds, added later: older files leave it out.
                Sound::Fx g = f;
                if (l >> g.cloudsMode >> g.cloudsPosition >> g.cloudsSize >> g.cloudsPitch >> g.cloudsDensity >>
                    g.cloudsTexture >> g.cloudsFeedback >> g.cloudsSpread >> g.cloudsReverb >> g.cloudsFreeze >>
                    g.cloudsLevel)
                {
                    int from = 0; // Pitch from, added later still
                    if (l >> from)
                        g.cloudsPitchFrom = from < 0 ? 0 : (from > kChannels ? kChannels : from);
                    f = g;
                }
                c.fx = f;
                c.hasFx = true;
            }
        }
        else if (k == "master")
        {
            // master I TARGET SHAPE AMOUNT RATE PHASE (target 0: off)
            int i = -1, t = 0, sh = 0, a = 0, r = 0, ph = 0;
            l >> i >> t >> sh >> a >> r >> ph;
            if (!l || i < 0 || i >= Sound::kMasterMods)
                continue;
            Mod m;
            m.cc = static_cast<uint8_t>(t < 0 || t > Sound::kFxTargets ? 0 : t);
            m.dest = m.cc ? ModDest::cc : ModDest::off;
            m.shape = sh >= 0 && sh < static_cast<int>(ModShape::count) ? static_cast<ModShape>(sh) : ModShape::sine;
            m.amount = static_cast<int8_t>(a < -100 ? -100 : (a > 100 ? 100 : a));
            m.rate = r >= 0 && r < static_cast<int>(ModRate::count) ? static_cast<ModRate>(r) : ModRate::bar1;
            m.phase = static_cast<uint8_t>(ph < 0 || ph > 99 ? 0 : ph);
            c.master[i] = m;
            c.hasMaster = true;
        }
        else if (k == "midi")
            c.midi = restOf(l);
        else if (k == "harmony")
            l >> c.voicing >> c.pitchLanes >> c.held;
        else if (k == "roles")
            for (int& r : c.roles)
                l >> r;
        else if (k == "scope")
            l >> c.scope;
        else if (k == "clock")
            l >> c.clock;
        else if (k == "perform")
            l >> c.fill;
        else if (k == "facelabels") // not "buttons": 0.1.29 saved the Nova swapped
            l >> c.buttons;
        else if (k == "heatharmony")
            l >> c.heatHarmony;
        else if (k == "performkeys")
            l >> c.keys[0] >> c.keys[1] >> c.keys[2];
        else if (k == "performpicks")
            for (int& p : c.picks)
                l >> p;
        else if (k == "project")
            c.project = restOf(l);
        else if (k == "moves")
            c.hasMoves = true;
        else if (k == "move")
        {
            int slot = -1, bars = 0;
            l >> slot >> bars;
            if (!l || slot < 0 || slot >= kMoves)
                continue;
            c.moves[slot] = parseMove(l);
            c.moves[slot].bars = static_cast<uint8_t>(bars < 0 ? 0 : (bars > 8 ? 8 : bars));
        }
    }
    return c;
}

void writeSound(std::ostream& c);
void writeConfig(Ui& u, std::ostream& c, bool moves = true)
{
    if (moves)
    {
        c << "moves " << kMoves << "\n";
        for (int i = 0; i < kMoves; i++)
            if (u.move(i).used)
                c << "move " << i << " " << static_cast<int>(u.move(i).bars) << formatMove(u.move(i)) << "\n";
    }
    c << "tempo " << P().getTempo() << "\n";
    c << "font " << (u.fontFile() > 0 ? u.fontName(u.fontFile()) : "-") << "\n";
    c << "prog " << u.progressionIndex() << "\n";
    writeSound(c);
    c << "roles";
    for (int ch = 0; ch < kChannels; ch++)
        c << " " << static_cast<int>(u.role(ch));
    c << "\n";
    // Kept here as well as in the set: the Tracker's working-state and slot
    // files leave the progression's settings out.
    c << "harmony " << static_cast<int>(E().getProgressionVoicing()) << " " << (E().getProgressionMutesLanes() ? 1 : 0)
      << " " << static_cast<int>(E().getHeldNotes()) << "\n";
}

// The sounds, the strips and the effects (a scene's sounds and mix, and
// part of the .pocket files).
void writeSound(std::ostream& c)
{
    Sound& snd = P().sound();
    for (int p = 0; p < Sound::kParts; p++)
    {
        const std::string sample = snd.partSampleName(p);
        const synth::Patch* patch = snd.stripPatch(p);
        if (!sample.empty())
            c << "partsample " << p << " " << sample << "\n";
        else if (patch)
        {
            c << "synth " << p << " " << synth::kParamCount;
            for (int v : patch->v)
                c << " " << v;
            c << " " << synth::preset(snd.stripSynthPreset(p)).name << "\n";
        }
        else
            c << "part " << p << " " << snd.partPreset(p) << "\n";
    }
    for (int s = 0; s < Sound::kStrips; s++)
    {
        const Sound::Mix& m = snd.mix(s);
        c << "mix " << s << " " << m.volume << " " << m.pan << " " << m.cutoff << " " << m.resonance << " " << m.reverb
          << " " << m.delay << " " << m.out << " " << m.clouds << "\n";
    }
    const Sound::Fx& f = snd.fx();
    c << "fx " << f.reverbSize << " " << f.reverbDamp << " " << f.reverbLevel << " " << f.delayTime << " "
      << f.delayFeedback << " " << f.delayPingPong << " " << f.delayLevel << " " << f.master << " " << f.cloudsMode << " "
      << f.cloudsPosition << " " << f.cloudsSize << " " << f.cloudsPitch << " " << f.cloudsDensity << " "
      << f.cloudsTexture << " " << f.cloudsFeedback << " " << f.cloudsSpread << " " << f.cloudsReverb << " "
      << f.cloudsFreeze << " " << f.cloudsLevel << " " << f.cloudsPitchFrom << "\n";
    for (int i = 0; i < Sound::kMasterMods; i++)
    {
        const Mod& m = snd.masterMod(i);
        c << "master " << i << " " << (m.dest == ModDest::off ? 0 : static_cast<int>(m.cc)) << " "
          << static_cast<int>(m.shape) << " " << static_cast<int>(m.amount) << " " << static_cast<int>(m.rate) << " "
          << static_cast<int>(m.phase) << "\n";
    }
}

void applyHarmony(const Config& c)
{
    if (c.voicing >= 0 && c.voicing < static_cast<int>(ProgVoicing::count))
        E().setProgressionVoicing(static_cast<ProgVoicing>(c.voicing));
    if (c.pitchLanes >= 0)
        E().setProgressionMutesLanes(c.pitchLanes != 0);
    if (c.held >= 0 && c.held < static_cast<int>(HeldNotes::count))
        E().setHeldNotes(static_cast<HeldNotes>(c.held));
}

// The SoundFont first (the part presets are its), then the rest.
void applyConfig(Ui& u, const Config& c)
{
    applyHarmony(c);
    if (c.hasMoves)
        for (int i = 0; i < kMoves; i++)
            u.move(i) = c.moves[i];
    for (int ch = 0; ch < kChannels; ch++)
        if (c.roles[ch] >= 0 && c.roles[ch] <= 4)
            u.role(ch) = static_cast<uint8_t>(c.roles[ch]);
    if (c.tempo > 0)
        P().setTempo(c.tempo);
    if (c.prog >= 0 && c.prog < progCount())
        u.progressionIndex() = c.prog;
    if (c.hasFont)
    {
        // The one saved, else the first in sounds/ (there's no Font setting).
        int fi = u.fontCount() > 1 ? 1 : 0;
        for (int i = 1; i < u.fontCount(); i++)
            if (u.fontName(i) == c.font)
                fi = i;
        if (fi != u.fontFile() || fi == 0)
            u.chooseFont(fi);
    }
    P().lock();
    Sound& snd = P().sound();
    for (int p = 0; p < Sound::kParts; p++)
        if (!c.partSamples[p].empty())
            snd.setPartSampleByName(p, c.partSamples[p]);
        else if (!c.synthNames[p].empty())
        {
            // The preset by name, then its settings as they were saved.
            const int i = synth::presetByName(c.synthNames[p].c_str());
            snd.setPartPreset(p, snd.firstSynth() + (i < 0 ? 0 : i));
            synth::Patch* patch = snd.stripPatch(p);
            for (size_t k = 0; patch && k < c.synthValues[p].size() && k < synth::kParamCount; k++)
            {
                const synth::ParamInfo& info = synth::paramInfo(static_cast<int>(k));
                const int v = c.synthValues[p][k];
                patch->v[k] = static_cast<int16_t>(v < info.lo ? info.lo : (v > info.hi ? info.hi : v));
            }
        }
        else if (c.parts[p] >= 0)
            snd.setPartPreset(p, c.parts[p]);
    for (int s = 0; s < Sound::kStrips; s++)
        if (c.hasMix[s])
        {
            snd.mix(s) = c.mix[s];
            snd.mixEdited(s);
        }
    if (c.hasFx)
        snd.fx() = c.fx;
    if (c.hasMaster)
        for (int i = 0; i < Sound::kMasterMods; i++)
            snd.masterMod(i) = c.master[i];
    P().unlock();
}

// A scene's sounds and mix put back: the strips in `strips` (bit per
// strip) and, with `fx`, the effects. Only what differs changes, so a sound
// that's the same keeps its notes ringing.
void applySound(const Config& c, uint32_t strips, bool fx)
{
    P().lock();
    Sound& snd = P().sound();
    for (int p = 0; p < Sound::kParts; p++)
    {
        if (!(strips >> p & 1))
            continue;
        if (!c.partSamples[p].empty())
        {
            if (snd.partSampleName(p) != c.partSamples[p])
                snd.setPartSampleByName(p, c.partSamples[p]);
        }
        else if (!c.synthNames[p].empty())
        {
            const int i = synth::presetByName(c.synthNames[p].c_str());
            const int want = snd.firstSynth() + (i < 0 ? 0 : i);
            if (snd.partPreset(p) != want || !snd.stripPatch(p))
                snd.setPartPreset(p, want);
            synth::Patch* patch = snd.stripPatch(p);
            for (size_t k = 0; patch && k < c.synthValues[p].size() && k < synth::kParamCount; k++)
            {
                const synth::ParamInfo& info = synth::paramInfo(static_cast<int>(k));
                int v = c.synthValues[p][k];
                v = v < info.lo ? info.lo : (v > info.hi ? info.hi : v);
                if (patch->v[k] == v)
                    continue;
                if (static_cast<int>(k) == synth::kEngine)
                    snd.stopPatch(p);
                patch->v[k] = static_cast<int16_t>(v);
            }
        }
        else if (c.parts[p] >= 0 && snd.partPreset(p) != c.parts[p])
            snd.setPartPreset(p, c.parts[p]);
    }
    for (int s = 0; s < Sound::kStrips; s++)
        if (strips >> s & 1 && c.hasMix[s])
        {
            Sound::Mix m = c.mix[s];
            m.out = snd.mix(s).out; // where it plays is the setup's, not the scene's
            snd.mix(s) = m;
            snd.mixEdited(s);
        }
    if (fx && c.hasFx)
        snd.fx() = c.fx;
    if (fx && c.hasMaster)
        for (int i = 0; i < Sound::kMasterMods; i++)
            snd.masterMod(i) = c.master[i];
    P().unlock();
}
} // namespace

std::string Ui::soundText() const
{
    std::ostringstream o;
    writeSound(o);
    return o.str();
}

// What `channels` (bit per channel) play through: their parts and Mono strips.
uint32_t channelStrips(uint8_t channels)
{
    uint32_t s = 0;
    for (int ch = 0; ch < kChannels; ch++)
        if (channels >> ch & 1)
            s |= (1u << ch) | (1u << (Sound::kParts + ch));
    return s;
}

void Ui::landSound(const std::string& text, uint8_t channels)
{
    if (text.empty())
        return;
    landAt(nextLaunch(), [text, channels] {
        std::istringstream in(text);
        applySound(readConfigFrom(in), channelStrips(channels), channels == 0xFF);
    });
}

// The next launch point (micro-steps from Play), or 0 when stopped: now.
uint32_t Ui::nextLaunch() const
{
    if (!P().isPlaying())
        return 0;
    const uint32_t span = launchToMicroSteps(E().getLaunch());
    return (P().playPosition() / span + 1) * span;
}

// The Pocket's changes (sounds, the mixer, the Synth page) with the music:
// each on its launch point, a little ahead of it (1/64), so the notes on
// it already play the new sound. At once while stopped.
void Ui::landAt(uint32_t at, std::function<void()> f)
{
    if (!P().isPlaying())
    {
        f();
        return;
    }
    landings.push_back({at, std::move(f)});
}

void Ui::landingTick()
{
    const bool playing = P().isPlaying();
    const uint32_t pos = P().playPosition();
    for (size_t i = 0; i < landings.size();)
        if (!playing || pos + 12 >= landings[i].at)
        {
            auto f = std::move(landings[i].f);
            landings.erase(landings.begin() + static_cast<long>(i));
            f();
        }
        else
            i++;
}

// Each channel plays through its own part (Part 1 for channel 1...): there's
// no Part setting, so sets from elsewhere are put right as they load.
void Ui::fixParts()
{
    for (int ch = 0; ch < kChannels; ch++)
    {
        Expression x = E().getExpression(ch);
        if (x.midiChannel != ch + 1)
        {
            x.midiChannel = static_cast<uint8_t>(ch + 1);
            E().setExpression(ch, x);
        }
    }
}

void Ui::init(const std::string& dataDir)
{
    dir = dataDir;
    E().setImmediate(true); // edits play at the next launch point, no Rec step
    library::init((fs::path(dir) / "sets").string());
    scanFiles();
    scanProjects();
    const std::string report = loadSampleFolder();
    loadState();
    if (fontFile() == 0 && fontCount() > 1)
        loadFont(1); // a SoundFont in sounds/: it's loaded (no Font setting)
    const int n = P().sound().sampleCount();
    messageUntil = 0;
    say(!report.empty() ? report
                        : "Tap Select for help.  Files: " + dir + (n ? "  (" + std::to_string(n) + " samples)" : ""));
}

// samples/: every instrument loaded now, before the sound starts.
std::string Ui::loadSampleFolder()
{
    std::error_code ec;
    fs::create_directories(fs::path(dir) / "samples", ec);
    std::string report;
    std::vector<SampleInstrument> found = loadSamples((fs::path(dir) / "samples").string(), &report);
    P().lock();
    P().sound().setSamples(std::move(found));
    P().unlock();
    return report;
}

std::string Ui::midiLabel(const std::string& name) const
{
    const std::string k = MidiOut::get().kind(name);
    std::string s = k.empty() ? name : k + "  " + name;
    if (!midiLink.empty() && name == MidiOut::get().current())
        s += " (" + midiLink + ")";
    return s;
}

const std::vector<std::string>& Ui::midiChoices()
{
    if (midiList.empty())
        refreshMidi();
    return midiList;
}

void Ui::refreshMidi()
{
    midiList.clear();
    midiList.push_back("Off");
    for (const std::string& d : MidiOut::get().devices())
        midiList.push_back(d);
    if (MidiOut::get().canScanBluetooth())
        midiList.push_back("Scan Bluetooth");
    midiListAt = now;
}

void Ui::shutdown()
{
    heatStop(true); // the set is saved as it was, not hot
    keepScene();
    saveState();
}

void Ui::say(const std::string& s)
{
    message = s;
    messageUntil = now + (now == 0 ? 8000 : 2500); // the first one, longer
}

void Ui::scanFiles()
{
    auto list = [](const fs::path& d, const char* ext) {
        std::vector<std::string> out;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(d, ec))
        {
            std::string x = e.path().extension().string();
            std::transform(x.begin(), x.end(), x.begin(), ::tolower);
            if (e.is_regular_file() && x == ext && e.path().filename().string()[0] != '.')
                out.push_back(e.path().filename().string());
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    sets = list(fs::path(dir) / "sets", ".eus");
    fonts = list(fs::path(dir) / "sounds", ".sf2");
    gSoundFontRow = fonts.size() >= 2;
    fonts.insert(fonts.begin(), ""); // the built-in synth
}

void Ui::loadSet(int index)
{
    if (index < 0 || index >= static_cast<int>(sets.size()))
        return;
    heatStop(false);
    const fs::path path = fs::path(dir) / "sets" / sets[index];
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (!library::loadSet(buf.data(), buf.size()))
    {
        say("Can't read " + sets[index]);
        return;
    }
    setIndex = index;
    library::setLoaded();
    homeSound.clear();
    landings.clear();
    forgetShapes();
    pendingPocket = 0;
    // Saved here with its sounds and mix: those too.
    fs::path side = path;
    side.replace_extension(".pocket");
    std::error_code ec;
    if (sets[index] != "pocket.eus" && sets[index] != "current.eus" && fs::exists(side, ec))
        applyConfig(*this, readConfig(side));
    say("Set " + path.stem().string() + (P().isPlaying() ? " at the launch point" : ""));
}

void Ui::loadFont(int index)
{
    if (index < 0 || index >= static_cast<int>(fonts.size()))
        return;
    const std::string path = index == 0 ? "" : (fs::path(dir) / "sounds" / fonts[index]).string();
    P().lock();
    const bool ok = P().sound().load(index == 0 ? nullptr : path.c_str());
    P().unlock();
    fontIndex = ok ? index : 0;
    say(ok ? "Sound: " + fonts[index] : (index == 0 ? "No SoundFont: the synth and samples" : "Can't read " + fonts[index]));
}

// The sounds and the mix, as text: pocket.cfg (with the MIDI device, for
// next time), and beside a set saved here (NAME.pocket, beside NAME.eus;
// the Tracker ignores it). The engine's settings are in the set itself.
//   tempo 100            font NAME.sf2 (or -)     prog 3
//   part P PRESET        partsample P NAME        (a part's sound)
//   synth P COUNT V1..VCOUNT PRESETNAME            (a synth sound, as edited)
//   mix S VOL PAN CUTOFF RESONANCE REVERB DELAY OUT     (strips 0-23)
//   fx SIZE DAMP REVERB TIME FEEDBACK PINGPONG DELAY MASTER
//   midi NAME            clock 0|1            perform FILL          project NAME
//   facelabels 0|1       (face buttons: by position, or by label: A/B and X/Y swapped)
//   harmony VOICING PITCHLANES HELDNOTES      roles R1..R8 (0-4)
void Ui::saveState()
{
    {
        std::ofstream c(fs::path(dir) / "pocket.cfg");
        writeConfig(*this, c);
        c << "midi " << MidiOut::get().current() << "\n";
        c << "clock " << (P().clockOut() ? 1 : 0) << "\n";
        c << "perform " << fillAmount << "\n";
        c << "facelabels " << swapFace << "\n";
        c << "heatharmony " << (E().getHeatHarmony() ? 1 : 0) << "\n";
        c << "performkeys " << performAct[0] << " " << performAct[1] << " " << performAct[2] << "\n";
        c << "performpicks " << pickMode << " " << pickChord << " " << pickInversion << " " << pickSpeed << " "
          << pickSpread << " " << pickTranspose << "\n";
        c << "project " << project << "\n";
    }
    library::autosave(); // sets/current.eus and current.scn, as the Tracker's
}

void Ui::loadState()
{
    Config cfg = readConfig(fs::path(dir) / "pocket.cfg");
    // The SoundFont named, else the first one there.
    if (!cfg.hasFont)
    {
        cfg.hasFont = true;
        cfg.font = fonts.size() > 1 ? fonts[1] : "-";
    }
    applyConfig(*this, cfg);
    if (!cfg.midi.empty())
        MidiOut::get().open(cfg.midi);
    if (cfg.clock >= 0)
        P().setClockOut(cfg.clock != 0);
    if (cfg.fill >= 1 && cfg.fill <= 16)
        fillAmount = cfg.fill;
    if (cfg.buttons == 0 || cfg.buttons == 1)
        swapFace = cfg.buttons;
    if (cfg.heatHarmony == 0 || cfg.heatHarmony == 1)
        E().setHeatHarmony(cfg.heatHarmony != 0);
    for (int k = 0; k < 3; k++)
        if (cfg.keys[k] >= 0 && cfg.keys[k] < kPerformActions)
            performAct[k] = cfg.keys[k];
    pickMode = cfg.picks[0];
    pickChord = cfg.picks[1];
    pickInversion = cfg.picks[2] < -3 || cfg.picks[2] > 3 ? 0 : cfg.picks[2];
    pickSpeed = cfg.picks[3];
    pickSpread = cfg.picks[4];
    pickTranspose = cfg.picks[5];
    project = cfg.project;

    loadDemoDefaults(E());
    // As on the Tracker: pitch lanes rest while a progression plays (a set
    // saved with it says which).
    E().setProgressionMutesLanes(true);
    // The working state and its scenes; the first time, a set that's there.
    if (!library::boot() && !sets.empty())
        loadSet(0);
    applyHarmony(cfg); // after the set, which would set them to its own
}

// A set slot: the set and its scenes (library), and the sounds and mix the
// Pocket keeps beside it.
void Ui::saveSlot(int slot)
{
    if (!library::saveSlot(slot))
    {
        say("Couldn't save set " + std::to_string(slot));
        return;
    }
    std::ofstream c(library::slotPath(slot, ".pocket"));
    writeConfig(*this, c, false); // moves are the project's, not a set's
    homeSound = soundText();
    scanFiles();
    if (pendingPocket == slot)
        pendingPocket = 0; // what's playing is its music now
    say("Saved set " + std::to_string(slot) + ", with its scenes");
}

// Loading shows the set's scenes; what's playing plays on, and the set's
// sounds and mix wait with its music until one of its scenes (or its home)
// is launched.
void Ui::loadSlot(int slot)
{
    if (stackRefuses())
        return;
    keepScene(); // the scene playing is this set's: kept before the next
    if (!library::loadSlot(slot))
        return;
    if (library::activeScene() == library::kElsewhere)
        homeSound.clear(); // the new set's home: its own .pocket
    std::error_code ec;
    pendingPocket = fs::exists(library::slotPath(slot, ".pocket"), ec) ? slot : 0;
    const std::string set = "Set " + std::to_string(slot);
    if (library::activeScene() != library::kElsewhere)
        say(set + ": already playing");
    else if (!library::slotExists(slot))
        say(set + " is empty: A + B on a scene saves what's playing into it");
    else
        say(set + " loaded: what's playing plays on until you launch one of its scenes or Home");
}

void Ui::forgetShapes()
{
    for (Shaped& sh : shaped)
    {
        sh.on = false;
        sh.climb = 0;
    }
}

// The loaded set's sounds and mix, when its music first plays.
void Ui::applyPendingPocket()
{
    if (pendingPocket == 0)
        return;
    const int slot = pendingPocket;
    pendingPocket = 0;
    std::error_code ec;
    if (slot == library::currentSlot() && fs::exists(library::slotPath(slot, ".pocket"), ec))
    {
        const Config c = readConfig(library::slotPath(slot, ".pocket"));
        landAt(nextLaunch(), [this, c] { applyConfig(*this, c); });
    }
}

// A scene or home saved into a slot that has no sounds and mix beside it
// yet: what's playing, theirs.
void Ui::savePocketIfMissing(bool always)
{
    const int slot = library::currentSlot();
    std::error_code ec;
    if (slot < 1 || (!always && fs::exists(library::slotPath(slot, ".pocket"), ec)))
        return;
    std::ofstream c(library::slotPath(slot, ".pocket"));
    writeConfig(*this, c, false);
    if (pendingPocket == slot)
        pendingPocket = 0; // what's playing is the set's now
}

// Projects: projects/NAME/Euclid holds the sets (library) and, as
// current.pocket and setN.pocket, the Pocket's sounds and mix.
std::string Ui::projectDir(const std::string& name) const
{
    return (fs::path(dir) / "projects" / name / "Euclid").string();
}

void Ui::scanProjects()
{
    projects.clear();
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(fs::path(dir) / "projects", ec))
        if (e.is_directory(ec) && fs::exists(e.path() / "Euclid" / "current.eus", ec))
            projects.push_back(e.path().filename().string());
    std::sort(projects.begin(), projects.end());
}

void Ui::deleteProject(const std::string& name)
{
    std::error_code ec;
    const fs::path p = fs::path(dir) / "projects" / name;
    // Only a folder in projects/ (a name, not a path).
    if (name.empty() || name.find('/') != std::string::npos || name == "." || name == ".." || !fs::is_directory(p, ec))
    {
        say("Can't delete " + name);
        return;
    }
    fs::remove_all(p, ec);
    if (ec)
    {
        say("Couldn't delete " + name + ": " + ec.message());
        return;
    }
    const bool wasOpen = name == project;
    if (wasOpen)
        project.clear(); // what's playing stays, unsaved
    scanProjects();
    say(name + " deleted" + (wasOpen ? ": what's playing stays, unsaved (Save project keeps it)" : ""));
}

void Ui::saveProject(bool asNew)
{
    heatStop(true);
    std::string name = asNew ? "" : project;
    for (int n = 1; name.empty() && n < 1000; n++)
    {
        std::error_code ec;
        const std::string candidate = "Project " + std::to_string(n);
        if (!fs::exists(fs::path(dir) / "projects" / candidate, ec))
            name = candidate;
    }
    {
        std::ofstream c(fs::path(dir) / "sets" / "current.pocket");
        writeConfig(*this, c);
    }
    if (name.empty() || !library::saveProject(projectDir(name)))
    {
        say("Couldn't save the project");
        return;
    }
    project = name;
    scanProjects();
    say("Saved " + name + ": every set, scene, sound and mix");
}

void Ui::openProject(const std::string& name)
{
    if (stackRefuses())
        return;
    heatStop(false);
    {
        std::ofstream c(fs::path(dir) / "sets" / "current.pocket");
        writeConfig(*this, c);
    }
    if (!library::openProject(projectDir(name)))
    {
        say("Can't open " + name);
        return;
    }
    std::error_code ec;
    clearMoves(); // the project's own, if it has any
    if (fs::exists(fs::path(dir) / "sets" / "current.pocket", ec))
        applyConfig(*this, readConfig(fs::path(dir) / "sets" / "current.pocket"));
    project = name;
    scanFiles();
    setIndex = -1;
    forgetShapes();
    pendingPocket = 0;
    forgetUndo();
    homeSound.clear();
    landings.clear();
    say("Opened " + name + (P().isPlaying() ? " at the launch point" : "") + "; what was here is in sets/Previous");
}

void Ui::newProject()
{
    if (stackRefuses())
        return;
    heatStop(false);
    {
        std::ofstream c(fs::path(dir) / "sets" / "current.pocket");
        writeConfig(*this, c);
    }
    library::newProject();
    clearMoves();
    forgetShapes();
    pendingPocket = 0;
    forgetUndo();
    homeSound.clear();
    landings.clear();
    project.clear();
    scanFiles();
    setIndex = -1;
    say(std::string("A new project") + (P().isPlaying() ? " at the launch point" : "") +
        "; what was here is in sets/Previous");
}

namespace
{
// The first word of a line, and for a synth line its part and its preset's
// name (after the values).
bool synthLine(const std::string& line, int& part, std::string& name)
{
    std::istringstream l(line);
    std::string k;
    int count = 0;
    if (!(l >> k) || k != "synth" || !(l >> part >> count))
        return false;
    for (int i = 0; i < count; i++)
    {
        int v;
        l >> v;
    }
    std::getline(l, name);
    return static_cast<bool>(l) || !name.empty();
}
} // namespace

// A scene's sound text with what's kept as it is now: the synth settings of
// the channels in `channels` whose part still plays the scene's preset, and
// (the whole scene) the master modulators. Sounds, sample choices and the
// mix stay as the scene saved them.
std::string keptSound(const std::string& scene, const std::string& live, uint8_t channels)
{
    std::map<int, std::string> liveSynth;
    std::vector<std::string> liveMaster;
    {
        std::istringstream in(live);
        std::string line;
        while (std::getline(in, line))
        {
            int part;
            std::string name;
            if (synthLine(line, part, name))
                liveSynth[part] = line;
            else if (line.rfind("master ", 0) == 0)
                liveMaster.push_back(line);
        }
    }
    const bool all = channels == 0xFF;
    std::ostringstream out;
    std::istringstream in(scene);
    std::string line;
    bool hadMaster = false;
    while (std::getline(in, line))
    {
        int part;
        std::string name;
        if (synthLine(line, part, name))
        {
            const auto it = liveSynth.find(part);
            int livePart;
            std::string liveName;
            if (part < kChannels && (channels >> part & 1) && it != liveSynth.end() &&
                synthLine(it->second, livePart, liveName) && synth::currentName(liveName) == synth::currentName(name))
                line = it->second;
        }
        else if (line.rfind("master ", 0) == 0 && all)
        {
            if (hadMaster)
                continue;
            hadMaster = true;
            for (const std::string& m : liveMaster)
                out << m << "\n";
            continue;
        }
        out << line << "\n";
    }
    if (all && !hadMaster)
        for (const std::string& m : liveMaster)
            out << m << "\n";
    return out.str();
}

void Ui::keepScene()
{
    const int s = library::activeScene();
    if (s < 0 || !library::hasScene(s))
        return;
    // A launch still on its way: what's playing isn't the scene's yet.
    if (!landings.empty())
        return;
    for (int ch = 0; ch < kChannels; ch++)
        if (E().hasStagedChange(ch))
            return;
    const std::string text = library::scenePocket(s);
    if (!text.empty())
        library::setScenePocket(s, keptSound(text, soundText(), library::sceneChannels()));
    library::keepIntoScene();
}

void Ui::scene(int s, bool save)
{
    if (!save && stackRefuses())
        return;
    if (!save)
    {
        releaseStuck();
        heatStop(false);
    }
    const char letter = static_cast<char>('A' + s);
    const int slot = library::currentSlot();
    if (save)
    {
        library::setScenePocket(s, soundText());
        std::string baked;
        const bool bake = bakeable();
        if (!library::saveScene(s, false, bake ? std::function<void(Engine&)>([&](Engine& e) { baked = bakePerformance(e); })
                                               : std::function<void(Engine&)>()))
        {
            say(std::string("Couldn't save scene ") + letter);
            return;
        }
        savePocketIfMissing(false);
        say(std::string("Scene ") + letter + " saved" + (slot ? " into set " + std::to_string(slot) : "") +
            (baked.empty() ? "" : ", with " + baked + " in it"));
    }
    else if (sceneScope != 0 && scopeMask() == 0)
        say(std::string("No channel is ") + kScopeNames[sceneScope] + ": give channels a Role (Settings)");
    else if (keepScene(), !library::hasScene(s))
        say(std::string("Scene ") + letter + " is empty: A + B on it saves what's playing");
    else if (const bool wasHome = library::activeScene() == -1; library::recallSceneFor(s, scopeMask()))
    {
        if (wasHome)
            homeSound = soundText(); // leaving home: its sounds, to come back to
        applyPendingPocket();
        landSound(library::scenePocket(s), scopeMask());
        forgetShapes(); // the channels are the scene's now
        say(std::string("Scene ") + letter + (sceneScope ? std::string(" for ") + kScopeNames[sceneScope] : "") +
            (P().isPlaying() ? " at the launch point" : ""));
    }
    else
        say(std::string("Scene ") + letter + " is empty: A + B on it saves what's playing");
}

namespace
{
// One meaningful change to a random channel of e (sound aside: that's the
// Pocket's, not the set's). Says what it did.
std::string mutateOnce(Engine& e)
{
    int playing[kChannels], n = 0;
    for (int ch = 0; ch < kChannels; ch++)
        if (e.getExpression(ch).enabled)
            playing[n++] = ch;
    if (n == 0)
        return "nothing playing";
    const int ch = playing[std::rand() % n];
    Rhythm r = e.getRhythm(ch);
    Expression x = e.getExpression(ch);
    const char* nm = soundName(ch);
    std::string who = "ch" + std::to_string(ch + 1) + (nm ? std::string(" ") + nm : "");
    char what[64];
    const int steps = r.steps ? r.steps : 1;
    switch (std::rand() % 6)
    {
        case 0: // rhythm: pulses
        {
            int d = (std::rand() % 2 ? 1 : -1) * (1 + std::rand() % 2);
            int p = r.pulses + d;
            p = p < 1 ? 1 : (p > steps - 1 ? steps - 1 : p);
            if (p == r.pulses)
                p = r.pulses > 1 ? r.pulses - 1 : r.pulses + 1;
            snprintf(what, sizeof(what), "pulses %d>%d", r.pulses, p);
            e.setPulses(ch, static_cast<uint8_t>(p));
            break;
        }
        case 1: // rhythm: rotation
        {
            const int k = 1 + std::rand() % 3;
            snprintf(what, sizeof(what), "rotated +%d", k);
            e.setRotation(ch, static_cast<uint8_t>((r.rotation + k) % steps));
            break;
        }
        case 2: // melody: a transformation, or another generated mode
            if (r.mode == NoteMode::seq)
            {
                const int op = std::rand() % 3;
                transformNotes(e, ch, op);
                snprintf(what, sizeof(what), "notes %s", kTransformNames[op]);
            }
            else
            {
                static const NoteMode modes[] = {NoteMode::walk,    NoteMode::scaleUp, NoteMode::scaleUpDown,
                                                 NoteMode::arpUp,   NoteMode::arpUpDown, NoteMode::random,
                                                 NoteMode::scale3s, NoteMode::scale4s, NoteMode::arp4ths,
                                                 NoteMode::arp5ths};
                NoteMode m = r.mode;
                while (m == r.mode)
                    m = modes[std::rand() % (sizeof(modes) / sizeof(modes[0]))];
                snprintf(what, sizeof(what), "mode %s", noteModeName(m));
                e.setMode(ch, m);
            }
            break;
        case 3: // harmony: the chord
        {
            static const ChordType chords[] = {ChordType::single, ChordType::triad, ChordType::seventh};
            ChordType t = x.chord;
            while (t == x.chord)
                t = chords[std::rand() % 3];
            x.chord = t;
            snprintf(what, sizeof(what), "chord %s", chordTypeName(t));
            e.setExpression(ch, x);
            break;
        }
        case 4: // register: octave
        {
            const int d = std::rand() % 2 ? 1 : -1;
            int o = x.octave + d;
            o = o < 1 ? 2 : (o > 7 ? 6 : o);
            snprintf(what, sizeof(what), "octave %d>%d", x.octave, o);
            x.octave = static_cast<uint8_t>(o);
            e.setExpression(ch, x);
            break;
        }
        default: // groove: swing or ghosts
            if (std::rand() % 2)
            {
                x.swing = x.swing ? 0 : 4;
                snprintf(what, sizeof(what), x.swing ? "swung" : "straight");
            }
            else
            {
                x.ghostPulses = static_cast<uint8_t>(x.ghostPulses ? 0 : 3);
                snprintf(what, sizeof(what), x.ghostPulses ? "ghost notes" : "no ghosts");
            }
            e.setExpression(ch, x);
    }
    return who + " " + what;
}
} // namespace

// Mutate scenes: A what's playing; B, C and D one meaningful change each,
// from A (clones) or from the scene before (generations), worked out on a
// scratch engine so nothing playing changes.
void Ui::mutateScenes(bool generations)
{
    static bool seeded = false;
    if (!seeded)
    {
        std::srand(static_cast<unsigned>(now ^ 0x5eed));
        seeded = true;
    }
    uint8_t base[kSetFileSize], img[kSetFileSize];
    const size_t len = serializeSet(E(), 0, base, sizeof(base));
    // Each variant plays with the sounds and mix playing now.
    const std::string sound = soundText();
    for (int k = 0; k < library::kScenes; k++)
        library::setScenePocket(k, sound);
    if (!len || !library::setScene(0, base, len))
    {
        say("Couldn't mutate");
        return;
    }
    Engine& s = library::scratch();
    std::string said = "A as now";
    size_t from = len;
    uint8_t prev[kSetFileSize];
    memcpy(prev, base, len);
    for (int k = 1; k < library::kScenes; k++)
    {
        if (!deserializeSet(s, generations ? prev : base, generations ? from : len))
            break;
        const std::string what = mutateOnce(s);
        const size_t n = serializeSet(s, 0, img, sizeof(img));
        library::setScene(k, img, n);
        if (generations)
        {
            memcpy(prev, img, n);
            from = n;
        }
        said += std::string("; ") + static_cast<char>('A' + k) + ": " + what;
    }
    say(said);
}

uint8_t Ui::scopeMask() const
{
    if (sceneScope == 0)
        return 0xFF;
    uint8_t m = 0;
    for (int ch = 0; ch < kChannels; ch++)
        if (sceneScope == 5 ? (roles[ch] == 1 || roles[ch] == 3) : roles[ch] == sceneScope)
            m = static_cast<uint8_t>(m | (1 << ch));
    return m;
}

// Select + B: the scope's channels muted, or unmuted if they all are, at the
// launch point. With Bed + Melody: Drop (the groove alone) and back.
void Ui::muteScope()
{
    const uint8_t m = scopeMask();
    if (m == 0)
    {
        say(std::string("No channel is ") + kScopeNames[sceneScope] + ": give channels a Role (Settings)");
        return;
    }
    auto isMuted = [&](int ch) { return stacking ? mutedShown(ch) : E().getLiveExpression(ch).muted; };
    const char* when = stacking ? " (stacked)" : P().isPlaying() ? " at the launch point" : "";
    // No role picked, and a role an earlier Select + B took out is still
    // out: that role back in.
    if (sceneScope == 0 && scopeOut)
    {
        bool out = false;
        for (int ch = 0; ch < kChannels; ch++)
            out = out || ((scopeOut >> ch) & 1 && isMuted(ch));
        if (out)
        {
            for (int ch = 0; ch < kChannels; ch++)
                if ((scopeOut >> ch) & 1)
                    setMute(ch, false, true);
            say(std::string(kScopeNames[scopeOutName]) + " back in" + when);
            scopeOut = 0;
            return;
        }
        scopeOut = 0;
    }
    bool allMuted = true;
    for (int ch = 0; ch < kChannels; ch++)
        if ((m >> ch) & 1 && !isMuted(ch))
            allMuted = false;
    for (int ch = 0; ch < kChannels; ch++)
        if ((m >> ch) & 1)
            setMute(ch, !allMuted, true);
    if (!allMuted && sceneScope != 0)
    {
        scopeOut = m;
        scopeOutName = sceneScope;
    }
    else if (allMuted)
        scopeOut = static_cast<uint8_t>(scopeOut & ~m);
    say(std::string(kScopeNames[sceneScope]) + (allMuted ? " back in" : " out") + when);
}

// A + B on the Role row: the channel set up for its role (its rhythm at the
// launch point). Its sound changes too, if no other channel plays its part.
void Ui::setUpRole(int ch)
{
    const int r = roles[ch];
    if (r == 0)
    {
        say("Pick a role first (Bed, Bass, Melody, Drums), then A + B");
        return;
    }
    Expression x = E().getExpression(ch);
    Rhythm rh = E().getRhythm(ch);
    const Key key = E().getGlobalKey();
    const char* sound = nullptr;
    x.enabled = true;
    x.chordChance = 100;
    x.chordSpread = 0;
    x.voiceLead = false;
    x.transpose = 0;
    x.probability = 100;
    for (Mod& m : x.mod)
        m = Mod();
    rh.rotation = 0;
    rh.forceOn = rh.forceOff = 0;
    switch (r)
    {
        case 1: // bed: slow, held, voice-led chords
            rh.mode = NoteMode::walk;
            rh.division = Division::d1_4;
            rh.steps = 8;
            rh.pulses = 2;
            x.chord = ChordType::seventh;
            x.voiceLead = true;
            x.chordSpread = 1;
            x.gate = kGateLegato;
            x.octave = 4;
            x.range = 1;
            x.velocity = 80;
            sound = "Warm Pad";
            break;
        case 2: // bass: roots and fifths, low, an eighth-note groove
        {
            rh.mode = NoteMode::seq;
            rh.division = Division::d1_8;
            rh.steps = 16;
            rh.pulses = 5;
            const uint8_t root = static_cast<uint8_t>(36 + key.root);
            const uint8_t notes[4] = {root, root, static_cast<uint8_t>(root + 7), root};
            E().setRhythm(ch, rh);
            E().setNotes(ch, notes, 4);
            rh = E().getRhythm(ch);
            x.chord = ChordType::single;
            x.gate = 60;
            x.velocity = 100;
            sound = "Saw Bass";
            // Resting under the kick (or the first drum channel), so the two
            // make one line.
            for (int other = 0; other < kChannels && !x.avoid; other++)
            {
                const char* nm = soundName(other);
                if (other != ch && roles[other] == 4 && nm && strstr(nm, "Kick"))
                    x.avoid = static_cast<uint8_t>(other + 1);
            }
            for (int other = 0; other < kChannels && !x.avoid; other++)
                if (other != ch && roles[other] == 4)
                    x.avoid = static_cast<uint8_t>(other + 1);
            break;
        }
        case 3: // melody: a walking line up high, accented, not every note
        {
            rh.mode = NoteMode::walk;
            rh.division = Division::d1_16;
            rh.steps = 16;
            rh.pulses = 7;
            x.chord = ChordType::single;
            x.gate = 50;
            x.octave = 5;
            x.range = 2;
            x.velocity = 95;
            x.probability = 85;
            Mod& accent = x.mod[0];
            accent.dest = ModDest::velocity;
            accent.shape = ModShape::euclidAccent;
            accent.amount = 35;
            accent.steps = 16;
            accent.pulses = 4;
            sound = "E-Piano";
            break;
        }
        default: // drums: a fixed-pitch drum, four on the floor to start
        {
            rh.mode = NoteMode::seq;
            rh.division = Division::d1_16;
            rh.steps = 16;
            rh.pulses = 4;
            const uint8_t notes[1] = {60};
            E().setRhythm(ch, rh);
            E().setNotes(ch, notes, 1);
            rh = E().getRhythm(ch);
            x.chord = ChordType::single;
            x.gate = 20;
            x.velocity = 110;
            const char* name = soundName(ch);
            static const char* const drums[] = {"Kick", "Snare", "Clap", "Closed Hat", "Open Hat", "Tom", "Rim"};
            sound = "Kick";
            for (const char* d : drums)
                if (name && (strstr(d, name) || strstr(name, d)))
                    sound = d;
            if (name && strcmp(name, "Hat") == 0)
                sound = "Closed Hat";
            break;
        }
    }
    E().setRhythm(ch, rh);
    E().setExpression(ch, x);

    // Its sound, if its part is its own.
    const int part = x.midiChannel - 1;
    bool shared = false;
    for (int other = 0; other < kChannels; other++)
        if (other != ch && E().getExpression(other).enabled && E().getExpression(other).midiChannel == x.midiChannel &&
            E().getExpression(other).output != ChannelOutput::sampler)
            shared = true;
    const int preset = sound ? synth::presetByName(sound) : -1;
    const bool setSound = x.output != ChannelOutput::sampler && !shared && preset >= 0;
    if (setSound)
    {
        // Its place in the depth (DeSantis's foreground, middle ground and
        // background): a melody near, bright and dry-ish; a bed far, dark
        // and wet; bass and drums dry and steady.
        P().lock();
        P().sound().setPartPreset(part, P().sound().firstSynth() + preset);
        Sound::Mix& m = P().sound().mix(part);
        m.pan = 0;
        m.resonance = 0;
        switch (r)
        {
            case 1: m.volume = 85; m.cutoff = 80; m.reverb = 75; m.delay = 10; break;
            case 2: m.volume = 100; m.cutoff = 110; m.reverb = 0; m.delay = 0; break;
            case 3: m.volume = 110; m.cutoff = 127; m.reverb = 25; m.delay = 30; break;
            default: m.volume = 100; m.cutoff = 127; m.reverb = 10; m.delay = 0; break;
        }
        P().sound().mixEdited(part);
        P().unlock();
    }
    say(std::string("Channel ") + std::to_string(ch + 1) + " set up as " + kRoleNames[r] +
        (setSound ? std::string(" (") + sound + ", its mix)" : shared ? " (its part is shared: sound and mix kept)" : "") +
        (r == 2 && x.avoid ? std::string(", avoiding channel ") + std::to_string(x.avoid) : "") +
        (P().isPlaying() ? ", the rhythm at the launch point" : ""));
}

const std::vector<int>& allMoveFields(); // the fields a move keeps (Moves, below)
bool isBlobField(int f);

// Stack: L2 held. Immediate edits go off, so every edit waits in the
// engine's staged layer; mutes and progressions wait here. Let go and all
// of it is committed together, to land on the next launch point.
void Ui::stackBegin()
{
    stacking = true;
    stackUsed = false;
    stackActions.clear();
    stackReturns.clear();
    for (int8_t& m : stackMute)
        m = -1;
    stackProgStart = -1;
    stackProgTrimmed = stackProgOff = false;
    stackLanding.clear();
    stackPend.clear();
    for (int ch = 0; ch < kChannels; ch++)
    {
        stackBefore[ch].assign(kMoveFieldIds, 0);
        stackBlobs[ch].assign(kMoveFieldIds, std::string());
        for (int f : allMoveFields())
            if (isBlobField(f))
                stackBlobs[ch][f] = moveBlob(ch, f);
            else
                stackBefore[ch][f] = moveField(ch, f);
    }
    const Key k = E().getGlobalKey();
    stackRoot = k.root;
    stackScale = k.scale;
    E().setImmediate(false);
}

void Ui::stackEnd()
{
    // Kept as a move (its changes, before they're committed), while the
    // mutes still show.
    recordStack();
    stacking = false;
    E().setImmediate(true);
    bool mutes = false;
    for (int8_t m : stackMute)
        mutes = mutes || m >= 0;
    if (!E().hasAnyStagedChange() && stackActions.empty() && !mutes && stackPend.empty())
    {
        // Nothing stacked: a tap, so the previous page (as L2 always did).
        if (!stackUsed && !held[static_cast<int>(Button::a)])
        {
            page = (page + kPages - 1) % kPages;
            snapModRow();
        }
        return;
    }
    stacking = true; // for the summary's mutes
    const std::string what = stackSummary();
    stacking = false;
    // The Pocket's settings held back: they land with the rest.
    for (const auto& e : stackPend)
    {
        const int ch = e.second.first, f = e.first.second, v = e.second.second;
        stackLanding.push_back([this, ch, f, v] { setMoveField(ch, f, v); });
    }
    stackPend.clear();
    // When it lands: the moves in it come back their bars after that.
    if (P().isPlaying())
    {
        const uint32_t span = launchToMicroSteps(E().getLaunch());
        const uint32_t landAt = (P().playPosition() / span + 1) * span;
        for (MoveReturn& r : stackReturns)
        {
            r.landAt = landAt;
            r.dueAt = landAt + r.bars * 768u;
            returns.push_back(r);
        }
    }
    stackReturns.clear();
    // All under the audio lock, so no launch point falls between them.
    P().lock();
    E().commitAll();
    for (int ch = 0; ch < kChannels; ch++)
        if (stackMute[ch] >= 0)
            E().setMutedAtLaunch(ch, stackMute[ch] != 0);
    auto actions = std::move(stackActions);
    stackActions.clear();
    for (auto& a : actions)
        a.second();
    P().unlock();
    // A move's sounds, mixer and synth changes: on the same launch point.
    const uint32_t at = nextLaunch();
    for (auto& f : stackLanding)
        landAt(at, std::move(f));
    stackLanding.clear();
    for (int8_t& m : stackMute)
        m = -1;
    say((P().isPlaying() ? "Stack lands at the launch point: " : "Stack: ") + what);
}

bool Ui::stackDefer(const std::string& what, std::function<void()> f)
{
    if (!stacking)
        return false;
    stackActions.emplace_back(what, std::move(f));
    say("Stacked: " + what);
    return true;
}

bool Ui::stackRefuses()
{
    if (!stacking)
        return false;
    say("Scenes, sets and projects launch on their own: let go of L2 first");
    return true;
}

bool Ui::mutedShown(int ch) const
{
    return stacking && stackMute[ch] >= 0 ? stackMute[ch] != 0 : E().getExpression(ch).muted;
}

void Ui::setMute(int ch, bool muted, bool atLaunch)
{
    if (stacking)
    {
        // Back to how it is: out of the stack.
        stackMute[ch] = muted == E().getExpression(ch).muted ? -1 : (muted ? 1 : 0);
        return;
    }
    if (atLaunch)
        E().setMutedAtLaunch(ch, muted);
    else
        E().setMuted(ch, muted);
}

bool Ui::inStack(int ch) const
{
    return stacking && (stackMute[ch] >= 0 || E().hasStagedChange(ch));
}

// What's stacked: "ch 1 3  +  key D Dorian  +  mute 2  +  progression".
std::string Ui::stackSummary() const
{
    std::string s, chans, mutes, unmutes;
    bool fx = false, strips[Sound::kStrips] = {};
    for (const auto& e : stackPend)
        if (e.first.first < 0)
            fx = true;
        else if (e.first.first < Sound::kStrips)
            strips[e.first.first] = true;
    for (int ch = 0; ch < kChannels; ch++)
    {
        const std::string n = " " + std::to_string(ch + 1);
        if (E().hasStagedChange(ch) || strips[stripOf(ch)])
            chans += n;
        if (stackMute[ch] == 1)
            mutes += n;
        else if (stackMute[ch] == 0)
            unmutes += n;
    }
    auto add = [&](const std::string& t) { s += (s.empty() ? "" : "  +  ") + t; };
    if (!chans.empty())
        add("ch" + chans);
    if (E().hasStagedGlobalKey())
    {
        const Key k = E().getGlobalKey();
        add(std::string("key ") + rootName(k.root) + " " + scaleName(k.scale));
    }
    if (!mutes.empty())
        add("mute" + mutes);
    if (!unmutes.empty())
        add("unmute" + unmutes);
    for (const auto& a : stackActions)
        add(a.first);
    if (fx)
        add("effects");
    return s;
}



//------------------------------------------------------------------------------
// Moves

// What a move can change: a channel's settings, by name (as saved).
enum MoveFieldId
{
    mfSteps, mfPulses, mfRotation, mfDivision, mfMode, mfOrder, mfOn, mfVelocity, mfGate, mfChance, mfOctave,
    mfRange, mfTranspose, mfChord, mfChordChance, mfSpread, mfVoiceLead, mfSwing, mfLayBack, mfGhosts, mfMute,
    // The channel's strip and sound (the Pocket's: they land on the launch
    // point with the rest), its Mono sample, then its modulators and lanes,
    // kept whole.
    mfVolume = kMoveFields, mfPan, mfCutoff, mfReso, mfReverb, mfDelay, mfClouds, mfSound, mfSample,
    mfModA, mfModD = mfModA + 3, mfShift, mfLane0, mfLaneLast = mfLane0 + kLaneKinds - 1,
    mfSynth = 64,  // + a synth setting (synth::Param), the patch's
    mfFx = 128,    // + one of the effects' (kFxFields)
};

// The effects, as a move keeps them: amounts as changes, choices as values.
struct FxField
{
    const char* name; // as saved
    const char* shown;
    int Sound::Fx::*m;
    bool rel;
    int lo, hi;
};
const FxField kFxFields[] = {
    {"reverbsize", "reverb size", &Sound::Fx::reverbSize, true, 0, 127},
    {"reverbdamp", "reverb damp", &Sound::Fx::reverbDamp, true, 0, 127},
    {"reverblevel", "reverb level", &Sound::Fx::reverbLevel, true, 0, 127},
    {"delaytime", "delay time", &Sound::Fx::delayTime, false, 0, Delay::kTimes - 1},
    {"feedback", "delay feedback", &Sound::Fx::delayFeedback, true, 0, 127},
    {"pingpong", "ping-pong", &Sound::Fx::delayPingPong, false, 0, 1},
    {"delaylevel", "delay level", &Sound::Fx::delayLevel, true, 0, 127},
    {"master", "master", &Sound::Fx::master, true, 0, 127},
    {"cloudsmode", "Haze mode", &Sound::Fx::cloudsMode, false, 0, mi::kCloudsModes - 1},
    {"cloudsposition", "Haze position", &Sound::Fx::cloudsPosition, true, 0, 127},
    {"cloudssize", "Haze size", &Sound::Fx::cloudsSize, true, 0, 127},
    {"cloudspitch", "Haze pitch", &Sound::Fx::cloudsPitch, true, -24, 24},
    {"cloudsdensity", "Haze density", &Sound::Fx::cloudsDensity, true, 0, 127},
    {"cloudstexture", "Haze texture", &Sound::Fx::cloudsTexture, true, 0, 127},
    {"cloudsfeedback", "Haze feedback", &Sound::Fx::cloudsFeedback, true, 0, 127},
    {"cloudsspread", "Haze spread", &Sound::Fx::cloudsSpread, true, 0, 127},
    {"cloudsreverb", "Haze reverb", &Sound::Fx::cloudsReverb, true, 0, 127},
    {"cloudsfreeze", "Haze freeze", &Sound::Fx::cloudsFreeze, false, 0, 1},
    {"cloudslevel", "Haze level", &Sound::Fx::cloudsLevel, true, 0, 127},
    {"cloudspitchfrom", "Haze pitch from", &Sound::Fx::cloudsPitchFrom, false, 0, kChannels},
};
constexpr int kFxFieldCount = sizeof(kFxFields) / sizeof(kFxFields[0]);
static_assert(mfLaneLast < mfSynth && mfSynth + synth::kParamCount <= mfFx && mfFx + kFxFieldCount <= kMoveFieldIds,
              "move field ids overlap");
constexpr int16_t kNoValue = INT16_MIN; // a synth setting on a strip that isn't the synth's

bool isFxField(int f) { return f >= mfFx && f < mfFx + kFxFieldCount; }
bool isSynthField(int f) { return f >= mfSynth && f < mfSynth + synth::kParamCount; }
bool isBlobField(int f) { return f == mfSound || (f >= mfModA && f <= mfLaneLast); }
// The Pocket's, not the engine's: they wait for the launch point here.
bool isPocketField(int f) { return (f >= mfVolume && f <= mfSound) || isSynthField(f) || isFxField(f); }
bool fieldExists(int f) { return f < mfSynth ? f <= mfLaneLast : isSynthField(f) || isFxField(f); }

// Every field id a stack is compared on, in the order a move applies them
// (a sound before its patch's settings).
const std::vector<int>& allMoveFields()
{
    static std::vector<int> all;
    if (all.empty())
        for (int f = 0; f < kMoveFieldIds; f++)
            if (fieldExists(f))
                all.push_back(f);
    return all;
}

struct MixField
{
    const char* name;
    int Sound::Mix::*m;
    int lo, hi;
};
const MixField kMixFields[] = {
    {"volume", &Sound::Mix::volume, 0, 127},   {"pan", &Sound::Mix::pan, -64, 63},
    {"cutoff", &Sound::Mix::cutoff, 0, 127},   {"reso", &Sound::Mix::resonance, 0, 127},
    {"reverb", &Sound::Mix::reverb, 0, 127},   {"delay", &Sound::Mix::delay, 0, 127},
    {"clouds", &Sound::Mix::clouds, 0, 127},
};

int Ui::stackValue(int ch, int f, int live) const
{
    if (!stacking || stackPend.empty())
        return live;
    const auto it = stackPend.find({isFxField(f) ? -1 : stripOf(ch), f});
    return it == stackPend.end() ? live : it->second.second;
}

bool Ui::stackSet(int ch, int f, int v)
{
    // Only the effects wait: sounds, the mixer and the Synth page change at
    // once while L2 is held, so you hear what you pick.
    if (!stacking || !isFxField(f))
        return false;
    stackUsed = true;
    stackPend[{isFxField(f) ? -1 : stripOf(ch), f}] = {ch, v};
    return true;
}

namespace
{
int fxRowField(int Sound::Fx::*m)
{
    for (int i = 0; i < kFxFieldCount; i++)
        if (kFxFields[i].m == m)
            return mfFx + i;
    return -1;
}

int mixRowField(int Sound::Mix::*m)
{
    for (int i = 0; i < static_cast<int>(sizeof(kMixFields) / sizeof(kMixFields[0])); i++)
        if (kMixFields[i].m == m)
            return mfVolume + i;
    return -1;
}

int synthRowField(int param) { return mfSynth + param; }
} // namespace

const char* const kBlobNames[] = {"sound", "sample", "modA", "modB", "modC", "modD", "shift",
                                  "lanemode", "lanediv", "laneorder", "lanechord", "lanesample", "lanepulses", "lanegrace",
                                  "lanetranspose"};
static_assert(sizeof(kBlobNames) / sizeof(kBlobNames[0]) == mfLaneLast - mfSound + 1, "a name for each");
struct MoveFieldInfo
{
    const char* name; // as saved, and shown
    bool rel;         // an amount (kept as a change) or a choice (a value)
    int lo, hi;
};
const MoveFieldInfo kMoveFieldInfo[kMoveFields] = {
    {"steps", true, 1, kMaxSteps},
    {"pulses", true, 0, kMaxSteps},
    {"rotate", true, 0, kMaxSteps - 1},
    {"division", false, 0, static_cast<int>(Division::count) - 1},
    {"mode", false, 0, static_cast<int>(NoteMode::count) - 1},
    {"order", false, 0, static_cast<int>(NoteDirection::count) - 1},
    {"on", false, 0, 1},
    {"velocity", true, 1, 127},
    {"gate", true, 1, kGateLegato},
    {"chance", true, 0, 100},
    {"octave", true, 0, 8},
    {"range", true, 1, 4},
    {"transpose", true, -kMaxTranspose, kMaxTranspose},
    {"chord", false, 0, static_cast<int>(ChordType::count) - 1},
    {"chord%", true, 0, 100},
    {"spread", true, 0, kSpreadCount - 1},
    {"voicelead", false, 0, 1},
    {"swing", true, 0, 7},
    {"layback", true, 0, 7},
    {"ghosts", true, 0, 31},
    {"mute", false, 0, 1},
};

std::string fieldName(int f)
{
    if (f < kMoveFields)
        return kMoveFieldInfo[f].name;
    if (f < mfSound)
        return kMixFields[f - mfVolume].name;
    if (f <= mfLaneLast)
        return kBlobNames[f - mfSound];
    if (isSynthField(f))
        return "synth" + std::to_string(f - mfSynth);
    return kFxFields[f - mfFx].name;
}

int fieldByName(const std::string& n)
{
    for (int f : allMoveFields())
        if (fieldName(f) == n)
            return f;
    return -1;
}

bool fieldRel(int f)
{
    if (f < kMoveFields)
        return kMoveFieldInfo[f].rel;
    if (f < mfSound)
        return true; // the strip's amounts
    if (isFxField(f))
        return kFxFields[f - mfFx].rel;
    return false; // a sound, a sample, a modulator or lane, a synth setting: as they were
}

int fieldClamp(int f, int v)
{
    int lo = 0, hi = 0;
    if (f < kMoveFields)
        lo = kMoveFieldInfo[f].lo, hi = kMoveFieldInfo[f].hi;
    else if (f < mfSound)
        lo = kMixFields[f - mfVolume].lo, hi = kMixFields[f - mfVolume].hi;
    else if (f == mfSample)
        lo = 0, hi = kSampleInstruments - 1;
    else if (isSynthField(f))
    {
        const synth::ParamInfo& info = synth::paramInfo(f - mfSynth);
        lo = info.lo, hi = info.hi;
    }
    else if (isFxField(f))
        lo = kFxFields[f - mfFx].lo, hi = kFxFields[f - mfFx].hi;
    return v < lo ? lo : (v > hi ? hi : v);
}

std::string toHex(const std::string& b)
{
    static const char* const d = "0123456789abcdef";
    std::string h;
    for (unsigned char c : b)
    {
        h += d[c >> 4];
        h += d[c & 15];
    }
    return h;
}

bool fromHex(const std::string& h, std::string& b)
{
    if (h.size() % 2)
        return false;
    b.clear();
    for (size_t i = 0; i < h.size(); i += 2)
    {
        int v = 0;
        for (size_t k = i; k < i + 2; k++)
        {
            const char c = h[k];
            const int n = c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1);
            if (n < 0)
                return false;
            v = v * 16 + n;
        }
        b += static_cast<char>(v);
    }
    return true;
}

// A kept-whole field's size (0: a name, any length).
size_t blobSize(int f)
{
    if (f >= mfModA && f <= mfModD)
        return sizeof(Mod);
    if (f == mfShift)
        return sizeof(Shift);
    if (f >= mfLane0 && f <= mfLaneLast)
        return sizeof(Lane);
    return 0;
}

int Ui::moveField(int ch, int f) const
{
    if (f >= kMoveFields)
    {
        Sound& snd = P().sound();
        if (isFxField(f))
            return stackValue(ch, f, snd.fx().*kFxFields[f - mfFx].m);
        if (f < mfSound)
            return stackValue(ch, f, snd.mix(stripOf(ch)).*kMixFields[f - mfVolume].m);
        if (f == mfSample)
            return E().getExpression(ch).instrument;
        if (isSynthField(f))
        {
            const synth::Patch* patch = snd.stripPatch(stripOf(ch));
            return patch ? stackValue(ch, f, patch->v[f - mfSynth]) : kNoValue;
        }
        return 0; // kept whole: moveBlob
    }
    const Rhythm r = E().getRhythm(ch);
    const Expression x = E().getExpression(ch);
    switch (f)
    {
        case mfSteps: return r.steps;
        case mfPulses: return r.pulses;
        case mfRotation: return r.rotation;
        case mfDivision: return static_cast<int>(r.division);
        case mfMode: return static_cast<int>(r.mode);
        case mfOrder: return static_cast<int>(r.direction);
        case mfOn: return x.enabled ? 1 : 0;
        case mfVelocity: return x.velocity;
        case mfGate: return x.gate;
        case mfChance: return x.probability;
        case mfOctave: return x.octave;
        case mfRange: return x.range;
        case mfTranspose: return x.transpose;
        case mfChord: return static_cast<int>(x.chord);
        case mfChordChance: return x.chordChance;
        case mfSpread: return x.chordSpread;
        case mfVoiceLead: return x.voiceLead ? 1 : 0;
        case mfSwing: return x.swing;
        case mfLayBack: return x.layBack;
        case mfGhosts: return x.ghostPulses;
        case mfMute: return mutedShown(ch) ? 1 : 0;
        default: return 0;
    }
}

void Ui::setMoveField(int ch, int f, int v)
{
    if (f >= kMoveFields)
    {
        if (v == kNoValue)
            return;
        v = fieldClamp(f, v);
        if (f == mfSample)
        {
            Expression x = E().getExpression(ch);
            x.instrument = static_cast<uint8_t>(v);
            E().setExpression(ch, x);
            return;
        }
        P().lock();
        Sound& snd = P().sound();
        const int s = stripOf(ch);
        if (isFxField(f))
            snd.fx().*kFxFields[f - mfFx].m = v;
        else if (f < mfSound)
        {
            snd.mix(s).*kMixFields[f - mfVolume].m = v;
            snd.mixEdited(s);
        }
        else if (synth::Patch* patch = isSynthField(f) ? snd.stripPatch(s) : nullptr)
        {
            const int k = f - mfSynth;
            if (k == synth::kEngine && patch->v[k] != v)
                snd.stopPatch(s);
            patch->v[k] = static_cast<int16_t>(v);
        }
        P().unlock();
        return;
    }
    const MoveFieldInfo& in = kMoveFieldInfo[f];
    v = v < in.lo ? in.lo : (v > in.hi ? in.hi : v);
    const Rhythm r = E().getRhythm(ch);
    switch (f)
    {
        case mfSteps: E().setSteps(ch, static_cast<uint8_t>(v)); return;
        case mfPulses: E().setPulses(ch, static_cast<uint8_t>(v > r.steps ? r.steps : v)); return;
        case mfRotation: E().setRotation(ch, static_cast<uint8_t>(r.steps ? v % r.steps : 0)); return;
        case mfDivision: E().setDivision(ch, static_cast<Division>(v)); return;
        case mfMode: E().setMode(ch, static_cast<NoteMode>(v)); return;
        case mfOrder: E().setDirection(ch, static_cast<NoteDirection>(v)); return;
        case mfOn: E().setEnabled(ch, v != 0); return;
        case mfMute: setMute(ch, v != 0, true); return;
        default: break;
    }
    Expression x = E().getExpression(ch);
    switch (f)
    {
        case mfVelocity: x.velocity = static_cast<uint8_t>(v); break;
        case mfGate: x.gate = static_cast<uint8_t>(v); break;
        case mfChance: x.probability = static_cast<uint8_t>(v); break;
        case mfOctave: x.octave = static_cast<uint8_t>(v); break;
        case mfRange: x.range = static_cast<uint8_t>(v); break;
        case mfTranspose: x.transpose = static_cast<int8_t>(v); break;
        case mfChord: x.chord = static_cast<ChordType>(v); break;
        case mfChordChance: x.chordChance = static_cast<uint8_t>(v); break;
        case mfSpread: x.chordSpread = static_cast<uint8_t>(v); break;
        case mfVoiceLead: x.voiceLead = v != 0; break;
        case mfSwing: x.swing = static_cast<uint8_t>(v); break;
        case mfLayBack: x.layBack = static_cast<uint8_t>(v); break;
        case mfGhosts: x.ghostPulses = static_cast<uint8_t>(v); break;
        default: return;
    }
    E().setExpression(ch, x);
}

std::string Ui::moveBlob(int ch, int f) const
{
    const Expression x = E().getExpression(ch);
    if (f == mfSound)
        return x.output == ChannelOutput::sampler ? std::string()
                                                  : P().sound().presetName(P().sound().partPreset(stripOf(ch)));
    if (f >= mfModA && f <= mfModD)
        return std::string(reinterpret_cast<const char*>(&x.mod[f - mfModA]), sizeof(Mod));
    if (f == mfShift)
        return std::string(reinterpret_cast<const char*>(&x.shift), sizeof(Shift));
    if (f >= mfLane0 && f <= mfLaneLast)
        return std::string(reinterpret_cast<const char*>(&x.lanes[f - mfLane0]), sizeof(Lane));
    return std::string();
}

void Ui::setMoveBlob(int ch, int f, const std::string& b)
{
    Expression x = E().getExpression(ch);
    if (f == mfSound)
    {
        // By name, so the same sound whatever SoundFont is loaded.
        if (x.output == ChannelOutput::sampler || b.empty())
            return;
        Sound& snd = P().sound();
        const int s = stripOf(ch);
        const std::string named = synth::currentName(b);
        for (int i = 0; i < snd.presetCount(); i++)
            if (named == snd.presetName(i))
            {
                if (snd.partPreset(s) != i)
                {
                    P().lock();
                    snd.setPartPreset(s, i);
                    P().unlock();
                }
                return;
            }
        return;
    }
    if (b.size() != blobSize(f) || !blobSize(f))
        return;
    if (f >= mfModA && f <= mfModD)
        memcpy(&x.mod[f - mfModA], b.data(), b.size());
    else if (f == mfShift)
        memcpy(&x.shift, b.data(), b.size());
    else
        memcpy(&x.lanes[f - mfLane0], b.data(), b.size());
    E().setExpression(ch, x);
}

// "Melody chord Dyad 3rd", "Bed out", "ch 2 pulses +2".
std::string Ui::moveItem(const MoveChange& m) const
{
    std::string who = m.role ? kRoleNames[m.role] : "ch " + std::to_string(m.ch + 1);
    if (m.field >= kMoveFields)
    {
        const int f = m.field;
        char v[64];
        if (isFxField(f))
        {
            if (fieldRel(f))
                snprintf(v, sizeof(v), "%s %+d", kFxFields[f - mfFx].shown, m.value);
            else if (f == mfFx + 8)
                snprintf(v, sizeof(v), "Haze %s", mi::cloudsModeName(m.value));
            else
                snprintf(v, sizeof(v), "%s %d", kFxFields[f - mfFx].shown, m.value);
            return v;
        }
        if (f < mfSound)
            snprintf(v, sizeof(v), "%s %+d", kMixFields[f - mfVolume].name, m.value);
        else if (f == mfSound)
            snprintf(v, sizeof(v), "sound %s", m.blob.c_str());
        else if (f == mfSample)
            snprintf(v, sizeof(v), "sample %s", P().sound().presetName(P().sound().monoSound(m.value)));
        else if (f >= mfModA && f <= mfModD)
            snprintf(v, sizeof(v), "mod %c", 'A' + (f - mfModA));
        else if (f >= mfShift && f <= mfLaneLast)
            snprintf(v, sizeof(v), "%s lane", kLaneNames[f - mfShift]);
        else
        {
            char val[24];
            synth::formatParam(f - mfSynth, m.value, val, sizeof(val));
            snprintf(v, sizeof(v), "%s %s", synth::paramInfo(f - mfSynth).label, val);
        }
        return who + " " + v;
    }
    const MoveFieldInfo& in = kMoveFieldInfo[m.field];
    char v[48];
    if (m.field == mfMute)
        return who + (m.value ? " out" : " in");
    if (m.field == mfOn)
        return who + (m.value ? " on" : " off");
    if (in.rel)
        snprintf(v, sizeof(v), "%s %+d", in.name, m.value);
    else if (m.field == mfChord)
        snprintf(v, sizeof(v), "%s", chordTypeName(static_cast<ChordType>(m.value)));
    else if (m.field == mfMode)
        snprintf(v, sizeof(v), "%s", noteModeName(static_cast<NoteMode>(m.value)));
    else if (m.field == mfDivision)
        snprintf(v, sizeof(v), "%s", divisionName(static_cast<Division>(m.value)));
    else if (m.field == mfOrder)
        snprintf(v, sizeof(v), "order %s", laneValueName(LaneKind::order, static_cast<int8_t>(m.value)));
    else if (m.field == mfVoiceLead)
        snprintf(v, sizeof(v), "voice lead %s", m.value ? "on" : "off");
    else
        snprintf(v, sizeof(v), "%s %d", in.name, m.value);
    return who + " " + v;
}

std::vector<std::string> Ui::moveSummary(int slot) const
{
    std::vector<std::string> out;
    const Move& m = moves[slot & 3];
    for (const MoveChange& c : m.changes)
        out.push_back(moveItem(c));
    if (m.keyShift || m.keyScale >= 0)
    {
        static const char* const steps[] = {"", "a half step", "a step", "a minor 3rd", "a 3rd", "a 4th", "a tritone"};
        std::string k = "key";
        if (m.keyShift)
            k += std::string(m.keyShift > 0 ? " up " : " down ") + steps[m.keyShift > 0 ? m.keyShift : -m.keyShift];
        if (m.keyScale >= 0)
            k += std::string(" ") + scaleName(static_cast<uint8_t>(m.keyScale));
        out.push_back(k);
    }
    if (m.progStart >= 0)
        out.push_back(isOneShot(m.progStart) ? "key change" : "progression");
    if (m.progOff)
        out.push_back("progression off");
    return out;
}

// The stack, as a move (when it's launched): each channel's settings
// against how they were when L2 went down.
void Ui::recordStack()
{
    Move m;
    std::vector<MoveChange> byCh;
    for (int ch = 0; ch < kChannels; ch++)
    {
        if (stackBefore[ch].size() != kMoveFieldIds)
            return; // no stack began
        const bool newSound = stackBlobs[ch][mfSound] != moveBlob(ch, mfSound);
        const synth::Patch* patch = P().sound().stripPatch(stripOf(ch));
        const int preset = P().sound().stripSynthPreset(stripOf(ch));
        for (int f : allMoveFields())
        {
            if (isFxField(f) && ch > 0)
                continue; // the effects: once
            MoveChange c;
            c.ch = static_cast<uint8_t>(ch);
            c.field = static_cast<uint8_t>(f);
            c.global = isFxField(f);
            if (isBlobField(f))
            {
                c.blob = moveBlob(ch, f);
                if (c.blob == stackBlobs[ch][f])
                    continue;
                byCh.push_back(c);
                continue;
            }
            const int before = stackBefore[ch][f], after = moveField(ch, f);
            if (before == after || after == kNoValue)
                continue;
            // A new sound brings its preset's settings: only those changed from it.
            if (isSynthField(f) && newSound && patch && preset >= 0 &&
                synth::preset(preset).v[f - mfSynth] == after)
                continue;
            c.rel = fieldRel(f) && before != kNoValue;
            c.value = static_cast<int16_t>(c.rel ? after - before : after);
            byCh.push_back(c);
        }
    }
    // By role, where every channel of the role that changed did the same;
    // else by channel. The effects are no channel's.
    for (const MoveChange& c : byCh)
    {
        if (c.global)
        {
            MoveChange g = c;
            g.ch = 0;
            m.changes.push_back(g);
            continue;
        }
        const int role = roles[c.ch];
        bool same = role != 0;
        for (const MoveChange& d : byCh)
            if (role && roles[d.ch] == role && d.field == c.field &&
                (d.value != c.value || d.rel != c.rel || d.blob != c.blob))
                same = false;
        MoveChange e = c;
        if (same)
        {
            bool dup = false;
            for (const MoveChange& k : m.changes)
                dup = dup || (k.role == role && k.field == c.field);
            if (dup)
                continue;
            e.role = static_cast<uint8_t>(role);
        }
        m.changes.push_back(e);
    }
    const Key k = E().getGlobalKey();
    if (k.root != stackRoot)
    {
        int s = ((k.root - stackRoot) % 12 + 12) % 12;
        m.keyShift = static_cast<int8_t>(s > 6 ? s - 12 : s);
    }
    if (k.scale != stackScale)
        m.keyScale = static_cast<int8_t>(k.scale);
    m.progStart = stackProgStart;
    m.progTrimmed = stackProgTrimmed;
    m.progOff = stackProgOff;
    m.used = !m.changes.empty() || m.keyShift || m.keyScale >= 0 || m.progStart >= 0 || m.progOff;
    if (m.used)
        lastStack = m;
}

void Ui::saveMove(int slot)
{
    if (!lastStack.used)
    {
        say("Launch a stack first (hold L2, make changes, let go), then A + B here keeps it");
        return;
    }
    const uint8_t bars = moves[slot].bars;
    moves[slot] = lastStack;
    moves[slot].bars = bars;
    say(std::string("Move ") + static_cast<char>('A' + slot) + ": the last stack");
}

// A move into the stack (or, with no stack, as one of its own).
void Ui::playMove(int slot)
{
    const Move& m = moves[slot & 3];
    const char letter = static_cast<char>('A' + slot);
    if (!m.used)
    {
        say(std::string("Move ") + letter + " is empty: A + B on its tile (Sets page) keeps the last stack");
        return;
    }
    const bool own = !stacking;
    if (own)
        stackBegin();
    MoveReturn ret;
    ret.letter = letter;
    ret.bars = m.bars;
    bool missing = false;
    for (const MoveChange& c : m.changes)
    {
        bool any = false;
        for (int ch = 0; ch < kChannels; ch++)
        {
            if (c.global ? ch != 0 : (c.role ? roles[ch] != c.role : ch != c.ch))
                continue;
            any = true;
            const int f = c.field;
            if (isBlobField(f))
            {
                const std::string before = moveBlob(ch, f);
                if (before == c.blob)
                    continue;
                MoveUndo u{static_cast<uint8_t>(ch), c.field, 0, 0, before, c.blob};
                if (isPocketField(f))
                    stackLanding.push_back([this, ch, f, b = c.blob] { setMoveBlob(ch, f, b); });
                else
                    setMoveBlob(ch, f, c.blob);
                ret.undo.push_back(u);
                continue;
            }
            const int before = moveField(ch, f);
            if (before == kNoValue)
                continue; // a synth setting, and this channel's sound isn't the synth's
            int after;
            if (isPocketField(f))
            {
                // Its value at the launch point, with the rest.
                after = fieldClamp(f, c.rel ? before + c.value : c.value);
                stackLanding.push_back([this, ch, f, after] { setMoveField(ch, f, after); });
            }
            else
            {
                setMoveField(ch, f, c.rel ? before + c.value : c.value);
                after = moveField(ch, f);
            }
            if (after != before)
                ret.undo.push_back({static_cast<uint8_t>(ch), c.field, static_cast<int16_t>(before),
                                    static_cast<int16_t>(after)});
        }
        missing = missing || !any;
    }
    if (m.keyShift || m.keyScale >= 0)
    {
        Key k = E().getGlobalKey();
        ret.key = true;
        ret.rootBefore = k.root;
        ret.scaleBefore = k.scale;
        k.root = static_cast<uint8_t>((k.root + m.keyShift + 12) % 12);
        if (m.keyScale >= 0)
            k.scale = static_cast<uint8_t>(m.keyScale);
        E().setGlobalKey(k);
        ret.rootAfter = k.root;
        ret.scaleAfter = k.scale;
    }
    if (m.progStart >= 0)
    {
        startProgression(m.progStart, m.progTrimmed);
        ret.prog = true;
    }
    if (m.progOff)
        stackDefer("progression off", [this] {
            if (E().isProgressing())
                toggleProgression();
        });
    if (m.bars && (!ret.undo.empty() || ret.key || ret.prog))
        stackReturns.push_back(ret);
    stackActions.emplace_back(std::string("move ") + letter, [] {});
    say(std::string("Stacked: move ") + letter + (missing ? " (a role it names has no channel here)" : ""));
    if (own)
        stackEnd();
}

// Moves coming back: each sent half a launch span ahead of its time (well
// clear of the launch point before it), to land on it; at once if playing
// stops.
void Ui::returnTick()
{
    if (returns.empty() || stacking)
        return;
    const bool playing = P().isPlaying();
    const uint32_t span = launchToMicroSteps(E().getLaunch());
    const uint32_t pos = P().playPosition();
    for (size_t i = 0; i < returns.size();)
        if (!playing || (pos > returns[i].landAt && pos + span / 2 >= returns[i].dueAt))
        {
            const MoveReturn r = returns[i];
            returns.erase(returns.begin() + static_cast<long>(i));
            applyReturn(r);
        }
        else
            i++;
}

void Ui::applyReturn(const MoveReturn& r)
{
    P().lock();
    E().setImmediate(false);
    for (const MoveUndo& u : r.undo)
    {
        const bool blob = isBlobField(u.field);
        if (isPocketField(u.field))
        {
            // On the launch point it's due (this runs half a span ahead).
            const MoveUndo w = u;
            landAt(P().isPlaying() ? r.dueAt : 0, [this, w, blob] {
                if (blob ? moveBlob(w.ch, w.field) == w.blobAfter : moveField(w.ch, w.field) == w.after)
                {
                    if (blob)
                        setMoveBlob(w.ch, w.field, w.blobBefore);
                    else
                        setMoveField(w.ch, w.field, w.before);
                }
            });
        }
        else if (blob ? moveBlob(u.ch, u.field) == u.blobAfter : moveField(u.ch, u.field) == u.after)
        {
            if (blob)
                setMoveBlob(u.ch, u.field, u.blobBefore);
            else
                setMoveField(u.ch, u.field, u.before);
        }
    }
    if (r.key)
    {
        const Key k = E().getGlobalKey();
        if (k.root == r.rootAfter && k.scale == r.scaleAfter)
        {
            Key b = k;
            b.root = r.rootBefore;
            b.scale = r.scaleBefore;
            E().setGlobalKey(b);
        }
    }
    if (r.prog && E().isProgressing())
    {
        if (P().isPlaying())
            E().queueProgression(nullptr);
        else
            E().stopProgression();
    }
    E().commitAll();
    E().setImmediate(true);
    P().unlock();
    say(std::string("Move ") + r.letter + " back" + (P().isPlaying() ? " at the launch point" : ""));
}

// A move as saved: "move SLOT BARS" and then its items,
//   R3/chord/=/11  C5/pulses/+/-2  (by role 1-4, or channel 1-8)
//   K/+/5  S/=/3   (the key moved, its scale)   P/start/INDEX/TRIMMED  P/off
namespace
{
std::string formatMove(const Move& m)
{
    std::string s;
    for (const MoveChange& c : m.changes)
    {
        s += std::string(" ") +
             (c.global ? std::string("G") : c.role ? "R" + std::to_string(c.role) : "C" + std::to_string(c.ch + 1)) +
             "/" + fieldName(c.field) + "/" + (c.rel ? "+" : "=") + "/" + std::to_string(c.value);
        if (isBlobField(c.field))
            s += "/" + toHex(c.blob); // a sound's name, a modulator or lane
    }
    if (m.keyShift)
        s += " K/+/" + std::to_string(m.keyShift);
    if (m.keyScale >= 0)
        s += " S/=/" + std::to_string(m.keyScale);
    if (m.progStart >= 0)
        s += " P/start/" + std::to_string(m.progStart) + "/" + (m.progTrimmed ? "1" : "0");
    if (m.progOff)
        s += " P/off";
    return s;
}

Move parseMove(std::istringstream& l)
{
    Move m;
    std::string item;
    while (l >> item)
    {
        std::vector<std::string> p;
        std::stringstream ss(item);
        for (std::string part; std::getline(ss, part, '/');)
            p.push_back(part);
        auto num = [](const std::string& t, int& v) {
            char* end = nullptr;
            const long n = strtol(t.c_str(), &end, 10);
            v = static_cast<int>(n);
            return end && *end == 0 && !t.empty();
        };
        int v = 0;
        if ((p.size() == 4 || p.size() == 5) && !p[0].empty() && (p[0][0] == 'R' || p[0][0] == 'C' || p[0] == "G"))
        {
            int who = 0;
            const int f = fieldByName(p[1]);
            if (f < 0 || !num(p[3], v) || (p[0] != "G" && !num(p[0].substr(1), who)))
                continue;
            if ((p[0] == "G") != isFxField(f) || (p.size() == 5) != isBlobField(f))
                continue;
            MoveChange c;
            if (p.size() == 5)
            {
                if (!fromHex(p[4], c.blob) || (blobSize(f) && c.blob.size() != blobSize(f)))
                    continue; // a modulator or lane from another version
                if (f == mfSound)
                    c.blob = synth::currentName(c.blob); // an older name (Plaits ...)
            }
            if (p[0] == "G")
                c.global = true;
            else if (p[0][0] == 'R')
            {
                if (who < 1 || who > 4)
                    continue;
                c.role = static_cast<uint8_t>(who);
            }
            else
            {
                if (who < 1 || who > kChannels)
                    continue;
                c.ch = static_cast<uint8_t>(who - 1);
            }
            c.field = static_cast<uint8_t>(f);
            c.rel = p[2] == "+";
            c.value = static_cast<int16_t>(v);
            m.changes.push_back(c);
        }
        else if (p.size() == 3 && p[0] == "K" && num(p[2], v))
            m.keyShift = static_cast<int8_t>(v);
        else if (p.size() == 3 && p[0] == "S" && num(p[2], v) && v >= 0 && v <= MAX_SCALE)
            m.keyScale = static_cast<int8_t>(v);
        else if (p.size() == 4 && p[0] == "P" && p[1] == "start" && num(p[2], v) && v >= 0 && v < progCount())
        {
            m.progStart = static_cast<int16_t>(v);
            m.progTrimmed = p[3] == "1";
        }
        else if (p.size() == 2 && p[0] == "P" && p[1] == "off")
            m.progOff = true;
    }
    m.used = !m.changes.empty() || m.keyShift || m.keyScale >= 0 || m.progStart >= 0 || m.progOff;
    return m;
}
} // namespace

void Ui::clearMoves()
{
    for (Move& m : moves)
        m = Move();
    lastStack = Move();
    returns.clear();
}

// Select + the D-pad, X and Z: the selected channel's notes moved up a
// fourth, a fifth or an octave (its Transpose, so every mode, in exact
// intervals), played the other way round (Order) or twice as fast
// (Division; Select + Z again, back to the speed before). Select + A
// (undo) takes them back as any other edit.
void Ui::shapeNotes(Button b)
{
    const int ch = channel;
    Shaped& was = shaped[ch];
    Expression x = E().getExpression(ch);
    const Rhythm r = E().getRhythm(ch);
    const std::string who = "Channel " + std::to_string(ch + 1) + ": ";
    if (!was.on)
    {
        was.on = true;
        was.transpose = x.transpose;
        was.direction = static_cast<uint8_t>(r.direction);
        was.division = static_cast<uint8_t>(r.division);
    }
    char buf[96];
    if (b == Button::x)
    {
        const NoteDirection d = r.direction == NoteDirection::backward ? NoteDirection::forward : NoteDirection::backward;
        E().setDirection(ch, d);
        say(who + (d == NoteDirection::backward ? "the other way round" : "forward again"));
        return;
    }
    if (b == Button::z)
    {
        auto faster = [](Division d) {
            switch (d)
            {
                case Division::d1_4: return Division::d1_8;
                case Division::d1_8: return Division::d1_16;
                case Division::d1_16: return Division::d1_32;
                case Division::d1_8T: return Division::d1_16T;
                default: return d;
            }
        };
        const Division base = static_cast<Division>(was.division);
        if (r.division != base && r.division == faster(base))
        {
            E().setDivision(ch, base);
            say(who + "back to its speed");
        }
        else if (faster(r.division) != r.division)
        {
            E().setDivision(ch, faster(r.division));
            say(who + "twice as fast");
        }
        else
            say(who + "already as fast as it goes");
        return;
    }
    // Pitch: semitones onto Transpose, kept within its two octaves either
    // way (an octave folded back if it would go past).
    if (was.climb && x.transpose != was.expect)
        was.climb = 0; // changed some other way since
    auto fold = [](int t) {
        while (t > kMaxTranspose)
            t -= 12;
        while (t < -kMaxTranspose)
            t += 12;
        return t;
    };
    int t;
    const char* what;
    const int n = was.climb < 0 ? -was.climb : was.climb;
    if ((b == Button::left && was.climb > 0) || (b == Button::right && was.climb < 0))
    {
        // The other way, after fifths (or fourths) up: one of them back down.
        const bool fifths = was.climb > 0;
        t = fold(x.transpose - was.climbed[n - 1]);
        was.climb = static_cast<int8_t>(fifths ? was.climb - 1 : was.climb + 1);
        what = was.climb ? (fifths ? "down a fifth" : "down a fourth")
                         : (fifths ? "down a fifth, back where it was" : "down a fourth, back where it was");
    }
    else
    {
        const int by = b == Button::up ? 12 : (b == Button::down ? -12 : (b == Button::right ? 7 : 5));
        t = fold(x.transpose + by);
        what = by == 12 ? "up an octave" : (by == -12 ? "down an octave" : (by == 7 ? "up a fifth" : "up a fourth"));
        if ((b == Button::right || b == Button::left) && n < 48)
        {
            was.climbed[n] = static_cast<int8_t>(t - x.transpose); // as folded
            was.climb = static_cast<int8_t>(b == Button::right ? n + 1 : -(n + 1));
        }
    }
    x.transpose = static_cast<int8_t>(t);
    was.expect = x.transpose;
    E().setExpression(ch, x);
    snprintf(buf, sizeof(buf), "%s (transposed %+d)", what, t);
    say(who + buf);
}

// Recording: recordings/<date and time>/ holds mix.wav (the stereo master)
// and a file for each strip a playing channel uses (its volume and pan,
// before the effects), named by its channels.
void Ui::startRecording()
{
    Recorder& rec = P().sound().recorder();
    if (rec.recording())
        return;
    if (rec.busy())
    {
        say("Not recording: the last take is still being written");
        return;
    }
    std::vector<std::string> names = {"mix"};
    std::vector<int> strips;
    for (int ch = 0; ch < kChannels; ch++)
    {
        if (!E().getExpression(ch).enabled)
            continue;
        const int s = stripOf(ch);
        bool seen = false;
        for (int k : strips)
            seen |= k == s;
        if (seen)
            continue;
        // Its name: the channels on this strip, and the first one's name.
        std::string n = "ch";
        const char* nm = nullptr;
        for (int o = 0; o < kChannels; o++)
            if (E().getExpression(o).enabled && stripOf(o) == s)
            {
                n += (n.size() > 2 ? "+" : "") + std::to_string(o + 1);
                if (!nm)
                    nm = soundName(o);
            }
        if (nm && nm[0])
        {
            n += " ";
            for (const char* p = nm; *p; p++)
                n += std::isalnum(static_cast<unsigned char>(*p)) || *p == ' ' || *p == '-' ? *p : '_';
        }
        strips.push_back(s);
        names.push_back(n);
    }
    char stamp[32];
    const time_t t = time(nullptr);
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H-%M-%S", localtime(&t));
    rec.strips = strips;
    if (!rec.start((fs::path(dir) / "recordings" / stamp).string(), names, P().getSampleRate()))
    {
        say("Couldn't start recording (can recordings/ be written?)");
        return;
    }
    recordSeconds = 0;
    say("Recording: the mix and " + std::to_string(strips.size()) + " channel file" + (strips.size() == 1 ? "" : "s"));
}

void Ui::finishRecording()
{
    Recorder& rec = P().sound().recorder();
    if (!rec.recording())
        return;
    recordSeconds = rec.seconds();
    rec.finish(2.0f); // the reverb and delay ring out
}

// Undo: the music (the set image: channels, notes, rhythms, lanes, key)
// as it was before each edit, kept once an edit has settled (600 ms with
// no button held and no performance on), the last kUndoSteps of them.
// Select + A puts the last back, landing at the launch point as a scene
// does. Sounds and the mix aren't in it.
void Ui::forgetUndo()
{
    undoSteps.clear();
    undoBase.clear();
    undoDirty = true; // the base is the project's music, once it's settled
}

void Ui::undoWatch()
{
    // The first base at once, so the first edit can be undone.
    if (undoBase.empty() && !anythingPending())
    {
        undoCount = E().getChangeCount();
        undoSettle();
        return;
    }
    const uint32_t count = E().getChangeCount();
    if (count != undoCount)
    {
        undoCount = count;
        undoDirty = true;
        undoAt = now;
    }
    // Not while anything waits for the launch point: what's playing isn't
    // what it will be yet.
    bool busy = heating || E().isFrozen() || E().getPulseBoost() > 0 || rangeLift > 0 || anythingPending();
    for (bool h : held)
        busy |= h;
    if (undoDirty && !busy && now - undoAt > 600)
        undoSettle();
}

void Ui::undoSettle()
{
    undoDirty = false;
    std::vector<uint8_t> img(kSetFileSize);
    const size_t n = serializeSet(E(), static_cast<uint8_t>(library::currentSlot()), img.data(), img.size(), true);
    if (!n)
        return;
    img.resize(n);
    if (undoBase.empty())
    {
        undoBase = img;
        return;
    }
    if (img == undoBase)
        return;
    undoSteps.push_back(undoBase);
    if (undoSteps.size() > kUndoSteps)
        undoSteps.erase(undoSteps.begin());
    undoBase = img;
}

void Ui::undo()
{
    if (stackRefuses())
        return;
    if (undoDirty)
        undoSettle(); // the edit just made counts, held buttons or not
    if (undoSteps.empty())
    {
        say("Nothing to undo");
        return;
    }
    heatStop(false);
    const std::vector<uint8_t> img = undoSteps.back();
    undoSteps.pop_back();
    if (!library::restore(img.data(), img.size()))
    {
        say("Couldn't undo");
        return;
    }
    undoBase = img;
    undoCount = E().getChangeCount();
    undoDirty = false;
    forgetShapes();
    say(std::string("Undone") + (P().isPlaying() ? " at the launch point" : "") +
        (undoSteps.empty() ? "" : " (" + std::to_string(undoSteps.size()) + " more)"));
}

void Ui::home(bool keep)
{
    if (stackRefuses())
        return;
    if (!keep)
    {
        releaseStuck();
        heatStop(false);
    }
    if (keep)
    {
        if (!library::keepAsHome())
        {
            say("Couldn't keep what's playing as home");
            return;
        }
        homeSound = soundText();
        savePocketIfMissing(true);
        const int slot = library::currentSlot();
        say(std::string("What's playing is home now") + (slot ? " (saved into set " + std::to_string(slot) + ")" : ""));
    }
    else if (keepScene(), library::returnHome())
    {
        // Home's sounds: as they were when a scene took over, else the set's.
        std::string text = homeSound;
        if (text.empty() && pendingPocket == 0 && library::currentSlot() > 0)
        {
            std::ifstream f(library::slotPath(library::currentSlot(), ".pocket"));
            text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        }
        applyPendingPocket();
        landSound(text, 0xFF);
        forgetShapes(); // the channels are the scene's now
        say(std::string("Home") + (P().isPlaying() ? " at the launch point" : ""));
    }
    else if (library::activeScene() == -1)
        say("Already home");
    else
        say("This set has no home yet: A + B on Home keeps what's playing as it");
}


//------------------------------------------------------------------------------
// Buttons

void Ui::press(Button b)
{
    const int i = static_cast<int>(b);
    if (held[i])
        return; // reported twice (gamepad and joystick)
    held[i] = true;
    lastButton = b;
    heldMs[i] = now;
    nextRepeat[i] = now + 350;
    // B while X, Y or Z is held (and playing): it sticks as it is, Freeze's
    // slide and all, without stopping.
    if (b == Button::b && !held[static_cast<int>(Button::a)] && !held[static_cast<int>(Button::select)])
    {
        bool stuckOne = false;
        for (int k = 0; k < 3; k++)
        {
            const Button pb = performButton(k);
            if (!performing[static_cast<int>(pb)] || stuck[k] || !actionActive(performAct[k]))
                continue;
            stuck[k] = true;
            adjusted[k] = true; // letting go of it doesn't let go
            stickNext[k] = false;
            stuckOne = true;
            const char* const keys[3] = {"X", "Y", "Z"};
            say(std::string(performAct[k] == kActHeat && heatDir < 0 ? "Cool" : performActionName(performAct[k])) +
                " stuck: the D-pad is free; tap " + keys[k] + " to let go");
        }
        if (stuckOne)
        {
            held[i] = false; // B did only this
            return;
        }
    }
    // Help open: any button closes it (and does nothing else).
    if (helpOpen)
    {
        helpOpen = false;
        selectTapped = false;
        held[i] = b != Button::select ? false : held[i];
        return;
    }
    // A project waiting to be deleted: C deletes it, any other button doesn't.
    if (confirmDelete >= 0)
    {
        const int v = confirmDelete;
        confirmDelete = -1;
        held[i] = false; // this press is only the answer
        if (b != Button::c || v >= static_cast<int>(projects.size()))
        {
            say("Not deleted");
            return;
        }
        deleteProject(projects[v]);
        return;
    }
    // A project waiting to open: C opens it, any other button doesn't.
    if (confirmProject >= 0)
    {
        const int v = confirmProject;
        confirmProject = -1;
        held[i] = false; // this press is only the answer
        if (b != Button::c)
        {
            say("Not opened: the project playing stays");
            return;
        }
        if (v >= static_cast<int>(projects.size()))
            newProject();
        else
            openProject(projects[v]);
        return;
    }
    // Start, then Select (the other order from Select + Start): quits too.
    if (b == Button::select && held[static_cast<int>(Button::start)] && now - heldMs[static_cast<int>(Button::start)] < 2000)
    {
        quit = true;
        return;
    }
    if (b == Button::select)
        selectTapped = true; // unless another button comes while it's held
    else
        selectTapped = false;
    // L2 held: a stack. A tap still pages back (on release).
    if (b == Button::l2)
    {
        stackBegin();
        return;
    }
    if (stacking)
        stackUsed = true;
    if (b == Button::a && page == 5)
        setsArmed = true; // loads or launches on release, unless B saves first
    act(b, false);
}

void Ui::release(Button b)
{
    const int i = static_cast<int>(b);
    if (!held[i])
        return;
    held[i] = false;
    // The scope lasts only while Select is held: let go, and Select + B's
    // mutes are for every channel again.
    if (b == Button::select)
        sceneScope = 0;
    if (b == Button::select && selectTapped)
    {
        selectTapped = false;
        helpOpen = true;
        return;
    }
    if (b == Button::l2)
    {
        stackEnd();
        return;
    }
    // Only a press that started Fill, Freeze or Heat (not Select + X...).
    if (performing[i])
    {
        performing[i] = false;
        const int k = performIndex(b);
        const bool tap = !adjusted[k] && now - performDown[k] < 300;
        const char* const keys[3] = {"X", "Y", "Z"};
        const int act = performAct[k];
        const char* const name = act == kActHeat && heatDir < 0 ? "Cool" : performActionName(act);
        const bool on = actionActive(act);
        if (stuck[k])
        {
            if (tap)
            {
                stuck[k] = false; // tapped again: let go
                quickTap[k] = false;
                performRelease(b);
                say(std::string(name) + " off");
            }
        }
        else if (stickNext[k] && on)
        {
            stickNext[k] = false;
            quickTap[k] = false;
            stuck[k] = true;
            say(std::string(name) + " stuck: the D-pad is free; tap " + keys[k] + " to let go, hold it to change it");
        }
        else if (tap)
        {
            // A quick tap: on a moment longer, so a second tap sticks it
            // without it stopping in between.
            stickNext[k] = false;
            lingering[k] = true;
            lingerUntil[k] = now + 350;
        }
        else
        {
            stickNext[k] = false;
            performRelease(b);
            performUp[k] = now;
        }
    }
    if (b == Button::b && bArmed)
    {
        bArmed = false;
        if (!bUsed)
            setMute(channel, !mutedShown(channel), false);
    }
    if (b == Button::c && cArmed)
    {
        cArmed = false;
        if (!cUsed)
            toggleProgression();
    }
    if (b == Button::a && page == 5 && setsArmed)
    {
        setsArmed = false;
        setsAction(false);
    }
    if (b == Button::a && pending && pendingRow)
    {
        pending = false;
        if (pendingValue != pendingRow->get(*this))
            pendingRow->set(*this, pendingValue);
    }
}

void Ui::update(uint32_t ms)
{
    now = ms;
    // MIDI out: the link's state, and a device that went away.
    if (now - midiPolled >= 500)
    {
        midiPolled = now;
        midiLink = MidiOut::get().linkStatus();
        const std::string lost = MidiOut::get().takeLost();
        if (!lost.empty())
        {
            tell(lost);
            refreshMidi();
        }
    }
    // Stuck, then ended some other way (a scene, Stop): not stuck any more.
    for (int k = 0; k < 3; k++)
    {
        if (lingering[k] && now >= lingerUntil[k])
        {
            lingering[k] = false;
            if (!held[static_cast<int>(performButton(k))])
                performRelease(performButton(k));
        }
        if (stuck[k] && !held[static_cast<int>(performButton(k))] && !actionActive(performAct[k]))
            stuck[k] = false;
    }
    if (E().getChangeCount() != partsCount)
    {
        fixParts();
        partsCount = E().getChangeCount();
    }
    landingTick();
    undoWatch();
    // Recording: stopped some other way, and the files done.
    Recorder& rec = P().sound().recorder();
    if (rec.recording() && !P().isPlaying())
        finishRecording();
    if (rec.poll())
    {
        const int secs = static_cast<int>(recordSeconds + 0.5f);
        char buf[48];
        snprintf(buf, sizeof(buf), "Recorded %d:%02d: ", secs / 60, secs % 60);
        say(buf + fs::path(rec.folder()).filename().string() + " in recordings/, the mix and " +
            std::to_string(rec.strips.size()) + " channel file" + (rec.strips.size() == 1 ? "" : "s"));
    }
    for (Button b : {Button::up, Button::down, Button::left, Button::right})
    {
        const int i = static_cast<int>(b);
        if (held[i] && now >= nextRepeat[i])
        {
            nextRepeat[i] = now + 60;
            act(b, true);
        }
    }

    // A key change reaching its last chord: that's the key now. While a
    // progression plays, setting the key moves its home (and the chord with
    // it), so set the chord as the key, then stop: it stays, from this beat.
    if (playingOneShot() && E().getProgressionSlot() == E().getProgression().count - 1)
    {
        P().lock();
        const Key k = E().getActiveGlobalKey();
        E().setGlobalKey(k);
        E().stopProgression();
        P().unlock();
        say(std::string("Now in ") + rootName(k.root) + " " + scaleName(k.scale));
    }

    heatTick();
    returnTick();

    // Each channel's SEQ entry playing (for the Notes editor's ring).
    for (int ch = 0; ch < kChannels; ch++)
    {
        const uint8_t next = E().getNextNoteIndex(ch);
        if (!P().isPlaying())
            seqPlaying[ch] = -1;
        else if (next != seqNext[ch])
            seqPlaying[ch] = seqNext[ch];
        else if (entryCount(E().getActiveRhythm(ch)) == 1)
            seqPlaying[ch] = 0;
        seqNext[ch] = next;
    }

    // Past a launch point: what was queued has started.
    {
        const uint32_t span = launchToMicroSteps(E().getLaunch());
        const uint32_t phase = P().launchPosition() % span;
        if (phase < lastPhase || !P().isPlaying())
            queuedProg = false;
        lastPhase = phase;
    }

    // New MIDI devices (plugged in, found by a scan, opened).
    if (now - midiListAt > 3000)
        refreshMidi();

    // The modulators' values, for their graphs, about 60 times a second.
    static_assert(kChannels == 8 && kModsPerChannel == 4, "history's size");
    if (now >= nextSample)
    {
        nextSample = now + 16;
        historyAt = (historyAt + 1) % kHistory;
        for (int ch = 0; ch < kChannels; ch++)
            for (int m = 0; m < kModsPerChannel; m++)
                history[ch][m][historyAt] = E().getModValue(ch, m);
        for (int m = 0; m < Sound::kMasterMods; m++)
            masterHistory[m][historyAt] = static_cast<int16_t>(P().sound().masterValue(m) * 1000);
    }
}

void Ui::synthAdjust(int delta, bool coarse)
{
    P().lock();
    synth::Patch* patch = P().sound().stripPatch(stripOf(channel));
    if (patch)
    {
        clampSynthCursor(patch);
        const int param = synthLayout(patch).columns[synthCol].params[synthRow];
        const synth::ParamInfo& info = synth::paramInfo(param);
        int v = stackValue(channel, synthRowField(param), patch->v[param]) + delta * (coarse ? info.coarse : 1);
        v = v < info.lo ? info.lo : (v > info.hi ? info.hi : v);
        if (param == synth::kEngine && v != patch->v[param])
            P().sound().stopPatch(stripOf(channel)); // its notes from the old engine, silenced
        patch->v[param] = static_cast<int16_t>(v);
    }
    P().unlock();
}

void Ui::clampSynthCursor(const synth::Patch* patch)
{
    const SynthLayout l = synthLayout(patch);
    if (synthCol >= l.count)
        synthCol = l.count - 1;
    if (synthRow >= l.columns[synthCol].count)
        synthRow = l.columns[synthCol].count - 1;
}

const Ui::Row* Ui::currentRow()
{
    if (page == 1)
        return &modRows(*this)[modRow];
    if (page == 3)
        return mixFx ? (fxClouds ? &kCloudsRows[cloudsRow] : &kFxRows[fxRow]) : &kMixRows[mixRow];
    return &rowAt(column, row[column]);
}

// The next row shown, up or down from the one picked, round the ends.
void Ui::moveModRow(int d)
{
    const Row* rows = modRows(*this);
    const int count = modRowCount(*this);
    for (int i = 1; i <= count; i++)
    {
        const int r = ((modRow + d * i) % count + count) % count;
        if (rowShown(*this, rows[r]))
        {
            modRow = r;
            return;
        }
    }
}

// The Sets page's A (on release) or A + B (save) on what's picked.
void Ui::setsAction(bool save)
{
    if (setsCol < 4 && setsRow == 2)
    {
        if (save)
            saveMove(setsCol);
        else
            playMove(setsCol);
    }
    else if (setsCol < 4)
    {
        const int slot = setsRow * 4 + setsCol + 1;
        if (save)
            saveSlot(slot);
        else
            loadSlot(slot);
    }
    else if (setsRow == 0)
        home(save);
    else
        scene((setsRow - 1) * 2 + (setsCol - 4), save);
}

//------------------------------------------------------------------------------
// Quick shifts

void Ui::startProgression(int index, bool trimmed)
{
    if (stacking)
    {
        stackProgStart = static_cast<int16_t>(index);
        stackProgTrimmed = trimmed;
    }
    if (stackDefer(isOneShot(index) ? "key change" : "progression",
                   [this, index, trimmed] { startProgression(index, trimmed); }))
        return;
    // A key change from the compass leaves out its opening chord (the key
    // it starts in, already playing), so it moves from the launch point.
    static Progression quick;
    const Progression* src = &progAt(index);
    if (trimmed && isOneShot(index) && src->count > 2)
    {
        quick = *src;
        quick.count = static_cast<uint8_t>(src->count - 1);
        for (int s = 0; s < quick.count; s++)
            quick.slot[s] = src->slot[s + 1];
        src = &quick;
    }
    const Progression& p = *src;
    if (P().isPlaying())
    {
        E().queueProgression(&p);
        queuedProg = true;
    }
    else
        E().startProgression(p);
}

void Ui::toggleProgression()
{
    if (stacking)
    {
        if (E().isProgressing())
            stackProgOff = true;
        else
        {
            stackProgStart = static_cast<int16_t>(progIndex);
            stackProgTrimmed = false;
        }
    }
    if (stackDefer(E().isProgressing() ? "progression off" : "progression", [this] { toggleProgression(); }))
        return;
    if (E().isProgressing())
    {
        E().stopProgression();
        say("Progression off");
        return;
    }
    startProgression(progIndex);
    say(isOneShot(progIndex) ? std::string("Key change: ") + progAt(progIndex).name + ", then it stays"
                             : std::string("Progression: ") + progAt(progIndex).name);
}

// C + the D-pad: to a neighbouring key, by one of the key changes.
void Ui::compass(Button b)
{
    const char* name = b == Button::up      ? "Key: gospel to IV"
                       : b == Button::right ? "Key: Lydian to V"
                       : b == Button::down  ? "Key: bVII home"
                                            : "Key: drift to vi";
    int index = -1;
    for (int k = 0; k < kOneShotCount; k++)
        if (strcmp(kOneShots[k].name, name) == 0)
            index = progressionPresetCount() + k;
    if (index < 0)
        return;
    // Where it lands: from the key now (a progression's home, if one plays).
    const Key from = E().isProgressing() ? E().getProgressionHome() : E().getLiveGlobalKey();
    const Progression& p = progAt(index);
    const ProgSlot& last = p.slot[p.count - 1];
    startProgression(index, true);
    say(std::string("Key change: ") + p.name + ", to " + rootName((from.root + last.root) % 12) + " " +
        scaleName(last.scale) + (P().isPlaying() ? " from the launch point" : ""));
}

// B or C held: the D-pad shifts. True if it took the press.
bool Ui::shortcutDir(Button b, bool repeat)
{
    const bool dir = b == Button::up || b == Button::down || b == Button::left || b == Button::right;
    if (!dir || held[static_cast<int>(Button::a)])
        return false;
    if (held[static_cast<int>(Button::b)] && bArmed)
    {
        bUsed = true;
        const Rhythm r = E().getRhythm(channel);
        const int steps = r.steps ? r.steps : 1;
        char buf[64];
        if (b == Button::up || b == Button::down)
        {
            int v = r.pulses + (b == Button::up ? 1 : -1);
            v = v < 0 ? 0 : (v > steps ? steps : v);
            E().setPulses(channel, static_cast<uint8_t>(v));
            snprintf(buf, sizeof(buf), "Channel %d: %d of %d pulses", channel + 1, v, steps);
        }
        else
        {
            const int v = (r.rotation + (b == Button::right ? 1 : steps - 1)) % steps;
            E().setRotation(channel, static_cast<uint8_t>(v));
            snprintf(buf, sizeof(buf), "Channel %d: rotated %d", channel + 1, v);
        }
        say(buf);
        return true;
    }
    if (held[static_cast<int>(Button::c)] && cArmed)
    {
        if (!repeat)
            compass(b);
        cUsed = true;
        return true;
    }
    return false;
}

int Ui::launchRemaining() const
{
    const int span = launchToMicroSteps(E().getLaunch());
    const int pos = static_cast<int>(P().launchPosition() % span);
    return (span - pos) % span;
}

bool Ui::anythingPending() const
{
    if (queuedProg || E().hasPendingGlobalKey())
        return true;
    for (int ch = 0; ch < kChannels; ch++)
        if (E().hasPendingChange(ch))
            return true;
    return false;
}

// Up or down a list of rows, round the ends, past the ones hidden.
void Ui::moveRow(int& r, const Row* rows, int count, int d)
{
    for (int i = 1; i <= count; i++)
    {
        const int n = ((r + d * i) % count + count) % count;
        if (rowShown(*this, rows[n]))
        {
            r = n;
            return;
        }
    }
}

// After the modulator or channel changes, a row it shows: this one, else
// the nearest above.
void Ui::snapModRow()
{
    if (modRow >= modRowCount(*this))
        modRow = modRowCount(*this) - 1;
    while (modRow > 0 && !rowShown(*this, modRows(*this)[modRow]))
        modRow--;
}

void Ui::adjust(int delta, bool coarse)
{
    if (page == 4)
    {
        synthAdjust(delta, coarse);
        return;
    }
    const Row& r = *currentRow();
    const int hi = rowHi(*this, r);
    if (hi < r.lo)
        return;
    const int step = coarse ? r.coarse : 1;
    int v = r.onRelease && pending ? pendingValue : r.get(*this);
    v += delta * step;
    v = v < r.lo ? r.lo : (v > hi ? hi : v);
    if (r.onRelease)
    {
        pending = true;
        pendingRow = &r;
        pendingValue = v;
        return;
    }
    if (v != r.get(*this))
        r.set(*this, v);
}

void Ui::act(Button b, bool repeat)
{
    const bool editing = held[static_cast<int>(Button::a)];
    // Select + D-pad, X, Z: the selected channel's notes transformed (up an
    // octave, a fifth, a fourth; down an octave; the other way round; twice
    // as fast); Select + A: undo. (Scenes are the Sets page's.)
    if (held[static_cast<int>(Button::select)] && !repeat)
    {
        const int s = b == Button::up ? 0 : (b == Button::right ? 1 : (b == Button::down ? 2 : (b == Button::left ? 3 : -1)));
        if (s >= 0 && stacking)
        {
            playMove(s); // L2 + Select + the D-pad: a move into the stack
            return;
        }
        if (b == Button::a)
        {
            setsArmed = false;
            undo();
            return;
        }
        if (s >= 0 || b == Button::x || b == Button::z)
        {
            shapeNotes(b);
            return;
        }
        if (b == Button::l1 || b == Button::r1)
        {
            sceneScope = (sceneScope + (b == Button::r1 ? 1 : 5)) % 6;
            say(std::string("While Select is held, Select + B for: ") + kScopeNames[sceneScope]);
            return;
        }
        if (b == Button::b)
        {
            muteScope();
            return;
        }
    }
    if (shortcutDir(b, repeat))
        return;
    if (performDir(b, repeat))
        return;
    if (page == 5)
    {
        if (b == Button::b && editing)
        {
            setsArmed = false;
            setsAction(true);
            return;
        }
        const bool dir = b == Button::up || b == Button::down || b == Button::left || b == Button::right;
        if (dir && !editing)
        {
            if (b == Button::left && setsCol > 0)
                setsCol--;
            else if (b == Button::right && setsCol < 5)
                setsCol++;
            else if (b == Button::up && setsRow > 0)
                setsRow--;
            else if (b == Button::down)
                setsRow++;
            setsRow = setsRow > 2 ? 2 : setsRow; // sets 2 rows and moves; Home and 2 rows of scenes
            return;
        }
        // A + left / right on a move: when it comes back.
        if (dir && editing && setsCol < 4 && setsRow == 2 && (b == Button::left || b == Button::right) && !repeat)
        {
            static const uint8_t lengths[] = {0, 1, 2, 4, 8};
            Move& m = moves[setsCol];
            int i = 0;
            while (i < 4 && lengths[i] != m.bars)
                i++;
            i = (i + (b == Button::right ? 1 : 4)) % 5;
            m.bars = lengths[i];
            setsArmed = false; // not played on A's release
            say(std::string("Move ") + static_cast<char>('A' + setsCol) +
                (m.bars ? " comes back after " + std::to_string(m.bars) + (m.bars == 1 ? " bar" : " bars") : " stays"));
            return;
        }
        if (dir)
            return;
    }
    if (!repeat && perform(b))
    {
        const int k = performIndex(b);
        performing[static_cast<int>(b)] = true;
        performDown[k] = now;
        adjusted[k] = false;
        if (stuck[k])
            return; // already on: held again, the D-pad plays it
        if (lingering[k])
        {
            // The second tap: it never stopped, and sticks on letting go.
            lingering[k] = false;
            stickNext[k] = true;
            return;
        }
        stickNext[k] = false;
        performPress(b);
        return;
    }
    if (page == 2 && laneAct(b, repeat))
        return;
    switch (b)
    {
        case Button::up:
        case Button::down:
        {
            const int d = b == Button::up ? 1 : -1;
            if (editing)
                adjust(d, true);
            else if (page == 1)
                moveModRow(-d);
            else if (page == 3)
            {
                if (mixFx && fxClouds)
                    moveRow(cloudsRow, kCloudsRows, kCloudsRowCount, -d);
                else if (mixFx)
                    moveRow(fxRow, kFxRows, kFxRowCount, -d);
                else
                    moveRow(mixRow, kMixRows, kMixRowCount, -d);
            }
            else if (page == 4)
            {
                const synth::Patch* patch = P().sound().stripPatch(stripOf(channel));
                clampSynthCursor(patch);
                const int n = synthLayout(patch).columns[synthCol].count;
                synthRow = (synthRow - d + n) % n;
            }
            else
            {
                int& r = row[column];
                r = (r - d + rowCount(column)) % rowCount(column);
            }
            break;
        }
        case Button::left:
        case Button::right:
        {
            const int d = b == Button::right ? 1 : -1;
            if (editing)
                adjust(d, false);
            else if (repeat)
                break;
            else if (page == 1)
            {
                // A-D, then the master modulators 1-4, round.
                const int at = (mod + (masterMods ? kModsPerChannel : 0) + d + 2 * kModsPerChannel) %
                               (2 * kModsPerChannel);
                masterMods = at >= kModsPerChannel;
                mod = at % kModsPerChannel;
                snapModRow();
            }
            else if (page == 4)
            {
                const synth::Patch* patch = P().sound().stripPatch(stripOf(channel));
                const int n = synthLayout(patch).count;
                clampSynthCursor(patch);
                synthCol = (synthCol + d + n) % n;
                clampSynthCursor(patch);
            }
            else if (page == 3)
            {
                // The channels' strips, then the effects at the right.
                if (mixFx)
                {
                    // Effects, then Clouds at the right.
                    if (d > 0)
                        fxClouds = true;
                    else if (fxClouds)
                        fxClouds = false;
                    else
                        mixFx = false;
                }
                else if (d > 0 && channel == kChannels - 1)
                    mixFx = true;
                else
                    channel = (channel + d + kChannels) % kChannels;
                if (!mixFx && !rowShown(*this, kMixRows[mixRow]))
                    mixRow = 0;
            }
            else
            {
                column = 1 - column;
                if (row[column] >= rowCount(column))
                    row[column] = rowCount(column) - 1;
            }
            break;
        }
        case Button::l1:
        case Button::r1:
            channel = (channel + (b == Button::r1 ? 1 : kChannels - 1)) % kChannels;
            snapModRow();
            if (!rowShown(*this, kMixRows[mixRow]))
                mixRow = 0;
            break;
        case Button::l2:
        case Button::r2:
            if (editing)
                break; // a page change mid-edit would edit the wrong row
            page = (page + (b == Button::r2 ? 1 : kPages - 1)) % kPages;
            snapModRow();
            break;
        case Button::b:
            if (page == 0 && editing && column == 0 && std::string(rowAt(0, row[0]).label) == "Role")
            {
                setUpRole(channel);
                break;
            }
            if (page == 4 && editing)
            {
                P().lock();
                P().sound().resetPatch(stripOf(channel));
                P().unlock();
                say("Back to the preset");
                break;
            }
            if (editing)
                setMute(channel, !mutedShown(channel), false);
            else
            {
                bArmed = true; // mutes on release, unless the D-pad edits the rhythm
                bUsed = false;
            }
            break;
        case Button::c:
            if (!editing)
            {
                cArmed = true; // progression on / off on release, unless a key change
                cUsed = false;
            }
            break;
        case Button::y:
            if (held[static_cast<int>(Button::select)])
            {
                buttonTest = !buttonTest;
                say(buttonTest ? "Button test on (Select + Y: off)" : "Button test off");
            }
            break;
        case Button::start:
            if (held[static_cast<int>(Button::select)])
            {
                quit = true;
                break;
            }
            if (P().isPlaying())
            {
                P().stop();
                finishRecording();
            }
            else
            {
                if (recordArmed)
                    startRecording();
                P().play();
            }
            break;
        default:
            break;
    }
}

//------------------------------------------------------------------------------
// Performance: X, Y, Z held.

namespace
{
// Freeze runs a copy of the engine on to find each channel's next notes.
Engine& scratchEngine()
{
    static Engine* e = new Engine();
    return *e;
}

// How long Heat takes to build fully: 4 bars.
uint32_t heatMs() { return static_cast<uint32_t>(16 * 60000.0f / P().getTempo()); }
} // namespace

int Ui::pulseBoostNow() const
{
    const int fill = actionOn(kActFill) ? fillAmount : 0;
    const int h = heating && heatDir > 0 ? static_cast<int>(heat * 6 + 0.5f) : 0;
    return fill > h ? fill : h;
}

// Heat (or Cool), every frame it's held: each channel from where it was
// toward hot (louder, shorter, wider, busier) or cool (softer, longer,
// narrower, sparser: fewer notes by chance, as pulses can't be taken away).
void Ui::heatTick(bool force)
{
    if (!heating)
        return;
    const float h = fminf(1.0f, static_cast<float>(now - heatFrom) / heatMs());
    if (!force && h - heat < 0.02f && h < 1)
        return;
    heat = h;
    for (int ch = 0; ch < kChannels; ch++)
    {
        Expression x = E().getExpression(ch);
        const Cool& c = cool[ch];
        int v, g, add, chance;
        if (heatDir > 0)
        {
            const int base = c.gate >= kGateLegato ? kGateLegato - 1 : c.gate;
            v = static_cast<int>(c.velocity + (127 - c.velocity) * h + 0.5f);
            g = static_cast<int>(fmaxf(1, base * (1 - 0.6f * h) + 0.5f));
            add = static_cast<int>(2 * h + 0.5f);
            chance = c.probability;
        }
        else
        {
            v = static_cast<int>(fmaxf(1, c.velocity * (1 - 0.45f * h) + 0.5f));
            const int longest = c.gate >= 100 ? c.gate : 100; // to a full step
            g = c.gate >= kGateLegato ? c.gate : static_cast<int>(c.gate + (longest - c.gate) * h + 0.5f);
            add = -static_cast<int>(2 * h + 0.5f);
            chance = static_cast<int>(c.probability * (1 - 0.55f * h) + 0.5f);
        }
        int r = c.range + add + rangeLift;
        r = r < 1 ? 1 : (r > 4 ? 4 : r);
        if (x.velocity != v || x.gate != g || x.range != r || x.probability != chance)
        {
            x.velocity = static_cast<uint8_t>(v);
            x.gate = static_cast<uint8_t>(g);
            x.range = static_cast<uint8_t>(r);
            x.probability = static_cast<uint8_t>(chance);
            E().setExpression(ch, x);
        }
    }
    E().setPulseBoost(static_cast<uint8_t>(pulseBoostNow()));
    // And the level, so held notes follow too: up to +3 dB hot, -9 dB cool.
    P().sound().setDynamics(heatDir > 0 ? 3.0f * h : -9.0f * h);
}

// Heat off: each channel back as it was (restore), or left as it is (a
// scene or set has just replaced them).
void Ui::releaseStuck()
{
    for (int k = 0; k < 3; k++)
    {
        if (!stuck[k] && !lingering[k])
            continue;
        stuck[k] = lingering[k] = false;
        // Heat's left to heatStop (the scene's own levels come with it).
        if (performAct[k] != kActHeat && !held[static_cast<int>(performButton(k))])
            performRelease(performButton(k));
    }
}

void Ui::heatStop(bool restore)
{
    for (int k = 0; k < 3; k++)
        if (performAct[k] == kActHeat)
            stuck[k] = false;
    if (!heating)
        return;
    heating = false;
    heat = 0;
    heatDir = 1;
    P().sound().setDynamics(0); // back at once: the subito
    if (restore)
        for (int ch = 0; ch < kChannels; ch++)
        {
            Expression x = E().getExpression(ch);
            x.velocity = cool[ch].velocity;
            x.gate = cool[ch].gate;
            const int r = cool[ch].range + rangeLift;
            x.range = static_cast<uint8_t>(r > 4 ? 4 : r);
            x.probability = cool[ch].probability;
            E().setExpression(ch, x);
        }
    E().setPulseBoost(static_cast<uint8_t>(pulseBoostNow()));
}

// Fill + up / down: the higher octaves, Heat's range without the rest.
void Ui::liftRange(int d)
{
    if (!rangeSaved)
    {
        for (int ch = 0; ch < kChannels; ch++)
        {
            rangeBase[ch] = heating ? cool[ch].range : E().getExpression(ch).range;
            transposeBase[ch] = E().getExpression(ch).transpose;
        }
        rangeSaved = true;
    }
    rangeLift = rangeLift + d < 0 ? 0 : (rangeLift + d > 3 ? 3 : rangeLift + d);
    liftSeq();
    if (heating)
    {
        heatTick(true);
        return;
    }
    for (int ch = 0; ch < kChannels; ch++)
    {
        Expression x = E().getExpression(ch);
        const int r = rangeBase[ch] + rangeLift;
        if (x.range != (r > 4 ? 4 : r))
        {
            x.range = static_cast<uint8_t>(r > 4 ? 4 : r);
            E().setExpression(ch, x);
        }
    }
}

// SEQ plays its own notes, so a range doesn't widen it: it goes up an
// octave a step of the lift instead (as far as Transpose goes, +2).
void Ui::liftSeq()
{
    for (int ch = 0; ch < kChannels; ch++)
    {
        if (E().getRhythm(ch).mode != NoteMode::seq)
            continue;
        Expression x = E().getExpression(ch);
        int t = transposeBase[ch] + 12 * rangeLift;
        while (t > kMaxTranspose)
            t -= 12;
        if (x.transpose != t)
        {
            x.transpose = static_cast<int8_t>(t);
            E().setExpression(ch, x);
        }
    }
}

// X let go: the range back as it was.
void Ui::dropRange()
{
    if (!rangeSaved)
        return;
    rangeLift = 0;
    liftSeq(); // SEQ channels back to their own transpose
    rangeSaved = false;
    if (heating)
    {
        heatTick(true);
        return;
    }
    for (int ch = 0; ch < kChannels; ch++)
    {
        Expression x = E().getExpression(ch);
        x.range = rangeBase[ch];
        E().setExpression(ch, x);
    }
}

bool Ui::perform(Button b) const
{
    if (held[static_cast<int>(Button::select)] || held[static_cast<int>(Button::a)])
        return false; // Select + Y: the button test; A + B etc. are edits
    return b == Button::x || b == Button::y || b == Button::z;
}

namespace
{
// What the assignable keys pick from, in the D-pad's order.
const NoteMode kPerformModes[] = {NoteMode::arpUp,   NoteMode::arpUpDown, NoteMode::scaleUp, NoteMode::scaleUpDown,
                                  NoteMode::scale3s, NoteMode::scale4s,   NoteMode::scale5s, NoteMode::arp4ths,
                                  NoteMode::arp5ths, NoteMode::digital1235, NoteMode::broken3rds, NoteMode::triadsUp,
                                  NoteMode::seventhsUp, NoteMode::upper3579, NoteMode::triadPairs, NoteMode::quartalCells,
                                  NoteMode::walk,      NoteMode::random,  NoteMode::walkBass};
const ChordType kPerformChords[] = {ChordType::triad,   ChordType::seventh,  ChordType::ninth,     ChordType::eleventh,
                                    ChordType::thirteenth, ChordType::sixNine, ChordType::shell,  ChordType::rootless,
                                    ChordType::altered, ChordType::sus2,     ChordType::sus4,      ChordType::power,
                                    ChordType::quartal, ChordType::dyad3,    ChordType::dyad4,     ChordType::dyad9,
                                    ChordType::dyad6, ChordType::dyad10, ChordType::dyad11};
const int8_t kPerformSpeeds[] = {Engine::kSpeedDouble, Engine::kSpeedHalf, Engine::kSpeedQuadruple, Engine::kSpeedTriplets};
const char* const kPerformSpeedNames[] = {"Double time", "Half time", "Four times", "Triplets"};
const int8_t kPerformTransposes[] = {5, 7, 12, -5, -7, -12};
const char* const kPerformTransposeNames[] = {"+4th", "+5th", "+8va", "-4th", "-5th", "-8va"};
template <typename T, size_t N> constexpr int countOf(const T (&)[N]) { return static_cast<int>(N); }
int wrapPick(int v, int n) { return ((v % n) + n) % n; }
} // namespace

const char* performActionName(int a)
{
    static const char* const kNames[kPerformActions] = {"Fill",   "Freeze", "Heat",     "Modes",
                                                        "Chords", "Double time", "Spread", "Transpose"};
    return a >= 0 && a < kPerformActions ? kNames[a] : "?";
}

Button Ui::performButton(int k) { return k == 0 ? Button::x : (k == 1 ? Button::y : Button::z); }

int Ui::actionOf(Button b) const
{
    const int k = performIndex(b);
    return k < 0 ? -1 : performAct[k];
}

bool Ui::actionHeld(int a) const
{
    for (int k = 0; k < 3; k++)
        if (performAct[k] == a && held[static_cast<int>(performButton(k))])
            return true;
    return false;
}

bool Ui::actionOn(int a) const
{
    for (int k = 0; k < 3; k++)
        if (performAct[k] == a && (stuck[k] || held[static_cast<int>(performButton(k))]))
            return true;
    return false;
}

bool Ui::actionActive(int a) const
{
    switch (a)
    {
        case kActFill: return E().getPulseBoost() > 0;
        case kActFreeze: return E().isFrozen();
        case kActHeat: return heating;
        case kActModes: return E().getModeOverride() >= 0;
        case kActChords: return E().getChordOverride() >= 0;
        case kActSpeed: return E().getSpeedOverride() != Engine::kSpeedOff;
        case kActSpread: return E().getChordSpreadOverride() >= 0;
        case kActTranspose: return E().getTransposeOverride() != 0;
        default: return false;
    }
}

// Every channel but the drums (Role) for the modes, chords, speed and
// transposition.
uint8_t Ui::performMask() const
{
    uint8_t m = 0;
    for (int ch = 0; ch < kChannels; ch++)
        if (roles[ch] != 4)
            m = static_cast<uint8_t>(m | (1u << ch));
    return m;
}

void Ui::setPerformAction(int k, int a)
{
    if (k < 0 || k > 2 || a < 0 || a >= kPerformActions || performAct[k] == a)
        return;
    if (stuck[k] || held[static_cast<int>(performButton(k))])
    {
        stuck[k] = false;
        performRelease(performButton(k));
    }
    performAct[k] = a;
    quickTap[k] = false;
    lingering[k] = false;
}

void Ui::performPress(Button b)
{
    const uint8_t mask = performMask();
    switch (actionOf(b))
    {
        case kActFill:
            E().setPulseBoost(static_cast<uint8_t>(fillAmount));
            break;
        case kActFreeze:
            if (!P().isPlaying())
            {
                say("Freeze holds what's playing: press Start first");
                break;
            }
            morph = 0;
            E().freeze(scratchEngine());
            break;
        case kActHeat:
            for (int ch = 0; ch < kChannels; ch++)
            {
                const Expression x = E().getExpression(ch);
                cool[ch] = {x.velocity, x.gate, rangeSaved ? rangeBase[ch] : x.range, x.probability};
            }
            heatDir = 1;
            heating = true;
            heatFrom = now;
            heat = 0;
            break;
        case kActModes:
            E().setOverrideMasks(mask, mask, 0xFF);
            E().setModeOverride(static_cast<int8_t>(kPerformModes[wrapPick(pickMode, countOf(kPerformModes))]));
            break;
        case kActChords:
            E().setOverrideMasks(mask, mask, 0xFF);
            E().setChordInversion(static_cast<int8_t>(pickInversion));
            E().setChordOverride(static_cast<int8_t>(kPerformChords[wrapPick(pickChord, countOf(kPerformChords))]));
            break;
        case kActSpeed:
            E().setSpeedOverride(kPerformSpeeds[wrapPick(pickSpeed, countOf(kPerformSpeeds))], mask);
            break;
        case kActSpread:
            E().setOverrideMasks(mask, mask, 0xFF);
            E().setChordSpreadOverride(static_cast<int8_t>(1 + wrapPick(pickSpread, kSpreadCount - 1)));
            break;
        case kActTranspose:
            E().setTransposeOverride(kPerformTransposes[wrapPick(pickTranspose, countOf(kPerformTransposes))], mask);
            break;
        default:
            break;
    }
}

void Ui::performRelease(Button b)
{
    switch (actionOf(b))
    {
        case kActFill:
            E().setPulseBoost(static_cast<uint8_t>(pulseBoostNow()));
            dropRange();
            break;
        case kActFreeze:
            P().setOctaves(0);
            if (E().isFrozen())
                E().unfreeze();
            morph = 0;
            break;
        case kActHeat:
            heatStop(true);
            break;
        case kActModes:
            if (!actionOn(kActModes))
                E().setModeOverride(-1);
            break;
        case kActChords:
            if (!actionOn(kActChords))
            {
                E().setChordOverride(-1);
                E().setChordInversion(0);
            }
            break;
        case kActSpeed:
            if (!actionOn(kActSpeed))
                E().setSpeedOverride(Engine::kSpeedOff, performMask());
            break;
        case kActSpread:
            if (!actionOn(kActSpread))
                E().setChordSpreadOverride(-1);
            break;
        case kActTranspose:
            if (!actionOn(kActTranspose))
                E().setTransposeOverride(0, performMask());
            break;
        default:
            break;
    }
}

// While X, Y or Z is held the D-pad plays what it's set to: Fill's amount
// (left / right) and range (up / down); Freeze's slide (left / right) and
// octaves on top (up / down); Heat or Cool (up / down); the mode, chord
// (up / down: its inversion), speed, spread or interval (left / right).
bool Ui::performDir(Button b, bool repeat)
{
    const bool dir = b == Button::up || b == Button::down || b == Button::left || b == Button::right;
    if (!dir || held[static_cast<int>(Button::a)])
        return false;
    const bool horizontal = b == Button::left || b == Button::right;
    const int d = b == Button::up || b == Button::right ? 1 : -1;
    int a = -1;
    for (int k = 0; k < 3; k++)
        if (held[static_cast<int>(performButton(k))])
        {
            adjusted[k] = true;
            if (a < 0)
                a = performAct[k];
        }
    switch (a)
    {
        case kActFreeze:
            if (!E().isFrozen())
                return false;
            if (!horizontal && !repeat)
                P().setOctaves(P().octaves() + d);
            if (horizontal)
            {
                morph = morph + d * 125;
                if (morph < 0)
                    morph = 0;
                E().setMorph(morph);
                morph = E().getMorph(); // as far as the notes go
            }
            return true;
        case kActFill:
            // Left / right: how many pulses; up / down: the range (octaves).
            if (horizontal)
            {
                fillAmount = fillAmount + d < 1 ? 1 : (fillAmount + d > 16 ? 16 : fillAmount + d);
                E().setPulseBoost(static_cast<uint8_t>(pulseBoostNow()));
            }
            else if (!repeat)
                liftRange(d);
            return true;
        case kActHeat:
        {
            if (!heating)
                return false;
            // Up: heat, down: cool; changing over starts it building again
            // from where the channels were.
            const int to = !horizontal && !repeat ? d : heatDir;
            if (to != heatDir)
            {
                heatDir = to;
                heatFrom = now;
                heat = 0;
                heatTick(true);
            }
            return true;
        }
        case kActModes:
            if (horizontal && !repeat)
            {
                pickMode = wrapPick(pickMode + d, countOf(kPerformModes));
                E().setModeOverride(static_cast<int8_t>(kPerformModes[pickMode]));
            }
            return true;
        case kActChords:
            if (repeat)
                return true;
            if (horizontal)
            {
                pickChord = wrapPick(pickChord + d, countOf(kPerformChords));
                E().setChordOverride(static_cast<int8_t>(kPerformChords[pickChord]));
            }
            else
            {
                pickInversion = pickInversion + d < -3 ? -3 : (pickInversion + d > 3 ? 3 : pickInversion + d);
                E().setChordInversion(static_cast<int8_t>(pickInversion));
            }
            return true;
        case kActSpeed:
            if (horizontal && !repeat)
            {
                pickSpeed = wrapPick(pickSpeed + d, countOf(kPerformSpeeds));
                E().setSpeedOverride(kPerformSpeeds[pickSpeed], performMask());
            }
            return true;
        case kActSpread:
            if (horizontal && !repeat)
            {
                pickSpread = wrapPick(pickSpread + d, kSpreadCount - 1);
                E().setChordSpreadOverride(static_cast<int8_t>(1 + pickSpread));
            }
            return true;
        case kActTranspose:
            if (horizontal && !repeat)
            {
                pickTranspose = wrapPick(pickTranspose + d, countOf(kPerformTransposes));
                E().setTransposeOverride(kPerformTransposes[pickTranspose], performMask());
            }
            return true;
        default:
            return false;
    }
}

// What an action is doing now, for the header ("" when it isn't).
bool Ui::bakeable() const
{
    for (int a : {kActFill, kActModes, kActChords, kActSpeed, kActSpread, kActTranspose})
        if (actionOn(a) && actionActive(a))
            return true;
    return false;
}

std::string Ui::bakePerformance(Engine& e) const
{
    std::vector<std::string> what;
    const uint8_t mask = performMask();
    const int8_t mode = actionOn(kActModes) ? E().getModeOverride() : -1;
    const int8_t chord = actionOn(kActChords) ? E().getChordOverride() : -1;
    const int8_t spread = actionOn(kActSpread) || actionOn(kActChords) ? E().getChordSpreadOverride() : -1;
    const uint8_t speed = actionOn(kActSpeed) ? E().getSpeedOverride() : 0;
    const int transpose = actionOn(kActTranspose) ? E().getTransposeOverride() : 0;
    const int boost = actionOn(kActFill) ? E().getPulseBoost() : 0;
    const int lift = actionOn(kActFill) ? E().getRangeLift() : 0;
    bool speedMissed = false;
    for (int ch = 0; ch < kChannels; ch++)
    {
        Rhythm r = e.getRhythm(ch);
        Expression x = e.getExpression(ch);
        // Fill: every channel, as it plays.
        if (boost > 0)
            r.pulses = static_cast<uint8_t>(r.pulses + boost > r.steps ? r.steps : r.pulses + boost);
        if (lift > 0)
            x.range = static_cast<uint8_t>(x.range + lift > 8 ? 8 : x.range + lift);
        if (mask & (1u << ch))
        {
            const bool ownKey = (r.mode == NoteMode::seq ? x.seqKeyMode : x.keyMode) == KeyMode::own;
            if (mode >= 0 && !ownKey)
                r.mode = static_cast<NoteMode>(mode);
            if (chord >= 0 && !ownKey)
            {
                x.chord = static_cast<ChordType>(chord);
                x.chordChance = 100;
            }
            if (spread >= 0 && !ownKey)
                x.chordSpread = static_cast<uint8_t>(spread);
            if (transpose)
                x.transpose = static_cast<int8_t>(x.transpose + transpose);
            if (speed != Engine::kSpeedOff)
            {
                // The division whose steps are as long as the sped-up ones.
                const uint32_t len = divisionToMicroSteps(r.division);
                uint32_t want = len;
                switch (speed)
                {
                    case Engine::kSpeedDouble: want = len / 2; break;
                    case Engine::kSpeedHalf: want = len * 2; break;
                    case Engine::kSpeedQuadruple: want = len / 4; break;
                    case Engine::kSpeedTriplets: want = len * 2 / 3; break;
                    default: break;
                }
                bool found = false;
                for (int d = 0; d < static_cast<int>(Division::count); d++)
                    if (divisionToMicroSteps(static_cast<Division>(d)) == want)
                    {
                        r.division = static_cast<Division>(d);
                        found = true;
                    }
                speedMissed = speedMissed || !found;
            }
        }
        e.setRhythm(ch, r);
        e.setExpression(ch, x);
    }
    if (boost > 0 || lift > 0)
        what.push_back("the fill");
    if (mode >= 0)
        what.push_back(noteModeName(static_cast<NoteMode>(mode)));
    if (chord >= 0)
        what.push_back(chordTypeName(static_cast<ChordType>(chord)) + std::string(" chords"));
    if (spread >= 0)
        what.push_back(std::string(chordSpreadName(static_cast<uint8_t>(spread))) + " spread");
    if (speed != Engine::kSpeedOff)
    {
        const char* const names[] = {"", "Double time", "Half time", "Four times", "Triplets"};
        what.push_back(std::string(speed < 5 ? names[speed] : "the speed") +
                       (speedMissed ? " (not where there's no such division)" : ""));
    }
    if (transpose)
        what.push_back((transpose > 0 ? "+" : "") + std::to_string(transpose) + " semitones");
    std::string s;
    for (size_t i = 0; i < what.size(); i++)
        s += (i ? (i + 1 == what.size() ? " and " : ", ") : "") + what[i];
    return s;
}

std::string Ui::performText(int a) const
{
    char m[48];
    switch (a)
    {
        case kActFill:
            return E().getPulseBoost() > 0 ? "FILL +" + std::to_string(E().getPulseBoost()) : "";
        case kActFreeze:
            if (!E().isFrozen())
                return "";
            snprintf(m, sizeof(m), morph ? "FREEZE > %d.%d" : "FREEZE", morph / 1000, morph % 1000 / 100);
            return std::string(m) + (P().octaves() > 0 ? " +" + std::to_string(P().octaves()) + " OCT" : "");
        case kActHeat:
            return heating ? std::string(heatDir > 0 ? "HEAT " : "COOL ") +
                                 std::to_string(static_cast<int>(heat * 100 + 0.5f)) + "%"
                           : "";
        case kActModes:
            return E().getModeOverride() >= 0 ? std::string("ALL ") + noteModeName(static_cast<NoteMode>(E().getModeOverride())) : "";
        case kActChords:
            if (E().getChordOverride() < 0)
                return "";
            snprintf(m, sizeof(m), E().getChordInversion() ? "ALL %s INV %+d" : "ALL %s",
                     chordTypeName(static_cast<ChordType>(E().getChordOverride())), E().getChordInversion());
            return m;
        case kActSpeed:
            return E().getSpeedOverride() != Engine::kSpeedOff
                       ? kPerformSpeedNames[wrapPick(pickSpeed, countOf(kPerformSpeeds))]
                       : "";
        case kActSpread:
            return E().getChordSpreadOverride() >= 0
                       ? std::string("SPREAD ") + chordSpreadName(static_cast<uint8_t>(E().getChordSpreadOverride()))
                       : "";
        case kActTranspose:
            return E().getTransposeOverride() != 0
                       ? std::string("TRANSPOSE ") + kPerformTransposeNames[wrapPick(pickTranspose, countOf(kPerformTransposes))]
                       : "";
        default:
            return "";
    }
}

bool Ui::performingAny() const
{
    for (int a = 0; a < kPerformActions; a++)
        if (actionActive(a))
            return true;
    return rangeLift > 0;
}

// The header's pill while one's on: what's playing, in amber.
void Ui::drawPerform(Canvas& c, int x, int y, int w, int h)
{
    std::string text;
    for (int a = 0; a < kPerformActions; a++)
    {
        std::string t = performText(a);
        if (t.empty())
            continue;
        if (a == kActFill && rangeLift > 0)
            t += "  RANGE +" + std::to_string(rangeLift);
        for (int k = 0; k < 3; k++)
            if (stuck[k] && performAct[k] == a)
                t += " STUCK";
        text += (text.empty() ? "" : "  ") + t;
    }
    if (rangeLift > 0 && performText(kActFill).empty())
        text += (text.empty() ? "" : "  ") + std::string("RANGE +") + std::to_string(rangeLift);
    for (char& ch : text)
        ch = static_cast<char>(toupper(static_cast<unsigned char>(ch)));
    c.rect(x, y, w, h, kPulse, 12, 52);
    char buf[96];
    snprintf(buf, sizeof(buf), "%s", text.c_str());
    fit(c, buf, w - 20, 18, Weight::bold);
    label(c, x + w / 2, y + h / 2, buf, kPulse, 18, Weight::bold, Align::center);
}

// The Lanes page: the D-pad moves through the list of lanes, then the
// editor's settings and steps; A + D-pad changes what's picked; A + B
// clears a step.
bool Ui::laneAct(Button b, bool repeat)
{
    const bool editing = held[static_cast<int>(Button::a)];
    const bool dir = b == Button::up || b == Button::down || b == Button::left || b == Button::right;
    if (dir && editing)
    {
        const int d = b == Button::up || b == Button::right ? 1 : -1;
        if (!(laneList && repeat)) // on / off: once a press
            laneEdit(d, b == Button::up || b == Button::down);
        return true;
    }
    if (b == Button::b && editing)
    {
        if (!laneList && laneRow == 0 && lane == kNotesLane && laneCol == 3)
        {
            if (transformNotes(E(), channel, transformChoice))
                say(std::string(kTransformNames[transformChoice]) + ": channel " + std::to_string(channel + 1) +
                    "'s notes");
            return true;
        }
        if (!laneList && laneRow > 0 && lane == kNotesLane)
        {
            // A note tied to the one before plays with it, as a chord (at most
            // kMaxEntryNotes together).
            const Rhythm r = E().getRhythm(channel);
            const int i = laneCol;
            if (i == 0 || i >= r.noteCount)
                return true;
            uint16_t ties = static_cast<uint16_t>(r.tieMask ^ (1u << i));
            int run = 1;
            for (int k = 1; k < r.noteCount; k++)
            {
                run = (ties & (1u << k)) ? run + 1 : 1;
                if (run > kMaxEntryNotes)
                {
                    say("A chord can have up to 6 notes");
                    return true;
                }
            }
            setNoteList(channel, r, r.noteCount, ties);
        }
        else if (!laneList && laneRow > 0)
        {
            Expression x = E().getExpression(channel);
            laneRef(x, lane).step[(laneRow - 1) * kLaneColumns + laneCol] = lane == 0 ? 0 : kLaneNone;
            E().setExpression(channel, x);
        }
        return true;
    }
    if (!dir)
        return false;

    if (laneList)
    {
        if (b == Button::up || b == Button::down)
            lane = laneAt((lanePos(lane) + (b == Button::down ? 1 : kLaneListCount - 1)) % kLaneListCount);
        if (lane == kNotesLane && laneRow > 1)
            laneRow = 1;
        else if (b == Button::right && !repeat)
            laneList = false;
        if (laneRow == 0 && laneCol >= laneRowCount(*this))
            laneCol = laneRowCount(*this) - 1;
        return true;
    }

    switch (b)
    {
        case Button::up:
            if (laneRow > 0)
                laneRow--;
            break;
        case Button::down:
            if (laneRow < (lane == kNotesLane ? 1 : 2))
                laneRow++;
            break;
        case Button::left:
            if (laneCol > 0)
                laneCol--;
            else if (!repeat)
                laneList = true;
            break;
        default:
            laneCol++;
            break;
    }
    const int cols = laneRow == 0 ? laneRowCount(*this) : kLaneColumns;
    if (laneCol >= cols)
        laneCol = cols - 1;
    return true;
}

void Ui::laneEdit(int delta, bool coarse)
{
    // In the list: on / off (the notes: nothing; they play in SEQ mode).
    if (laneList && lane == kNotesLane)
        return;
    if (laneList)
    {
        Expression x = E().getExpression(channel);
        bool& on = *laneRef(x, lane).on;
        on = !on;
        E().setExpression(channel, x);
        return;
    }
    if (laneRow == 0)
    {
        const Row& r = laneRows(*this)[laneCol];
        const int hi = rowHi(*this, r);
        int v = r.get(*this) + delta * (coarse ? r.coarse : 1);
        v = v < r.lo ? r.lo : (v > hi ? hi : v);
        if (v != r.get(*this))
            r.set(*this, v);
        return;
    }

    // A note: by a semitone, or an octave; past the end, the list grows to it.
    if (lane == kNotesLane)
    {
        Rhythm r = E().getRhythm(channel);
        const int i = laneCol;
        int count = r.noteCount;
        if (i >= count)
        {
            for (int k = count; k <= i; k++)
                r.notes[k] = r.notes[count - 1];
            count = i + 1;
        }
        int v = r.notes[i] + delta * (coarse ? 12 : 1);
        r.notes[i] = static_cast<uint8_t>(v < 0 ? 0 : (v > 127 ? 127 : v));
        setNoteList(channel, r, count, r.tieMask);
        return;
    }

    // A step: by 1, or (up / down) by an octave for pitch, 4 otherwise.
    Expression x = E().getExpression(channel);
    LaneRef r = laneRef(x, lane);
    int8_t& s = r.step[(laneRow - 1) * kLaneColumns + laneCol];
    const int step = !coarse ? 1 : (lane == 0 ? (x.shift.units == ShiftUnits::scaleSteps ? 7 : 12) : 4);
    int v = s + delta * step;
    v = v < laneLo(lane) ? laneLo(lane) : (v > laneHi(lane) ? laneHi(lane) : v);
    if (v == s)
        return;
    s = static_cast<int8_t>(v);
    // Drawing on a lane that's off turns it on, so the change is heard.
    if (!*r.on)
    {
        *r.on = true;
        say(std::string(kLaneNames[lane]) + " lane on");
    }
    E().setExpression(channel, x);
}

//------------------------------------------------------------------------------
// Screen

void Ui::draw(Canvas& c)
{
    struct Help
    {
        Ui& u;
        Canvas& c;
        ~Help()
        {
            if (u.helpOpen)
                u.drawHelp(c);
        }
    } help{*this, c};
    c.rect(0, 0, kWidth, kHeight, kBg);
    drawHeader(c);
    drawChannels(c);
    drawPanel(c);
    drawFooter(c);
}

void Ui::drawHeader(Canvas& c)
{
    char buf[64];
    const bool playing = P().isPlaying();
    const int cy = kHeaderY + kHeaderH / 2;
    c.rect(kMargin, kHeaderY, kWidth - 2 * kMargin, kHeaderH, kCard, 16);

    // Play: a triangle on the accent; stopped: a square.
    const int bx = kMargin + 12, by = kHeaderY + 10, bs = kHeaderH - 20;
    c.rect(bx, by, bs, bs, playing ? kAccent : kFaint, 12);
    if (playing)
        c.playSign(bx + bs / 2 - 8, cy - 10, 20, kCard);
    else
        c.rect(bx + bs / 2 - 8, cy - 8, 16, 16, kDim, 3);

    int x = bx + bs + 18;
    snprintf(buf, sizeof(buf), "%d", static_cast<int>(P().getTempo() + 0.5f));
    x += label(c, x, cy, buf, kText, kTitle, Weight::bold);
    label(c, x + 8, cy, "BPM", kDim, kSmall, Weight::bold);

    const Key k = E().getActiveGlobalKey();
    x = 280;
    x += label(c, x, cy, rootName(k.root), kText, kBody, Weight::bold);
    const int tabsX = 440, tabW = 70;
    snprintf(buf, sizeof(buf), "%s", scaleName(k.scale));
    fit(c, buf, tabsX - 20 - (x + 10), kBody);
    label(c, x + 10, cy, buf, kSoft, kBody);

    // The pages (L2 / R2).
    static const char* const pages[kPages] = {"Settings", "Mods", "Lanes", "Mixer", "Synth", "Sets"};
    c.rect(tabsX, by, kPages * tabW + 8, bs, kBg, 12);
    for (int i = 0; i < kPages; i++)
    {
        if (i == page)
            c.rect(tabsX + 4 + i * tabW, by + 4, tabW, bs - 8, kAccent, 9, 46);
        label(c, tabsX + 4 + i * tabW + tabW / 2, cy, pages[i], i == page ? kAccent : kDim, 15, Weight::bold,
              Align::center);
    }

    // While a performance button's held, its pill; else the beat in the
    // bar, and the level.
    if (held[static_cast<int>(Button::select)])
    {
        // Select held: what it does to the channel's notes, and whose
        // mute Select + B is.
        char sel[96];
        snprintf(sel, sizeof(sel), "^v 8ve  >5th <4th  X rev  Z x2  A undo  B mute %s", kScopeNames[sceneScope]);
        c.rect(868, by, kWidth - kMargin - 10 - 868, bs, kAccent, 12, 46);
        label(c, 868 + (kWidth - kMargin - 10 - 868) / 2, cy, sel, kAccent, 14, Weight::bold, Align::center);
    }
    else if (held[static_cast<int>(Button::b)] && bArmed)
    {
        c.rect(868, by, 200, bs, kAccent, 12, 46);
        label(c, 968, cy, "^v pulses   <> rotate", kAccent, 15, Weight::bold, Align::center);
    }
    else if (held[static_cast<int>(Button::c)] && cArmed)
    {
        c.rect(868, by, 200, bs, kAccent, 12, 46);
        label(c, 968, cy, "^IV  >V  vbVII  <vi", kAccent, 15, Weight::bold, Align::center);
    }
    else if (performingAny())
        drawPerform(c, 868, by, 200, bs);
    else if (playing && anythingPending())
    {
        // What's waiting lands at the launch point: how far off it is.
        const int beats = (launchRemaining() + kMicroStepsPerBar / 4 - 1) / (kMicroStepsPerBar / 4);
        char when[32];
        if (beats <= 0)
            snprintf(when, sizeof(when), "lands now");
        else
            snprintf(when, sizeof(when), "lands in %d beat%s", beats, beats == 1 ? "" : "s");
        c.rect(868, by, 200, bs, kAccent, 12, 30);
        label(c, 968, cy, when, kAccent, 17, Weight::bold, Align::center);
    }
    else
    {
        const int beat = playing ? static_cast<int>(E().getBarMicroStep() / (kMicroStepsPerStep * 4)) : -1;
        for (int i = 0; i < 4; i++)
            c.rect(880 + i * 20, cy - 5, 10, 10, i == beat ? kAccent : kFaint, 5);
        const int meterX = 968, meterW = 96;
        if (P().sound().recorder().recording())
        {
            // Recording: the time in place of the level.
            const int secs = static_cast<int>(P().sound().recorder().seconds());
            char rt[24];
            snprintf(rt, sizeof(rt), "REC %d:%02d", secs / 60, secs % 60);
            c.rect(meterX - 6, by, meterW + 12, bs, kMuted, 12, 60);
            label(c, meterX + meterW / 2, cy, rt, kText, 15, Weight::bold, Align::center);
        }
        else
        {
            const int level = static_cast<int>(P().peak() * meterW);
            c.rect(meterX, cy - 3, meterW, 6, kFaint, 3);
            c.rect(meterX, cy - 3, level > meterW ? meterW : level, 6, P().peak() > 0.98f ? kMuted : kSoft, 3);
        }
    }

    if (E().isProgressing())
    {
        char chord[16];
        const Progression& p = E().getProgression();
        progressionChordName(p.slot[E().getProgressionSlot()], E().getProgressionHome().root, chord, sizeof(chord));
        const int w = c.textWidth(chord, kBody, Weight::bold) + 36;
        const int right = kWidth - kMargin - 10;
        c.rect(right - w, by, w, bs, kPulse, 12, 36);
        label(c, right - w / 2, cy, chord, kPulse, kBody, Weight::bold, Align::center);
    }
}

void Ui::drawChannels(Canvas& c)
{
    char buf[32];
    for (int ch = 0; ch < kChannels; ch++)
    {
        const int top = kChannelsY + ch * kChannelLine;
        const int cy = top + kChannelLine / 2;
        const Expression x = E().getExpression(ch);
        Rhythm r = E().getActiveRhythm(ch);
        // A rhythm change waiting for the launch point (B + the D-pad, the
        // Steps, Pulses or Rotate rows): shown beside what's playing.
        Rhythm next = E().getRhythm(ch);
        const bool preview = P().isPlaying() && (E().hasPendingChange(ch) || inStack(ch)) &&
                             (next.steps != r.steps || next.pulses != r.pulses || next.rotation != r.rotation ||
                              next.forceOn != r.forceOn || next.forceOff != r.forceOff);
        // Fill held: the extra pulses it's playing.
        if (E().getPulseBoost() > 0)
        {
            const int p = r.pulses + E().getPulseBoost();
            r.pulses = static_cast<uint8_t>(p > r.steps ? r.steps : p);
            const int q = next.pulses + E().getPulseBoost();
            next.pulses = static_cast<uint8_t>(q > next.steps ? next.steps : q);
        }
        const bool here = ch == channel;
        if (here)
        {
            c.rect(kMargin, top + 2, kWidth - 2 * kMargin, kChannelLine - 4, kCard, 12);
            c.rect(kMargin, top + 10, 4, kChannelLine - 20, kAccent, 2);
        }
        const uint32_t ink = !x.enabled ? kDim : (x.muted ? kMuted : kText);

        snprintf(buf, sizeof(buf), "%d", ch + 1);
        label(c, kMargin + 28, cy, buf, inStack(ch) ? kPulse : (here ? kAccent : kDim), kRowText, Weight::bold,
              Align::center);
        const char* name = soundName(ch);
        snprintf(buf, sizeof(buf), "%s", name);
        fit(c, buf, kStripX - 72 - 20, kBody);
        label(c, 72, cy, buf, ink, kBody, here ? Weight::bold : Weight::regular);

        // The rhythm: pulses lit, the step playing marked. With a change
        // waiting: pulses staying solid, ones going faded, ones coming as
        // outlines (a new step count: the new pattern, all outlines).
        const bool newSteps = preview && next.steps != r.steps;
        const Rhythm& shown = newSteps ? next : r;
        const int steps = shown.steps ? shown.steps : 1;
        int w = kStripW / steps;
        if (w > 44)
            w = 44;
        const int gap = w > 16 ? 6 : 3;
        const int cur = P().isPlaying() && !newSteps ? E().getCurrentStep(ch) : -1;
        const uint32_t lit = x.enabled ? (x.muted ? kMuted : kPulse) : kDim;
        for (int i = 0; i < steps; i++)
        {
            const bool now = !newSteps && stepIsPulse(r, static_cast<uint8_t>(i));
            const bool then = preview ? stepIsPulse(next, static_cast<uint8_t>(i)) : now;
            const int px = kStripX + i * w, pw = w - gap, rad = pw < 12 ? pw / 2 : 6;
            if (i == cur && x.enabled)
                c.rect(px, cy - 12, pw, 24, now ? kHead : kStepHead, rad);
            else if (now && then)
                c.rect(px, cy - 12, pw, 24, lit, rad);
            else if (now) // going
            {
                c.rect(px, cy - 12, pw, 24, kStep, rad);
                c.rect(px, cy - 12, pw, 24, lit, rad, 70);
            }
            else
                c.rect(px, cy - 12, pw, 24, kStep, rad);
            if (then && !now) // coming
            {
                c.rect(px, cy - 12, pw, 24, lit, rad);
                c.rect(px + 3, cy - 9, pw - 6, 18, i == cur ? kStepHead : kStep, rad > 3 ? rad - 3 : 1);
            }
        }

        uint8_t notes[kMaxVoices];
        const uint8_t n = E().getLastNotes(ch, notes);
        if (preview)
        {
            // What's coming, in amber, where the note usually is.
            snprintf(buf, sizeof(buf), "> %d/%d", next.pulses, next.steps);
            if (next.rotation != r.rotation)
                snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), " r%d", next.rotation);
            label(c, kStripX + kStripW + 16, cy, buf, kPulse, kRowText, Weight::bold);
        }
        else if (n && x.enabled)
        {
            noteName(notes[0], buf, sizeof(buf));
            if (n > 1)
                snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), " +%d", n - 1);
            label(c, kStripX + kStripW + 16, cy, buf, x.muted ? kMuted : kSoft, kRowText);
        }
    }
}

void Ui::drawRow(Canvas& c, const Row& r, int x0, int top, int w, bool here)
{
    char buf[64];
    int v = r.get(*this);
    if (here && pending && pendingRow == &r)
        v = pendingValue;
    if (rowHi(*this, r) < r.lo)
        snprintf(buf, sizeof(buf), "-");
    else
        r.fmt(*this, v, buf, sizeof(buf));
    drawCell(c, r.label, buf, x0, top, w, here);
    // The Prog row: a dot for how the progression shown fits the key (teal
    // fits, amber borrows notes, red starts in another key).
    if (strcmp(r.label, "Prog") == 0)
    {
        const int i = progAtPosition(v);
        if (!isOneShot(i))
        {
            const ProgFit f = progressionFit(progAt(i), E().getGlobalKey());
            const uint32_t ink = f.kind == ProgFitKind::fits ? kAccent : (f.kind == ProgFitKind::borrows ? kPulse : kMuted);
            const int lx = x0 + 24 + c.textWidth(r.label, kRowText, here ? Weight::bold : Weight::regular) + 14;
            c.rect(lx, top + kPanelLine / 2 - 5, 10, 10, ink, 5);
        }
    }
}

// A setting's line: its label at the left, its value at the right; picked,
// it's lit, and while A is held its value sits between arrows.
void Ui::drawCell(Canvas& c, const char* name, const char* value, int x0, int top, int w, bool here)
{
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", value);
    const bool editing = here && held[static_cast<int>(Button::a)];
    const int cy = top + kPanelLine / 2;
    const bool narrow = w < 400; // the modulators', effects' and synth's cards
    const int pad = narrow ? 18 : 24;
    const int size = narrow ? 21 : kRowText;
    if (here)
        c.rect(x0 + 8, top, w - 16, kPanelLine, kAccent, 8, editing ? 64 : 34);

    const int lw = label(c, x0 + pad, cy, name, here ? kAccent : kDim, size, here ? Weight::bold : Weight::regular);
    int right = x0 + w - pad;
    if (editing)
    {
        c.playSign(right - 10, cy - 5, 10, kAccent);
        right -= 22;
    }
    fit(c, buf, right - (x0 + pad + lw + 16) - (editing ? 22 : 0), size, Weight::bold);
    const int vw = label(c, right, cy, buf, editing ? kHead : kText, size, Weight::bold, Align::right);
    if (editing)
        c.playSign(right - vw - 22, cy - 5, 10, kAccent, true);
}

void Ui::drawPanel(Canvas& c)
{
    if (page == 1)
    {
        drawMods(c);
        return;
    }
    if (page == 2)
    {
        drawLanes(c);
        return;
    }
    if (page == 3)
    {
        drawMixer(c);
        return;
    }
    if (page == 4)
    {
        drawSynth(c);
        return;
    }
    if (page == 5)
    {
        drawSets(c);
        return;
    }
    const int h = kPanelRows * kPanelLine + 2 * kPanelPad;
    c.rect(kLeftX, kPanelY, kLeftW, h, kCard, 16);
    c.rect(kRightX, kPanelY, kRightW, h, kCard, 16);
    for (int col = 0; col < 2; col++)
    {
        // More rows than fit: the window follows the cursor, with a line
        // at the bottom saying how many are above and below.
        const int n = rowCount(col);
        const int shown = n > kPanelRows ? kPanelRows - 1 : n;
        int first = 0;
        if (n > shown)
        {
            first = row[col] - shown / 2;
            first = first < 0 ? 0 : (first > n - shown ? n - shown : first);
        }
        const int x0 = col == 0 ? kLeftX : kRightX, w = col == 0 ? kLeftW : kRightW;
        for (int i = first; i < n && i < first + shown; i++)
            drawRow(c, rowAt(col, i), x0, kPanelY + kPanelPad + (i - first) * kPanelLine, w,
                    col == column && i == row[col]);
        if (n > shown)
        {
            char more[40];
            snprintf(more, sizeof(more), "^ %d above      %d below v", first, n - first - shown);
            label(c, x0 + w / 2, kPanelY + h - 22, more, kDim, 14, Weight::regular, Align::center);
        }
    }
}

// The selected channel's four modulators, side by side: each with a graph
// of its recent values and the settings that apply to its shape and
// destination.
void Ui::drawMods(Canvas& c)
{
    const int h = kPanelRows * kPanelLine + 2 * kPanelPad;
    const int gap = 12;
    const int w = (kWidth - 2 * kMargin - (kModsPerChannel - 1) * gap) / kModsPerChannel;
    const int saved = mod;
    const Expression x = E().getExpression(channel);
    for (int m = 0; m < kModsPerChannel; m++)
    {
        const int x0 = kMargin + m * (w + gap);
        const bool here = m == mod;
        const Mod md = masterMods ? P().sound().masterMod(m) : x.mod[m];
        const bool on = md.dest != ModDest::off;
        if (here)
            c.rect(x0 - 2, kPanelY - 2, w + 4, h + 4, kAccent, 18, 150);
        c.rect(x0, kPanelY, w, h, kCard, 16);

        // A badge with its letter, and where it goes.
        // The master modulators (M1-M4) move the effects.
        char letter[3] = {static_cast<char>(masterMods ? 'M' : 'A' + m), static_cast<char>(masterMods ? '1' + m : 0), 0};
        const int cy = kPanelY + 34;
        c.rect(x0 + 16, cy - 16, masterMods ? 40 : 32, 32, on ? kAccent : kFaint, 16);
        label(c, x0 + (masterMods ? 36 : 32), cy, letter, on ? kCard : kDim, masterMods ? 17 : 19, Weight::bold,
              Align::center);
        char dest[32];
        snprintf(dest, sizeof(dest), "%s", on ? modDestName(md.dest) : "Off");
        if (masterMods)
            snprintf(dest, sizeof(dest), "%s", on ? Sound::fxTargetName(md.cc) : "Off");
        else if (md.dest == ModDest::cc && Sound::targetOfCc(md.cc) >= 0)
            snprintf(dest, sizeof(dest), "%s", targetName(Sound::targetOfCc(md.cc)));
        else if (md.dest == ModDest::cc)
            snprintf(dest, sizeof(dest), "CC %d", md.cc);
        else if (md.dest == ModDest::modAmount || md.dest == ModDest::modRate)
            snprintf(dest, sizeof(dest), "%c %s", 'A' + md.target, md.dest == ModDest::modAmount ? "depth" : "rate");
        fit(c, dest, w - 84, 22, Weight::bold);
        label(c, x0 + (masterMods ? 68 : 60), cy, dest, on ? kText : kDim, 22, Weight::bold);

        // The graph: the last two seconds, newest at the right. Smooth
        // shapes swing both ways round the middle, Euclidean ones push up.
        const int gx = x0 + 14, gy = kPanelY + 66, gw = w - 28, gh = 76;
        c.rect(gx, gy, gw, gh, kBg, 10);
        const bool bipolar = masterMods || !isEuclidShape(md.shape);
        const int base = bipolar ? gy + gh / 2 : gy + gh - 8;
        const int span = bipolar ? gh / 2 - 8 : gh - 16;
        if (bipolar)
            c.rect(gx + 8, base, gw - 16, 1, kFaint);
        const uint32_t ink = on ? (here ? kAccent : kSoft) : kDim;
        const int16_t* hist = masterMods ? masterHistory[m] : history[channel][m];
        int prevY = -1;
        for (int k = 0; k < kHistory; k++)
        {
            const int v = hist[(historyAt + 1 + k) % kHistory];
            const int px = gx + 8 + k * (gw - 16) / kHistory;
            const int pw = gx + 8 + (k + 1) * (gw - 16) / kHistory - px;
            const int y = base - v * span / 1000;
            c.rect(px, y < base ? y : base, pw, y < base ? base - y : y - base, ink, 0, 40);
            const int top = prevY < 0 ? y : (prevY < y ? prevY : y);
            const int bot = prevY < 0 ? y : (prevY > y ? prevY : y);
            c.rect(px, top - 1, pw, bot - top + 3, ink);
            prevY = y;
        }

        // Its settings (the rows read the selected modulator, so point it
        // at this one while drawing).
        mod = m;
        int top = kPanelY + 156;
        const Row* rows = modRows(*this);
        for (int i = 0; i < modRowCount(*this); i++)
        {
            if (!rowShown(*this, rows[i]))
                continue;
            drawRow(c, rows[i], x0, top, w, here && i == modRow);
            top += kPanelLine;
        }
        mod = saved;
    }
}

// The Lanes page: the channel's lanes in a list at the left, the one picked
// in an editor beside it: its settings, then its 32 steps as two rows of
// bars, the ones past its length dimmed and the one playing lit.
// The SEQ notes' editor: Notes, Order and Mode as chips, then the notes,
// one a cell, as bars by pitch; a note tied to the one before is joined to
// it (a chord), and the entry playing is ringed in amber.
void Ui::drawNotes(Canvas& c, int ex, int ew, int h)
{
    char buf[48];
    const bool editing = held[static_cast<int>(Button::a)];
    const Rhythm r = E().getRhythm(channel);
    const bool seq = r.mode == NoteMode::seq;
    c.rect(ex, kPanelY, ew, h, kCard, 16);
    const int hy = kPanelY + 34;
    const int tx = ex + 24 + label(c, ex + 24, hy, "Notes", kText, kBody, Weight::bold);
    if (!laneList && laneRow == 0 && laneCol == 3)
    {
        // On the Transform chip: how to use it, as keycaps.
        int x = tx + 20;
        auto cap = [&](const char* keys, const char* what, uint32_t ink) {
            const int kw = c.textWidth(keys, 15, Weight::bold) + 16;
            c.rect(x, hy - 13, kw, 26, kFaint, 7);
            label(c, x + kw / 2, hy, keys, kText, 15, Weight::bold, Align::center);
            x += kw + 8;
            x += label(c, x, hy, what, ink, 17) + 18;
        };
        char apply[40];
        snprintf(apply, sizeof(apply), "apply %s", kTransformNames[transformChoice]);
        cap("A + < >", "pick", kSoft);
        cap("A + B", apply, kPulse);
    }
    else
        label(c, tx + 16, hy, seq ? "SEQ plays these, one a pulse; tied notes play together"
                                  : "Only heard in SEQ mode: set Mode to SEQ",
              seq ? kDim : kPulse, 18);

    int cx = ex + 16;
    const int chipY = kPanelY + 64, chipH = 44;
    for (int i = 0; i < 4; i++)
    {
        const Row& row = kNoteRows[i];
        const bool here = !laneList && laneRow == 0 && laneCol == i;
        row.fmt(*this, row.get(*this), buf, sizeof(buf));
        const int lw = c.textWidth(row.label, 16), vw = c.textWidth(buf, 20, Weight::bold);
        const int w = lw + vw + 44;
        c.rect(cx, chipY, w, chipH, here ? kAccent : kBg, 12, here ? (editing ? 70 : 40) : 255);
        label(c, cx + 16, chipY + chipH / 2, row.label, here ? kAccent : kDim, 16);
        label(c, cx + 28 + lw, chipY + chipH / 2, buf, here && editing ? kHead : kText, 20, Weight::bold);
        cx += w + 10;
    }

    // The next entry's notes.
    // The entry playing (its notes, the chord's all of them).
    const int sounding = seqPlaying[channel];
    const int nowFrom = sounding >= 0 ? entryStart(r, static_cast<uint8_t>(sounding)) : -1;
    const int nowTo = sounding >= 0 ? nowFrom + entryLength(r, static_cast<uint8_t>(sounding)) : -1;
    const bool playing = P().isPlaying() && seq;

    const int gx = ex + 24, gw = ew - 48, cellGap = 8;
    const int cw = (gw - (kMaxNotes - 1) * cellGap) / kMaxNotes;
    const int top = chipY + chipH + 22;
    const int cellH = kPanelY + h - 20 - top - 36;
    for (int i = 0; i < kMaxNotes; i++)
    {
        const int px = gx + i * (cw + cellGap);
        const bool inside = i < r.noteCount;
        const bool here = !laneList && laneRow == 1 && laneCol == i;
        const bool tied = inside && i > 0 && (r.tieMask & (1u << i));
        if (tied) // joined to the one before
            c.rect(px - cellGap - 2, top + cellH / 2 - 3, cellGap + 4, 6, kAccent, 3);
        if (here)
            c.rect(px - 3, top - 3, cw + 6, cellH + 6, kAccent, 12, editing ? 255 : 170);
        else if (playing && inside && i >= nowFrom && i < nowTo)
            c.rect(px - 3, top - 3, cw + 6, cellH + 6, kPulse, 12, 160);
        c.rect(px, top, cw, cellH, inside ? kStep : kBg, 10);
        if (!inside)
        {
            label(c, px + cw / 2, top + cellH - 17, "-", kFaint, 15, Weight::bold, Align::center);
            continue;
        }
        // A bar by pitch: C1 (24) at the bottom to C8 (96) at the top.
        const int n = r.notes[i];
        const int barTop = top + 26, barBot = top + cellH - 34;
        const int len = (n < 24 ? 0 : (n > 96 ? 72 : n - 24)) * (barBot - barTop) / 72;
        c.rect(px + 6, barBot - len - 4, cw - 12, 8, seq ? kPulse : kDim, 4);
        c.rect(px + cw / 2 - 1, barBot - len + 4, 2, len > 4 ? len - 4 : 0, kFaint);
        snprintf(buf, sizeof(buf), "%d", i + 1);
        label(c, px + cw / 2, top + 14, buf, kDim, 13, Weight::bold, Align::center);
        noteName(n, buf, sizeof(buf));
        label(c, px + cw / 2, top + cellH - 17, buf, here && editing ? kHead : kText, 15, Weight::bold, Align::center);
    }
    label(c, gx, top + cellH + 22,
          "A + left / right: a semitone.  A + up / down: an octave.  A + B: tie to the note before (a chord).", kDim, 15);
}

void Ui::drawLanes(Canvas& c)
{
    char buf[48];
    const int h = kPanelRows * kPanelLine + 2 * kPanelPad;
    const int listW = 260, gap = 12;
    const int ex = kMargin + listW + gap, ew = kWidth - kMargin - ex;
    Expression x = E().getExpression(channel);
    const bool editing = held[static_cast<int>(Button::a)];

    // The list.
    c.rect(kMargin, kPanelY, listW, h, kCard, 16);
    const int line = (h - 2 * kPanelPad) / kLaneListCount;
    const Rhythm rhythm = E().getRhythm(channel);
    const bool seq = rhythm.mode == NoteMode::seq;
    for (int pos = 0; pos < kLaneListCount; pos++)
    {
        const int l = laneAt(pos);
        const int top = kPanelY + kPanelPad + pos * line;
        const bool here = l == lane;
        bool on;
        if (l == kNotesLane)
        {
            on = seq;
            snprintf(buf, sizeof(buf), seq ? "SEQ  %d notes" : "%d notes (in SEQ)", rhythm.noteCount);
        }
        else
        {
            const LaneRef r = laneRef(x, l);
            on = *r.on;
            snprintf(buf, sizeof(buf), "%s  %d steps", on ? "On" : "Off", *r.length);
        }
        if (here)
            c.rect(kMargin + 8, top + 4, listW - 16, line - 8, kAccent, 10, laneList ? (editing ? 64 : 46) : 20);
        c.rect(kMargin + 24, top + line / 2 - 5, 10, 10, on ? kAccent : kFaint, 5);
        label(c, kMargin + 46, top + line / 2 - 10, l == kNotesLane ? "Notes" : kLaneNames[l], here ? kText : kSoft, 21,
              here ? Weight::bold : Weight::regular);
        label(c, kMargin + 46, top + line / 2 + 14, buf, kDim, 15);
    }
    if (lane == kNotesLane)
    {
        drawNotes(c, ex, ew, h);
        return;
    }

    // The editor: its name, what it does, and whether a progression is
    // overriding it.
    const LaneRef r = laneRef(x, lane);
    const bool on = *r.on;
    c.rect(ex, kPanelY, ew, h, kCard, 16);
    const int hy = kPanelY + 34;
    int tx = ex + 24;
    tx += label(c, tx, hy, kLaneNames[lane], kText, kBody, Weight::bold);
    const char* about = kLaneAbout[lane];
    uint32_t aboutInk = kDim;
    char aboutBuf[96];
    if (lane == 0 && E().isProgressing() && E().getProgressionMutesLanes())
        about = "Off while the progression plays";
    if (lane == 1 + static_cast<int>(LaneKind::sample))
    {
        // The step picked's sound in full (the cells cut names short).
        const int i = laneRow > 0 ? (laneRow - 1) * kLaneColumns + laneCol : -1;
        if (x.output != ChannelOutput::sampler)
        {
            about = "Heard on a Mono output: set Output to Mono (Settings)";
            aboutInk = kPulse;
        }
        else if (!laneList && i >= 0 && i < kShiftSteps && r.step[i] >= 0)
        {
            snprintf(aboutBuf, sizeof(aboutBuf), "Step %d: %s", i + 1,
                     P().sound().presetName(P().sound().monoSound(r.step[i])));
            about = aboutBuf;
            aboutInk = kText;
        }
    }
    if (lane == 1 + static_cast<int>(LaneKind::grace) && !laneList && laneRow > 0)
    {
        // The step picked's grace in words.
        const int i = (laneRow - 1) * kLaneColumns + laneCol;
        if (i >= 0 && i < kShiftSteps && r.step[i] >= 0)
        {
            snprintf(aboutBuf, sizeof(aboutBuf), "Step %d: %s", i + 1, graceName(static_cast<Grace>(r.step[i])));
            about = aboutBuf;
            aboutInk = kText;
        }
    }
    label(c, tx + 16, hy, about, aboutInk, 18);

    // Its settings, as chips.
    int cx = ex + 16;
    const int chipY = kPanelY + 64, chipH = 44;
    for (int i = 0; i < laneRowCount(*this); i++)
    {
        const Row& row = kLaneRows[i];
        const bool here = !laneList && laneRow == 0 && laneCol == i;
        row.fmt(*this, row.get(*this), buf, sizeof(buf));
        if (i == 2 && laneFixedAdvance(lane))
            copyText(buf, sizeof(buf), "Cycle");
        const int lw = c.textWidth(row.label, 16), vw = c.textWidth(buf, 20, Weight::bold);
        const int w = lw + vw + 44;
        c.rect(cx, chipY, w, chipH, here ? kAccent : kBg, 12, here ? (editing ? 70 : 40) : 255);
        label(c, cx + 16, chipY + chipH / 2, row.label, here ? kAccent : kDim, 16);
        label(c, cx + 28 + lw, chipY + chipH / 2, buf, here && editing ? kHead : kText, 20, Weight::bold);
        cx += w + 10;
    }

    // The steps.
    const int gx = ex + 24, gw = ew - 48;
    const int cellGap = 8;
    const int cw = (gw - (kLaneColumns - 1) * cellGap) / kLaneColumns;
    const int rowsTop = chipY + chipH + 22;
    const int rowH = (kPanelY + h - 20 - rowsTop - 16) / 2;
    const int playing = P().isPlaying() ? lanePlaying(channel, lane) : -1;
    for (int i = 0; i < kShiftSteps; i++)
    {
        const int gr = i / kLaneColumns, gc = i % kLaneColumns;
        const int px = gx + gc * (cw + cellGap);
        const int py = rowsTop + gr * (rowH + 16);
        const bool inside = i < *r.length;
        const bool here = !laneList && laneRow == gr + 1 && laneCol == gc;
        const bool now = i == playing && on;
        const int v = r.step[i];

        if (here)
            c.rect(px - 3, py - 3, cw + 6, rowH + 6, kAccent, 12, editing ? 255 : 170);
        c.rect(px, py, cw, rowH, now ? kStepHead : (inside ? kStep : kBg), 10);

        // The bar: pitch both ways from the middle, other lanes up from
        // the bottom by their value (none: no bar).
        const int barTop = py + 26, barBot = py + rowH - 34, barH = barBot - barTop;
        const uint32_t ink = !inside ? kFaint : (!on ? kDim : (now ? kHead : (lane == 0 ? kPulse : kAccent)));
        if (lane == 0)
        {
            const int mid = barTop + barH / 2;
            const int len = v * (barH / 2) / kMaxShift;
            if (v)
                c.rect(px + 6, len > 0 ? mid - len : mid, cw - 12, len > 0 ? len : -len, ink, 4);
            c.rect(px + 6, mid, cw - 12, 1, inside ? kDim : kFaint);
        }
        else if (v >= 0)
        {
            const int len = (v + 1) * barH / (laneHi(lane) + 1);
            c.rect(px + 6, barBot - len, cw - 12, len, ink, 4);
        }

        // Its number every four, and its value.
        if (gc % 4 == 0)
        {
            snprintf(buf, sizeof(buf), "%d", i + 1);
            label(c, px + cw / 2, py + 14, buf, inside ? kDim : kFaint, 13, Weight::bold, Align::center);
        }
        if (lane == 0 || v >= 0)
            laneStepName(lane, v, buf, sizeof(buf));
        else
            copyText(buf, sizeof(buf), "-");
        fit(c, buf, cw - 4, 15, Weight::bold);
        const uint32_t tint = !inside ? kFaint : (here && editing ? kHead : (v == 0 && lane == 0 ? kDim : kText));
        label(c, px + cw / 2, py + rowH - 17, buf, (lane != 0 && v < 0 && inside) ? kDim : tint, 15, Weight::bold,
              Align::center);
    }
}

// The Mixer page: a strip for each channel (its part's, or its Mono
// output's: channels sharing a part share a strip), then the effects. Each
// strip shows its level and its settings as cells with a bar; a setting a
// CC is holding shows the CC's value, in amber.
void Ui::drawMixer(Canvas& c)
{
    char buf[48];
    const int h = kPanelRows * kPanelLine + 2 * kPanelPad;
    const int fxW = 300, gap = 8;
    const int fxX = kWidth - kMargin - fxW;
    const int sw = (fxX - 12 - kMargin - (kChannels - 1) * gap) / kChannels;
    const bool editing = held[static_cast<int>(Button::a)];
    Sound& snd = P().sound();

    for (int ch = 0; ch < kChannels; ch++)
    {
        const int x0 = kMargin + ch * (sw + gap);
        const bool here = !mixFx && ch == channel;
        const int s = stripOf(ch);
        if (here)
            c.rect(x0 - 2, kPanelY - 2, sw + 4, h + 4, kAccent, 16, 150);
        c.rect(x0, kPanelY, sw, h, kCard, 14);

        // Which channel, its sound, its strip.
        snprintf(buf, sizeof(buf), "%d", ch + 1);
        label(c, x0 + 14, kPanelY + 24, buf, here ? kAccent : kText, 22, Weight::bold);
        const Expression x = E().getExpression(ch);
        const int sound = s < Sound::kParts ? snd.partPreset(s) : snd.monoSound(x.instrument);
        snprintf(buf, sizeof(buf), "%s", snd.presetName(sound));
        fit(c, buf, sw - 20, 14);
        label(c, x0 + 10, kPanelY + 50, buf, kSoft, 14);
        if (s < Sound::kParts)
            snprintf(buf, sizeof(buf), "Part %d", s + 1);
        else
            copyText(buf, sizeof(buf), "Mono");
        label(c, x0 + sw - 10, kPanelY + 24, buf, kDim, 13, Weight::bold, Align::right);

        // Its level.
        const float pk = snd.stripPeak(s);
        const int lw = sw - 20;
        const int lv = static_cast<int>(sqrtf(pk > 1 ? 1 : pk) * lw);
        c.rect(x0 + 10, kPanelY + 68, lw, 6, kBg, 3);
        c.rect(x0 + 10, kPanelY + 68, lv, 6, pk > 0.95f ? kMuted : kAccent, 3);

        // Its settings.
        int top = kPanelY + 86;
        const int cellH = 62;
        for (int i = 0; i < kMixRowCount; i++)
        {
            const Row& r = kMixRows[i];
            // (Rows read the selected channel: point them at this one.)
            const int saved = channel;
            channel = ch;
            const bool shown = rowShown(*this, r);
            int v = shown ? r.get(*this) : 0;
            channel = saved;
            if (!shown)
                continue;
            const int heldV = kMixCc[i] >= 0 ? snd.heldValue(s, kMixCc[i]) : -1;
            const bool fromCc = heldV >= 0;
            if (fromCc)
                v = i == 1 ? heldV - 64 : heldV;
            const bool cell = here && i == mixRow;
            const int cx = x0 + 6, cw = sw - 12;
            if (cell)
                c.rect(cx, top, cw, cellH - 6, kAccent, 10, editing ? 64 : 34);
            label(c, cx + 8, top + 14, r.label, cell ? kAccent : kDim, 14, Weight::bold);
            r.fmt(*this, v, buf, sizeof(buf));
            fit(c, buf, cw - 16, 20, Weight::bold);
            label(c, cx + 8, top + 36, buf, fromCc ? kPulse : (cell && editing ? kHead : kText), 20, Weight::bold);
            // A bar for where it sits in its range (pan: from the middle).
            if (i < kMixRowCount - 1)
            {
                const int bx = cx + 8, bw = cw - 16, by = top + cellH - 14;
                c.rect(bx, by, bw, 3, kBg, 1);
                const uint32_t ink = fromCc ? kPulse : (cell ? kAccent : kDim);
                if (i == 1)
                {
                    const int mid = bx + bw / 2, off = v * (bw / 2) / 64;
                    c.rect(off < 0 ? mid + off : mid, by, off < 0 ? -off : (off ? off : 2), 3, ink, 1);
                }
                else
                    c.rect(bx, by, (v - r.lo) * bw / (r.hi - r.lo), 3, ink, 1);
            }
            top += cellH;
        }
    }

    // The effects and the master.
    c.rect(fxX, kPanelY, fxW, h, kCard, 16);
    if (mixFx)
        c.rect(fxX - 2, kPanelY - 2, fxW + 4, h + 4, kAccent, 18, 150);
    if (mixFx)
        c.rect(fxX, kPanelY, fxW, h, kCard, 16);
    label(c, fxX + 18, kPanelY + 26, fxClouds ? "Haze" : "Effects", mixFx ? kAccent : kText, 22, Weight::bold);
    label(c, fxX + fxW - 18, kPanelY + 26, fxClouds ? "< Effects" : "Haze >", kDim, 15, Weight::bold, Align::right);
    if (fxClouds)
    {
        // Mutable Instruments Clouds, wet only: the strips' Clouds sends in.
        for (int i = 0; i < kCloudsRowCount; i++)
            drawRow(c, kCloudsRows[i], fxX, kPanelY + 52 + i * kPanelLine, fxW, mixFx && i == cloudsRow);
        int y = kPanelY + 52 + kCloudsRowCount * kPanelLine + 28;
        static const char* const notes[mi::kCloudsModes][3] = {
            {"Grains of what's sent: Density", "how many (under noon even, over", "random), Texture their shape"},
            {"Stretched and pitched: Position", "and Size its window; Density", "diffuses, Texture filters"},
            {"A looping delay: Position its", "time, Pitch shifts it; Density", "diffuses, Texture filters"},
            {"Spectral: Texture quantizes,", "Density the refresh, Size", "warps the spectrum"},
        };
        const int mode = snd.fx().cloudsMode;
        for (const char* line : notes[mode < 0 || mode >= mi::kCloudsModes ? 0 : mode])
        {
            label(c, fxX + 18, y, line, kDim, 15);
            y += 22;
        }
        label(c, fxX + 18, y + 10, "Haze, the granular processor", kDim, 15);
        return;
    }
    for (int i = 0; i < kFxRowCount; i++)
        drawRow(c, kFxRows[i], fxX, kPanelY + 52 + i * kPanelLine, fxW, mixFx && i == fxRow);

    // The limiter: how much it's turning the mix down now.
    const int ly = kPanelY + 52 + kFxRowCount * kPanelLine + 28;
    label(c, fxX + 18, ly, "Limiter", kDim, 16);
    const float red = 1 - snd.limiting();
    const int bw = fxW - 120;
    c.rect(fxX + 100, ly - 3, bw, 6, kBg, 3);
    c.rect(fxX + 100, ly - 3, static_cast<int>((red > 0.5f ? 1 : red * 2) * bw), 6, kPulse, 3);

    // Where the MIDI goes, and the clock.
    const std::string dev = MidiOut::get().current();
    const uint32_t lost = MidiOut::get().dropped();
    snprintf(buf, sizeof(buf), "MIDI: %s%s%s", dev.empty() ? "off" : midiLabel(dev).c_str(),
             !dev.empty() && P().clockOut() ? " + clock" : "",
             !dev.empty() && lost ? ("  (" + std::to_string(lost) + " lost: the link is full)").c_str()
             : !dev.empty() && P().midiCatchingUp() ? "  (catching up)" : "");
    fit(c, buf, fxW - 36, 15);
    label(c, fxX + 18, ly + 32, buf, kDim, 15);
}

// The Synth page: the selected channel's synth sound, in four cards. A
// channel playing a SoundFont preset or a sample gets a note on how to
// pick a synth sound instead.
void Ui::drawSynth(Canvas& c)
{
    char buf[64];
    const int h = kPanelRows * kPanelLine + 2 * kPanelPad;
    const int gap = 12;
    const int w = (kWidth - 2 * kMargin - (kSynthColumnCount - 1) * gap) / kSynthColumnCount;
    Sound& snd = P().sound();
    const int s = stripOf(channel);
    const synth::Patch* patch = snd.stripPatch(s);

    if (!patch)
    {
        c.rect(kMargin, kPanelY, kWidth - 2 * kMargin, h, kCard, 16);
        const Expression x = E().getExpression(channel);
        const int sound = s < Sound::kParts ? snd.partPreset(s) : snd.monoSound(x.instrument);
        snprintf(buf, sizeof(buf), "Channel %d plays %s, not the synth.", channel + 1, snd.presetName(sound));
        label(c, kMargin + 32, kPanelY + 60, buf, kText, kBody, Weight::bold);
        label(c, kMargin + 32, kPanelY + 104,
              "To use the synth, pick one of its sounds in Sound (Settings page): FM Piano, Bell, Acid,", kSoft, 20);
        label(c, kMargin + 32, kPanelY + 134,
              "Warm Pad, Kick, Prism Pluck, Strike Modal... They come after the SoundFont's presets.", kSoft, 20);
        return;
    }

    const SynthLayout layout = synthLayout(patch);
    const bool classic = layout.columns == kSynthColumns;
    if (synthCol >= layout.count)
        synthCol = layout.count - 1;
    if (synthRow >= layout.columns[synthCol].count)
        synthRow = layout.columns[synthCol].count - 1;
    for (int col = 0; col < layout.count; col++)
    {
        const SynthColumn& sc = layout.columns[col];
        const int x0 = kMargin + col * (w + gap);
        const bool hereCol = col == synthCol;
        if (hereCol)
            c.rect(x0 - 2, kPanelY - 2, w + 4, h + 4, kAccent, 18, 150);
        c.rect(x0, kPanelY, w, h, kCard, 16);
        label(c, x0 + 18, kPanelY + 26, sc.title, hereCol ? kAccent : kText, 22, Weight::bold);
        for (int i = 0; i < sc.count; i++)
        {
            const int param = sc.params[i];
            synth::formatParam(param, stackValue(channel, synthRowField(param), patch->v[param]), buf, sizeof(buf));
            // Env 1 shapes the level, Env 2 the filter and FM.
            const synth::ParamInfo& info = synth::paramInfo(param);
            int top = kPanelY + 52 + i * kPanelLine;
            if (classic && col == 2 && i >= 4)
                top += 34;
            drawCell(c, info.label, buf, x0, top, w, hereCol && i == synthRow);
        }
        // Notes under a column: what the envelopes do; what an engine's
        // controls are.
        const int below = kPanelY + 52 + sc.count * kPanelLine + 20;
        if (classic && col == 2)
            label(c, x0 + 18, kPanelY + 52 + 4 * kPanelLine + 17, "Env 1: level.  Env 2: filter, FM", kDim, 15);
        else if (!classic && col == 0 && layout.columns == kPlaitsColumns)
        {
            label(c, x0 + 18, below, "Prism, the macro oscillator:", kDim, 15);
            label(c, x0 + 18, below + 22, "Harmonics, Timbre and Morph", kDim, 15);
            label(c, x0 + 18, below + 44, "do what the model makes them", kDim, 15);
        }
        else if (!classic && col == 1 && layout.columns == kPlaitsColumns)
        {
            label(c, x0 + 18, below, "Pings: each note strikes the", kDim, 15);
            label(c, x0 + 18, below + 22, "LPG, as LPG decay has it.", kDim, 15);
            label(c, x0 + 18, below + 44, "Envelope: Env 1 opens it.", kDim, 15);
            label(c, x0 + 18, below + 66, "Env >: the strike's sweep", kDim, 15);
        }
        else if (!classic && col == 2 && layout.columns == kPlaitsColumns)
            label(c, x0 + 18, below, "With LPG Envelope", kDim, 15);
        else if (!classic && col == 0 && layout.columns == kRingsColumns)
        {
            label(c, x0 + 18, below, "Strike, the resonator:", kDim, 15);
            label(c, x0 + 18, below + 22, "each note strikes it, its", kDim, 15);
            label(c, x0 + 18, below + 44, "voices taking them in turn;", kDim, 15);
            label(c, x0 + 18, below + 66, "Damping sets how long they", kDim, 15);
            label(c, x0 + 18, below + 88, "ring. Symp. chords: Structure", kDim, 15);
            label(c, x0 + 18, below + 110, "picks the chord", kDim, 15);
        }
    }

    // In the last slot, under its column if there is one: the sound, and
    // whether it's been changed.
    const int x3 = kMargin + 3 * (w + gap);
    int y = layout.count > 3 ? kPanelY + 52 + layout.columns[3].count * kPanelLine + 40 : kPanelY + 26;
    for (int slot = layout.count; slot < kSynthColumnCount; slot++) // empty cards in the slots left
        c.rect(kMargin + slot * (w + gap), kPanelY, w, h, kCard, 16);
    label(c, x3 + 18, y, "Sound", kDim, 16);
    snprintf(buf, sizeof(buf), "%s", synth::preset(snd.stripSynthPreset(s)).name);
    fit(c, buf, w - 36, 24, Weight::bold);
    label(c, x3 + 18, y + 30, buf, kText, 24, Weight::bold);
    const bool edited = snd.patchEdited(s);
    if (s < Sound::kParts)
        snprintf(buf, sizeof(buf), "Part %d%s", s + 1, edited ? ", edited" : "");
    else
        snprintf(buf, sizeof(buf), "Mono output%s", edited ? ", edited" : "");
    label(c, x3 + 18, y + 58, buf, edited ? kPulse : kDim, 16, Weight::bold);
    if (edited)
        label(c, x3 + 18, y + 84, "A + B: back to the preset", kDim, 15);
    label(c, x3 + 18, kPanelY + h - 50, "Saved with the set and", kDim, 15);
    label(c, x3 + 18, kPanelY + h - 28, "in pocket.cfg", kDim, 15);
}

// The Sets page: the 8 set slots at the left (the one the working state
// came from lit, amber if it's been changed since), Home and scenes A-D at
// the right (the one playing in amber).
void Ui::drawSets(Canvas& c)
{
    char buf[48];
    const int h = kPanelRows * kPanelLine + 2 * kPanelPad;
    const int scW = 420, gap = 12;
    const int slW = kWidth - 2 * kMargin - scW - gap;
    const int scX = kMargin + slW + gap;
    const bool editing = held[static_cast<int>(Button::a)];

    // A tile: picked (teal ring), lit (fill), its title and a line under it.
    auto tile = [&](int x, int y, int w, int th, bool picked, uint32_t fill, int alpha, const char* title,
                    const char* sub, uint32_t subInk) {
        if (picked)
            c.rect(x - 3, y - 3, w + 6, th + 6, kAccent, 14, editing ? 255 : 170);
        c.rect(x, y, w, th, kStep, 12); // opaque, so the ring stays a ring
        if (fill != kStep)
            c.rect(x, y, w, th, fill, 12, alpha);
        label(c, x + 18, y + 30, title, kText, 26, Weight::bold);
        label(c, x + 18, y + th - 24, sub, subInk, 16, Weight::bold);
    };

    // What A and A + B do to the tile picked, as keycaps, in its card's
    // header (the other card says what it is).
    auto keys = [&](int x, int cy, const char* a, const char* ab) {
        const char* const caps[2] = {"A", "A + B"};
        const char* const what[2] = {a, ab};
        for (int i = 0; i < 2; i++)
        {
            const int kw = c.textWidth(caps[i], 15, Weight::bold) + 16;
            c.rect(x, cy - 12, kw, 24, kFaint, 7);
            label(c, x + kw / 2, cy, caps[i], kText, 15, Weight::bold, Align::center);
            x += kw + 8;
            x += label(c, x, cy, what[i], kSoft, 15) + 18;
        }
    };
    const bool inSlots = setsCol < 4 && setsRow < 2, inMoves = setsCol < 4 && setsRow == 2;
    char doA[40], doAB[48];
    if (inMoves)
    {
        snprintf(doA, sizeof(doA), "play move %c", 'A' + setsCol);
        snprintf(doAB, sizeof(doAB), "keep the last stack");
    }
    else if (inSlots)
    {
        const int slot = setsRow * 4 + setsCol + 1;
        snprintf(doA, sizeof(doA), "load set %d", slot);
        snprintf(doAB, sizeof(doAB), "save into set %d", slot);
    }
    else if (setsRow == 0)
    {
        copyText(doA, sizeof(doA), "back home");
        copyText(doAB, sizeof(doAB), "keep this as home");
    }
    else
    {
        const char s = static_cast<char>('A' + (setsRow - 1) * 2 + (setsCol - 4));
        snprintf(doA, sizeof(doA), "launch %c", s);
        snprintf(doAB, sizeof(doAB), "save as %c", s);
    }

    c.rect(kMargin, kPanelY, slW, h, kCard, 16);
    label(c, kMargin + 20, kPanelY + 28, "Set slots", kText, 22, Weight::bold);
    if (inSlots)
        keys(kMargin + 140, kPanelY + 28, doA, doAB);
    else
        label(c, kMargin + 140, kPanelY + 28, "the Tracker's set1-set8, each with its scenes", kDim, 15);
    const int cur = library::currentSlot();
    const int tw = (slW - 40 - 3 * gap) / 4, th = 104;
    for (int i = 0; i < library::kSlots; i++)
    {
        const int col = i % 4, row = i / 4;
        const int x = kMargin + 20 + col * (tw + gap), y = kPanelY + 56 + row * (th + gap);
        const bool exists = library::slotExists(i + 1);
        const bool isCur = cur == i + 1;
        const bool waiting = isCur && library::activeScene() == library::kElsewhere;
        const bool edited = isCur && !waiting && library::editedSinceSlot();
        snprintf(buf, sizeof(buf), "Set %d", i + 1);
        const char* sub = isCur ? (waiting ? (exists ? "Loaded, not playing" : "Loaded, empty")
                                           : (edited ? "Playing, changed" : "Playing"))
                                : (exists ? "Saved" : "Empty");
        tile(x, y, tw, th, setsCol == col && setsRow == row, isCur ? kAccent : kStep, isCur ? 40 : 255, buf, sub,
             edited ? kPulse : (isCur ? kAccent : (exists ? kSoft : kDim)));
    }

    // Moves: a row under the sets.
    const int my = kPanelY + 56 + 2 * th + gap + 22;
    label(c, kMargin + 20, my + 14, "Moves", kText, 22, Weight::bold);
    if (inMoves)
    {
        keys(kMargin + 110, my + 14, doA, doAB);
        label(c, kMargin + slW - 20, my + 14, "A + < >  comes back", kSoft, 15, Weight::regular, Align::right);
    }
    else
        label(c, kMargin + 110, my + 14, "changes to play over any scene: L2 + Select + pad", kDim, 15);
    const int mty = my + 40, mth = kPanelY + h - 20 - mty;
    for (int i = 0; i < kMoves; i++)
    {
        const int x = kMargin + 20 + i * (tw + gap);
        const Move& m = moves[i];
        snprintf(buf, sizeof(buf), "Move %c", 'A' + i);
        char back[40];
        if (!m.used)
            copyText(back, sizeof(back), "Empty");
        else if (m.bars)
            snprintf(back, sizeof(back), "back after %d bar%s", m.bars, m.bars == 1 ? "" : "s");
        else
            copyText(back, sizeof(back), "stays");
        tile(x, mty, tw, mth, inMoves && setsCol == i, kStep, 255, buf, back, m.used ? kSoft : kDim);
        // What it does, a line each (as many as fit).
        const std::vector<std::string> items = moveSummary(i);
        const int lines = (mth - 62 - 44) / 22;
        for (int k = 0; k < static_cast<int>(items.size()) && k < lines; k++)
        {
            char t[64];
            if (k == lines - 1 && static_cast<int>(items.size()) > lines)
                snprintf(t, sizeof(t), "+ %d more", static_cast<int>(items.size()) - k);
            else
                snprintf(t, sizeof(t), "%s", items[k].c_str());
            fit(c, t, tw - 30, 15);
            label(c, x + 18, mty + 66 + k * 22, t, kPulse, 15);
        }
    }

    c.rect(scX, kPanelY, scW, h, kCard, 16);
    label(c, scX + 20, kPanelY + 28, "Scenes", kText, 22, Weight::bold);
    if (!inSlots && !inMoves)
        keys(scX + 112, kPanelY + 28, doA, doAB);
    else
    {
        char sub[48];
        const int slot = library::currentSlot();
        if (slot)
            snprintf(sub, sizeof(sub), "set %d's, at the launch point", slot);
        else
            copyText(sub, sizeof(sub), "land at the launch point");
        label(c, scX + 116, kPanelY + 28, sub, kDim, 15);
    }
    const int playing = library::activeScene();
    const int sw = (scW - 40 - gap) / 2, homeH = 96, sh = (h - 64 - 20 - homeH - 2 * gap) / 2;
    const bool atHome = playing == -1;
    tile(scX + 20, kPanelY + 56, scW - 40, homeH, setsCol >= 4 && setsRow == 0, atHome ? kAccent : kStep,
         atHome ? 40 : 255, "Home",
         atHome ? "Playing" : (library::hasHome() ? "The set as saved" : "Empty: A + B keeps what's playing"),
         atHome ? kAccent : (library::hasHome() ? kSoft : kDim));
    for (int s = 0; s < library::kScenes; s++)
    {
        const int col = s % 2, row = s / 2 + 1;
        const int x = scX + 20 + col * (sw + gap), y = kPanelY + 56 + homeH + gap + (row - 1) * (sh + gap);
        const bool full = library::hasScene(s);
        snprintf(buf, sizeof(buf), "%c", 'A' + s);
        tile(x, y, sw, sh, setsCol == 4 + col && setsRow == row, playing == s ? kPulse : kStep, playing == s ? 46 : 255,
             buf, playing == s ? "Playing" : (full ? "Saved" : "Empty"),
             playing == s ? kPulse : (full ? kSoft : kDim));

        // What's in it: its key, and which channels play (lit) or don't.
        uint8_t mask = 0, root = 0, scale = 0;
        if (library::sceneSummary(s, mask, root, scale))
        {
            snprintf(buf, sizeof(buf), "%s %s", rootName(root), scaleName(scale));
            fit(c, buf, sw - 36, 17, Weight::bold);
            label(c, x + 18, y + 62, buf, kText, 17, Weight::bold);
            const int box = 15, step = (sw - 36 - box) / 7;
            for (int ch = 0; ch < kChannels; ch++)
            {
                const bool on = (mask >> ch) & 1;
                const int bx = x + 18 + ch * step, by = y + 86;
                c.rect(bx, by, box, box + 4, on ? kAccent : kFaint, 4);
                char num[4];
                snprintf(num, sizeof(num), "%d", ch + 1);
                label(c, bx + box / 2, by + (box + 4) / 2, num, on ? kCard : kDim, 11, Weight::bold, Align::center);
            }
        }
    }
}

// The help screen (Select tapped): every shortcut, in four groups.
void Ui::drawHelp(Canvas& c)
{
    struct Line
    {
        const char* keys;
        const char* what;
    };
    struct Group
    {
        const char* title;
        int count;
        Line lines[10];
    };
    // X, Y and Z: what they're set to (Settings).
    static std::string keyHelp[3];
    {
        static const char* const kAbout[kPerformActions] = {
            "fill: l / r pulses, up / down range", "freeze: l / r slide, up / down octaves",
            "heat; down: cool, up: heat",          "all one mode: l / r picks",
            "all chords: l / r picks, up / dn inverts", "speed: l / r double, half, x4, triplets",
            "spread: l / r open .. drop 2+4",      "transpose: l / r picks the interval"};
        for (int k = 0; k < 3; k++)
            keyHelp[k] = kAbout[performAct[k]];
    }
    const Group groups[4] = {
        {"Play",
         7,
         {{"Start", "play / stop"},
          {"L1  R1", "previous / next channel"},
          {"L2  R2", "previous / next page"},
          {"B", "mute the channel (tap)"},
          {"C  (R3)", "progression on / off (tap)"},
          {"Select", "this help (tap)"},
          {"Select + Start", "quit (saves)"}}},
        {"Edit",
         8,
         {{"Pad", "move between settings"},
          {"A + left / right", "change by one"},
          {"A + up / down", "change by more"},
          {"A + B  Role row", "set the channel up for its role"},
          {"A + B  Lanes", "clear a step; tie a note (Notes)"},
          {"A + B  Synth", "back to the preset"},
          {"A  /  A + B  Sets", "load or launch / save here"},
          {"Select + Y", "button test"}}},
        {"Shift the music (hold)",
         8,
         {{"B + up / down", "more / fewer pulses"},
          {"B + left / right", "rotate the rhythm"},
          {"C (R3) + pad", "key: ^IV  >V  vbVII  <vi"},
          {"X", keyHelp[0].c_str()},
          {"Y", keyHelp[1].c_str()},
          {"Z  (R stick)", keyHelp[2].c_str()},
          {"L2 (hold)", "stack: changes land together"},
          {"X/Y/Z twice, or + B", "stays on, pad free; tap: off"}}},
        {"Notes, roles, scenes",
         7,
         {{"Select + pad", "notes ^ up 8ve, v down, > 5th, < 4th"},
          {"Select + X / Z", "notes reversed / twice as fast"},
          {"Select + A", "undo (the music; 32 steps)"},
          {"Select + L1 / R1", "Select + B for one role, while held"},
          {"Select + B", "mute the scope; again: back in"},
          {"L2 + Select + pad", "a move into the stack"},
          {"Sets page", "load a set; launch its scenes, Home"}}},
    };

    const int x0 = kMargin, y0 = kChannelsY - 4, w = kWidth - 2 * kMargin, h = kHeight - 40 - y0;
    c.rect(x0, y0, w, h, kCard, 16);
    label(c, x0 + 28, y0 + 34, "Shortcuts", kText, 26, Weight::bold);
    label(c, x0 + w - 28, y0 + 34, "any button closes this", kDim, 16, Weight::regular, Align::right);

    const int colW = (w - 28 * 3) / 2;
    for (int g = 0; g < 4; g++)
    {
        const Group& gr = groups[g];
        const int gx = x0 + 28 + (g % 2) * (colW + 28);
        int gy = y0 + 76 + (g / 2) * 440;
        label(c, gx, gy, gr.title, kAccent, 20, Weight::bold);
        gy += 40;
        for (int i = 0; i < gr.count; i++)
        {
            const Line& l = gr.lines[i];
            const int cy = gy + i * 42;
            if (l.keys[0])
            {
                const int kw = c.textWidth(l.keys, 16, Weight::bold) + 20;
                c.rect(gx, cy - 15, kw, 30, kFaint, 8);
                label(c, gx + kw / 2, cy, l.keys, kText, 16, Weight::bold, Align::center);
                char buf[64];
                snprintf(buf, sizeof(buf), "%s", l.what);
                fit(c, buf, colW - kw - 16, 17);
                label(c, gx + kw + 14, cy, buf, kSoft, 17);
            }
            else
                label(c, gx, cy, l.what, kDim, 16);
        }
    }
}

void Ui::drawFooter(Canvas& c)
{
    const int cy = kFooterMid;
    if (buttonTest)
    {
        static const char* const names[] = {"Up", "Down", "Left", "Right", "A", "B", "C", "X", "Y", "Z",
                                            "L1", "R1", "L2", "R2", "Start", "Select", "-"};
        char buf[96];
        snprintf(buf, sizeof(buf), "%s -> %s", lastRaw.empty() ? "press a button" : lastRaw.c_str(),
                 names[static_cast<int>(lastButton)]);
        label(c, kMargin + 8, cy, buf, kAccent, kBody);
        return;
    }
    // A project to delete, waiting for C.
    if (confirmDelete >= 0 && confirmDelete < static_cast<int>(projects.size()))
    {
        char buf[160];
        snprintf(buf, sizeof(buf), "Delete %s for good?   C: delete it   any other button: no",
                 projects[confirmDelete].c_str());
        fit(c, buf, kWidth - 2 * kMargin - 16, 22, Weight::bold);
        label(c, kMargin + 8, cy, buf, kPulse, 22, Weight::bold);
        return;
    }
    // A project waiting for C.
    if (confirmProject >= 0)
    {
        char buf[160];
        if (confirmProject >= static_cast<int>(projects.size()))
            copyText(buf, sizeof(buf), "Start a new, empty project?   C: yes   any other button: no");
        else
            snprintf(buf, sizeof(buf), "Open %s?   C: open it   any other button: no",
                     projects[confirmProject].c_str());
        fit(c, buf, kWidth - 2 * kMargin - 16, 22, Weight::bold);
        label(c, kMargin + 8, cy, buf, kPulse, 22, Weight::bold);
        return;
    }
    // L2 held: what's stacked so far.
    if (stacking)
    {
        const std::string what = stackSummary();
        char buf[256];
        snprintf(buf, sizeof(buf), "Stack: %s", what.empty() ? "make changes, then let go of L2: they land together"
                                                             : (what + "   (let go of L2 to launch)").c_str());
        const int size = c.textWidth(buf, 22) > kWidth - 2 * kMargin - 16 ? 17 : 22;
        fit(c, buf, kWidth - 2 * kMargin - 16, size);
        label(c, kMargin + 8, cy, buf, kPulse, size, Weight::bold);
        return;
    }
    // A performance button held: what the D-pad does with it.
    const char* playing = nullptr;
    if (actionHeld(kActFreeze) && E().isFrozen())
        playing = "Freeze: left / right slides toward the next notes, up / down adds octaves on top";
    else if (actionHeld(kActFill) && E().getPulseBoost() > 0)
        playing = "Fill: left / right more or fewer pulses, up / down the range (higher octaves)";
    else if (heating && actionHeld(kActHeat))
        playing = heatDir > 0 ? "Heat builds: louder, shorter, wider, busier. Down: cool instead"
                              : "Cool builds: softer, longer, narrower, sparser. Up: heat instead";
    else if (actionHeld(kActModes))
        playing = "Modes: every channel but the drums in one mode; left / right picks it";
    else if (actionHeld(kActChords))
        playing = "Chords: every single note a chord; left / right picks it, up / down inverts";
    else if (actionHeld(kActSpeed))
        playing = "Speed: everything but the drums faster or slower; left / right: double, half, x4, triplets";
    else if (actionHeld(kActSpread))
        playing = "Spread: every chord opened up; left / right: open, wide, widest, drop 2, drop 2+4";
    else if (actionHeld(kActTranspose))
        playing = "Transpose: everything but the drums up or down; left / right picks the interval";
    if (playing)
    {
        label(c, kMargin + 8, cy, playing, kPulse, 22);
        return;
    }
    // On the Prog row: how the progression picked fits the key.
    if (page == 0 && column == 1 && strcmp(rowAt(1, row[1]).label, "Prog") == 0)
    {
        const Key home = E().getGlobalKey();
        const Row& pr = rowAt(1, row[1]);
        const int pos = held[static_cast<int>(Button::a)] && pending && pendingRow == &pr ? pendingValue : pr.get(*this);
        const int i = progAtPosition(pos);
        const Progression& p = progAt(i);
        const ProgFit f = progressionFit(p, home);
        char buf[200];
        uint32_t ink = kSoft;
        if (isOneShot(i))
            snprintf(buf, sizeof(buf), "A key change: from %s %s to %s %s, and it stays there", rootName(home.root),
                     scaleName(home.scale), rootName(f.last.root), scaleName(f.last.scale));
        else if (f.kind == ProgFitKind::fits)
        {
            snprintf(buf, sizeof(buf), "Fits %s %s: every chord in the key", rootName(home.root), scaleName(home.scale));
            ink = kAccent;
        }
        else if (f.kind == ProgFitKind::borrows)
        {
            snprintf(buf, sizeof(buf), "Starts in %s %s, borrows %s along the way", rootName(home.root),
                     scaleName(home.scale), noteNames(f.outside, home.root).c_str());
            ink = kPulse;
        }
        else
        {
            snprintf(buf, sizeof(buf), "Starts in %s %s (%s): the key changes as it starts", rootName(f.first.root),
                     scaleName(f.first.scale), noteNames(f.firstOut, home.root).c_str());
            ink = kMuted;
        }
        fit(c, buf, kWidth - 2 * kMargin - 16, 20, Weight::bold);
        label(c, kMargin + 8, cy, buf, ink, 20, Weight::bold);
        return;
    }
    if (now < messageUntil)
    {
        // Long ones (Mutate's list) smaller, then cut to fit.
        char buf[256];
        snprintf(buf, sizeof(buf), "%s", message.c_str());
        const int size = c.textWidth(buf, 22) > kWidth - 2 * kMargin - 16 ? 17 : 22;
        fit(c, buf, kWidth - 2 * kMargin - 16, size);
        label(c, kMargin + 8, cy, buf, kPulse, size);
        return;
    }

    // The buttons, as keycaps.
    static const char* const hints[][2] = {{"A + Pad", "edit"}, {"L1  R1", "channel"}, {"L2  R2", "page"},
                                           {"B", "mute, rhythm"}, {"C", "prog, key"}, {"X Y Z", "fill freeze heat"},
                                           {"Start", "play"}};
    static const char* laneHints[][2] = {{"A + Pad", "edit"}, {"A + B", "clear step"}, {"L1  R1", "channel"},
                                         {"L2  R2", "page"},  {"B", "mute"},        {"Start", "play"}};
    // What A + B does where the cursor is.
    laneHints[1][1] = lane != kNotesLane || laneList ? "clear step"
                      : laneRow == 0                 ? (laneCol == 3 ? "apply transform" : "on Transform: apply")
                                                     : "tie to the note before";
    int x = kMargin + 8;
    static const char* const mixHints[][2] = {{"A + Pad", "edit"},   {"Left  Right", "strips, effects"},
                                              {"L2  R2", "page"},    {"B", "mute"},
                                              {"Start", "play"}};
    static const char* const synthHints[][2] = {{"A + Pad", "edit"},       {"A + B", "back to the preset"},
                                                {"L1  R1", "channel"},     {"L2  R2", "page"},
                                                {"Start", "play"}};
    static const char* const setHints[][2] = {{"A", "load / launch"},     {"A + B", "save here"},
                                              {"Load", "plays on till launched"}, {"L1  R1", "channel"},
                                              {"Start", "play"}};
    const int count = page == 2 ? 6 : (page >= 3 ? 5 : 7);
    for (int i = 0; i < count; i++)
    {
        const char* const* h = page == 2   ? laneHints[i]
                               : page == 3 ? mixHints[i]
                               : page == 4 ? synthHints[i]
                               : page == 5 ? setHints[i]
                                           : hints[i];
        const int kw = c.textWidth(h[0], 17, Weight::bold) + 20;
        c.rect(x, cy - 14, kw < 30 ? 30 : kw, 28, kFaint, 8);
        label(c, x + (kw < 30 ? 30 : kw) / 2, cy, h[0], kText, 17, Weight::bold, Align::center);
        x += (kw < 30 ? 30 : kw) + 10;
        x += label(c, x, cy, h[1], kDim, kSmall) + 28;
    }
}
