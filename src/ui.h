#pragma once

#include <stdint.h>
#include <string>
#include <functional>
#include <map>
#include <vector>

namespace synth
{
struct Patch;
}

// The screen and the buttons, with no platform code: the SDL front end turns
// keys and gamepad buttons into Button presses and draws through Canvas.
//
// Laid out for the Retroid Pocket Classic: 1240 x 1080, a D-pad, A B C on the
// bottom row and X Y Z above, L1 L2 R1 R2, Start and Select.

enum class Button : uint8_t
{
    up,
    down,
    left,
    right,
    a,
    b,
    c,
    x,
    y,
    z,
    l1,
    r1,
    l2,
    r2,
    start,
    select,
    count
};

// A move: a stack saved to play again over any scene (A + B on a Move tile
// keeps the last stack; L2 + Select + the D-pad plays one). Amounts are
// kept as changes (pulses +2, key up a fourth), choices as values (Dyad
// 3rd, muted), and channels by role where they have one.
constexpr int kMoves = 4;
constexpr int kMoveFields = 21;
// Fields 0-20 are the channel's music; past them its strip (mix, sound),
// its Mono sample, its modulators and lanes (kept whole, as `blob`), its
// synth patch's settings, and the effects (`global`: no channel).
constexpr int kMoveFieldIds = 160;
struct MoveChange
{
    uint8_t role = 0; // 1-4: every channel with this role; 0: channel ch
    uint8_t ch = 0;
    uint8_t field = 0;
    bool rel = false; // value is a change, not a value
    int16_t value = 0;
    bool global = false; // the effects: no channel
    std::string blob;    // a sound's name; a modulator or lane as it was
};
struct Move
{
    bool used = false;
    uint8_t bars = 0; // back after this many bars; 0: it stays
    std::vector<MoveChange> changes;
    int8_t keyShift = 0;  // the key moved this many semitones
    int8_t keyScale = -1; // and to this scale (-1: as it is)
    int16_t progStart = -1; // a progression started (its index), or
    bool progTrimmed = false;
    bool progOff = false;   // the one playing stopped
};
// What a played move changed, to put back when its bars are up (each only
// if it's still as the move left it).
struct MoveUndo
{
    uint8_t ch, field;
    int16_t before, after;
    std::string blobBefore, blobAfter;
};
struct MoveReturn
{
    char letter = 'A';
    uint8_t bars = 0;
    uint32_t landAt = 0, dueAt = 0; // launch positions: when it lands, when it's back
    std::vector<MoveUndo> undo;
    bool key = false;
    uint8_t rootBefore = 0, scaleBefore = 0, rootAfter = 0, scaleAfter = 0;
    bool prog = false; // it started a progression: stop it
};

enum class Weight : uint8_t
{
    regular,
    bold
};

class Canvas
{
  public:
    virtual ~Canvas() = default;
    // Filled, its corners rounded to `radius`, drawn at `alpha` (0-255) over
    // what's there.
    virtual void rect(int x, int y, int w, int h, uint32_t rgb, int radius = 0, int alpha = 255) = 0;
    // The play sign: a triangle pointing right (or left) in a size x size square.
    virtual void playSign(int x, int y, int size, uint32_t rgb, bool left = false) = 0;
    // Text starting at x on the baseline y, `size` pixels to the em. Returns
    // its width.
    virtual int text(int x, int y, const char* s, uint32_t rgb, int size, Weight w = Weight::regular) = 0;
    virtual int textWidth(const char* s, int size, Weight w = Weight::regular) = 0;
};

namespace euclid
{
class Engine;
}

// What a performance key (X, Y, Z) can do.
enum PerformAct
{
    kActFill = 0,
    kActFreeze,
    kActHeat,
    kActModes,  // every channel (but drums) in one mode
    kActChords, // every single note a chord
    kActSpeed,  // double time (half, four times, triplets)
    kActSpread, // the chords spread
    kActTranspose,
    kPerformActions
};
const char* performActionName(int a);

class Ui
{
  public:
    static constexpr int kWidth = 1240;
    static constexpr int kHeight = 1080;

    // dataDir holds sets/ (.eus, the Tracker's set files) and sounds/ (.sf2).
    void init(const std::string& dataDir);
    void shutdown(); // saves the state

    void press(Button b);
    void release(Button b);
    void update(uint32_t ms); // button repeat
    void draw(Canvas& c);

    bool quitRequested() const { return quit; }
    void requestQuit() { quit = true; }

    // The last raw key or button event, for the button test (Select + Y).
    // What it's taken as starts as none, so an event that isn't a button
    // doesn't show the last one's.
    void rawInput(const char* text)
    {
        lastRaw = text;
        lastButton = Button::count;
    }

    // Face buttons by label rather than by position (A / B and X / Y
    // swapped), for a handheld labelled the other way round (the Retroid
    // Pocket Nova): pocket.cfg's "facelabels". Off: by position, as the
    // Classic's.
    int faceSwap() const { return swapFace; }
    void setFaceSwap(bool on) { swapFace = on ? 1 : 0; }

  public:
    struct Row;

  private:
    std::string dir;
    int channel = 0;
    int column = 0; // 0: the channel's settings, 1: global
    int row[2] = {0, 0};
    bool held[static_cast<int>(Button::count)] = {};
    uint32_t heldMs[static_cast<int>(Button::count)] = {};
    uint32_t nextRepeat[static_cast<int>(Button::count)] = {};
    uint32_t now = 0;
    bool quit = false;

    std::vector<std::string> sets;  // file names in sets/
    std::vector<std::string> fonts; // file names in sounds/; index 0 = built-in
    int setIndex = -1;
    int fontIndex = 0;
    int progIndex = 0;

    // Set and Font rows: A + D-pad picks, letting go of A loads it.
    bool pending = false;
    int pendingValue = 0;
    const Row* pendingRow = nullptr;
    int confirmProject = -1; // a project waiting for C (the list's index; past its end: New)
    int confirmDelete = -1;  // a project to delete, waiting for C (the list's index)

    bool buttonTest = false;

    // The help screen: Select tapped on its own opens it (any button closes
    // it); Select held with another button is a shortcut, not a tap.
    bool helpOpen = false;
    bool selectTapped = false;
    void drawHelp(Canvas& c);
    std::string lastRaw;
    Button lastButton = Button::count;

    std::string message;
    uint32_t messageUntil = 0;

    // Pages, L2 / R2: the settings, the selected channel's modulators, its
    // lanes, the mixer, its synth sound, the sets and scenes.
    static constexpr int kPages = 6;
    int page = 0;
    int mod = 0;    // the modulator picked (A-D, or the master's 1-4)
    bool masterMods = false; // the Mods page showing the master modulators (right past D)
    int modRow = 0; // its row, an index into the modulator rows (some hidden)

    // Lanes page: the lane picked (0 the Shift pitch lane, then the
    // engine's LaneKinds), and where the cursor is: the list of lanes, or
    // the editor's row (0 its settings, 1-2 the steps) and column.
    int lane = 0;
    bool laneList = true;
    int laneRow = 1;
    int laneCol = 0;

    // Mixer page: a channel's strip (the channel picked) or the effects.
    bool mixFx = false;
    bool fxClouds = false; // the Effects card showing Clouds
    int cloudsRow = 0;
    int mixRow = 0;
    int fxRow = 0;

    // Performance, held: X Fill (more pulses), Y Freeze (with a morph
    // toward the next notes), Z Heat (builds over 4 bars: louder, shorter,
    // wider, busier; back as it was on letting go).
    int fillAmount = 4;
    int swapFace = 0;
    int morph = 0;     // Freeze's, 0..1000 a note
    bool heating = false;
    uint32_t heatFrom = 0;
    float heat = 0;    // 0..1
    int heatDir = 1;   // Z: 1 heat, -1 cool (Z + down / up)
    struct Cool
    {
        uint8_t velocity, gate, range, probability;
    } cool[8];         // each channel's, before the heat
    void heatTick(bool force = false);

    // Fill (X) + up / down: the channels' range lifted 0-3 octaves while
    // X is held, from each channel's own (rangeBase).
    int rangeLift = 0;
    bool rangeSaved = false;
    uint8_t rangeBase[8];
    int8_t transposeBase[8];
    void liftSeq(); // SEQ channels: lifted an octave a step instead (they've no range)
    void liftRange(int d);
    void dropRange();

    // Quick shifts: B or C held with the D-pad. Tapped alone they act on
    // release (mute; progression on / off). B + up / down: the channel's
    // pulses, + left / right: its rotation. C + the D-pad: a key change to a
    // neighbouring key (up IV, right V, down bVII, left vi).
    // Stack (L2 held): edits, mutes and progressions wait, and land
    // together on the next launch point when L2 is let go.
    bool stacking = false, stackUsed = false;
    int8_t stackMute[8] = {-1, -1, -1, -1, -1, -1, -1, -1}; // -1 unchanged, else muted
    std::vector<std::pair<std::string, std::function<void()>>> stackActions;
    void stackBegin();
    void stackEnd();
  public:
    // While stacking: keeps f for the landing (labelled what) and says so.
    bool stackDefer(const std::string& what, std::function<void()> f);
    bool isStacking() const { return stacking; }
    int pageIndex() const { return page; }

  private:
    // While stacking: says scenes, sets and projects aren't stacked.
    bool stackRefuses();
    bool inStack(int ch) const;
    std::string stackSummary() const;
    bool mutedShown(int ch) const; // with a stacked mute
    void setMute(int ch, bool muted, bool atLaunch);
    // Moves (see Move).
    Move moves[kMoves];
    Move lastStack;               // the last stack launched, as a move
    std::vector<int> stackBefore[8];         // by field id
    std::vector<std::string> stackBlobs[8];  // the kept-whole fields
    std::vector<std::function<void()>> stackLanding; // a move's Pocket changes, for its launch point
    // The Pocket's settings (effects, mixer strips, synth) edited while L2
    // is held: shown, but kept here until the stack lands. Key: strip (-1
    // for the effects) and move field; value: a channel of it and the value.
    std::map<std::pair<int, int>, std::pair<int, int>> stackPend;
  public:
    int stackValue(int ch, int f, int live) const; // the pending value, else live
    bool stackSet(int ch, int f, int v);           // L2 held: pended (true)
  private:
    uint8_t stackRoot = 0, stackScale = 0;
    int16_t stackProgStart = -1;  // the stack's progression, for its move
    bool stackProgTrimmed = false, stackProgOff = false;
    std::vector<MoveReturn> stackReturns; // moves played in this stack, coming back
    std::vector<MoveReturn> returns;      // moves landed, coming back
    int moveField(int ch, int f) const;
    void setMoveField(int ch, int f, int v);
    std::string moveBlob(int ch, int f) const;
    void setMoveBlob(int ch, int f, const std::string& b);
    void recordStack();
    void returnTick();
    void applyReturn(const MoveReturn& r);
    std::string moveItem(const MoveChange& m) const;

  public:
    void playMove(int slot);
    void saveMove(int slot);
    std::vector<std::string> moveSummary(int slot) const;
    Move& move(int slot) { return moves[slot & 3]; }
    void clearMoves();

  private:
    bool bArmed = false, bUsed = false;
    bool cArmed = false, cUsed = false;
    bool shortcutDir(Button b, bool repeat);
    void compass(Button b);
    void toggleProgression();
    void startProgression(int index, bool trimmed = false);

    // Something waiting for the launch point (a queued progression; the
    // engine knows about edits and keys), for the header's count to it.
    bool queuedProg = false;
    uint32_t lastPhase = 0;
    int launchRemaining() const; // micro-steps to the next launch point
    bool anythingPending() const;
    void heatStop(bool restore);
    int pulseBoostNow() const; // Fill's and Heat's together
    bool perform(Button b) const;
    void performPress(Button b);
    void performRelease(Button b);
    bool performDir(Button b, bool repeat); // the D-pad while one's held
    void drawPerform(Canvas& c, int x, int y, int w, int h);

    // Synth page: the column and row picked (the columns are the patch's
    // engine's).
    int synthCol = 0;
    int synthRow = 0;
    void synthAdjust(int delta, bool coarse);
    void clampSynthCursor(const synth::Patch* patch); // into its engine's columns
    void drawSynth(Canvas& c);
    void drawCell(Canvas& c, const char* label, const char* value, int x0, int top, int w, bool here);

    // Sets page: the cursor (slots in columns 0-3, rows 0-1; Home, then
    // scenes A B / C D in columns 4-5, rows 0-2), and A pressed there
    // waiting for its release (A + B saves instead).
    int setsCol = 0;
    int setsRow = 0;
    bool setsArmed = false;
    void saveSlot(int slot);
    void loadSlot(int slot);
    int pendingPocket = 0; // a loaded slot whose sounds and mix wait for its music
    void applyPendingPocket();
    void savePocketIfMissing(bool always);
    void scene(int s, bool save);
    // Leaving the scene playing: its modulators, lanes and synth settings as
    // they are now, kept into it (library::keepIntoScene; keptSound).
    void keepScene();
    void home(bool keep);
    void startRecording();
    // The Pocket's sounds and mix with the music: scenes keep theirs, and
    // they land with the scene, on its launch point.
    struct Landing
    {
        uint32_t at;
        std::function<void()> f;
    };
    std::vector<Landing> landings;
    std::string homeSound; // home's sounds and mix, kept when a scene took over
    uint32_t partsCount = ~0u;
    std::string soundText() const;
    void landSound(const std::string& text, uint8_t channels);
    uint32_t nextLaunch() const;
    void landAt(uint32_t at, std::function<void()> f);
    void landingTick();
    void fixParts();
    static constexpr size_t kUndoSteps = 32;
    std::vector<std::vector<uint8_t>> undoSteps; // oldest first
    std::vector<uint8_t> undoBase;               // the music as it settled last
    uint32_t undoCount = 0;
    uint32_t undoAt = 0;
    bool undoDirty = true; // so the first update takes a base
    void undoWatch();
    void forgetUndo();
    void undoSettle();
    void undo();
    void finishRecording();
    float recordSeconds = 0;

  public:
    bool recordArmed = false; // Settings' Record: Start records

  private:
    // Select + the pad, X, Z, A: the selected channel's notes transformed,
    // and put back (how they were before the first).
    struct Shaped
    {
        bool on = false;
        int8_t transpose = 0;
        uint8_t direction = 0; // euclid::NoteDirection
        uint8_t division = 0;  // euclid::Division
        // Select + right / left: the fifths (+) or fourths (-) gone up, each
        // step's change (folded at two octaves), so the other way takes
        // them back one by one; and the transpose they left, to notice
        // another change (an undo, the setting) and start afresh.
        int8_t climb = 0;
        int8_t climbed[48] = {};
        int8_t expect = 0;
    };
    Shaped shaped[8];
    void shapeNotes(Button b);
    void forgetShapes();
    bool performing[static_cast<int>(Button::count)] = {}; // Fill, Freeze, Heat started by this press
    // Fill, Freeze and Heat (X, Y, Z) tapped twice quickly stick: they stay
    // on as they are, the D-pad free for everything else, until tapped again
    // (held again, the D-pad plays them as ever, and they stay stuck).
    bool stuck[3] = {};
    bool stickNext[3] = {};   // this press is the second tap: stick on release
    bool quickTap[3] = {};    // the last release was a quick tap
    bool lingering[3] = {};   // a quick tap's effect, kept on a moment for a second tap
    uint32_t lingerUntil[3] = {};
    void releaseStuck();      // a scene or Home launched: everything stuck lets go
    bool adjusted[3] = {};    // the D-pad played it during this press
    uint32_t performDown[3] = {}, performUp[3] = {};
    static int performIndex(Button b) { return b == Button::x ? 0 : (b == Button::y ? 1 : (b == Button::z ? 2 : -1)); }
    static Button performButton(int k);
    // What X, Y and Z do (Settings: X / Y / Z button), and what the
    // assignable ones last picked with the D-pad.
    int performAct[3] = {kActFill, kActFreeze, kActHeat};
    int pickMode = 0, pickChord = 1, pickInversion = 0, pickSpeed = 0, pickSpread = 1, pickTranspose = 1;
    int actionOf(Button b) const;
    bool actionHeld(int a) const;   // a key with it held
    bool actionOn(int a) const;     // held or stuck
    bool actionActive(int a) const; // the engine (or Heat) doing it
    uint8_t performMask() const;
    std::string performText(int a) const;
    bool performingAny() const;
    // The performance keys on (but Heat and Freeze) as settings of e's
    // channels; what was baked, for the message ("" if nothing).
    std::string bakePerformance(euclid::Engine& e) const;
    bool bakeable() const;
  public:
    void setPerformAction(int key, int action);
    int performAction(int key) const { return key >= 0 && key < 3 ? performAct[key] : 0; }
  private:
    void setsAction(bool save);
    void drawSets(Canvas& c);

    // Roles: what each channel is for (0 none, 1 bed, 2 bass, 3 melody, 4
    // drums). While Select is held, Select + L1 / R1 picks a scope that
    // Select + D-pad scenes and Select + B mutes act on: 0 all, 1-4 a role,
    // 5 bed and melody. Letting go of Select puts it back to all.
    uint8_t roles[8] = {};
    int transformChoice = 0; // the Notes editor's Transform: 0 invert .. 4 down a step
    // The SEQ entry each channel is playing: the engine says which is next,
    // so when that moves on, the one it left is the one that just played.
    uint8_t seqNext[8] = {};
    int seqPlaying[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
  public:
    int seqEntryPlaying(int ch) const { return seqPlaying[ch & 7]; }

  private:
    int sceneScope = 0;
    // The role the last Select + B took out (its channels, its scope), so
    // Select + B on its own brings it back rather than muting everything.
    uint8_t scopeOut = 0;
    int scopeOutName = 0;
    uint8_t scopeMask() const;
    void setUpRole(int ch);
    void muteScope();

    std::vector<std::string> projects; // projects/ folders with a project in them
    std::string project;               // the one open ("" none)
    void scanProjects();
    std::string projectDir(const std::string& name) const;

    // MIDI out: the devices to choose from, refreshed now and then.
    std::vector<std::string> midiList;
    std::string midiLink;      // the open device's link ("connecting"), polled
    uint32_t midiPolled = 0;   //   twice a second
  public:
    // A MIDI out choice as shown: its kind first ("USB", "BT"), and the
    // open one's link while it's connecting.
    std::string midiLabel(const std::string& name) const;
  private:
    uint32_t midiListAt = 0;

    // Each modulator's recent values, for the graphs: 8 channels, 4 each.
    static constexpr int kHistory = 128;
    int16_t history[8][4][kHistory] = {};
    int16_t masterHistory[4][kHistory] = {}; // the master modulators'
    int historyAt = 0;
    uint32_t nextSample = 0;

    void act(Button b, bool repeat);
    void adjust(int delta, bool coarse);
    void say(const std::string& s);
    void scanFiles();
    void loadSet(int index);
    void loadFont(int index);
    std::string loadSampleFolder(); // what went wrong, if anything
    void saveState();
    void loadState();

    void drawHeader(Canvas& c);
    void drawChannels(Canvas& c);
    void drawPanel(Canvas& c);
    void drawFooter(Canvas& c);
    void drawMods(Canvas& c);
    void drawLanes(Canvas& c);
    void drawNotes(Canvas& c, int ex, int ew, int h);
    void drawMixer(Canvas& c);
    void moveRow(int& r, const Row* rows, int count, int d);
    bool laneAct(Button b, bool repeat); // the Lanes page's buttons; true if it took it
    void laneEdit(int delta, bool coarse);
    void drawRow(Canvas& c, const Row& r, int x0, int top, int w, bool here);

    const Row* currentRow();
    void moveModRow(int d);
    void snapModRow();

  public:
    // For the rows' callbacks.
    int selectedChannel() const { return channel; }
    int selectedMod() const { return mod; }
    bool inMasterMods() const { return masterMods; }
    int selectedLane() const { return lane; }
    int& progressionIndex() { return progIndex; }
    int& setFile() { return setIndex; }
    int& fontFile() { return fontIndex; }
    int setCount() const { return static_cast<int>(sets.size()); }
    int fontCount() const { return static_cast<int>(fonts.size()); }
    const std::string& setName(int i) const { return sets[i]; }
    const std::string& fontName(int i) const { return fonts[i]; }
    void chooseSet(int i) { loadSet(i); }
    void chooseFont(int i) { loadFont(i); }
    const std::string& dataDir() const { return dir; }
    void tell(const std::string& s) { say(s); }
    // MIDI out's choices: Off, the devices, then (Android) a Bluetooth scan.
    const std::vector<std::string>& midiChoices();
    void refreshMidi();
    // Projects (projects/NAME/Euclid): save (as a new "Project N", or over
    // the one open), open, or start a new, empty one.
    const std::vector<std::string>& projectList() const { return projects; }
    const std::string& projectName() const { return project; }
    uint8_t& role(int ch) { return roles[ch & 7]; }
    int& transformPick() { return transformChoice; }
    void mutateScenes(bool generations);
    void saveProject(bool asNew);
    void openProject(const std::string& name);
    // The Project row asks first: C opens it, any other button doesn't.
    void askProject(int v) { confirmProject = v; }
    void askDelete(int v) { confirmDelete = v >= 1 && v <= static_cast<int>(projects.size()) ? v - 1 : -1; }
    void deleteProject(const std::string& name);
    void newProject();
};
