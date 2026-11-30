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

using namespace euclid;
namespace fs = std::filesystem;

namespace
{
Engine& E() { return euclidEngine; }
Player& P() { return Player::get(); }

constexpr uint32_t kBg = 0x000000;
constexpr uint32_t kPanel = 0x0E1216;
constexpr uint32_t kText = 0xD8DEE4;
constexpr uint32_t kDim = 0x56606B;
constexpr uint32_t kFaint = 0x262C33;
constexpr uint32_t kAccent = 0x2EC4B6;
constexpr uint32_t kPulse = 0xE9C46A;
constexpr uint32_t kHead = 0xFFFFFF;
constexpr uint32_t kMuted = 0x8A4242;
constexpr uint32_t kCursor = 0x163A3F;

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

const Row& rowAt(int column, int index) { return column == 0 ? kChannelRows[index] : kGlobalRows[index]; }
int rowCount(int column) { return column == 0 ? kChannelRowCount : kGlobalRowCount; }
int rowHi(Ui& u, const Row& r) { return r.hiFn ? r.hiFn(u) : r.hi; }

// Layout, in the 1240 x 1080 screen.
constexpr int kScale = 4; // 32-pixel characters
constexpr int kChar = 8 * kScale;
constexpr int kHeaderY = 10;
constexpr int kChannelsY = 62;
constexpr int kChannelLine = 44;
constexpr int kPanelY = kChannelsY + 8 * kChannelLine + 16;
constexpr int kPanelLine = 34;
constexpr int kLeftX = 16;
constexpr int kRightX = 744;
constexpr int kLeftLabel = 8;  // characters
constexpr int kRightLabel = 7;
constexpr int kStripX = 296;
constexpr int kStripW = 704;
constexpr int kFooterY = Ui::kHeight - 38;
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
}

void Ui::adjust(int delta, bool coarse)
{
    const Row& r = rowAt(column, row[column]);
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
    switch (b)
    {
        case Button::up:
        case Button::down:
        {
            const int d = b == Button::up ? 1 : -1;
            if (editing)
                adjust(d, true);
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
            else if (!repeat)
            {
                column = 1 - column;
                if (row[column] >= rowCount(column))
                    row[column] = rowCount(column) - 1;
            }
            break;
        }
        case Button::l1:
            channel = (channel + kChannels - 1) % kChannels;
            break;
        case Button::r1:
            channel = (channel + 1) % kChannels;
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
    // Play: a triangle; stopped: a square.
    if (playing)
        for (int i = 0; i < 14; i++)
            c.rect(kLeftX + i * 2, kHeaderY + 2 + i, 2, 28 - 2 * i, kAccent);
    else
        c.rect(kLeftX, kHeaderY + 4, 24, 24, kDim);
    snprintf(buf, sizeof(buf), "%3d BPM", static_cast<int>(P().getTempo() + 0.5f));
    c.text(kLeftX + 44, kHeaderY, buf, kText, kScale);

    const Key k = E().getActiveGlobalKey();
    snprintf(buf, sizeof(buf), "%s %s", rootName(k.root), scaleName(k.scale));
    c.text(kLeftX + 44 + 9 * kChar, kHeaderY, buf, kText, kScale);

    if (E().isProgressing())
    {
        char chord[16];
        const Progression& p = E().getProgression();
        progressionChordName(p.slot[E().getProgressionSlot()], E().getProgressionHome().root, chord, sizeof(chord));
        c.text(kWidth - 16 - 6 * kChar, kHeaderY, chord, kPulse, kScale);
    }

    // The beat in the bar, and the level.
    const int beat = playing ? static_cast<int>(E().getBarMicroStep() / (kMicroStepsPerStep * 4)) : -1;
    for (int i = 0; i < 4; i++)
        c.rect(kLeftX + 44 + i * 18, kHeaderY + 38, 14, 6, i == beat ? kAccent : kFaint);
    const int level = static_cast<int>(P().peak() * 200);
    c.rect(kLeftX + 140, kHeaderY + 40, 200, 3, kFaint);
    c.rect(kLeftX + 140, kHeaderY + 40, level > 200 ? 200 : level, 3, P().peak() > 0.98f ? kMuted : kDim);
}

void Ui::drawChannels(Canvas& c)
{
    char buf[32];
    for (int ch = 0; ch < kChannels; ch++)
    {
        const int y = kChannelsY + ch * kChannelLine;
        const Expression x = E().getExpression(ch);
        const Rhythm r = E().getActiveRhythm(ch);
        if (ch == channel)
            c.rect(0, y - 4, kWidth, kChannelLine, kPanel);
        const uint32_t ink = !x.enabled ? kDim : (x.muted ? kMuted : kText);

        snprintf(buf, sizeof(buf), "%d", ch + 1);
        c.text(kLeftX, y, buf, ch == channel ? kAccent : kDim, kScale);
        const char* name = E().getNameShown(ch);
        if (!name)
            name = x.output == ChannelOutput::sampler ? P().sound().presetName(x.instrument)
                                                      : P().sound().presetName(P().sound().partPreset(x.midiChannel - 1));
        snprintf(buf, sizeof(buf), "%.7s", name);
        c.text(kLeftX + 40, y, buf, ink, kScale);

        // The rhythm: pulses lit, the step playing marked.
        const int steps = r.steps ? r.steps : 1;
        int w = kStripW / steps;
        if (w > 44)
            w = 44;
        const int cur = P().isPlaying() ? E().getCurrentStep(ch) : -1;
        for (int i = 0; i < steps; i++)
        {
            const bool pulse = stepIsPulse(r, static_cast<uint8_t>(i));
            uint32_t col = pulse ? (x.enabled ? (x.muted ? kMuted : kPulse) : kDim) : kFaint;
            if (i == cur && x.enabled)
                col = pulse ? kHead : kDim;
            c.rect(kStripX + i * w, y + 2, w - (w > 8 ? 4 : 1), 28, col);
        }

        uint8_t notes[kMaxVoices];
        const uint8_t n = E().getLastNotes(ch, notes);
        if (n && x.enabled)
        {
            noteName(notes[0], buf, sizeof(buf));
            if (n > 1)
                snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), "+%d", n - 1);
            c.text(kStripX + kStripW + 16, y + 4, buf, ink, 3);
        }
    }
}

void Ui::drawPanel(Canvas& c)
{
    char buf[64], label[24];
    const bool editing = held[static_cast<int>(Button::a)];
    for (int col = 0; col < 2; col++)
    {
        const int x0 = col == 0 ? kLeftX : kRightX;
        const int labelChars = col == 0 ? kLeftLabel : kRightLabel;
        const int valueChars = col == 0 ? 13 : 8;
        const int width = (labelChars + valueChars + 1) * kChar - 16;
        if (col == 1)
            c.rect(kRightX - 16, kPanelY - 6, 2, rowCount(0) * kPanelLine, kFaint);
        for (int i = 0; i < rowCount(col); i++)
        {
            const Row& r = rowAt(col, i);
            const int y = kPanelY + i * kPanelLine;
            const bool here = col == column && i == row[col];
            if (here)
                c.rect(x0 - 8, y - 1, width + 16, kPanelLine, kCursor);
            snprintf(label, sizeof(label), "%s", r.label);
            c.text(x0, y, label, here ? kAccent : kDim, kScale);
            int v = r.get(*this);
            if (here && pending && pendingRow == &r)
                v = pendingValue;
            const int hi = rowHi(*this, r);
            if (hi < r.lo)
                snprintf(buf, sizeof(buf), "-");
            else
                r.fmt(*this, v, buf, sizeof(buf));
            buf[valueChars] = 0;
            c.text(x0 + labelChars * kChar, y, buf, here && editing ? kAccent : kText, kScale);
        }
    }
}

void Ui::drawFooter(Canvas& c)
{
    c.rect(0, kFooterY - 8, kWidth, 1, kFaint);
    if (buttonTest)
    {
        static const char* const names[] = {"Up", "Down", "Left", "Right", "A", "B", "C", "X", "Y", "Z",
                                            "L1", "R1", "L2", "R2", "Start", "Select", "-"};
        char buf[96];
        snprintf(buf, sizeof(buf), "%s -> %s", lastRaw.empty() ? "press a button" : lastRaw.c_str(),
                 names[static_cast<int>(lastButton)]);
        c.text(kLeftX, kFooterY, buf, kAccent, 3);
    }
    else if (now < messageUntil)
        c.text(kLeftX, kFooterY, message.c_str(), kPulse, 3);
    else
        c.text(kLeftX, kFooterY, "A+pad edit L1/R1 ch B mute X on C prog START play", kDim, 3);
}
