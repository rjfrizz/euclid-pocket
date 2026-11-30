#pragma once

#include "ui.h"

#include <SDL.h>
#include <map>
#include <string>
#include <vector>

// Canvas on an SDL renderer: TrueType text (stb_truetype, the fonts in
// assets/fonts) and antialiased rounded shapes. Without the fonts it falls
// back to the 8x8 bitmap font.
class SdlCanvas : public Canvas
{
  public:
    // fontDirs: folders to look for Inter-Regular.ttf and Inter-SemiBold.ttf
    // in, first match wins ("fonts/" in the APK's assets on Android).
    SdlCanvas(SDL_Renderer* r, const std::vector<std::string>& fontDirs);
    ~SdlCanvas() override;

    void rect(int x, int y, int w, int h, uint32_t rgb, int radius, int alpha) override;
    void playSign(int x, int y, int size, uint32_t rgb, bool left) override;
    int text(int x, int y, const char* s, uint32_t rgb, int size, Weight w) override;
    int textWidth(const char* s, int size, Weight w) override;

  private:
    struct Face;
    struct Atlas;

    SDL_Renderer* ren;
    Face* faces[2] = {};
    std::map<int, Atlas*> atlases;        // by size * 2 + weight
    std::map<int, SDL_Texture*> shapes;   // by kind << 16 | size
    SDL_Texture* bitmapFont = nullptr;

    Atlas* atlas(int size, Weight w);
    SDL_Texture* shape(int kind, int size);
    int bitmapText(int x, int y, const char* s, uint32_t rgb, int size, bool draw);
};
