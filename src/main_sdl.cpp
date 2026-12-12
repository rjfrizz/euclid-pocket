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

#include "sdl_canvas.h"

#include <SDL.h>
#include <filesystem>
#include <stdio.h>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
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
// bottom face button. Swapped (Settings > Buttons), A / B and X / Y trade
// places, for a handheld labelled the other way round. The stick clicks: the
// right one is C (the Nova has no C or Z; the right stick plays Z, below).
bool padButton(Uint8 p, Button& b, bool swapped)
{
    switch (p)
    {
        case SDL_CONTROLLER_BUTTON_A: b = swapped ? Button::b : Button::a; return true;
        case SDL_CONTROLLER_BUTTON_B: b = swapped ? Button::a : Button::b; return true;
        case SDL_CONTROLLER_BUTTON_X: b = swapped ? Button::y : Button::x; return true;
        case SDL_CONTROLLER_BUTTON_Y: b = swapped ? Button::x : Button::y; return true;
#ifndef __ANDROID__
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: b = Button::c; return true; // Android: joyButton
#endif
        case SDL_CONTROLLER_BUTTON_DPAD_UP: b = Button::up; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: b = Button::down; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: b = Button::left; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: b = Button::right; return true;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: b = Button::l1; return true;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: b = Button::r1; return true;
        case SDL_CONTROLLER_BUTTON_START: b = Button::start; return true;
        case SDL_CONTROLLER_BUTTON_BACK: b = Button::select; return true;
        default: return false;
    }
}

// Files the app ships with (assets/), copied into the data folder when
// they're missing, so there's a set to start with. The sounds are the
// built-in synth's; SoundFonts are the player's own, in sounds/.
const char* const kBundled[] = {"sets/tracker-current.eus"};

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
// for (SDL_sysjoystick.c): L2 15, R2 16, C 17, Z 18; and the stick clicks,
// 7 and 8, which it names only if the handheld says it has them (the Nova
// doesn't): the right one is C.
bool joyButton(Uint8 j, Button& b)
{
    switch (j)
    {
        case 8: b = Button::c; return true;
        case 15: b = Button::l2; return true;
        case 16: b = Button::r2; return true;
        case 17: b = Button::c; return true;
        case 18: b = Button::z; return true;
        default: return false;
    }
}
#endif

// A stick as buttons: the left one is the shoulders, left / right L1 / R1
// (the channel), up / down L2 / R2 (the page; held up, L2's Stack); the
// right one up is Z
// (Heat), down Z + down (Cool), as Z and the D-pad are on the Classic. One
// direction at a time, the stronger axis; it takes a firm push to start and
// lets go nearer the middle, so it doesn't chatter.
struct Stick
{
    int x = 0, y = 0;
    int dir = -1; // 0 up, 1 right, 2 down, 3 left; -1 none

    int direction() const
    {
        const int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
        const int far = ax > ay ? ax : ay;
        if (far < (dir < 0 ? 20000 : 12000))
            return -1;
        if (ay >= ax)
            return y < 0 ? 0 : 2;
        return x > 0 ? 1 : 3;
    }
};

const Button kShoulders[4] = {Button::l2, Button::r1, Button::r2, Button::l1}; // up, right, down, left

void moveStick(Ui& ui, Stick& s, bool right)
{
    const int now = s.direction();
    if (now == s.dir)
        return;
    // Let go of the last direction, then press the new one.
    if (s.dir >= 0)
    {
        if (!right)
            ui.release(kShoulders[s.dir]);
        else if (s.dir == 0 || s.dir == 2)
        {
            if (s.dir == 2)
                ui.release(Button::down);
            ui.release(Button::z);
        }
    }
    s.dir = now;
    if (now < 0)
        return;
    if (!right)
        ui.press(kShoulders[now]);
    else if (now == 0 || now == 2)
    {
        ui.press(Button::z);
        if (now == 2)
            ui.press(Button::down);
    }
}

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
    // Face buttons, the first time: swapped on a 4:3 screen (the Nova,
    // 1280 x 960), as labelled otherwise (the Classic). Settings > Buttons.
    if (ui.faceSwap() < 0)
    {
        SDL_DisplayMode mode;
        bool fourThree = false;
#ifdef __ANDROID__
        if (SDL_GetCurrentDisplayMode(0, &mode) == 0 && mode.h > 0)
        {
            const int w = mode.w > mode.h ? mode.w : mode.h, h = mode.w > mode.h ? mode.h : mode.w;
            fourThree = w * 3 == h * 4;
        }
#else
        (void)mode;
#endif
        ui.setFaceSwap(fourThree);
    }
    Stick sticks[2];
    Button padAs[SDL_CONTROLLER_BUTTON_MAX];
    bool padDown[SDL_CONTROLLER_BUTTON_MAX] = {};
    if (dev)
        SDL_PauseAudioDevice(dev, 0);

#ifdef __ANDROID__
    SdlCanvas canvas(ren, {"fonts/"}); // in the APK's assets
#else
    std::vector<std::string> fontDirs = {(fs::path(dataDir) / "assets" / "fonts").string() + "/"};
    if (char* base = SDL_GetBasePath())
    {
        fontDirs.push_back(std::string(base) + "assets/fonts/");
        SDL_free(base);
    }
    SdlCanvas canvas(ren, fontDirs);
#endif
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
                    // Let go as what it was pressed as, even if Buttons
                    // changed in between.
                    if (e.cbutton.button < SDL_CONTROLLER_BUTTON_MAX && padButton(e.cbutton.button, b, ui.faceSwap() > 0))
                    {
                        padAs[e.cbutton.button] = b;
                        padDown[e.cbutton.button] = true;
                        ui.press(b);
                    }
                    break;
                case SDL_CONTROLLERBUTTONUP:
                    if (e.cbutton.button < SDL_CONTROLLER_BUTTON_MAX && padDown[e.cbutton.button])
                    {
                        padDown[e.cbutton.button] = false;
                        ui.release(padAs[e.cbutton.button]);
                    }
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
#ifdef __ANDROID__
                // The sticks, from the raw axes (0-1 left, 2-3 right, as
                // SDL's Android mapping has them): the gamepad layer leaves
                // them out when the handheld doesn't list them.
                case SDL_JOYAXISMOTION:
                {
                    const int a = e.jaxis.axis;
                    const int v = e.jaxis.value;
                    static bool far[16];
                    const bool isFar = v > 16000 || v < -16000;
                    if (a < 16 && isFar != far[a])
                    {
                        far[a] = isFar;
                        if (isFar)
                        {
                            snprintf(raw, sizeof(raw), "joy axis %d %s", a, v > 0 ? "+" : "-");
                            ui.rawInput(raw);
                        }
                    }
                    if (a > 3)
                        break;
                    Stick& s = sticks[a / 2];
                    (a & 1 ? s.y : s.x) = v;
                    moveStick(ui, s, a >= 2);
                    break;
                }
#endif
                case SDL_CONTROLLERAXISMOTION:
                {
                    // L2 and R2 are triggers on most pads.
                    static bool down[2];
#ifndef __ANDROID__ // Android: the raw axes, above
                    switch (e.caxis.axis)
                    {
                        case SDL_CONTROLLER_AXIS_LEFTX: sticks[0].x = e.caxis.value; moveStick(ui, sticks[0], false); break;
                        case SDL_CONTROLLER_AXIS_LEFTY: sticks[0].y = e.caxis.value; moveStick(ui, sticks[0], false); break;
                        case SDL_CONTROLLER_AXIS_RIGHTX: sticks[1].x = e.caxis.value; moveStick(ui, sticks[1], true); break;
                        case SDL_CONTROLLER_AXIS_RIGHTY: sticks[1].y = e.caxis.value; moveStick(ui, sticks[1], true); break;
                        default: break;
                    }
#endif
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
        // The whole screen first: on one that isn't the layout's shape (the
        // Nova's 4:3) the bars beside it are outside what the UI paints,
        // and would show whatever the buffer held. The UI's background.
        SDL_SetRenderDrawColor(ren, 0x0A, 0x0C, 0x10, 0xFF);
        SDL_RenderClear(ren);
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
