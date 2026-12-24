#include "player.h"

#include "midi.h"

#include <chrono>
#include <thread>
#include <math.h>

namespace
{
uint32_t rng = 0x9E3779B9u;
uint32_t nextRandom()
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

Sound& snd() { return Player::get().sound(); }

// Freeze's morph plays its notes at a channel's set velocity, louder than
// what it was playing (after modulators, accents and chance). While frozen,
// a part's notes are held to the velocity it last played, so Freeze keeps
// the level it found.
uint8_t lastVelocity[Sound::kStrips];
uint8_t level(int strip, uint8_t velocity)
{
    if (strip < 0 || strip >= Sound::kStrips)
        return velocity;
    if (!euclidEngine.isFrozen())
        return lastVelocity[strip] = velocity;
    return lastVelocity[strip] && velocity > lastVelocity[strip] ? lastVelocity[strip] : velocity;
}

// Where a part's notes go: the internal sound, the MIDI device, or both.
bool toSound(int part) { return part < 0 || part >= Sound::kParts || snd().mix(part).out != Sound::kMidi; }
bool toMidi(int part) { return part >= 0 && part < Sound::kParts && snd().mix(part).out != Sound::kInternal; }

// A note to a part's sound and / or MIDI (velocity 0: off).
void sendNote(int part, int note, int velocity)
{
    if (note < 0 || note > 127)
        return;
    if (toSound(part))
    {
        if (velocity)
            snd().noteOn(part, note, velocity);
        else
            snd().noteOff(part, note);
    }
    if (toMidi(part))
        Player::get().midiNote(part, note, velocity);
}

// The octave layer: each part's notes sounding, and which copies above
// them are playing (bit k-1: k octaves up).
struct Sounding
{
    uint8_t note, velocity, copies;
};
constexpr int kSounding = 24;
Sounding sounding[Sound::kParts][kSounding];
uint8_t soundingCount[Sound::kParts];
int octaveLayer = 0;

bool noteSounding(int part, int note)
{
    for (int i = 0; i < soundingCount[part]; i++)
    {
        const Sounding& s = sounding[part][i];
        if (s.note == note)
            return true;
        for (int k = 1; k <= 2; k++)
            if ((s.copies >> (k - 1)) & 1 && s.note + 12 * k == note)
                return true;
    }
    return false;
}

// Brings one sounding note's copies to `want` octaves up (softer, and not
// on a note already sounding, which its note-off would cut).
void setCopies(int part, Sounding& s, int want)
{
    for (int k = 1; k <= 2; k++)
    {
        const bool on = (s.copies >> (k - 1)) & 1;
        const int note = s.note + 12 * k;
        if (k <= want && !on && note <= 127 && !noteSounding(part, note))
        {
            sendNote(part, note, s.velocity * 3 / 4 > 0 ? s.velocity * 3 / 4 : 1);
            s.copies = static_cast<uint8_t>(s.copies | (1 << (k - 1)));
        }
        else if (k > want && on)
        {
            sendNote(part, note, 0);
            s.copies = static_cast<uint8_t>(s.copies & ~(1 << (k - 1)));
        }
    }
}

// Clouds' Pitch from: a note on a strip the chosen channel plays through
// moves Clouds' pitch to it (semitones from the key's root, octave 4).
void cloudsFollow(int strip, int note)
{
    const int from = snd().fx().cloudsPitchFrom;
    if (from < 1 || from > euclid::kChannels)
        return;
    const euclid::Expression x = euclidEngine.getExpression(from - 1);
    const int src = x.output == euclid::ChannelOutput::sampler ? Sound::kParts + from - 1 : x.midiChannel - 1;
    if (src == strip)
        snd().cloudsFollow(note - (60 + euclidEngine.getActiveGlobalKey().root));
}

void onNoteOn(uint8_t note, uint8_t velocity, uint8_t channel)
{
    const int part = channel - 1;
    cloudsFollow(part, note);
    velocity = level(part, velocity);
    sendNote(part, note, velocity);
    if (part < 0 || part >= Sound::kParts)
        return;
    if (soundingCount[part] < kSounding)
    {
        Sounding& s = sounding[part][soundingCount[part]++];
        s = {note, velocity, 0};
        setCopies(part, s, octaveLayer);
    }
}
void onNoteOff(uint8_t note, uint8_t channel)
{
    const int part = channel - 1;
    sendNote(part, note, 0);
    if (part < 0 || part >= Sound::kParts)
        return;
    for (int i = 0; i < soundingCount[part]; i++)
        if (sounding[part][i].note == note)
        {
            setCopies(part, sounding[part][i], 0);
            sounding[part][i] = sounding[part][--soundingCount[part]];
            break;
        }
}
void onSampleOn(uint8_t ch, uint8_t instrument, uint8_t note, uint8_t velocity)
{
    cloudsFollow(Sound::kParts + ch, note);
    snd().samplerOn(ch, instrument, note, level(Sound::kParts + ch, velocity));
}
void onSampleOff(uint8_t ch) { snd().samplerOff(ch); }
void onCc(uint8_t cc, uint8_t value, uint8_t channel)
{
    const int part = channel - 1;
    // A Sound target's CC is applied straight from the modulator (above).
    if (toSound(part) && Sound::targetOfCc(cc) < 0)
        snd().controlChange(part, cc, value);
    // To the device: not the CCs that are the Pocket's own synth settings
    // (they mean nothing there), and spaced out (Player::midiCc).
    if (toMidi(part) && !(Sound::targetOfCc(cc) >= Sound::kMixTargets))
        Player::get().midiCc(part, cc, value);
}
void onBend(int16_t value, uint8_t channel)
{
    const int part = channel - 1;
    if (toSound(part))
        snd().pitchBend(part, value);
    if (toMidi(part))
    {
        const int v = value + 8192;
        const uint8_t m[3] = {static_cast<uint8_t>(0xE0 | (part & 15)), static_cast<uint8_t>(v & 127),
                              static_cast<uint8_t>((v >> 7) & 127)};
        Player::get().midiMessage(m, 3);
    }
}
uint8_t onRandomPercent() { return static_cast<uint8_t>(nextRandom() % 100); }
uint8_t onRandomBelow(uint8_t n) { return n ? static_cast<uint8_t>(nextRandom() % n) : 0; }
uint32_t onMillis()
{
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - start).count());
}
void onLock() { Player::get().lock(); }
void onUnlock() { Player::get().unlock(); }
} // namespace

Player& Player::get()
{
    static Player p;
    return p;
}

void Player::init(int rate)
{
    static bool threadUp = false;
    if (!threadUp)
    {
        threadUp = true;
        std::thread([this] { midiThread(); }).detach();
    }
    for (int p = 0; p < 16; p++)
        for (int k = 0; k < 128; k++)
        {
            ccSent[p][k] = ccWaiting[p][k] = -1;
            ccAt[p][k] = 0;
        }
    sampleRate = rate;
    snd.setSampleRate(rate);
    rng ^= onMillis() * 2654435761u;
    euclid::Output o;
    o.noteOn = onNoteOn;
    o.noteOff = onNoteOff;
    o.sampleOn = onSampleOn;
    o.sampleOff = onSampleOff;
    o.controlChange = onCc;
    o.pitchBend = onBend;
    o.randomPercent = onRandomPercent;
    o.randomBelow = onRandomBelow;
    o.millis = onMillis;
    o.lock = onLock;
    o.unlock = onUnlock;
    euclidEngine.init(o);
}

void Player::play()
{
    std::lock_guard<std::recursive_mutex> g(mutex);
    if (playing)
        return;
    samplesToNext = 0;
    microSteps = 0;
    launchPos = 0;
    playPos = 0;
    startPending = true;
    euclidEngine.start();
    playing = true;
}

void Player::stop()
{
    std::lock_guard<std::recursive_mutex> g(mutex);
    if (!playing)
        return;
    playing = false;
    euclidEngine.stop();
    snd.allOff();
    for (uint8_t& n : soundingCount)
        n = 0;
    // MIDI: stop, and every note off on the parts that send.
    if (sendClock)
    {
        const uint8_t stopMsg = 0xFC;
        sendOrKeep(&stopMsg, 1, 0); // after any clocks still waiting
    }
    for (int p = 0; p < Sound::kParts; p++)
        if (toMidi(p))
        {
            const uint8_t m[3] = {static_cast<uint8_t>(0xB0 | p), 123, 0};
            sendOrKeep(m, 3, 0);
        }
}

void Player::setTempo(float bpm)
{
    tempo = bpm < 20 ? 20 : (bpm > 300 ? 300 : bpm);
}

void Player::render(float* out, int frames)
{
    std::lock_guard<std::recursive_mutex> g(mutex);
    const double perMicro = sampleRate * 60.0 / (tempo * 192.0);
    snd.setTempo(tempo);
    blockFrames = frames;
    blockNs = MidiOut::nowNs();
    // The CCs' gap: wider while the link is behind, back down once it's
    // kept up a while.
    if (midiBehind)
    {
        clearBlocks = 0;
        ccGapMs = ccGapMs * 2 > 400 ? 400 : ccGapMs * 2;
    }
    else if (++clearBlocks > 200 && ccGapMs > kCcGapMs)
    {
        clearBlocks = 0;
        ccGapMs = ccGapMs / 2 < kCcGapMs ? kCcGapMs : ccGapMs / 2;
    }
    flushCcs(false);
    int done = 0;
    while (done < frames)
    {
        if (playing && samplesToNext <= 0)
        {
            blockAt = done;
            if (sendClock && MidiOut::get().isOpen())
            {
                if (startPending)
                {
                    const uint8_t start = 0xFA;
                    midiMessage(&start, 1);
                }
                if (microSteps % 8 == 0) // 192 a beat: 24 clocks
                {
                    const uint8_t clock = 0xF8;
                    midiMessage(&clock, 1);
                }
            }
            startPending = false;
            microSteps++;
            const bool moves = !(euclidEngine.isFrozen() && euclidEngine.isClockHeld());
            euclidEngine.onMicroStep();
            if (moves)
            {
                launchPos = (launchPos + 1) % (euclid::kMicroStepsPerBar * 4);
                playPos = playPos + 1;
            }
            samplesToNext += perMicro;
        }
        int n = frames - done;
        if (playing)
        {
            const int due = static_cast<int>(ceil(samplesToNext));
            if (due < n)
                n = due < 1 ? 1 : due;
        }
        // Modulators on the sound's own settings (a CC that's a Sound
        // target): their output now, straight onto the strip and patch.
        snd.clearModOffsets();
        if (playing)
            for (int ch = 0; ch < euclid::kChannels; ch++)
                for (int k = 0; k < euclid::kModsPerChannel; k++)
                {
                    const euclid::Mod& m = euclidEngine.getLiveMod(ch, k);
                    if (m.dest != euclid::ModDest::cc)
                        continue;
                    const int t = Sound::targetOfCc(m.cc);
                    if (t < 0)
                        continue;
                    const bool mono = euclidEngine.getLiveExpression(ch).output == euclid::ChannelOutput::sampler;
                    snd.addModOffset(mono ? Sound::kParts + ch : ch, t, euclidEngine.getModOutput(ch, k) / 1000.0f);
                }
        snd.setClock(playPos + (playing ? 1.0 - samplesToNext / perMicro : 0.0), playing);
        snd.render(out + 2 * done, n);
        framePos += n;
        if (playing)
            samplesToNext -= n;
        done += n;
    }
    // Freeze holds every channel's notes at once, with no gaps between them:
    // far louder than the rhythms were (pads most of all). While frozen the
    // mix is turned down to the loudness it had while playing (never up),
    // quickly; after, back up slowly.
    {
        double sum = 0;
        for (int i = 0; i < 2 * frames; i++)
            sum += out[i] * out[i];
        const float power = static_cast<float>(sum / (2 * frames));
        const float dt = static_cast<float>(frames) / sampleRate;
        float target = 1;
        if (euclidEngine.isFrozen())
        {
            frozenPower += (power - frozenPower) * (1 - expf(-dt / 0.25f));
            const float ref = playingPower > 0.0009f ? playingPower : 0.0009f; // a floor: -30 dB
            if (frozenPower > ref)
                target = sqrtf(ref / frozenPower);
        }
        else
        {
            if (playing)
                playingPower += (power - playingPower) * (1 - expf(-dt / 3.0f));
            frozenPower = power;
        }
        const float tau = target < duck ? 0.08f : 0.4f; // down fast, up slow
        const float next = duck + (target - duck) * (1 - expf(-dt / tau));
        if (duck < 0.999f || next < 0.999f)
            for (int i = 0; i < frames; i++)
            {
                const float g = duck + (next - duck) * (i + 1) / frames;
                out[2 * i] *= g;
                out[2 * i + 1] *= g;
            }
        duck = next;
    }

    // (Sound's limiter keeps it below clipping.)
    float p = 0;
    for (int i = 0; i < 2 * frames; i++)
    {
        const float a = fabsf(out[i]);
        if (a > p)
            p = a;
    }
    lastPeak = p;
}

void Player::setOctaves(int n)
{
    n = n < 0 ? 0 : (n > 2 ? 2 : n);
    std::lock_guard<std::recursive_mutex> g(mutex);
    octavesUp = octaveLayer = n;
    for (int part = 0; part < Sound::kParts; part++)
        for (int i = 0; i < soundingCount[part]; i++)
            setCopies(part, sounding[part][i], n);
}

// A message due at the engine's place in this block, a block later: the
// sound of the same moment leaves the speaker about a block after it's
// rendered, so MIDI and the sound line up.
void Player::midiMessage(const uint8_t* bytes, int count)
{
    const uint64_t at = blockNs + static_cast<uint64_t>((blockAt + blockFrames) * 1e9 / sampleRate);
    sendOrKeep(bytes, count, at);
}

// Queued for the MIDI thread, to go at atNs (0: now), after what's waiting.
void Player::sendOrKeep(const uint8_t* bytes, int count, uint64_t atNs)
{
    if (count < 1 || count > 3 || !MidiOut::get().isOpen())
        return;
    const uint32_t t = qTail.load(std::memory_order_relaxed);
    if (t - qHead.load(std::memory_order_acquire) >= static_cast<uint32_t>(kQueue))
    {
        MidiOut::get().droppedCount++; // far behind: this one's lost
        return;
    }
    Pending& p = queue[t % kQueue];
    p.atNs = atNs ? atNs : MidiOut::nowNs();
    for (int i = 0; i < count; i++)
        p.bytes[i] = bytes[i];
    p.count = static_cast<uint8_t>(count);
    qTail.store(t + 1, std::memory_order_release);
}

// Sends each message when its time comes (to within a fraction of a ms),
// with that time, so the gaps between clock pulses stay even.
void Player::midiThread()
{
    using namespace std::chrono;
    uint64_t refusedAt = 0;
    for (;;)
    {
        const uint32_t h = qHead.load(std::memory_order_relaxed);
        if (h == qTail.load(std::memory_order_acquire))
        {
            if (midiBehind && MidiOut::nowNs() - refusedAt > 500000000ull)
                midiBehind = false;
            std::this_thread::sleep_for(microseconds(500));
            continue;
        }
        const Pending& p = queue[h % kQueue];
        const uint64_t now = MidiOut::nowNs();
        if (p.atNs > now + 200000) // early: wait for it (in short naps)
        {
            const uint64_t wait = p.atNs - now - 100000;
            std::this_thread::sleep_for(nanoseconds(wait < 2000000 ? wait : 2000000));
            continue;
        }
        if (!MidiOut::get().isOpen())
        {
            qHead.store(h + 1, std::memory_order_release); // closed: drop
            continue;
        }
        // Always with a real time (never 0): Bluetooth puts it in each
        // packet, and the receiver evens out the link's delivery by it.
        if (MidiOut::get().send(p.bytes, p.count, p.atNs > now ? p.atNs : now))
        {
            qHead.store(h + 1, std::memory_order_release);
            continue;
        }
        // Refused (the link full): the same one again shortly, in order.
        midiBehind = true;
        refusedAt = now;
        std::this_thread::sleep_for(milliseconds(1));
    }
}

void Player::midiCc(int part, int cc, int value)
{
    part &= 15;
    cc &= 127;
    value &= 127;
    if (ccSent[part][cc] == value && ccWaiting[part][cc] < 0)
        return;
    const uint64_t now = MidiOut::nowNs();
    if (!midiBehind && now - ccAt[part][cc] >= static_cast<uint64_t>(ccGapMs) * 1000000ull)
    {
        const uint8_t m[3] = {static_cast<uint8_t>(0xB0 | part), static_cast<uint8_t>(cc), static_cast<uint8_t>(value)};
        midiMessage(m, 3);
        ccSent[part][cc] = static_cast<int16_t>(value);
        ccWaiting[part][cc] = -1;
        ccAt[part][cc] = now;
        return;
    }
    ccWaiting[part][cc] = static_cast<int16_t>(value);
    ccAny = true;
}

void Player::flushCcs(bool all)
{
    if (!ccAny)
        return;
    const uint64_t now = MidiOut::nowNs();
    bool left = false;
    for (int p = 0; p < 16; p++)
        for (int k = 0; k < 128; k++)
        {
            const int v = ccWaiting[p][k];
            if (v < 0)
                continue;
            if (!all && (midiBehind || now - ccAt[p][k] < static_cast<uint64_t>(ccGapMs) * 1000000ull))
            {
                left = true;
                continue;
            }
            const uint8_t m[3] = {static_cast<uint8_t>(0xB0 | p), static_cast<uint8_t>(k), static_cast<uint8_t>(v)};
            sendOrKeep(m, 3, 0);
            ccSent[p][k] = static_cast<int16_t>(v);
            ccWaiting[p][k] = -1;
            ccAt[p][k] = now;
        }
    ccAny = left;
}

void Player::midiNote(int part, int note, int velocity)
{
    const uint8_t m[3] = {static_cast<uint8_t>((velocity ? 0x90 : 0x80) | (part & 15)), static_cast<uint8_t>(note & 127),
                          static_cast<uint8_t>(velocity & 127)};
    midiMessage(m, 3);
}
