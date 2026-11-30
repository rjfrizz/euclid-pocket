// The SDL front end: a window (fullscreen on Android), the audio device, and
// the keyboard and gamepad turned into the handheld's buttons.
//
// Mac keys, laid out like the Retroid's buttons:
//   arrows       D-pad
//   Z X C        A B C (bottom row)
//   A S D        X Y Z (top row)
//   Q / E        L1 / R1      1 / 3   L2 / R2
//   Return       Start        Tab     Select

#include "player.h"
#include "ui.h"

#include "font8x8_basic.h"

#include <SDL.h>
#include <filesystem>
#include <stdio.h>
#include <string>

namespace fs = std::filesystem;

namespace
{
class SdlCanvas : public Canvas
{
  public:
    explicit SdlCanvas(SDL_Renderer* r) : ren(r)
    {
        // The font as one texture: 128 glyphs of 8 x 8, white on clear.
        font = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, 128 * 8, 8);
        static uint32_t px[128 * 8 * 8];
        for (int g = 0; g < 128; g++)
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                    px[y * 128 * 8 + g * 8 + x] = (font8x8_basic[g][y] >> x) & 1 ? 0xFFFFFFFFu : 0;
        SDL_UpdateTexture(font, nullptr, px, 128 * 8 * 4);
        SDL_SetTextureBlendMode(font, SDL_BLENDMODE_BLEND);
    }
    ~SdlCanvas() override { SDL_DestroyTexture(font); }

    void rect(int x, int y, int w, int h, uint32_t rgb) override
    {
        SDL_SetRenderDrawColor(ren, rgb >> 16, (rgb >> 8) & 0xFF, rgb & 0xFF, 255);
        SDL_Rect r{x, y, w, h};
        SDL_RenderFillRect(ren, &r);
    }

    void text(int x, int y, const char* s, uint32_t rgb, int scale) override
    {
        SDL_SetTextureColorMod(font, rgb >> 16, (rgb >> 8) & 0xFF, rgb & 0xFF);
        for (; *s; s++, x += 8 * scale)
        {
            const unsigned char ch = static_cast<unsigned char>(*s);
            if (ch == ' ' || ch >= 128)
                continue;
            SDL_Rect src{ch * 8, 0, 8, 8};
            SDL_Rect dst{x, y, 8 * scale, 8 * scale};
            SDL_RenderCopy(ren, font, &src, &dst);
        }
    }

  private:
    SDL_Renderer* ren;
    SDL_Texture* font;
};

bool keyButton(SDL_Keycode k, Button& b)
{
    switch (k)
    {
        case SDLK_UP: b = Button::up; return true;
        case SDLK_DOWN: b = Button::down; return true;
        case SDLK_LEFT: b = Button::left; return true;
        case SDLK_RIGHT: b = Button::right; return true;
        case SDLK_z: b = Button::a; return true;
        case SDLK_x: b = Button::b; return true;
        case SDLK_c: b = Button::c; return true;
        case SDLK_a: b = Button::x; return true;
        case SDLK_s: b = Button::y; return true;
        case SDLK_d: b = Button::z; return true;
        case SDLK_q: b = Button::l1; return true;
        case SDLK_e: b = Button::r1; return true;
        case SDLK_1: b = Button::l2; return true;
        case SDLK_3: b = Button::r2; return true;
        case SDLK_RETURN: b = Button::start; return true;
        case SDLK_TAB: b = Button::select; return true;
        // Android: the handheld's C and Z come through as key events, and
        // Back as the Select key.
        case SDLK_AC_BACK: b = Button::select; return true;
        default: return false;
    }
}

// SDL's gamepad names the buttons by position, Xbox style: its A is the
// bottom face button.
bool padButton(Uint8 p, Button& b)
{
    switch (p)
    {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: b = Button::up; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: b = Button::down; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: b = Button::left; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: b = Button::right; return true;
        case SDL_CONTROLLER_BUTTON_A: b = Button::a; return true;
        case SDL_CONTROLLER_BUTTON_B: b = Button::b; return true;
        case SDL_CONTROLLER_BUTTON_X: b = Button::x; return true;
        case SDL_CONTROLLER_BUTTON_Y: b = Button::y; return true;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: b = Button::l1; return true;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: b = Button::r1; return true;
        case SDL_CONTROLLER_BUTTON_START: b = Button::start; return true;
        case SDL_CONTROLLER_BUTTON_BACK: b = Button::select; return true;
        default: return false;
    }
}

// Files the app ships with (assets/), copied into the data folder when
// they're missing, so there's a sound and a set to start with.
const char* const kBundled[] = {"sounds/florestan-subset.sf2", "sets/tracker-current.eus"};

void copyBundled(const std::string& dataDir)
{
    for (const char* rel : kBundled)
    {
        const fs::path dst = fs::path(dataDir) / rel;
        std::error_code ec;
        fs::create_directories(dst.parent_path(), ec);
        if (fs::exists(dst, ec))
            continue;
#ifdef __ANDROID__
        const std::string src = rel; // in the APK's assets
#else
        const std::string src = (fs::path(dataDir) / "assets" / rel).string();
#endif
        SDL_RWops* in = SDL_RWFromFile(src.c_str(), "rb");
        if (!in)
            continue;
        SDL_RWops* out = SDL_RWFromFile(dst.string().c_str(), "wb");
        if (out)
        {
            char buf[16384];
            size_t n;
            while ((n = SDL_RWread(in, buf, 1, sizeof(buf))) > 0)
                SDL_RWwrite(out, buf, 1, n);
            SDL_RWclose(out);
        }
        SDL_RWclose(in);
    }
}

#ifdef __ANDROID__
// "EUCLID Pocket" on the shared storage if the app may write there (All
// files access), else the app's own folder.
std::string androidDataDir()
{
    const fs::path shared = "/storage/emulated/0/EUCLID Pocket";
    std::error_code ec;
    fs::create_directories(shared, ec);
    const fs::path probe = shared / ".probe";
    if (FILE* f = fopen(probe.c_str(), "w"))
    {
        fclose(f);
        fs::remove(probe, ec);
        return shared.string();
    }
    const char* ext = SDL_AndroidGetExternalStoragePath();
    return ext ? ext : ".";
}

// SDL's raw joystick numbers for the buttons its gamepad layer has no name
// for (SDL_sysjoystick.c): L2 15, R2 16, C 17, Z 18.
bool joyButton(Uint8 j, Button& b)
{
    switch (j)
    {
        case 15: b = Button::l2; return true;
        case 16: b = Button::r2; return true;
        case 17: b = Button::c; return true;
        case 18: b = Button::z; return true;
        default: return false;
    }
}
#endif

void audioCallback(void*, Uint8* stream, int bytes)
{
    Player::get().render(reinterpret_cast<float*>(stream), bytes / static_cast<int>(2 * sizeof(float)));
}
} // namespace

int main(int argc, char** argv)
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0)
    {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    // Where sets/ and sounds/ are: the argument, else the current folder
    // (Android: the app's external files folder).
    std::string dataDir = argc > 1 ? argv[1] : ".";
#ifdef __ANDROID__
    dataDir = androidDataDir();
#endif
    copyBundled(dataDir);

    SDL_AudioSpec want{}, have{};
    want.freq = 48000;
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = 256;
    want.callback = audioCallback;
    Player::get().init(want.freq);
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (!dev)
        fprintf(stderr, "No audio: %s\n", SDL_GetError());
    else if (have.freq != want.freq)
        Player::get().init(have.freq);

#ifdef __ANDROID__
    const Uint32 flags = SDL_WINDOW_FULLSCREEN;
    const int ww = Ui::kWidth, wh = Ui::kHeight;
#else
    const Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    const int ww = Ui::kWidth / 2, wh = Ui::kHeight / 2;
#endif
    SDL_Window* win = SDL_CreateWindow("EUCLID Pocket", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, ww, wh, flags);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_RenderSetLogicalSize(ren, Ui::kWidth, Ui::kHeight);

    Ui ui;
    ui.init(dataDir);
    if (dev)
        SDL_PauseAudioDevice(dev, 0);

    SdlCanvas canvas(ren);
    bool running = true;
    while (running && !ui.quitRequested())
    {
        SDL_Event e;
        while (SDL_PollEvent(&e))
        {
            Button b;
            char raw[64];
            switch (e.type)
            {
                case SDL_QUIT: running = false; break;
                // Android may stop the app any time once it's in the background.
                case SDL_APP_WILLENTERBACKGROUND: ui.shutdown(); break;
                case SDL_KEYDOWN:
                    snprintf(raw, sizeof(raw), "key %s (%d)", SDL_GetKeyName(e.key.keysym.sym), e.key.keysym.scancode);
                    ui.rawInput(raw);
                    if (!e.key.repeat && keyButton(e.key.keysym.sym, b))
                        ui.press(b);
                    break;
                case SDL_KEYUP:
                    if (keyButton(e.key.keysym.sym, b))
                        ui.release(b);
                    break;
                case SDL_CONTROLLERDEVICEADDED: SDL_GameControllerOpen(e.cdevice.which); break;
                case SDL_CONTROLLERBUTTONDOWN:
                    snprintf(raw, sizeof(raw), "pad %s", SDL_GameControllerGetStringForButton(
                                                             static_cast<SDL_GameControllerButton>(e.cbutton.button)));
                    ui.rawInput(raw);
                    if (padButton(e.cbutton.button, b))
                        ui.press(b);
                    break;
                case SDL_CONTROLLERBUTTONUP:
                    if (padButton(e.cbutton.button, b))
                        ui.release(b);
                    break;
                case SDL_JOYBUTTONDOWN:
                    snprintf(raw, sizeof(raw), "joy button %d", e.jbutton.button);
                    ui.rawInput(raw);
#ifdef __ANDROID__
                    if (joyButton(e.jbutton.button, b))
                        ui.press(b);
#endif
                    break;
                case SDL_JOYBUTTONUP:
#ifdef __ANDROID__
                    if (joyButton(e.jbutton.button, b))
                        ui.release(b);
#endif
                    break;
                case SDL_CONTROLLERAXISMOTION:
                {
                    // L2 and R2 are triggers on most pads.
                    static bool down[2];
                    const int which = e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT    ? 0
                                      : e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT ? 1
                                                                                         : -1;
                    if (which < 0)
                        break;
                    const bool now = e.caxis.value > 16000;
                    if (now != down[which])
                    {
                        down[which] = now;
                        const Button t = which ? Button::r2 : Button::l2;
                        if (now)
                            ui.press(t);
                        else
                            ui.release(t);
                    }
                    break;
                }
                default: break;
            }
        }
        ui.update(SDL_GetTicks());
        ui.draw(canvas);
        SDL_RenderPresent(ren);
    }

    ui.shutdown();
    if (dev)
        SDL_CloseAudioDevice(dev);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
