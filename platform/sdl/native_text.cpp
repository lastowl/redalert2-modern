// SPDX-License-Identifier: GPL-3.0-or-later
// Native touch's text (native_text.hpp; lane A3). stb_truetype (Sean Barrett, public domain / MIT,
// vendor/launcher-assets) compiled into this file alone, its functions static (the launcher's launcher_text.cpp has
// its own copy in the thin host; each engine keeps its names to itself).
#include "native_text.hpp"

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wsign-compare"
#endif
#include "stb_truetype.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

// native_fonts.c: the two fonts, built in.
extern "C" {
extern const unsigned char ra2_native_font_oxanium_bold[], ra2_native_font_oxanium_semibold[];
}

namespace native_text {
namespace {
stbtt_fontinfo fonts[2];
bool tried = false, loaded = false;
SDL_Renderer *owner = nullptr;
using Key = std::tuple<int, int, std::string, int, bool>;
std::map<Key, Text> cache;
constexpr size_t kMaxCached = 96;

bool load()
{
    if (!tried) {
        tried = true;
        const unsigned char *data[2] = {ra2_native_font_oxanium_bold, ra2_native_font_oxanium_semibold};
        loaded = true;
        for (int i = 0; i < 2; ++i) loaded = loaded && stbtt_InitFont(&fonts[i], data[i], stbtt_GetFontOffsetForIndex(data[i], 0));
    }
    return loaded;
}
void clear()
{
    for (auto &e : cache)
        if (e.second.texture) SDL_DestroyTexture(e.second.texture);
    cache.clear();
}
}  // namespace

float cap_height(Font font, float px)
{
    if (!load()) return px * 0.7f;
    int x0, y0, x1, y1;
    float s = stbtt_ScaleForMappingEmToPixels(&fonts[font], px);
    if (stbtt_GetCodepointBox(&fonts[font], 'H', &x0, &y0, &x1, &y1)) return y1 * s;
    return px * 0.7f;
}

const Text &get(SDL_Renderer *renderer, Font font, float px, const char *text, float tracking, bool tabular)
{
    static const Text none;
    if (!renderer || !text || !load()) return none;
    if (renderer != owner) {     // a new renderer: the old one's textures went with it
        cache.clear();
        owner = renderer;
    }
    Key key{(int)font, (int)lroundf(px * 4), text, (int)lroundf(tracking * 1000), tabular};
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    if (cache.size() >= kMaxCached) clear();
    const stbtt_fontinfo &f = fonts[font];
    float s = stbtt_ScaleForMappingEmToPixels(&f, px);
    int asc = 0, desc = 0, gap = 0;
    stbtt_GetFontVMetrics(&f, &asc, &desc, &gap);
    int digit_adv = 0;
    for (int d = '0'; d <= '9'; ++d) {
        int a = 0, l = 0;
        stbtt_GetCodepointHMetrics(&f, d, &a, &l);
        digit_adv = a > digit_adv ? a : digit_adv;
    }
    // Pen positions first (whole string), then one bitmap.
    struct Place { int cp; float x; };
    std::vector<Place> places;
    float pen = 1;
    size_t n = strlen(text);
    for (size_t i = 0; i < n; ++i) {
        int cp = (unsigned char)text[i];
        int a = 0, l = 0;
        stbtt_GetCodepointHMetrics(&f, cp, &a, &l);
        bool digit = tabular && cp >= '0' && cp <= '9';
        float adv = (digit ? digit_adv : a) * s;
        float x = pen + (digit ? (digit_adv - a) * s / 2 : 0);
        places.push_back({cp, x});
        if (!digit && i + 1 < n) adv += stbtt_GetCodepointKernAdvance(&f, cp, (unsigned char)text[i + 1]) * s;
        pen += adv + tracking * px;
    }
    int W = (int)ceilf(pen - tracking * px) + 2, ascent = (int)ceilf(asc * s) + 1, H = ascent + (int)ceilf(-desc * s) + 2;
    if (W < 1 || H < 1) return none;
    std::vector<uint8_t> alpha((size_t)W * H, 0);
    for (const Place &p : places) {
        int x0, y0, x1, y1;
        float fx = p.x - floorf(p.x);
        stbtt_GetCodepointBitmapBoxSubpixel(&f, p.cp, s, s, fx, 0, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw <= 0 || gh <= 0) continue;
        std::vector<uint8_t> g((size_t)gw * gh);
        stbtt_MakeCodepointBitmapSubpixel(&f, g.data(), gw, gh, gw, s, s, fx, 0, p.cp);
        int ox = (int)floorf(p.x) + x0, oy = ascent + y0;
        for (int y = 0; y < gh; ++y)
            for (int x = 0; x < gw; ++x) {
                int X = ox + x, Y = oy + y;
                if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
                int v = alpha[(size_t)Y * W + X] + g[(size_t)y * gw + x];
                alpha[(size_t)Y * W + X] = (uint8_t)(v > 255 ? 255 : v);
            }
    }
    std::vector<uint8_t> rgba((size_t)W * H * 4);
    for (size_t i = 0; i < alpha.size(); ++i) {
        rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = alpha[i];
    }
    Text t;
    t.texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, W, H);
    if (t.texture) {
        SDL_UpdateTexture(t.texture, nullptr, rgba.data(), W * 4);
        SDL_SetTextureBlendMode(t.texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t.texture, SDL_SCALEMODE_NEAREST);
    }
    t.w = (float)W;
    t.h = (float)H;
    t.ascent = (float)ascent;
    return cache[key] = t;
}

void draw(SDL_Renderer *renderer, const Text &t, float x, float baseline, SDL_Color c)
{
    if (!t.texture) return;
    SDL_SetTextureColorMod(t.texture, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t.texture, c.a);
    SDL_FRect dst = {floorf(x + 0.5f), floorf(baseline - t.ascent + 0.5f), t.w, t.h};
    SDL_RenderTexture(renderer, t.texture, nullptr, &dst);
}

}  // namespace native_text
