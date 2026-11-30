#include "player.h"

#include <chrono>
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

void onNoteOn(uint8_t note, uint8_t velocity, uint8_t channel) { snd().noteOn(channel - 1, note, velocity); }
void onNoteOff(uint8_t note, uint8_t channel) { snd().noteOff(channel - 1, note); }
void onSampleOn(uint8_t ch, uint8_t instrument, uint8_t note, uint8_t velocity) { snd().samplerOn(ch, instrument, note, velocity); }
void onSampleOff(uint8_t ch) { snd().samplerOff(ch); }
void onCc(uint8_t cc, uint8_t value, uint8_t channel) { snd().controlChange(channel - 1, cc, value); }
void onBend(int16_t value, uint8_t channel) { snd().pitchBend(channel - 1, value); }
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
}

void Player::setTempo(float bpm)
{
    tempo = bpm < 20 ? 20 : (bpm > 300 ? 300 : bpm);
}

void Player::render(float* out, int frames)
{
    std::lock_guard<std::recursive_mutex> g(mutex);
    const double perMicro = sampleRate * 60.0 / (tempo * 192.0);
    int done = 0;
    while (done < frames)
    {
        if (playing && samplesToNext <= 0)
        {
            euclidEngine.onMicroStep();
            samplesToNext += perMicro;
        }
        int n = frames - done;
        if (playing)
        {
            const int due = static_cast<int>(ceil(samplesToNext));
            if (due < n)
                n = due < 1 ? 1 : due;
        }
        snd.render(out + 2 * done, n);
        framePos += n;
        if (playing)
            samplesToNext -= n;
        done += n;
    }
    float p = 0;
    for (int i = 0; i < 2 * frames; i++)
    {
        // A gentle limit, so a big chord doesn't clip hard.
        float s = out[i];
        if (s > 1.0f || s < -1.0f)
            s = tanhf(s);
        out[i] = s;
        const float a = fabsf(s);
        if (a > p)
            p = a;
    }
    lastPeak = p;
}
