#include "sdl_canvas.h"

#include "font8x8_basic.h"

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

#include <math.h>

namespace
{
constexpr int kFirst = 32, kLast = 126; // the glyphs baked: printable ASCII
constexpr int kGlyphs = kLast - kFirst + 1;
constexpr int kOversample = 2; // horizontally, for positions between pixels

enum Shape
{
    kCircle,
    kPlay,
    kPlayLeft,
};

void setColor(SDL_Texture* t, uint32_t rgb, int alpha)
{
    SDL_SetTextureColorMod(t, rgb >> 16, (rgb >> 8) & 0xFF, rgb & 0xFF);
    SDL_SetTextureAlphaMod(t, static_cast<Uint8>(alpha));
}

// White, with the alpha given; linear filtering so it scales smoothly.
SDL_Texture* alphaTexture(SDL_Renderer* ren, int w, int h, const unsigned char* a)
{
    SDL_Texture* t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!t)
        return nullptr;
    std::vector<uint32_t> px(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < px.size(); i++)
        px[i] = 0xFFFFFF00u | a[i];
    SDL_UpdateTexture(t, nullptr, px.data(), w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
    return t;
}

bool readFile(const std::string& path, std::vector<unsigned char>& out)
{
    SDL_RWops* f = SDL_RWFromFile(path.c_str(), "rb");
    if (!f)
        return false;
    const Sint64 n = SDL_RWsize(f);
    if (n > 0)
    {
        out.resize(static_cast<size_t>(n));
        out.resize(SDL_RWread(f, out.data(), 1, out.size()));
    }
    SDL_RWclose(f);
    return !out.empty();
}
} // namespace

struct SdlCanvas::Face
{
    std::vector<unsigned char> data;
    stbtt_fontinfo info;
};

struct SdlCanvas::Atlas
{
    SDL_Texture* tex = nullptr;
    stbtt_packedchar ch[kGlyphs];
    float scale = 1;
    const stbtt_fontinfo* info = nullptr;
};

SdlCanvas::SdlCanvas(SDL_Renderer* r, const std::vector<std::string>& fontDirs) : ren(r)
{
    const char* const names[2] = {"Inter-Regular.ttf", "Inter-SemiBold.ttf"};
    for (int i = 0; i < 2; i++)
        for (const std::string& d : fontDirs)
        {
            Face* f = new Face;
            if (readFile(d + names[i], f->data) &&
                stbtt_InitFont(&f->info, f->data.data(), stbtt_GetFontOffsetForIndex(f->data.data(), 0)))
            {
                faces[i] = f;
                break;
            }
            delete f;
        }
    if (faces[0] && !faces[1])
        SDL_Log("EUCLID Pocket: no Inter-SemiBold.ttf, using the regular weight");

    // The fallback: 128 glyphs of 8 x 8.
    std::vector<unsigned char> a(128 * 8 * 8);
    for (int g = 0; g < 128; g++)
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                a[y * 128 * 8 + g * 8 + x] = (font8x8_basic[g][y] >> x) & 1 ? 255 : 0;
    bitmapFont = alphaTexture(ren, 128 * 8, 8, a.data());
    if (bitmapFont)
        SDL_SetTextureScaleMode(bitmapFont, SDL_ScaleModeNearest);
}

SdlCanvas::~SdlCanvas()
{
    for (auto& a : atlases)
    {
        SDL_DestroyTexture(a.second->tex);
        delete a.second;
    }
    for (auto& s : shapes)
        SDL_DestroyTexture(s.second);
    SDL_DestroyTexture(bitmapFont);
    delete faces[0];
    delete faces[1];
}

//------------------------------------------------------------------------------
// Shapes

// A coverage mask, 4 x 4 samples a pixel, cached by kind and size.
SDL_Texture* SdlCanvas::shape(int kind, int size)
{
    const int key = kind << 16 | size;
    auto it = shapes.find(key);
    if (it != shapes.end())
        return it->second;

    const int w = size, h = size;
    std::vector<unsigned char> a(static_cast<size_t>(w) * h);
    const float r = size * 0.5f;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            int in = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++)
                {
                    float px = x + (sx + 0.5f) / 4;
                    const float py = y + (sy + 0.5f) / 4;
                    if (kind == kCircle)
                        in += (px - r) * (px - r) + (py - r) * (py - r) <= r * r;
                    else // a triangle pointing right (mirrored for left), its point mid-edge
                    {
                        if (kind == kPlayLeft)
                            px = size - px;
                        const float left = size * 0.08f;
                        const float t = (px - left) / (size - left); // 0 at the base, 1 at the point
                        in += t >= 0 && t <= 1 && fabsf(py - r) <= r * (1 - t);
                    }
                }
            a[y * w + x] = static_cast<unsigned char>(in * 255 / 16);
        }
    SDL_Texture* t = alphaTexture(ren, w, h, a.data());
    shapes[key] = t;
    return t;
}

void SdlCanvas::rect(int x, int y, int w, int h, uint32_t rgb, int radius, int alpha)
{
    if (w <= 0 || h <= 0)
        return;
    SDL_SetRenderDrawBlendMode(ren, alpha < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(ren, rgb >> 16, (rgb >> 8) & 0xFF, rgb & 0xFF, static_cast<Uint8>(alpha));
    int r = radius;
    if (r > w / 2)
        r = w / 2;
    if (r > h / 2)
        r = h / 2;
    if (r <= 0)
    {
        SDL_Rect a{x, y, w, h};
        SDL_RenderFillRect(ren, &a);
        return;
    }

    // The middle and the sides as rectangles, the corners as quarter circles.
    const SDL_Rect fills[3] = {{x + r, y, w - 2 * r, h}, {x, y + r, r, h - 2 * r}, {x + w - r, y + r, r, h - 2 * r}};
    for (const SDL_Rect& f : fills)
        if (f.w > 0 && f.h > 0)
            SDL_RenderFillRect(ren, &f);
    SDL_Texture* c = shape(kCircle, 2 * r);
    if (!c)
        return;
    setColor(c, rgb, alpha);
    const SDL_Rect src[4] = {{0, 0, r, r}, {r, 0, r, r}, {0, r, r, r}, {r, r, r, r}};
    const SDL_Rect dst[4] = {{x, y, r, r}, {x + w - r, y, r, r}, {x, y + h - r, r, r}, {x + w - r, y + h - r, r, r}};
    for (int i = 0; i < 4; i++)
        SDL_RenderCopy(ren, c, &src[i], &dst[i]);
}

void SdlCanvas::playSign(int x, int y, int size, uint32_t rgb, bool left)
{
    SDL_Texture* t = shape(left ? kPlayLeft : kPlay, size);
    if (!t)
        return;
    setColor(t, rgb, 255);
    SDL_Rect d{x, y, size, size};
    SDL_RenderCopy(ren, t, nullptr, &d);
}

//------------------------------------------------------------------------------
// Text

SdlCanvas::Atlas* SdlCanvas::atlas(int size, Weight w)
{
    const int wi = w == Weight::bold && faces[1] ? 1 : 0;
    if (!faces[wi])
        return nullptr;
    const int key = size * 2 + wi;
    auto it = atlases.find(key);
    if (it != atlases.end())
        return it->second;

    Atlas* a = new Atlas;
    a->info = &faces[wi]->info;
    a->scale = stbtt_ScaleForMappingEmToPixels(a->info, static_cast<float>(size));
    // Big enough for ASCII at the size, doubled until it fits.
    int tw = 512, th = 256;
    std::vector<unsigned char> px;
    for (;;)
    {
        px.assign(static_cast<size_t>(tw) * th, 0);
        stbtt_pack_context pc;
        stbtt_PackBegin(&pc, px.data(), tw, th, 0, 1, nullptr);
        stbtt_PackSetOversampling(&pc, kOversample, 1);
        const int ok = stbtt_PackFontRange(&pc, faces[wi]->data.data(), 0, STBTT_POINT_SIZE(static_cast<float>(size)),
                                           kFirst, kGlyphs, a->ch);
        stbtt_PackEnd(&pc);
        if (ok || tw >= 4096)
            break;
        if (tw == th)
            tw *= 2;
        else
            th *= 2;
    }
    // Light text on a dark screen looks thin with linear coverage: lift it.
    for (unsigned char& v : px)
        v = static_cast<unsigned char>(powf(v / 255.0f, 0.8f) * 255 + 0.5f);
    a->tex = alphaTexture(ren, tw, th, px.data());
    atlases[key] = a;
    return a;
}

int SdlCanvas::text(int x, int y, const char* s, uint32_t rgb, int size, Weight w)
{
    Atlas* a = atlas(size, w);
    if (!a || !a->tex)
        return bitmapText(x, y, s, rgb, size, true);
    setColor(a->tex, rgb, 255);
    float fx = static_cast<float>(x), fy = static_cast<float>(y);
    int prev = 0;
    for (; *s; s++)
    {
        int ch = static_cast<unsigned char>(*s);
        if (ch < kFirst || ch > kLast)
            ch = '?';
        if (prev)
            fx += a->scale * stbtt_GetCodepointKernAdvance(a->info, prev, ch);
        prev = ch;
        const stbtt_packedchar& g = a->ch[ch - kFirst];
        stbtt_aligned_quad q;
        stbtt_GetPackedQuad(a->ch, 1, 1, ch - kFirst, &fx, &fy, &q, 0);
        if (g.x1 > g.x0)
        {
            const SDL_Rect src{g.x0, g.y0, g.x1 - g.x0, g.y1 - g.y0};
            const SDL_FRect dst{q.x0, q.y0, q.x1 - q.x0, q.y1 - q.y0};
            SDL_RenderCopyF(ren, a->tex, &src, &dst);
        }
    }
    return static_cast<int>(fx + 0.5f) - x;
}

int SdlCanvas::textWidth(const char* s, int size, Weight w)
{
    Atlas* a = atlas(size, w);
    if (!a)
        return bitmapText(0, 0, s, 0, size, false);
    float fx = 0;
    int prev = 0;
    for (; *s; s++)
    {
        int ch = static_cast<unsigned char>(*s);
        if (ch < kFirst || ch > kLast)
            ch = '?';
        if (prev)
            fx += a->scale * stbtt_GetCodepointKernAdvance(a->info, prev, ch);
        prev = ch;
        fx += a->ch[ch - kFirst].xadvance;
    }
    return static_cast<int>(fx + 0.5f);
}

// The 8x8 font, scaled to about the size asked for; y is the baseline.
int SdlCanvas::bitmapText(int x, int y, const char* s, uint32_t rgb, int size, bool draw)
{
    int scale = (size + 6) / 11;
    if (scale < 1)
        scale = 1;
    int n = 0;
    for (const char* p = s; *p; p++, n++)
    {
        const unsigned char ch = static_cast<unsigned char>(*p);
        if (!draw || !bitmapFont || ch == ' ' || ch >= 128)
            continue;
        setColor(bitmapFont, rgb, 255);
        SDL_Rect src{ch * 8, 0, 8, 8};
        SDL_Rect dst{x + n * 8 * scale, y - 7 * scale, 8 * scale, 8 * scale};
        SDL_RenderCopy(ren, bitmapFont, &src, &dst);
    }
    return n * 8 * scale;
}
