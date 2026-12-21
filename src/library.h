#pragma once

#include <stddef.h>
#include <stdint.h>
#include <functional>
#include <string>

namespace euclid
{
class Engine;
}

// Sets and scenes, kept as the Tracker keeps them, in the same files, so a
// Sets/ folder copied between the two carries everything:
//
//   sets/current.eus, current.scn   the working state and its scenes
//   sets/set1.eus .. set8.eus       the 8 set slots
//   sets/set1.scn .. set8.scn       each slot's scenes
//
// Scenes A-D are snapshots of the 8 channels and the key. Recalling one
// lands at the next launch point; the set's home is what it was saved as
// (or what was playing before its first scene), to go back to, and edits
// made in a scene don't change it (or the scene, unless it's saved again).
//
// Loading a slot brings its scenes and its home but plays neither: what's
// playing plays on (a scene of the last set, say) until one of the new
// set's scenes, or its home, is launched. A slot with nothing saved loads
// too, empty: a scene saved there makes it (its home what was playing).
// Scenes and home saved (A + B) go straight into the loaded slot's files.
// Launch, freeze length and layer stay as they are.
//
// The engine only: the Pocket's sounds and mix beside a slot (setN.pocket)
// are the screen's to read and write.
namespace library
{
constexpr int kSlots = 8;
constexpr int kScenes = 4;

void init(const std::string& setsDir);
// At start: the working state and its scenes (current.eus, else the
// Pocket's older pocket.eus). False if there's none.
bool boot();
// On quit and when Android puts the app away: the working state (home, if a
// scene is playing) and its scenes.
void autosave();

bool saveSlot(int slot); // 1-8: what's playing as its home, and the scenes
bool loadSlot(int slot); // its scenes and home, playing on as before
bool slotExists(int slot);
std::string slotPath(int slot, const char* extension); // ".eus", ".scn", ".pocket"
int currentSlot();      // the slot the working state came from or went to, 0 if none
bool editedSinceSlot(); // changed since that save or load

// bake, if given, changes a copy of what's playing before it's saved (the
// stuck performance keys, as the channels' own settings).
bool saveScene(int scene, bool withProgression = false,
               const std::function<void(euclid::Engine&)>& bake = nullptr); // 0-3
bool recallScene(int scene); // false if it's empty
// A scene for some channels only (bit per channel; the rest play on as
// they are): their part of it lands at the launch point. Home still brings
// all of them back.
bool recallSceneFor(int scene, uint8_t channels);
bool hasScene(int scene);
// Leaving a scene: each of its channels' modulators and lanes (the Shift
// pitch lane and the engine's) as they are now, into it and the loaded
// slot's files. Only the channels it was launched for. The rest of it
// (notes, rhythm, sounds) stays as saved. False if no scene is playing.
bool keepIntoScene();
uint8_t sceneChannels(); // the channels the playing scene was launched for
// A scene's sounds and mix (the screen's text, kept beside the scenes in
// a .pscn file; the Tracker ignores it): set before saveScene() or
// setScene(), which write it. Empty for a scene saved without it.
void setScenePocket(int scene, const std::string& text);
const std::string& scenePocket(int scene);
// What a stored scene holds at a glance: its key, and the channels
// playing in it (on and not muted, bit per channel). False if it's empty
// or from an older set format.
bool sceneSummary(int scene, uint8_t& playing, uint8_t& root, uint8_t& scale);
// A scene from a set image made elsewhere (Mutate's variants).
bool setScene(int scene, const uint8_t* image, size_t length);
// A copy of the engine that plays nothing: for working on a set image
// without touching what's playing.
euclid::Engine& scratch();
bool returnHome(); // false if home is playing, or the set has none
bool keepAsHome(); // what's playing becomes home (saved into the loaded slot)
bool hasHome();
constexpr int kElsewhere = -2; // playing what was there before the set was loaded
int activeScene(); // -1: home, 0-3 a scene, kElsewhere

// After a set file is loaded some other way (the Set row): it's the new
// home, its scenes stay, and it's no slot's.
void setLoaded();

// Projects, as the Tracker keeps a project's EUCLID side: a folder
// (PROJECT/Euclid) with the working state and its scenes, the chain and
// progressions files if there are any, the 8 slots and theirs, and the
// Pocket's .pocket files beside them (the Tracker ignores those). Opening
// one, or starting afresh, first copies what's in sets/ to sets/Previous.
bool saveProject(const std::string& euclidDir); // after autosave: sets/ -> the folder
bool openProject(const std::string& euclidDir); // the folder -> sets/, then loaded
void newProject();                              // the slots and scenes emptied, each channel's music cleared

// A set image into the engine, all of it waiting for the launch point (while
// playing). The Pocket edits with the engine's immediate edits on, so a set
// loaded through them would change each channel's sound (chord, velocity,
// gate...) at once and only its rhythm and key at the launch point; this
// turns them off for the load, as the Tracker has them unless Shift is held.
bool loadSet(const uint8_t* image, size_t length, uint8_t* slot = nullptr);
// The music of a set image (undo's), as a scene's: launch, freeze length
// and layer stay.
bool restore(const uint8_t* image, size_t length);
} // namespace library
