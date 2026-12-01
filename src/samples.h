#pragma once

#include <memory>
#include <string>
#include <vector>

// Samples from WAV files (16 / 24 / 32-bit, float, mono or stereo, any
// rate), loaded from samples/ into memory as instruments:
//
//  - Files named with a note (C4.wav, "Rhodes F#3.wav", "pad_Bb2.wav") in
//    a folder make one pitched instrument named after the folder: a note
//    plays the file whose note is nearest, repitched. C4 is middle C
//    (MIDI 60). Loop points in a file (its smpl chunk) loop a held note.
//    Only names make a file pitched: drum one-shots often carry a root
//    note too.
//  - Every other file is a one-shot named "folder/file" ("Kit 808/Kick"):
//    any note plays it as recorded, so a channel playing it is a drum.
//
// Subfolders are searched too; instruments are sorted by name.
struct SampleData
{
    std::vector<float> pcm; // interleaved, `channels` (1 or 2)
    int channels = 1;
    int rate = 48000;
    int frames = 0;
    int root = 60;                     // the MIDI note it plays as recorded
    int loopStart = -1, loopEnd = -1;  // frames, the end excluded; -1: none
};

struct SampleInstrument
{
    std::string name;
    bool pitched = false;
    std::vector<std::shared_ptr<SampleData>> zones; // pitched: by root, low to high

    // The zone for a note: nearest root (a one-shot has one).
    const SampleData* zoneFor(int note) const;
};

// Loads every instrument under dir. `report` gets a line for files that
// couldn't be read.
std::vector<SampleInstrument> loadSamples(const std::string& dir, std::string* report = nullptr);

// "C4" in a name, as a MIDI note (60), or -1: the last note-like word, a
// letter A-G with an optional # or b, then an octave from -1 to 9.
int noteInName(const std::string& name);
