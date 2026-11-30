// Renders a set to a WAV, with no screen or audio device: a check that the
// engine, the clock and the instruments work together.
//   render <set.eus|-> <font.sf2|-> <bars> <out.wav> [tempo] [progression]
// "-" for the set: the demo channels; for the font: the built-in FM piano.

#include "euclid/euclidSets.h"
#include "player.h"

#include <fstream>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

int main(int argc, char** argv)
{
    if (argc < 5)
    {
        fprintf(stderr, "render <set.eus|-> <font.sf2|-> <bars> <out.wav> [tempo] [progression]\n");
        return 1;
    }
    const int rate = 48000;
    Player& p = Player::get();
    p.init(rate);
    euclid::loadDemoDefaults(p.engine());
    if (std::string(argv[1]) != "-")
    {
        std::ifstream f(argv[1], std::ios::binary);
        std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (!euclid::deserializeSet(p.engine(), buf.data(), buf.size()))
        {
            fprintf(stderr, "can't read the set %s\n", argv[1]);
            return 1;
        }
    }
    if (std::string(argv[2]) != "-" && !p.sound().load(argv[2]))
    {
        fprintf(stderr, "can't read the SoundFont %s\n", argv[2]);
        return 1;
    }
    const int bars = atoi(argv[3]);
    if (argc > 5)
        p.setTempo(static_cast<float>(atof(argv[5])));
    if (argc > 6)
        p.engine().startProgression(euclid::progressionPreset(static_cast<uint8_t>(atoi(argv[6]))));

    for (int ch = 0; ch < euclid::kChannels; ch++)
    {
        const euclid::Expression x = p.engine().getExpression(ch);
        const euclid::Rhythm r = p.engine().getRhythm(ch);
        if (x.enabled)
            printf("ch %d: midi %d %s steps %d pulses %d %s\n", ch + 1, x.midiChannel, euclid::noteModeName(r.mode),
                   r.steps, r.pulses, x.muted ? "(muted)" : "");
    }

    p.play();
    const long frames = static_cast<long>(bars * 4 * 60.0 / p.getTempo() * rate);
    std::vector<float> out(2 * frames);
    for (long i = 0; i < frames; i += 256)
        p.render(out.data() + 2 * i, static_cast<int>(frames - i < 256 ? frames - i : 256));
    p.stop();

    std::vector<int16_t> pcm(out.size());
    float peak = 0;
    for (size_t i = 0; i < out.size(); i++)
    {
        pcm[i] = static_cast<int16_t>(out[i] * 32767);
        peak = out[i] > peak ? out[i] : (-out[i] > peak ? -out[i] : peak);
    }
    std::ofstream w(argv[4], std::ios::binary);
    auto u32 = [&](uint32_t v) { w.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { w.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = static_cast<uint32_t>(pcm.size() * 2);
    w.write("RIFF", 4);
    u32(36 + data);
    w.write("WAVEfmt ", 8);
    u32(16);
    u16(1);
    u16(2);
    u32(rate);
    u32(rate * 4);
    u16(4);
    u16(16);
    w.write("data", 4);
    u32(data);
    w.write(reinterpret_cast<const char*>(pcm.data()), data);
    printf("%ld frames, peak %.2f -> %s\n", frames, peak, argv[4]);
    return 0;
}
