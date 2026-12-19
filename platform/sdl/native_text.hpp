// SPDX-License-Identifier: GPL-3.0-or-later
// Native touch's text (lane A3, the touch sidebar's polish): Oxanium Bold and SemiBold (Severin Meyer, SIL OFL 1.1,
// vendor/launcher-assets, the launcher's own fonts, unmodified), rasterised by stb_truetype at the screen's own pixel
// size. Each string is made into a texture once and kept (a small cache, cleared when full or when the renderer
// changes), so a frame draws a texture, not glyphs: no text layout per frame. White, tinted at the draw.
#pragma once
#include <SDL3/SDL.h>

namespace native_text {

enum Font { bold, semibold };

struct Text {
    SDL_Texture *texture = nullptr;
    float w = 0, h = 0;          // the texture's size (pixels)
    float ascent = 0;            // the baseline's distance below the texture's top
};

// The string at px pixels a em; tracking is extra space after each glyph (in em); tabular gives every digit the
// widest digit's advance (a readout that does not jitter as it counts). nullptr texture when it cannot be made.
const Text &get(SDL_Renderer *renderer, Font font, float px, const char *text, float tracking = 0, bool tabular = false);
// Drawn with its left edge at x and its baseline at y (pixels), in colour.
void draw(SDL_Renderer *renderer, const Text &t, float x, float baseline, SDL_Color colour);
// The font's cap height at px (for centring capitals and digits).
float cap_height(Font font, float px);

}  // namespace native_text
