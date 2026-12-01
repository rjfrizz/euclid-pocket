#include "ui.h"

#include "euclid/euclidSets.h"
#include "player.h"
#include "scales.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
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

void fmtInt(Ui&, int v, char* o, size_t n) { snprintf(o, n, "%d", v); }
void fmtSigned(Ui&, int v, char* o, size_t n) { snprintf(o, n, "%+d", v); }
void fmtPercent(Ui&, int v, char* o, size_t n) { snprintf(o, n, "%d%%", v); }
void fmtOnOff(Ui&, int v, char* o, size_t n) { copyText(o, n, v ? "On" : "Off"); }

const Row kChannelRows[] = {
    EXPR_ROW("On", enabled, 0, 1, 1, fmtOnOff),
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
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, P().sound().presetName(v)); }, 0, 0, 10,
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
    EXPR_ROW("Part", midiChannel, 1, 16, 4, fmtInt),
    {"Mode", [](Ui& u) { return static_cast<int>(E().getRhythm(u.selectedChannel()).mode); },
     [](Ui& u, int v) { E().setMode(u.selectedChannel(), static_cast<NoteMode>(v)); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, noteModeName(static_cast<NoteMode>(v))); }, 0,
     static_cast<int>(NoteMode::count) - 1, 1},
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
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, chordSpreadName(static_cast<uint8_t>(v))); }, 0, kMaxSpread,
     1},
    EXPR_ROW("Chord %", chordChance, 0, 100, 10, fmtPercent),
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
    {"Prog", [](Ui& u) { return u.progressionIndex(); },
     [](Ui& u, int v) {
         u.progressionIndex() = v;
         if (E().isProgressing())
             E().queueProgression(&progressionPreset(static_cast<uint8_t>(v)));
     },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, progressionPreset(static_cast<uint8_t>(v)).name); }, 0, 0, 5,
     [](Ui&) { return static_cast<int>(progressionPresetCount()) - 1; }},
    {"Voicing", [](Ui&) { return static_cast<int>(E().getProgressionVoicing()); },
     [](Ui&, int v) { E().setProgressionVoicing(static_cast<ProgVoicing>(v)); },
     [](Ui&, int v, char* o, size_t n) { copyText(o, n, voicingName(v)); }, 0,
     static_cast<int>(ProgVoicing::count) - 1, 1},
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
    {"Font", [](Ui& u) { return u.fontFile(); }, [](Ui& u, int v) { u.chooseFont(v); },
     [](Ui& u, int v, char* o, size_t n) {
         if (v <= 0 || v >= u.fontCount())
             copyText(o, n, "Built-in");
         else
             copyText(o, n, fs::path(u.fontName(v)).stem().string().c_str());
     },
     0, 0, 1, [](Ui& u) { return u.fontCount() - 1; }, true},
};

constexpr int kChannelRowCount = sizeof(kChannelRows) / sizeof(kChannelRows[0]);
constexpr int kGlobalRowCount = sizeof(kGlobalRows) / sizeof(kGlobalRows[0]);

// The modulators page: the selected channel's modulator `selectedMod()`.
Mod getMod(Ui& u) { return E().getExpression(u.selectedChannel()).mod[u.selectedMod()]; }
void putMod(Ui& u, const Mod& m)
{
    Expression x = E().getExpression(u.selectedChannel());
    x.mod[u.selectedMod()] = m;
    E().setExpression(u.selectedChannel(), x);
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
    MOD_ROW("Dest", dest, 0, static_cast<int>(ModDest::count) - 1, 1,
            [](Ui&, int v, char* o, size_t n) { copyText(o, n, modDestName(static_cast<ModDest>(v))); }, nullptr,
            nullptr),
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
    MOD_ROW("CC", cc, 0, 127, 10, fmtInt, nullptr, modCc),
    MOD_ROW("Delay", delay, 0, kModTimeCount - 1, 4, fmtModTime, nullptr, modTimed),
    MOD_ROW("Fade", fade, 0, kModTimeCount - 1, 4, fmtModTime, nullptr, modTimed),
};
constexpr int kModRowCount = sizeof(kModRows) / sizeof(kModRows[0]);
bool rowShown(Ui& u, const Row& r) { return !r.shown || r.shown(u); }

// The Lanes page: lane 0 is the Shift pitch lane, 1-6 the engine's
// LaneKinds. Both have on, length, advance and 32 steps.
constexpr int kLaneCount = 1 + kLaneKinds;
constexpr int kLaneColumns = 16; // steps on a grid row

const char* const kLaneNames[kLaneCount] = {"Pitch", "Mode", "Division", "Order", "Chord", "Sample", "Pulses"};
const char* const kLaneAbout[kLaneCount] = {
    "Moves the notes up or down",           "Each step's note mode",
    "Step length, a cycle at a time",       "SEQ note order",
    "The chord each step plays",            "Sample instrument (Mono output)",
    "Pulses, a cycle at a time",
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
int laneRowCount(Ui& u) { return u.selectedLane() == 0 ? 4 : 3; }

const Row& rowAt(int column, int index) { return column == 0 ? kChannelRows[index] : kGlobalRows[index]; }
int rowCount(int column) { return column == 0 ? kChannelRowCount : kGlobalRowCount; }
int rowHi(Ui& u, const Row& r) { return r.hiFn ? r.hiFn(u) : r.hi; }

// Layout, in the 1240 x 1080 screen.
constexpr int kMargin = 16;
constexpr int kHeaderY = 12;
constexpr int kHeaderH = 64;
constexpr int kChannelsY = 88;
constexpr int kChannelLine = 42;
constexpr int kPanelY = kChannelsY + 8 * kChannelLine + 12;
constexpr int kPanelPad = 8;
constexpr int kPanelLine = 32;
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

void Ui::init(const std::string& dataDir)
{
    dir = dataDir;
    E().setImmediate(true); // edits play at the next launch point, no Rec step
    scanFiles();
    loadState();
    say("Files: " + dir);
}

void Ui::shutdown() { saveState(); }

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
    fonts.insert(fonts.begin(), ""); // the built-in synth
}

void Ui::loadSet(int index)
{
    if (index < 0 || index >= static_cast<int>(sets.size()))
        return;
    std::ifstream f(fs::path(dir) / "sets" / sets[index], std::ios::binary);
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (!deserializeSet(E(), buf.data(), buf.size()))
    {
        say("Can't read " + sets[index]);
        return;
    }
    setIndex = index;
    say("Set " + fs::path(sets[index]).stem().string() + (P().isPlaying() ? " at the launch point" : ""));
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
    say(ok ? "Sound: " + fonts[index] : (index == 0 ? "Built-in FM piano" : "Can't read " + fonts[index]));
}

// pocket.cfg: tempo, SoundFont, each part's preset, the progression; the
// engine's settings go in sets/pocket.eus, the Tracker's set format.
void Ui::saveState()
{
    std::ofstream c(fs::path(dir) / "pocket.cfg");
    c << "tempo " << P().getTempo() << "\n";
    c << "font " << (fontIndex > 0 ? fonts[fontIndex] : "-") << "\n";
    c << "prog " << progIndex << "\n";
    for (int p = 0; p < Sound::kParts; p++)
        c << "part " << p << " " << P().sound().partPreset(p) << "\n";
    uint8_t buf[8192];
    const size_t len = serializeSet(E(), 0, buf, sizeof(buf), true);
    if (len)
    {
        std::error_code ec;
        fs::create_directories(fs::path(dir) / "sets", ec);
        std::ofstream s(fs::path(dir) / "sets" / "pocket.eus", std::ios::binary);
        s.write(reinterpret_cast<const char*>(buf), static_cast<std::streamsize>(len));
    }
}

void Ui::loadState()
{
    std::ifstream c(fs::path(dir) / "pocket.cfg");
    std::string line, font = "-";
    int parts[Sound::kParts];
    for (int& p : parts)
        p = -1;
    while (std::getline(c, line))
    {
        std::istringstream l(line);
        std::string k;
        l >> k;
        if (k == "tempo")
        {
            float t = 100;
            l >> t;
            P().setTempo(t);
        }
        else if (k == "font")
            l >> font;
        else if (k == "prog")
            l >> progIndex;
        else if (k == "part")
        {
            int p = -1, v = 0;
            l >> p >> v;
            if (p >= 0 && p < Sound::kParts)
                parts[p] = v;
        }
    }
    if (progIndex < 0 || progIndex >= progressionPresetCount())
        progIndex = 0;

    // The SoundFont named, else the first one there.
    int fi = fonts.size() > 1 ? 1 : 0;
    for (size_t i = 1; i < fonts.size(); i++)
        if (fonts[i] == font)
            fi = static_cast<int>(i);
    loadFont(fi);
    P().lock();
    for (int p = 0; p < Sound::kParts; p++)
        if (parts[p] >= 0)
            P().sound().setPartPreset(p, parts[p]);
    P().unlock();

    loadDemoDefaults(E());
    int si = -1;
    for (size_t i = 0; i < sets.size(); i++)
        if (sets[i] == "pocket.eus")
            si = static_cast<int>(i);
    if (si < 0 && !sets.empty())
        si = 0;
    if (si >= 0)
        loadSet(si);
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
    act(b, false);
}

void Ui::release(Button b)
{
    const int i = static_cast<int>(b);
    if (!held[i])
        return;
    held[i] = false;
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
    for (Button b : {Button::up, Button::down, Button::left, Button::right})
    {
        const int i = static_cast<int>(b);
        if (held[i] && now >= nextRepeat[i])
        {
            nextRepeat[i] = now + 60;
            act(b, true);
        }
    }

    // The modulators' values, for their graphs, about 60 times a second.
    static_assert(kChannels == 8 && kModsPerChannel == 4, "history's size");
    if (now >= nextSample)
    {
        nextSample = now + 16;
        historyAt = (historyAt + 1) % kHistory;
        for (int ch = 0; ch < kChannels; ch++)
            for (int m = 0; m < kModsPerChannel; m++)
                history[ch][m][historyAt] = E().getModValue(ch, m);
    }
}

const Ui::Row* Ui::currentRow()
{
    if (page == 1)
        return &kModRows[modRow];
    return &rowAt(column, row[column]);
}

// The next row shown, up or down from the one picked, round the ends.
void Ui::moveModRow(int d)
{
    for (int i = 1; i <= kModRowCount; i++)
    {
        const int r = ((modRow + d * i) % kModRowCount + kModRowCount) % kModRowCount;
        if (rowShown(*this, kModRows[r]))
        {
            modRow = r;
            return;
        }
    }
}

// After the modulator or channel changes, a row it shows: this one, else
// the nearest above.
void Ui::snapModRow()
{
    while (modRow > 0 && !rowShown(*this, kModRows[modRow]))
        modRow--;
}

void Ui::adjust(int delta, bool coarse)
{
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
                mod = (mod + d + kModsPerChannel) % kModsPerChannel;
                snapModRow();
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
            break;
        case Button::l2:
        case Button::r2:
            if (editing)
                break; // a page change mid-edit would edit the wrong row
            page = (page + (b == Button::r2 ? 1 : kPages - 1)) % kPages;
            snapModRow();
            break;
        case Button::b:
        {
            const Expression x = E().getExpression(channel);
            E().setMuted(channel, !x.muted);
            break;
        }
        case Button::x:
        {
            const Expression x = E().getExpression(channel);
            E().setEnabled(channel, !x.enabled);
            break;
        }
        case Button::c:
            if (E().isProgressing())
            {
                E().stopProgression();
                say("Progression off");
            }
            else
            {
                const Progression& p = progressionPreset(static_cast<uint8_t>(progIndex));
                if (P().isPlaying())
                    E().queueProgression(&p);
                else
                    E().startProgression(p);
                say(std::string("Progression: ") + p.name);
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
                P().stop();
            else
                P().play();
            break;
        default:
            break;
    }
}

// The Lanes page: the D-pad moves through the list of lanes, then the
// editor's settings and steps; A + D-pad changes what's picked; Y clears a
// step.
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
    if (b == Button::y && !held[static_cast<int>(Button::select)])
    {
        if (!laneList && laneRow > 0)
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
            lane = (lane + (b == Button::down ? 1 : kLaneCount - 1)) % kLaneCount;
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
            if (laneRow < 2)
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
    // In the list: on / off.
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
        const Row& r = kLaneRows[laneCol];
        const int hi = rowHi(*this, r);
        int v = r.get(*this) + delta * (coarse ? r.coarse : 1);
        v = v < r.lo ? r.lo : (v > hi ? hi : v);
        if (v != r.get(*this))
            r.set(*this, v);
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
    const int tabsX = 540, tabW = 94;
    snprintf(buf, sizeof(buf), "%s", scaleName(k.scale));
    fit(c, buf, tabsX - 20 - (x + 10), kBody);
    label(c, x + 10, cy, buf, kSoft, kBody);

    // The pages (L2 / R2).
    static const char* const pages[kPages] = {"Settings", "Mods", "Lanes"};
    c.rect(tabsX, by, kPages * tabW + 8, bs, kBg, 12);
    for (int i = 0; i < kPages; i++)
    {
        if (i == page)
            c.rect(tabsX + 4 + i * tabW, by + 4, tabW, bs - 8, kAccent, 9, 46);
        label(c, tabsX + 4 + i * tabW + tabW / 2, cy, pages[i], i == page ? kAccent : kDim, 19, Weight::bold,
              Align::center);
    }

    // The beat in the bar, and the level.
    const int beat = playing ? static_cast<int>(E().getBarMicroStep() / (kMicroStepsPerStep * 4)) : -1;
    for (int i = 0; i < 4; i++)
        c.rect(852 + i * 22, cy - 6, 12, 12, i == beat ? kAccent : kFaint, 6);
    const int meterX = 950, meterW = 110;
    const int level = static_cast<int>(P().peak() * meterW);
    c.rect(meterX, cy - 3, meterW, 6, kFaint, 3);
    c.rect(meterX, cy - 3, level > meterW ? meterW : level, 6, P().peak() > 0.98f ? kMuted : kSoft, 3);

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
        const Rhythm r = E().getActiveRhythm(ch);
        const bool here = ch == channel;
        if (here)
        {
            c.rect(kMargin, top + 2, kWidth - 2 * kMargin, kChannelLine - 4, kCard, 12);
            c.rect(kMargin, top + 10, 4, kChannelLine - 20, kAccent, 2);
        }
        const uint32_t ink = !x.enabled ? kDim : (x.muted ? kMuted : kText);

        snprintf(buf, sizeof(buf), "%d", ch + 1);
        label(c, kMargin + 28, cy, buf, here ? kAccent : kDim, kRowText, Weight::bold, Align::center);
        const char* name = E().getNameShown(ch);
        if (!name)
            name = x.output == ChannelOutput::sampler ? P().sound().presetName(x.instrument)
                                                      : P().sound().presetName(P().sound().partPreset(x.midiChannel - 1));
        snprintf(buf, sizeof(buf), "%s", name);
        fit(c, buf, kStripX - 72 - 20, kBody);
        label(c, 72, cy, buf, ink, kBody, here ? Weight::bold : Weight::regular);

        // The rhythm: pulses lit, the step playing marked.
        const int steps = r.steps ? r.steps : 1;
        int w = kStripW / steps;
        if (w > 44)
            w = 44;
        const int gap = w > 16 ? 6 : 3;
        const int cur = P().isPlaying() ? E().getCurrentStep(ch) : -1;
        for (int i = 0; i < steps; i++)
        {
            const bool pulse = stepIsPulse(r, static_cast<uint8_t>(i));
            uint32_t col = pulse ? (x.enabled ? (x.muted ? kMuted : kPulse) : kDim) : kStep;
            if (i == cur && x.enabled)
                col = pulse ? kHead : kStepHead;
            const int pw = w - gap;
            c.rect(kStripX + i * w, cy - 12, pw, 24, col, pw < 12 ? pw / 2 : 6);
        }

        uint8_t notes[kMaxVoices];
        const uint8_t n = E().getLastNotes(ch, notes);
        if (n && x.enabled)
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
    const bool editing = here && held[static_cast<int>(Button::a)];
    const int cy = top + kPanelLine / 2;
    const bool narrow = w < 400; // the modulators' cards
    const int pad = narrow ? 18 : 24;
    const int size = narrow ? 21 : kRowText;
    if (here)
        c.rect(x0 + 8, top, w - 16, kPanelLine, kAccent, 8, editing ? 64 : 34);

    const int lw = label(c, x0 + pad, cy, r.label, here ? kAccent : kDim, size, here ? Weight::bold : Weight::regular);
    int v = r.get(*this);
    if (here && pending && pendingRow == &r)
        v = pendingValue;
    if (rowHi(*this, r) < r.lo)
        snprintf(buf, sizeof(buf), "-");
    else
        r.fmt(*this, v, buf, sizeof(buf));

    // The value at the right; while editing, between arrows.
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
    const int h = rowCount(0) * kPanelLine + 2 * kPanelPad;
    c.rect(kLeftX, kPanelY, kLeftW, h, kCard, 16);
    c.rect(kRightX, kPanelY, kRightW, h, kCard, 16);
    for (int col = 0; col < 2; col++)
        for (int i = 0; i < rowCount(col); i++)
            drawRow(c, rowAt(col, i), col == 0 ? kLeftX : kRightX, kPanelY + kPanelPad + i * kPanelLine,
                    col == 0 ? kLeftW : kRightW, col == column && i == row[col]);
}

// The selected channel's four modulators, side by side: each with a graph
// of its recent values and the settings that apply to its shape and
// destination.
void Ui::drawMods(Canvas& c)
{
    const int h = rowCount(0) * kPanelLine + 2 * kPanelPad;
    const int gap = 12;
    const int w = (kWidth - 2 * kMargin - (kModsPerChannel - 1) * gap) / kModsPerChannel;
    const int saved = mod;
    const Expression x = E().getExpression(channel);
    for (int m = 0; m < kModsPerChannel; m++)
    {
        const int x0 = kMargin + m * (w + gap);
        const bool here = m == mod;
        const Mod& md = x.mod[m];
        const bool on = md.dest != ModDest::off;
        if (here)
            c.rect(x0 - 2, kPanelY - 2, w + 4, h + 4, kAccent, 18, 150);
        c.rect(x0, kPanelY, w, h, kCard, 16);

        // A badge with its letter, and where it goes.
        char letter[2] = {static_cast<char>('A' + m), 0};
        const int cy = kPanelY + 34;
        c.rect(x0 + 16, cy - 16, 32, 32, on ? kAccent : kFaint, 16);
        label(c, x0 + 32, cy, letter, on ? kCard : kDim, 19, Weight::bold, Align::center);
        char dest[32];
        snprintf(dest, sizeof(dest), "%s", on ? modDestName(md.dest) : "Off");
        if (md.dest == ModDest::cc)
            snprintf(dest, sizeof(dest), "CC %d", md.cc);
        else if (md.dest == ModDest::modAmount || md.dest == ModDest::modRate)
            snprintf(dest, sizeof(dest), "%c %s", 'A' + md.target, md.dest == ModDest::modAmount ? "depth" : "rate");
        fit(c, dest, w - 76, 22, Weight::bold);
        label(c, x0 + 60, cy, dest, on ? kText : kDim, 22, Weight::bold);

        // The graph: the last two seconds, newest at the right. Smooth
        // shapes swing both ways round the middle, Euclidean ones push up.
        const int gx = x0 + 14, gy = kPanelY + 66, gw = w - 28, gh = 76;
        c.rect(gx, gy, gw, gh, kBg, 10);
        const bool bipolar = !isEuclidShape(md.shape);
        const int base = bipolar ? gy + gh / 2 : gy + gh - 8;
        const int span = bipolar ? gh / 2 - 8 : gh - 16;
        if (bipolar)
            c.rect(gx + 8, base, gw - 16, 1, kFaint);
        const uint32_t ink = on ? (here ? kAccent : kSoft) : kDim;
        const int16_t* hist = history[channel][m];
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
        for (int i = 0; i < kModRowCount; i++)
        {
            if (!rowShown(*this, kModRows[i]))
                continue;
            drawRow(c, kModRows[i], x0, top, w, here && i == modRow);
            top += kPanelLine;
        }
        mod = saved;
    }
}

// The Lanes page: the channel's lanes in a list at the left, the one picked
// in an editor beside it: its settings, then its 32 steps as two rows of
// bars, the ones past its length dimmed and the one playing lit.
void Ui::drawLanes(Canvas& c)
{
    char buf[48];
    const int h = rowCount(0) * kPanelLine + 2 * kPanelPad;
    const int listW = 260, gap = 12;
    const int ex = kMargin + listW + gap, ew = kWidth - kMargin - ex;
    Expression x = E().getExpression(channel);
    const bool editing = held[static_cast<int>(Button::a)];

    // The list.
    c.rect(kMargin, kPanelY, listW, h, kCard, 16);
    const int line = (h - 2 * kPanelPad) / kLaneCount;
    for (int l = 0; l < kLaneCount; l++)
    {
        const LaneRef r = laneRef(x, l);
        const int top = kPanelY + kPanelPad + l * line;
        const bool here = l == lane;
        if (here)
            c.rect(kMargin + 8, top + 4, listW - 16, line - 8, kAccent, 10, laneList ? (editing ? 64 : 46) : 20);
        c.rect(kMargin + 24, top + line / 2 - 5, 10, 10, *r.on ? kAccent : kFaint, 5);
        label(c, kMargin + 46, top + line / 2 - 11, kLaneNames[l], here ? kText : kSoft, 22,
              here ? Weight::bold : Weight::regular);
        snprintf(buf, sizeof(buf), "%s  %d steps", *r.on ? "On" : "Off", *r.length);
        label(c, kMargin + 46, top + line / 2 + 15, buf, kDim, 16);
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
    if (lane == 0 && E().isProgressing() && E().getProgressionMutesLanes())
        about = "Off while the progression plays";
    label(c, tx + 16, hy, about, kDim, 18);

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
    if (now < messageUntil)
    {
        label(c, kMargin + 8, cy, message.c_str(), kPulse, 22);
        return;
    }

    // The buttons, as keycaps.
    static const char* const hints[][2] = {{"A + Pad", "edit"}, {"L1  R1", "channel"}, {"L2  R2", "page"},
                                           {"B", "mute"},       {"X", "on / off"},       {"C", "progression"},
                                           {"Start", "play"}};
    static const char* const laneHints[][2] = {{"A + Pad", "edit"}, {"Y", "clear step"}, {"L1  R1", "channel"},
                                               {"L2  R2", "page"},  {"B", "mute"},        {"Start", "play"}};
    int x = kMargin + 8;
    const int count = page == 2 ? 6 : 7;
    for (int i = 0; i < count; i++)
    {
        const char* const* h = page == 2 ? laneHints[i] : hints[i];
        const int kw = c.textWidth(h[0], 17, Weight::bold) + 20;
        c.rect(x, cy - 14, kw < 30 ? 30 : kw, 28, kFaint, 8);
        label(c, x + (kw < 30 ? 30 : kw) / 2, cy, h[0], kText, 17, Weight::bold, Align::center);
        x += (kw < 30 ? 30 : kw) + 10;
        x += label(c, x, cy, h[1], kDim, kSmall) + 28;
    }
}
