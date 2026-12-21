#include "library.h"

#include "euclid/euclidSets.h"
#include "player.h"

#include <filesystem>
#include <fstream>
#include <string.h>
#include <vector>

namespace fs = std::filesystem;
using namespace euclid;

namespace library
{
namespace
{
Engine& E() { return euclidEngine; }

std::string dir;
int slotOfState = 0;
void adoptFirstSlot();
uint32_t changeAtSlot = 0;

uint8_t sceneImage[kScenes][kSetFileSize];
uint16_t sceneLength[kScenes] = {};
std::string scenePockets[kScenes]; // each scene's sounds and mix (the screen's text)

// A .scn's Pocket side: the same name with .pscn.
std::string pocketSide(const std::string& scn)
{
    return (fs::path(scn).replace_extension(".pscn")).string();
}

void readPockets(const std::string& scn)
{
    for (std::string& p : scenePockets)
        p.clear();
    std::ifstream in(pocketSide(scn));
    std::string line;
    int s = -1;
    while (std::getline(in, line))
    {
        if (line.rfind("scene ", 0) == 0)
        {
            s = atoi(line.c_str() + 6);
            if (s < 0 || s >= kScenes)
                s = -1;
        }
        else if (line == "end")
            s = -1;
        else if (s >= 0)
            scenePockets[s] += line + "\n";
    }
}

void writePockets(const std::string& scn)
{
    std::string text;
    for (int s = 0; s < kScenes; s++)
        if (sceneLength[s] && !scenePockets[s].empty())
            text += "scene " + std::to_string(s) + "\n" + scenePockets[s] + "end\n";
    std::error_code ec;
    if (text.empty())
    {
        fs::remove(pocketSide(scn), ec);
        return;
    }
    std::ofstream out(pocketSide(scn) + ".tmp", std::ios::binary);
    out << text;
    out.close();
    fs::rename(pocketSide(scn) + ".tmp", pocketSide(scn), ec);
}
uint8_t homeImage[kSetFileSize];
uint16_t homeLength = 0;
int playing = -1; // -1 home, a scene, or kElsewhere
uint8_t playingMask = 0xFF; // the channels the scene playing was launched for

// Scenes file (the Tracker's, version 1):
//   'E' 'U' 'S' 'N', version (1), scene count (4), 2 reserved
//   per scene: length (2 bytes, little-endian; 0 = empty), then a set image
//   CRC-32 of all that (little-endian)
constexpr uint8_t kScenesVersion = 1;

bool readFile(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

// Written beside, then renamed over: a crash leaves the old file whole.
bool writeFile(const std::string& path, const uint8_t* data, size_t n)
{
    const std::string temp = path + ".tmp";
    {
        std::ofstream f(temp, std::ios::binary);
        f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(n));
        if (!f)
            return false;
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
    return !ec;
}

bool readScenesOnly(const std::string& path);
bool readScenes(const std::string& path)
{
    readPockets(path);
    return readScenesOnly(path);
}

bool readScenesOnly(const std::string& path)
{
    for (uint16_t& l : sceneLength)
        l = 0;
    std::vector<uint8_t> b;
    if (!readFile(path, b) || b.size() < 12)
        return false;
    const size_t n = b.size();
    uint32_t crc = 0;
    for (int i = 0; i < 4; i++)
        crc |= static_cast<uint32_t>(b[n - 4 + i]) << (8 * i);
    if (crc != crc32(b.data(), n - 4) || memcmp(b.data(), "EUSN", 4) != 0 || b[4] != kScenesVersion)
        return false;
    size_t at = 8;
    for (int s = 0; s < kScenes && s < b[5]; s++)
    {
        if (at + 2 > n - 4)
            return false;
        const uint16_t len = static_cast<uint16_t>(b[at] | (b[at + 1] << 8));
        at += 2;
        if (len > kSetFileSize || at + len > n - 4)
            return false;
        memcpy(sceneImage[s], b.data() + at, len);
        sceneLength[s] = len;
        at += len;
    }
    return true;
}

bool writeScenesOnly(const std::string& path);
bool writeScenes(const std::string& path)
{
    writePockets(path);
    return writeScenesOnly(path);
}

bool writeScenesOnly(const std::string& path)
{
    std::vector<uint8_t> b = {'E', 'U', 'S', 'N', kScenesVersion, kScenes, 0, 0};
    for (int s = 0; s < kScenes; s++)
    {
        b.push_back(static_cast<uint8_t>(sceneLength[s]));
        b.push_back(static_cast<uint8_t>(sceneLength[s] >> 8));
        b.insert(b.end(), sceneImage[s], sceneImage[s] + sceneLength[s]);
    }
    const uint32_t crc = crc32(b.data(), b.size());
    for (int i = 0; i < 4; i++)
        b.push_back(static_cast<uint8_t>(crc >> (8 * i)));
    return writeFile(path, b.data(), b.size());
}

bool readSet(const std::string& path, uint8_t* slot)
{
    std::vector<uint8_t> b;
    return readFile(path, b) && b.size() <= kSetFileSize && loadSet(b.data(), b.size(), slot);
}

// A scene or home is the music: how things launch, freeze and layer stay.
bool loadImage(const uint8_t* image, size_t length)
{
    const Launch launch = E().getLaunch();
    const FreezeLength freeze = E().getFreezeLength();
    const bool layer = E().getLayer();
    const bool ok = loadSet(image, length);
    E().setLaunch(launch);
    E().setFreezeLength(freeze);
    E().setLayer(layer);
    return ok;
}

std::string current(const char* ext) { return (fs::path(dir) / (std::string("current") + ext)).string(); }
} // namespace

namespace
{
// The files a project holds, as the Tracker's, then the Pocket's.
std::vector<std::string> projectFiles()
{
    std::vector<std::string> names = {"current.eus",  "current.scn",    "chain.chn",
                                      "progress.prg", "current.pocket", "current.pscn"};
    for (int s = 1; s <= kSlots; s++)
        for (const char* ext : {".eus", ".scn", ".pocket", ".pscn"})
            names.push_back("set" + std::to_string(s) + ext);
    return names;
}

// Each file from one folder to another (or removed there, if the first
// hasn't it, when `mirror`).
bool copyFiles(const fs::path& from, const fs::path& to, bool mirror)
{
    std::error_code ec;
    fs::create_directories(to, ec);
    bool ok = true;
    for (const std::string& n : projectFiles())
    {
        if (fs::exists(from / n, ec))
            ok &= fs::copy_file(from / n, to / n, fs::copy_options::overwrite_existing, ec);
        else if (mirror)
            fs::remove(to / n, ec);
    }
    return ok;
}

void keepPrevious()
{
    autosave();
    copyFiles(dir, fs::path(dir) / "Previous", true);
}
} // namespace

bool saveProject(const std::string& euclidDir)
{
    autosave();
    return copyFiles(dir, euclidDir, true);
}

bool openProject(const std::string& euclidDir)
{
    std::error_code ec;
    if (!fs::exists(fs::path(euclidDir) / "current.eus", ec))
        return false;
    keepPrevious();
    copyFiles(euclidDir, dir, true);
    playing = -1;
    homeLength = 0;
    uint8_t slot = 0;
    slotOfState = readSet(current(".eus"), &slot) ? slot : 0;
    readScenes(current(".scn"));
    adoptFirstSlot();
    E().stopProgression(); // as at start-up
    changeAtSlot = E().getChangeCount();
    return true;
}

void newProject()
{
    keepPrevious();
    std::error_code ec;
    for (const std::string& n : projectFiles())
        if (n != "current.eus")
            fs::remove(fs::path(dir) / n, ec);
    for (uint16_t& l : sceneLength)
        l = 0;
    for (std::string& t : scenePockets)
        t.clear();
    playing = -1;
    homeLength = 0;
    slotOfState = 0;
    adoptFirstSlot(); // set 1, so scenes saved go into it
    // Each channel's music cleared; where it plays (on, part, output) stays,
    // as the Tracker's new project. All at the launch point while playing.
    E().setImmediate(false);
    E().stopProgression();
    for (int ch = 0; ch < kChannels; ch++)
    {
        const Expression old = E().getExpression(ch);
        Expression x;
        x.enabled = old.enabled;
        x.muted = old.muted;
        x.midiChannel = old.midiChannel;
        x.output = old.output;
        x.instrument = old.instrument;
        Rhythm r;
        const Key k = E().getGlobalKey();
        r.homeRoot = k.root;
        r.homeScale = k.scale;
        E().setRhythm(ch, r);
        E().setExpression(ch, x);
        E().setName(ch, 0);
    }
    E().commitAll();
    E().setImmediate(true);
    changeAtSlot = E().getChangeCount();
    autosave();
}

bool loadSet(const uint8_t* image, size_t length, uint8_t* slot)
{
    E().setImmediate(false);
    const bool ok = deserializeSet(E(), image, length, slot);
    E().setImmediate(true);
    return ok;
}

bool restore(const uint8_t* image, size_t length) { return loadImage(image, length); }

void init(const std::string& setsDir)
{
    dir = setsDir;
    std::error_code ec;
    fs::create_directories(dir, ec);
}

std::string slotPath(int slot, const char* extension)
{
    return (fs::path(dir) / ("set" + std::to_string(slot) + extension)).string();
}

bool boot()
{
    uint8_t slot = 0;
    const bool ok = readSet(current(".eus.tmp"), &slot) || readSet(current(".eus"), &slot) ||
                    readSet((fs::path(dir) / "pocket.eus").string(), &slot);
    if (ok)
        slotOfState = slot;
    readScenes(current(".scn"));
    adoptFirstSlot();
    // A progression starts when it's played (or a scene brings it), not at
    // start-up, as on the Tracker.
    E().stopProgression();
    changeAtSlot = E().getChangeCount();
    return ok;
}

void autosave()
{
    uint8_t buf[kSetFileSize];
    size_t n = homeLength;
    if (playing != -1 && homeLength > 0)
        memcpy(buf, homeImage, homeLength);
    else
        n = serializeSet(E(), static_cast<uint8_t>(slotOfState), buf, sizeof(buf));
    if (n)
        writeFile(current(".eus"), buf, n);
    writeScenes(current(".scn"));
}

bool saveSlot(int slot)
{
    if (slot < 1 || slot > kSlots)
        return false;
    uint8_t buf[kSetFileSize];
    const size_t n = serializeSet(E(), static_cast<uint8_t>(slot), buf, sizeof(buf));
    if (!n || !writeFile(slotPath(slot, ".eus"), buf, n))
        return false;
    writeScenes(slotPath(slot, ".scn"));
    // What's playing is its home now.
    memcpy(homeImage, buf, n);
    homeLength = static_cast<uint16_t>(n);
    playing = -1;
    slotOfState = slot;
    changeAtSlot = E().getChangeCount();
    autosave(); // so the working copy remembers its slot
    return true;
}

bool loadSlot(int slot)
{
    if (slot < 1 || slot > kSlots)
        return false;
    // Its home, checked (in the engine that plays nothing), not played.
    std::vector<uint8_t> b;
    homeLength = 0;
    if (readFile(slotPath(slot, ".eus"), b) && !b.empty() && b.size() <= kSetFileSize &&
        deserializeSet(scratch(), b.data(), b.size()))
    {
        memcpy(homeImage, b.data(), b.size());
        homeLength = static_cast<uint16_t>(b.size());
    }
    readScenes(slotPath(slot, ".scn")); // none there: no scenes
    // The same set again, while its home or a scene plays: still that.
    if (slot != slotOfState || playing == kElsewhere)
        playing = kElsewhere;
    slotOfState = slot;
    changeAtSlot = E().getChangeCount();
    return true;
}

namespace
{
// A scene or home saved: into the loaded slot's files at once. A slot with
// nothing saved gets its home too, what's playing.
void saveIntoSlot()
{
    if (slotOfState < 1)
        return;
    std::error_code ec;
    if (!fs::exists(slotPath(slotOfState, ".eus"), ec))
    {
        if (homeLength == 0)
            homeLength = static_cast<uint16_t>(
                serializeSet(E(), static_cast<uint8_t>(slotOfState), homeImage, sizeof(homeImage), true));
        if (homeLength)
            writeFile(slotPath(slotOfState, ".eus"), homeImage, homeLength);
    }
    writeScenes(slotPath(slotOfState, ".scn"));
}
} // namespace

namespace
{
// No slot loaded, and set 1 has nothing saved: set 1 is the loaded set, so
// the scenes saved (now, and any already here) are set 1's, and loading
// set 1 later doesn't lose them.
void adoptFirstSlot()
{
    std::error_code ec;
    if (slotOfState != 0 || fs::exists(slotPath(1, ".eus"), ec))
        return;
    slotOfState = 1;
    bool scenes = false;
    for (uint16_t l : sceneLength)
        scenes |= l > 0;
    if (scenes)
        saveIntoSlot();
}
} // namespace

bool slotExists(int slot)
{
    std::error_code ec;
    return slot >= 1 && slot <= kSlots && fs::exists(slotPath(slot, ".eus"), ec);
}

int currentSlot() { return slotOfState; }
bool editedSinceSlot() { return E().getChangeCount() != changeAtSlot; }

bool saveScene(int s, bool withProgression, const std::function<void(Engine&)>& bake)
{
    if (s < 0 || s >= kScenes)
        return false;
    size_t n = serializeSet(E(), 0, sceneImage[s], sizeof(sceneImage[s]), withProgression);
    if (n > 0 && bake)
    {
        // Through the engine that plays nothing: changed there, saved from it.
        Engine& e = scratch();
        if (deserializeSet(e, sceneImage[s], n))
        {
            bake(e);
            e.commitAll();
            n = serializeSet(e, 0, sceneImage[s], sizeof(sceneImage[s]), withProgression);
        }
    }
    sceneLength[s] = static_cast<uint16_t>(n);
    if (n > 0)
        saveIntoSlot();
    return n > 0;
}

bool recallScene(int s)
{
    if (s < 0 || s >= kScenes || sceneLength[s] == 0)
        return false;
    // Leaving home: keep it to come back to, with what's playing.
    if (playing == -1)
    {
        homeLength = static_cast<uint16_t>(
            serializeSet(E(), static_cast<uint8_t>(slotOfState), homeImage, sizeof(homeImage), true));
        if (!homeLength)
            return false;
    }
    if (!loadImage(sceneImage[s], sceneLength[s]))
        return false;
    playing = s;
    playingMask = 0xFF;
    return true;
}

bool recallSceneFor(int s, uint8_t mask)
{
    if (mask == 0xFF)
        return recallScene(s);
    if (s < 0 || s >= kScenes || sceneLength[s] == 0 || mask == 0)
        return false;
    if (playing == -1)
    {
        homeLength = static_cast<uint16_t>(
            serializeSet(E(), static_cast<uint8_t>(slotOfState), homeImage, sizeof(homeImage), true));
        if (!homeLength)
            return false;
    }
    // The scene, unpacked into a copy of the engine that plays nothing,
    // then those channels copied across, waiting for the launch point.
    Engine* scratch = &library::scratch();
    if (!deserializeSet(*scratch, sceneImage[s], sceneLength[s]))
        return false;
    E().setImmediate(false);
    for (int ch = 0; ch < kChannels; ch++)
    {
        if (!((mask >> ch) & 1))
            continue;
        E().setRhythm(ch, scratch->getRhythm(ch));
        Expression x = scratch->getExpression(ch);
        x.muted = E().getExpression(ch).muted;
        E().setExpression(ch, x);
        E().setName(ch, scratch->getName(ch));
        const char* text = scratch->getTextName(ch);
        if (text && text[0])
            E().setTextName(ch, text);
        E().setMutedAtLaunch(ch, scratch->getExpression(ch).muted);
    }
    E().commitAll();
    E().setImmediate(true);
    playing = s;
    playingMask = mask;
    return true;
}

namespace
{
// A scene image from an older set format, as this version's (the records
// spaced out, the fields they don't have 0: off, as loading gives them).
bool upgradeImage(uint8_t* img, uint16_t& len)
{
    if (len < kSetHeaderSize)
        return false;
    const uint8_t v = img[4];
    if (v == kSetVersion && len == kSetFileSize)
        return true;
    size_t record = 0, prog = 0;
    if (v == 13 && len == kSetV13FileSize)
        record = kSetV13ChannelSize, prog = kSetV13ProgOffset;
    else if (v == 12 && len == kSetV12FileSize)
        record = kSetV12ChannelSize, prog = kSetV12ProgOffset;
    else if (v == 11 && len == kSetV11FileSize)
        record = kSetV12ChannelSize;
    else
        return false;
    std::vector<uint8_t> out(kSetFileSize, 0);
    memcpy(out.data(), img, kSetHeaderSize);
    out[4] = kSetVersion;
    for (int ch = 0; ch < kChannels; ch++)
        memcpy(out.data() + kSetHeaderSize + ch * kSetChannelSize, img + kSetHeaderSize + ch * record, record);
    if (prog)
        memcpy(out.data() + kSetProgOffset, img + prog, kSetProgSize);
    memcpy(img, out.data(), kSetFileSize);
    len = static_cast<uint16_t>(kSetFileSize);
    return true;
}
} // namespace

uint8_t sceneChannels() { return playingMask; }

bool keepIntoScene()
{
    const int s = playing;
    if (s < 0 || s >= kScenes || sceneLength[s] == 0 || !upgradeImage(sceneImage[s], sceneLength[s]))
        return false;
    uint8_t live[kSetFileSize];
    if (serializeSet(E(), 0, live, sizeof(live)) != kSetFileSize)
        return false;
    // In each record: the modulators and the Shift lane (48-139), the mode,
    // division, order and chord lanes (152-291), and the sample, pulses,
    // grace and transpose lanes (300-439).
    static const size_t kRanges[][2] = {{48, kSetTextNameOffset}, {kSetLanesOffset, kSetForceOffset},
                                        {kSetSampleLaneOffset, kSetJazzOffset}};
    for (int ch = 0; ch < kChannels; ch++)
    {
        if (!((playingMask >> ch) & 1))
            continue;
        const size_t at = kSetHeaderSize + ch * kSetChannelSize;
        for (const auto& r : kRanges)
            memcpy(sceneImage[s] + at + r[0], live + at + r[0], r[1] - r[0]);
    }
    const uint32_t crc = crc32(sceneImage[s], kSetFileSize - 4);
    for (int i = 0; i < 4; i++)
        sceneImage[s][kSetFileSize - 4 + i] = static_cast<uint8_t>(crc >> (8 * i));
    saveIntoSlot();
    return true;
}

bool hasScene(int s) { return s >= 0 && s < kScenes && sceneLength[s] > 0; }

void setScenePocket(int s, const std::string& text)
{
    if (s >= 0 && s < kScenes)
        scenePockets[s] = text;
}

const std::string& scenePocket(int s)
{
    static const std::string none;
    return s >= 0 && s < kScenes ? scenePockets[s] : none;
}

bool sceneSummary(int s, uint8_t& playingMask, uint8_t& root, uint8_t& scale)
{
    if (s < 0 || s >= kScenes)
        return false;
    // This version's records, or an older one's (each file size its own:
    // a scene saved before an update still shows what it plays).
    size_t record;
    const uint8_t version = sceneLength[s] > 4 ? sceneImage[s][4] : 0;
    if (sceneLength[s] == kSetFileSize && version == kSetVersion)
        record = kSetChannelSize;
    else if (sceneLength[s] == kSetV13FileSize && version == 13)
        record = kSetV13ChannelSize;
    else if (sceneLength[s] == kSetV12FileSize && version == 12)
        record = kSetV12ChannelSize;
    else if (sceneLength[s] == kSetV11FileSize && version == 11)
        record = kSetV12ChannelSize;
    else if (sceneLength[s] == kSetV10FileSize && version == 10)
        record = kSetV10ChannelSize;
    else
        return false;
    const uint8_t* img = sceneImage[s];
    root = img[7];
    scale = img[8];
    playingMask = 0;
    for (int ch = 0; ch < kChannels; ch++)
    {
        const uint8_t* rec = img + kSetHeaderSize + ch * record;
        if (rec[22] && !rec[23]) // enabled, not muted
            playingMask = static_cast<uint8_t>(playingMask | (1u << ch));
    }
    return true;
}

bool setScene(int s, const uint8_t* image, size_t length)
{
    if (s < 0 || s >= kScenes || length == 0 || length > kSetFileSize)
        return false;
    memcpy(sceneImage[s], image, length);
    sceneLength[s] = static_cast<uint16_t>(length);
    return true;
}

Engine& scratch()
{
    static Engine* e = nullptr;
    if (!e)
    {
        e = new Engine();
        e->init(Output());
    }
    return *e;
}

bool returnHome()
{
    if (playing == -1 || homeLength == 0)
        return false;
    if (!loadImage(homeImage, homeLength))
        return false;
    playing = -1;
    return true;
}

bool keepAsHome()
{
    const size_t n = serializeSet(E(), static_cast<uint8_t>(slotOfState), homeImage, sizeof(homeImage), true);
    if (!n)
        return false;
    homeLength = static_cast<uint16_t>(n);
    playing = -1;
    if (slotOfState >= 1)
    {
        writeFile(slotPath(slotOfState, ".eus"), homeImage, homeLength);
        writeScenes(slotPath(slotOfState, ".scn"));
    }
    return true;
}

bool hasHome() { return playing == -1 || homeLength > 0; }

int activeScene() { return playing; }

void setLoaded()
{
    playing = -1;
    slotOfState = 0;
    changeAtSlot = E().getChangeCount();
}
} // namespace library
