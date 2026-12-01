#include "samples.h"

#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"

#include <algorithm>
#include <ctype.h>
#include <filesystem>
#include <map>
#include <stdlib.h>

namespace fs = std::filesystem;

const SampleData* SampleInstrument::zoneFor(int note) const
{
    if (zones.empty())
        return nullptr;
    const SampleData* best = zones[0].get();
    for (const auto& z : zones)
        if (abs(z->root - note) < abs(best->root - note))
            best = z.get();
    return best;
}

int noteInName(const std::string& name)
{
    static const int pitch[7] = {9, 11, 0, 2, 4, 5, 7}; // A B C D E F G
    int found = -1;
    const size_t n = name.size();
    for (size_t i = 0; i < n; i++)
    {
        const char c = static_cast<char>(toupper(static_cast<unsigned char>(name[i])));
        if (c < 'A' || c > 'G' || (i > 0 && isalnum(static_cast<unsigned char>(name[i - 1]))))
            continue;
        size_t j = i + 1;
        int pc = pitch[c - 'A'];
        if (j < n && (name[j] == '#' || name[j] == 's'))
            pc++, j++;
        else if (j < n && name[j] == 'b')
            pc--, j++;
        bool negative = false;
        if (j < n && name[j] == '-')
            negative = true, j++;
        if (j >= n || !isdigit(static_cast<unsigned char>(name[j])))
            continue;
        const int octave = (name[j] - '0') * (negative ? -1 : 1);
        j++;
        if (j < n && isalnum(static_cast<unsigned char>(name[j])))
            continue; // "C40", "D5x": not a note
        if (negative && octave != -1)
            continue;
        const int note = (octave + 1) * 12 + pc;
        if (note >= 0 && note <= 127)
            found = note;
    }
    return found;
}

namespace
{
std::shared_ptr<SampleData> readWav(const fs::path& path)
{
    drwav wav;
    if (!drwav_init_file_with_metadata(&wav, path.string().c_str(), 0, nullptr))
        return nullptr;
    auto s = std::make_shared<SampleData>();
    s->channels = wav.channels >= 2 ? 2 : 1;
    s->rate = static_cast<int>(wav.sampleRate);
    const drwav_uint64 frames = wav.totalPCMFrameCount;
    if (frames == 0 || frames > 48000ull * 600 || wav.channels == 0)
    {
        drwav_uninit(&wav);
        return nullptr;
    }
    std::vector<float> all(static_cast<size_t>(frames) * wav.channels);
    const drwav_uint64 got = drwav_read_pcm_frames_f32(&wav, frames, all.data());
    s->frames = static_cast<int>(got);
    if (wav.channels <= 2)
    {
        all.resize(static_cast<size_t>(got) * wav.channels);
        s->pcm = std::move(all);
    }
    else // more than stereo: the first two
    {
        s->pcm.resize(static_cast<size_t>(got) * 2);
        for (drwav_uint64 f = 0; f < got; f++)
        {
            s->pcm[2 * f] = all[f * wav.channels];
            s->pcm[2 * f + 1] = all[f * wav.channels + 1];
        }
    }

    // The smpl chunk: a root note, and the first loop.
    s->root = -1;
    for (drwav_uint32 i = 0; i < wav.metadataCount; i++)
    {
        const drwav_metadata& m = wav.pMetadata[i];
        if (m.type != drwav_metadata_type_smpl)
            continue;
        const drwav_smpl& smpl = m.data.smpl;
        if (smpl.midiUnityNote <= 127)
            s->root = static_cast<int>(smpl.midiUnityNote);
        if (smpl.sampleLoopCount > 0 && smpl.pLoops)
        {
            const drwav_smpl_loop& l = smpl.pLoops[0];
            const int a = static_cast<int>(l.firstSampleOffset), b = static_cast<int>(l.lastSampleOffset) + 1;
            if (a >= 0 && b > a + 16 && b <= s->frames)
            {
                s->loopStart = a;
                s->loopEnd = b;
            }
        }
    }
    drwav_uninit(&wav);
    return s;
}

bool isWav(const fs::path& p)
{
    std::string x = p.extension().string();
    std::transform(x.begin(), x.end(), x.begin(), ::tolower);
    return x == ".wav" && p.filename().string()[0] != '.';
}
} // namespace

std::vector<SampleInstrument> loadSamples(const std::string& dir, std::string* report)
{
    std::vector<SampleInstrument> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec))
        return out;

    // Files by folder, the folder relative to samples/.
    std::map<std::string, std::vector<fs::path>> folders;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec)
            break;
        if (it->is_regular_file(ec) && isWav(it->path()))
        {
            const std::string rel = fs::relative(it->path().parent_path(), dir, ec).generic_string();
            folders[rel == "." ? "" : rel].push_back(it->path());
        }
    }

    int failed = 0;
    for (auto& [folder, files] : folders)
    {
        std::sort(files.begin(), files.end());
        SampleInstrument pitched;
        pitched.pitched = true;
        pitched.name = folder.empty() ? "Samples" : folder;
        for (const fs::path& f : files)
        {
            auto s = readWav(f);
            if (!s)
            {
                failed++;
                continue;
            }
            const std::string stem = f.stem().string();
            const int named = noteInName(stem);
            if (named >= 0)
            {
                s->root = named;
                pitched.zones.push_back(s);
            }
            else
            {
                SampleInstrument one;
                one.name = folder.empty() ? stem : folder + "/" + stem;
                if (s->root < 0)
                    s->root = 60;
                one.zones.push_back(s);
                out.push_back(std::move(one));
            }
        }
        if (!pitched.zones.empty())
        {
            std::sort(pitched.zones.begin(), pitched.zones.end(),
                      [](const auto& a, const auto& b) { return a->root < b->root; });
            // A single named file at the top level: named after the file.
            if (folder.empty() && pitched.zones.size() == 1)
                for (const fs::path& f : files)
                    if (noteInName(f.stem().string()) == pitched.zones[0]->root)
                        pitched.name = f.stem().string();
            out.push_back(std::move(pitched));
        }
    }
    std::sort(out.begin(), out.end(), [](const SampleInstrument& a, const SampleInstrument& b) { return a.name < b.name; });
    if (report && failed)
        *report = std::to_string(failed) + " WAV file" + (failed == 1 ? "" : "s") + " couldn't be read";
    return out;
}
