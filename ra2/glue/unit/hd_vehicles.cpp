// SPDX-License-Identifier: GPL-3.0-or-later
// NATIVE (lane P8, branch ports-on-rebuild): compiled as one more unit with the units' flags (CMakeLists.txt, glue/unit/). NOT original
// code; never part of an exact build. HD vehicles on this port: the YR port's glue/yr_hd_vehicles.cpp (lane N19) under the
// rebuild's names, which are its tree's (TibSun's) names here too (VoxelDrawBuffer, ZBuffer::Get_Buffer_Offset/Wrap_Overflow,
// Blit_Clip, VoxelDrawSystem's _Render); Red Alert 2's Bit_Blit has no tint argument, so the tinted copy is gone. Its notes follow.
//
// HD vehicles for yr-native (lane N19; a native addition, not in the original game): Red Alert 2's
// link/native_hd_vehicles.cpp (lanes C16, C17, C23) written again against the YR tree's classes and
// hooked by native fixups (yr/fixups.json). The mechanism is RA2's (its notes below): the game draws
// exactly what it drew before, and an Nx image of each voxel object exists beside it, made by the
// game's own voxel renderer run again N*N - 1 times at sub-pixel offsets (VoxelDrawSystem's _Render,
// gamemd.exe 0x007542F0/0x00754510; VoxelLibrary::Render_Object 0x00756590 and Render_Shadow
// 0x00756860 start offsets), carried through every Bit_Blit (gamemd.exe 0x004373B0, blowfish.cpp; Yuri's
// Revenge's adds a tint, applied to the Nx rows by the blitter's own tinted copy) and DirectDraw
// copy (DSurface::Blit_From 0x004BB0D0's Blt), and laid over the picture by the host (platform/sdl/host.cpp,
// shared). Yuri's Revenge's depth and alpha buffers hand the blitters addresses (ZBuffer/ABuffer
// Get_Buffer_Offset, Wrap_Overflow) where RA2's hand pointers with Wrap_Pointer: the Nx rows' depth
// and alpha values are laid at the row's own place for the blit and put back after it.
//
// Red Alert 2's notes (its addresses game.exe's):
//   HD vehicles (native addition, not in the original; lane C16, user 2026-11-14: the
//   Enhancements page's "HD vehicles", Off, 2x or 3x (3x: lane C17, user 2026-11-15), off by
//   default and in the Original preset). N below is the scale, 2 or 3; "2x" in the notes reads Nx.
//   Written from the behaviour the redalert2-recomp design notes describe (docs/voxels.md: the
//   sub-pixel passes of the voxel finish stage, a 2x image that follows the unit's own 1x pixels,
//   shown where the picture still shows them); no code taken from it, and the mechanism here is
//   our own: the game's draw path is recovered C++, so the 2x image is made by the game's own
//   code run again at 2x, not learnt from the 1x picture.
//  
//   The game draws exactly what it drew before; the 2x image exists beside it:
//     * VoxelDrawSystem::Render 0x007178E0 draws a voxel object (or its shadow) into the
//       256x256 voxel buffer. With HD on, N*N - 1 more passes draw it again, each starting 1/N
//       pixel further left, up, or both (VoxelLibrary::Render_Object / Render_Shadow start
//       offsets, Native_Hd_Voxel_Dx/Dy); the N*N 1x images interleaved are the Nx image of the
//       same object. At 2x the half-pixel offsets tile exactly (no holes). At 3x the thirds do not
//       separate the fixed voxel splats into clean sub-columns, so some sub-pixels inside the unit
//       stay uncovered: such a sub-pixel takes the unit's own 1x colour there (the redalert2-recomp
//       notes' remedy), else the ground stipples through. The buffer and its depth buffer get their
//       1x contents back.
//     * Every Bit_Blit 0x00434B40 whose source holds a 2x image (the voxel buffer, then the
//       unit's 256x256 staging surface, then the battlefield, then the screen) runs the same
//       blitter (the house colours, lighting, shadow darkening) over the 2x rows into the
//       destination's 2x image, for the destination pixels the 1x blit changed (the depth
//       buffer's say: a pixel the 1x blit did not write is not taken) and the transparent ones
//       beside them (the 2x edge). DirectDraw copies (DSurface::Copy_From) carry it along.
//     * Each 2x pixel group is stamped with the 1x value it belongs to; it counts only while the
//       surface still holds that value there, so whatever is drawn later over a unit (a health
//       bar, smoke, the cursor) shows at 1x, and nothing needs clearing.
//     * The host (platform/sdl/host.cpp) lays the screen's 2x pixels over the picture where they
//       still count, at the picture's scale: with Map zoom the units are genuinely sharper.
//   The game's voxel and shadow caches are off while HD is on (cached images have no 2x image):
//   the game's own DisableVoxelCache / DisableShadowCache behaviour. The setting is taken when a
//   game starts or loads, so a cache filled with it off is never used with it on.
#include "always.h"
#include "geometry.h"
#include "rect.h"
#include "surface.h"
#include "dsurface.h"
#include "_surface.h"
#include "blit.h"
#include "blitter.h"
#include "blitblit.h"
#include "xsurface.h"
#include "zbuffer.h"
#include "abuffer.h"
#include "voxdrsys.h"
#include "voxlib.h"
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

bool Bit_Blit_Core_Native(Surface & dest, Rect const & dcliprect, Rect const & ddrect, Surface const & source,
                          Rect const & scliprect, Rect const & ssrect, Blitter const & blitter, int zdepth,
                          ZGradientType zgrad, int alpha, int unknown);   // blowfish.cpp 0x004373B0 (native fixup)
void RB_Hd_Voxel_Replay(Vector3 & center, VoxelRenderStruct ** render_data);    // voxdrsys.cpp (native fixup)
extern unsigned char VoxelDrawBuffer[256 * 256];      // the voxel draw buffer
extern unsigned char VoxelDrawZBuffer[256 * 256];     // its depth buffer
extern int VoxelRenderDataCount;                      // objects queued for the draw
extern int VoxelShadowRenderDataCount;                // shadows queued for the draw

extern "C" int ra2port_last_frame(void);                   // port: the last Main_Loop frame

// The setting (platform/sdl/enhancements.cpp): 0 off, 2 for 2x, 3 for 3x. Weak default: off.
extern "C" __attribute__((weak)) int ra2_enh_hd_vehicles(void) { return 0; }

int RB_Hd_Voxel_Dx = 0, RB_Hd_Voxel_Dy = 0;   // the passes' start offsets (8.8 fixed point)

namespace {

// A growable buffer (the link units are built in the game's dialect, without the C++ library).
template <class T>
struct Buf {
    T *p = nullptr;
    size_t n = 0;
    void resize(size_t count)
    {
        if (count <= n) return;
        p = (T *)realloc(p, count * sizeof(T));
        n = count;
    }
    void assign(size_t count, T value)
    {
        free(p);
        p = (T *)malloc(count * sizeof(T));
        n = count;
        for (size_t i = 0; i < count; ++i) p[i] = value;
    }
    T &operator[](size_t i) { return p[i]; }
    T const &operator[](size_t i) const { return p[i]; }
    T *data() { return p; }
};

bool active = false;             // taken when a game starts or loads
// The thread that draws the game (the one that starts it). The 2x work is that thread's only (lane
// C23): the mouse thread's cursor copies (WWMouseClass Save/Restore_Background, Draw_Cursor) run
// beside it and would change the layers under it. They need none: the cursor drawn over the
// screen's 2x pixels changes the 1x pixels, so those 2x groups stop counting (their stamps), and
// the background put back restores the 1x values they were stamped with.
DWORD game_thread = 0;
bool off_game_thread() { return GetCurrentThreadId() != game_thread; }
int S = 2;                       // the scale, 2 or 3 (taken with it)
const bool stats = getenv("RA2_NATIVE_HD_STATS") != nullptr;
struct Stats { long renders, blits, pixels, shown, mismatched, drops, filled; } counts = {0, 0, 0, 0, 0, 0, 0};
// Whose voxels a render drew (TechnoClass's voxel renderers set it, native fixup in techno.cpp):
// 0 vehicles, 1 aircraft, 2 buildings, 3 the rest (infantry, debris). Per kind: renders, and the
// screen pixels the last picture showed at Nx (the tests' proof that each kind is on screen).
enum { kKinds = 4 };
int owner = 3;
long kind_renders[kKinds], kind_shown[kKinds];
const char *const kind_names[kKinds] = {"vehicles", "aircraft", "buildings", "other"};
// Time spent on the 2x work (microseconds; RA2_NATIVE_HD_STATS logs it per frame).
long long busy_us = 0, stage_us[4] = {0, 0, 0, 0};   // all; passes, blits, copies, overlay
long long now_us()
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
struct Timed {
    int stage;
    long long start = now_us();
    explicit Timed(int s) : stage(s) {}
    ~Timed()
    {
        long long d = now_us() - start;
        busy_us += d;
        stage_us[stage] += d;
    }
};

// A surface's Nx image: hd (Nw x Nh) and, per 1x pixel, the 1x value it was made for.
struct Layer {
    Surface *surface = nullptr;
    int w = 0, h = 0, bpp = 0, scale = 0;
    Buf<uint16_t> hd, stamp;
    Buf<uint8_t> valid, kind;   // kind: whose voxels (the owner kinds above), per 1x pixel
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;      // the box holding every valid pixel (empty: x0 >= x1)
    // The areas holding valid pixels (the box is their union): a few units' rectangles, so copies and
    // the host's overlay work over them, not over the whole box between them.
    enum { kAreas = 64 };
    int areas = 0, area[kAreas][4];
    bool empty() const { return x0 >= x1 || y0 >= y1; }
    void clear_box()
    {
        for (int k = 0; k < areas; ++k)
            for (int y = area[k][1]; y < area[k][3]; ++y) memset(&valid[(size_t)y * w + area[k][0]], 0, area[k][2] - area[k][0]);
        areas = 0;
        x0 = y0 = x1 = y1 = 0;
    }
    void grow(int x, int y, int xe, int ye)
    {
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (xe > w) xe = w;
        if (ye > h) ye = h;
        if (x >= xe || y >= ye) return;
        if (empty()) { x0 = x; y0 = y; x1 = xe; y1 = ye; }
        else {
            if (x < x0) x0 = x;
            if (y < y0) y0 = y;
            if (xe > x1) x1 = xe;
            if (ye > y1) y1 = ye;
        }
        // Into an area it overlaps or touches, else a new one; when they run out, the box.
        for (int k = 0; k < areas; ++k) {
            int *a = area[k];
            if (x <= a[2] && xe >= a[0] && y <= a[3] && ye >= a[1]) {
                if (x < a[0]) a[0] = x;
                if (y < a[1]) a[1] = y;
                if (xe > a[2]) a[2] = xe;
                if (ye > a[3]) a[3] = ye;
                return;
            }
        }
        if (areas == kAreas) {
            areas = 1;
            area[0][0] = x0; area[0][1] = y0; area[0][2] = x1; area[0][3] = y1;
            return;
        }
        int *a = area[areas++];
        a[0] = x; a[1] = y; a[2] = xe; a[3] = ye;
    }
    // The copied area (x, y, xe, ye) loses its valid pixels; areas wholly inside it go.
    void drop(int x, int y, int xe, int ye)
    {
        int kept = 0;
        for (int k = 0; k < areas; ++k) {
            int *a = area[k];
            int ax = x > a[0] ? x : a[0], ay = y > a[1] ? y : a[1], bx = xe < a[2] ? xe : a[2], by = ye < a[3] ? ye : a[3];
            for (int row = ay; row < by && ax < bx; ++row) memset(&valid[(size_t)row * w + ax], 0, bx - ax);
            if (a[0] >= x && a[1] >= y && a[2] <= xe && a[3] <= ye) continue;
            if (kept != k) memcpy(area[kept], a, sizeof area[0]);
            ++kept;
        }
        areas = kept;
        if (!areas) x0 = y0 = x1 = y1 = 0;
    }
};
Layer *layers[16];
int layer_count = 0;

Layer *find(Surface *s)
{
    for (int i = 0; i < layer_count; ++i)
        if (layers[i]->surface == s) return layers[i];
    return nullptr;
}
Layer *make(Surface *s)
{
    int w = s->Get_Width(), h = s->Get_Height(), bpp = s->Bytes_Per_Pixel();
    Layer *l = find(s);
    if (l && l->w == w && l->h == h && l->bpp == bpp && l->scale == S) return l;
    if (!l) {
        if (layer_count == 16) return nullptr;
        l = new Layer;
        layers[layer_count++] = l;
    }
    l->surface = s;
    l->w = w;
    l->h = h;
    l->bpp = bpp;
    l->scale = S;
    l->hd.assign((size_t)w * h * S * S, 0);
    l->stamp.assign((size_t)w * h, 0);
    l->valid.assign((size_t)w * h, 0);
    l->kind.assign((size_t)w * h, 3);
    l->x0 = l->y0 = l->x1 = l->y1 = 0;
    l->areas = 0;
    return l;
}
// A layer that may hold something for the 1x size it was made for.
Layer *live(Surface *s)
{
    Layer *l = find(s);
    if (!l || l->empty()) return nullptr;
    if (l->w != s->Get_Width() || l->h != s->Get_Height() || l->bpp != s->Bytes_Per_Pixel() || l->scale != S) return nullptr;
    return l;
}

// A 1x surface read through its lock: base pointer, stride, pixel size.
struct Pixels {
    unsigned char *base = nullptr;
    int stride = 0, bpp = 0;
    uint16_t at(int x, int y) const
    {
        unsigned char *p = base + (size_t)y * stride + (size_t)x * bpp;
        return bpp == 1 ? *p : *(uint16_t *)p;
    }
};
bool lock(Surface &s, Pixels &p)
{
    p.base = (unsigned char *)s.Lock(Point2D(0, 0));
    if (!p.base) return false;
    p.stride = s.Stride();
    p.bpp = s.Bytes_Per_Pixel();
    return true;
}

// The 2x pixel (X, Y) of a surface: its layer's where that still counts, else its 1x pixel.
inline uint16_t hd_at(Layer const *l, Pixels const &p, int X, int Y)
{
    int x = X / S, y = Y / S;
    uint16_t v = p.at(x, y);
    if (l && x >= l->x0 && x < l->x1 && y >= l->y0 && y < l->y1) {
        size_t i = (size_t)y * l->w + x;
        if (l->valid[i] && l->stamp[i] == v) return l->hd[(size_t)Y * (l->w * S) + X];
    }
    return v;
}

// Scratch rows for the Nx blit (N times the widest blit) and a depth/alpha row the blitter may read and
// write: the game's own buffer from the row's place on, put back after each row.
Buf<unsigned char> src_row, dst_row;
Buf<uint16_t> keep_depth, keep_alpha;

// The row an Nx blit row reads its depth or alpha values from: the game's buffer values at the 1x
// destination pixels (x, y) .. (x + w - 1, y), each N times, written from the row's own place in the
// buffer on (Yuri's Revenge's buffers hand the blitters addresses and wrap them with Wrap_Overflow; what
// was there is kept in keep and put back by row_restore). The Nx blit then sees the light (the alpha
// buffer) and the depth the 1x blit saw at each pixel.
// Columns x0 .. x1 of an Nx row: each 1x value N times, or, where the 1x pixel is the layer's own
// (valid, and its stamp still the value there), the layer's N pixels. Without branches, so the
// compiler can vectorise it; N fixed so the inner copies unroll.
template <int N, class T, class V>
inline void expand_span(T *out, const V *in, int x0, int x1, const unsigned char *valid, const uint16_t *stamp, const uint16_t *hd)
{
    for (int x = x0; x < x1; ++x) {
        uint16_t v = in[x];
        bool own = valid[x] && stamp[x] == v;
        const uint16_t *q = hd + N * x;
        for (int k = 0; k < N; ++k) out[N * x + k] = (T)(own ? q[k] : v);
    }
}
template <int N, class T, class V>
inline void repeat_span(T *out, const V *in, int x0, int x1)
{
    for (int x = x0; x < x1; ++x)
        for (int k = 0; k < N; ++k) out[N * x + k] = (T)in[x];
}
template <int N, class T, class V>
void expand_n(T *out, const V *in, int w, int x0, int x1, const unsigned char *valid, const uint16_t *stamp, const uint16_t *hd)
{
    if (x0 >= x1) {
        repeat_span<N>(out, in, 0, w);
        return;
    }
    repeat_span<N>(out, in, 0, x0);
    expand_span<N>(out, in, x0, x1, valid, stamp, hd);
    repeat_span<N>(out, in, x1, w);
}
// One Nx row of the source (its layer's own pixels in the columns x0 .. x1: all of them, or none where
// the row lies outside the layer's box), or of the destination as it was (before: its 1x values).
template <class T, class V>
void expand_row(T *out, const V *in, int w, int x0, int x1, const unsigned char *valid, const uint16_t *stamp, const uint16_t *hd)
{
    if (S == 2) expand_n<2>(out, in, w, x0, x1, valid, stamp, hd);
    else expand_n<3>(out, in, w, x0, x1, valid, stamp, hd);
}
Buf<uint16_t> values_depth, values_alpha;
template <class Buffer>
unsigned short *row_start(Buffer *b, int x, int y, int w, Buf<uint16_t> &keep, Buf<uint16_t> &row_values)
{
    if (!b || !b->Get_Buffer_End()) return nullptr;
    int length = S * w;
    row_values.resize(length);
    keep.resize(length);
    uintptr_t start = b->Get_Buffer_Offset(Point2D(x, y - b->Bounds.Y));
    // A row that does not reach the buffer's end needs no wrapping: read, keep and write it straight
    // (most rows; the wrapped walk below is the same thing a value at a time).
    if (start + (uintptr_t)length * 2 <= b->Get_Buffer_End()) {
        unsigned short *row = (unsigned short *)start;
        if (S == 2) repeat_span<2>(row_values.p, row, 0, w);
        else repeat_span<3>(row_values.p, row, 0, w);
        memcpy(keep.data(), row, (size_t)length * 2);
        memcpy(row, row_values.data(), (size_t)length * 2);
        return row;
    }
    uintptr_t v = start;
    for (int i = 0; i < w; ++i) {
        for (int k = 0; k < S; ++k) row_values[S * i + k] = *(unsigned short *)v;
        v = b->Wrap_Overflow(v + 2);
    }
    uintptr_t q = start;
    for (int i = 0; i < length; ++i) {
        keep[i] = *(unsigned short *)q;
        *(unsigned short *)q = row_values[i];
        q = b->Wrap_Overflow(q + 2);
    }
    return (unsigned short *)start;
}
// The same row's values written again (row_start already kept what was there and filled the values): a
// second or third Nx row over the same 1x row starts from the same depth and alpha values.
template <class Buffer>
void row_again(Buffer *b, unsigned short *p, Buf<uint16_t> const &row_values, int length)
{
    if (!p) return;
    uintptr_t q = (uintptr_t)p;
    if (q + (uintptr_t)length * 2 <= b->Get_Buffer_End()) {
        memcpy(p, row_values.p, (size_t)length * 2);
        return;
    }
    for (int i = 0; i < length; ++i) {
        *(unsigned short *)q = row_values[i];
        q = b->Wrap_Overflow(q + 2);
    }
}
template <class Buffer>
void row_restore(Buffer *b, unsigned short *p, Buf<uint16_t> const &keep, int length)
{
    if (!p) return;
    uintptr_t q = (uintptr_t)p;
    if (q + (uintptr_t)length * 2 <= b->Get_Buffer_End()) {
        memcpy(p, keep.p, (size_t)length * 2);
        return;
    }
    for (int i = 0; i < length; ++i) {
        *(unsigned short *)q = keep[i];
        q = b->Wrap_Overflow(q + 2);
    }
}

bool is_plain(Blitter const &blitter)
{
    static BlitPlain<unsigned short> plain16;
    static BlitPlain<unsigned char> plain8;
    void *vt = *(void *const *)&blitter;
    return vt == *(void **)&plain16 || vt == *(void **)&plain8;
}

// A plain copy of (sx, sy, w, h) of source to (dx, dy) of dest, after the 1x copy: the 2x pixels that
// counted in the source count in the dest; the rest of the copied area loses its own.
void copy_layer(Surface &dest, int dx, int dy, Surface &source, int sx, int sy, int w, int h)
{
    Layer *dl = live(&dest), *sl = live(&source);
    if (!sl && !dl) return;
    Timed timed(2);
    if (dl) dl->drop(dx, dy, dx + w, dy + h);     // the copied area takes the source's
    if (!sl) return;
    if (sx + w <= sl->x0 || sx >= sl->x1 || sy + h <= sl->y0 || sy >= sl->y1) return;
    Pixels sp, dp;
    if (!lock(source, sp)) return;
    if (!lock(dest, dp)) {
        source.Unlock();
        return;
    }
    dl = make(&dest);
    if (!dl) {
        dest.Unlock();
        source.Unlock();
        return;
    }
    int ox = dx - sx, oy = dy - sy;
    for (int k = 0; k < sl->areas; ++k) {
        int *a = sl->area[k];
        int ax = sx > a[0] ? sx : a[0], ay = sy > a[1] ? sy : a[1];
        int bx = sx + w < a[2] ? sx + w : a[2], by = sy + h < a[3] ? sy + h : a[3];
        if (ax + ox < 0) ax = -ox;
        if (ay + oy < 0) ay = -oy;
        if (bx + ox > dl->w) bx = dl->w - ox;
        if (by + oy > dl->h) by = dl->h - oy;
        if (ax >= bx || ay >= by) continue;
        bool any = false;
        for (int y = ay; y < by; ++y) {
            int ty = y + oy;
            for (int x = ax; x < bx; ++x) {
                size_t si = (size_t)y * sl->w + x;
                if (!sl->valid[si] || sl->stamp[si] != sp.at(x, y)) continue;
                int tx = x + ox;
                size_t di = (size_t)ty * dl->w + tx;
                dl->valid[di] = 1;
                dl->stamp[di] = dp.at(tx, ty);
                dl->kind[di] = sl->kind[si];
                size_t s0 = (size_t)(S * y) * (sl->w * S) + S * x, d0 = (size_t)(S * ty) * (dl->w * S) + S * tx;
                for (int j = 0; j < S; ++j)
                    for (int i = 0; i < S; ++i) dl->hd[d0 + (size_t)j * dl->w * S + i] = sl->hd[s0 + (size_t)j * sl->w * S + i];
                any = true;
            }
        }
        if (any) dl->grow(ax + ox, ay + oy, bx + ox, by + oy);
    }
    dest.Unlock();
    source.Unlock();
}

// A shadow's 2x image (its buffer holds 1 where the shadow falls): the four passes interleaved leave
// a checkered edge where they part; a closing (3x3 dilation, then erosion) makes it a solid edge at
// 2x. The 1x render's own pixels (each group's top left) stay as drawn.
void close_shadow(Layer *l, int x0, int y0, int x1, int y1)
{
    int W = l->w * S, X0 = S * x0, Y0 = S * y0, X1 = S * x1, Y1 = S * y1, w = X1 - X0, h = Y1 - Y0;
    if (w < 3 || h < 3) return;
    // Separable: a 3x3 dilation is a 3-wide OR along the rows, then a 3-high OR down the columns; the
    // erosion the same with AND, where a 3x3 window reaching past the area never holds (as before).
    // Each pass leaves its first and last columns (rows) to the end, so its loop has no branches.
    static Buf<unsigned char> mask, grown, line;
    mask.resize((size_t)w * h);
    grown.resize((size_t)w * h);
    line.resize((size_t)w * h);
    for (int y = 0; y < h; ++y) {
        const uint16_t *src = &l->hd[(size_t)(Y0 + y) * W + X0];
        unsigned char *m = &mask[(size_t)y * w];
        for (int x = 0; x < w; ++x) m[x] = src[x] != 0;
    }
    for (int y = 0; y < h; ++y) {
        const unsigned char *m = &mask[(size_t)y * w];
        unsigned char *o = &line[(size_t)y * w];
        o[0] = m[0] | m[1];
        for (int x = 1; x + 1 < w; ++x) o[x] = m[x - 1] | m[x] | m[x + 1];
        o[w - 1] = m[w - 2] | m[w - 1];
    }
    memcpy(&grown[0], &line[0], w);
    for (int x = 0; x < w; ++x) grown[x] |= line[w + x];
    for (int y = 1; y + 1 < h; ++y) {
        const unsigned char *a = &line[(size_t)(y - 1) * w], *b = a + w, *c = b + w;
        unsigned char *g = &grown[(size_t)y * w];
        for (int x = 0; x < w; ++x) g[x] = a[x] | b[x] | c[x];
    }
    {
        const unsigned char *a = &line[(size_t)(h - 2) * w], *b = a + w;
        unsigned char *g = &grown[(size_t)(h - 1) * w];
        for (int x = 0; x < w; ++x) g[x] = a[x] | b[x];
    }
    for (int y = 0; y < h; ++y) {
        const unsigned char *g = &grown[(size_t)y * w];
        unsigned char *o = &line[(size_t)y * w];
        o[0] = o[w - 1] = 0;
        for (int x = 1; x + 1 < w; ++x) o[x] = g[x - 1] & g[x] & g[x + 1];
    }
    for (int y = 1; y + 1 < h; ++y) {
        const unsigned char *a = &line[(size_t)(y - 1) * w], *b = a + w, *c = b + w;
        const unsigned char *m = &mask[(size_t)y * w];
        uint16_t *dst = &l->hd[(size_t)(Y0 + y) * W + X0];
        if ((Y0 + y) % S != 0) {
            for (int x = 1; x + 1 < w; ++x)
                if (a[x] & b[x] & c[x] & (m[x] ^ 1)) dst[x] = 1;
        } else {
            // This Nx row holds the 1x render's own pixels, every S-th: those stay.
            int phase = (X0 + 1) % S;
            for (int x = 1; x + 1 < w; ++x, phase = phase + 1 == S ? 0 : phase + 1)
                if (phase && (a[x] & b[x] & c[x] & (m[x] ^ 1))) dst[x] = 1;
        }
    }
}

// The Nx frame budget (3x only): the Nx work a picture costs, averaged over windows of 60 pictures;
// two windows running over RA2_NATIVE_HD_BUDGET_MS (default 8 ms, half a 60 Hz frame; 0 = no limit)
// drop the game to 2x for the rest of it (the next game takes the setting again).
const double budget_ms = getenv("RA2_NATIVE_HD_BUDGET_MS") ? atof(getenv("RA2_NATIVE_HD_BUDGET_MS")) : 8.0;
long long window_busy = 0;
int window_pictures = 0, over_windows = 0;
void RB_Hd_Budget_Reset()
{
    window_busy = busy_us;
    window_pictures = over_windows = 0;
}
void budget_check()
{
    if (S < 3 || budget_ms <= 0) return;
    if (++window_pictures < 60) return;
    double ms = (busy_us - window_busy) / 1000.0 / window_pictures;
    window_busy = busy_us;
    window_pictures = 0;
    if (ms <= budget_ms) {
        over_windows = 0;
        return;
    }
    if (++over_windows < 2) return;
    fprintf(stderr, "hd-vehicles: 3x work %.2f ms a picture, over the %.2f ms budget: 2x for the rest of this game\n", ms,
            budget_ms);
    S = 2;     // every layer is made again at 2x as it is next drawn (live() refuses the 3x ones)
    for (int i = 0; i < layer_count; ++i) layers[i]->clear_box();
    RB_Hd_Budget_Reset();
}

}  // namespace

// The voxel renderers' owner (techno.cpp native fixup: TechnoClass::Render_Voxel_Object 0x006D24E0
// and Render_Voxel_Shadow 0x006D2810 pass their object's Kind_Of(): 1 unit, 2 aircraft, 6 building).
void RB_Hd_Owner(int kind_of)
{
    owner = kind_of == 1 ? 0 : kind_of == 2 ? 1 : kind_of == 6 ? 2 : 3;
}

// The scale the host's overlay is at (platform/sdl/host.cpp): 2 or 3.
extern "C" int ra2_hd_scale(void) { return S; }

// Whether the game in play draws HD vehicles (the voxel caches are off then: techno.cpp fixups).
bool RB_Hd_Vehicles_Active() { return active; }

// A game starts or loads (link/native_map_zoom.cpp, beside the map zoom): it takes the setting now.
// A network game (user, 2026-11-16) plays 3x at 2x: the slowest machine paces every player (the
// Duo's 3x ran over its budget in a LAN game); the setting itself is unchanged, so the next
// single-player game takes 3x again (with its budget fallback).
void RB_Hd_Vehicles_Start()
{
    int setting = ra2_enh_hd_vehicles();
    bool on = setting >= 2;
    int scale = setting >= 3 ? 3 : 2;
    if (on && scale == 3 && (Session.Type != GAME_NORMAL && Session.Type != GAME_SKIRMISH)) {
        fprintf(stderr, "hd-vehicles: 3x chosen, 2x for this network game\n");
        scale = 2;
    }
    if (on != active || (on && scale != S)) fprintf(stderr, "hd-vehicles: %s for this game\n", on ? (scale == 3 ? "3x" : "2x") : "off");
    active = on;
    S = scale;
    game_thread = GetCurrentThreadId();
    RB_Hd_Budget_Reset();
    for (int i = 0; i < layer_count; ++i) layers[i]->clear_box();
}

// VoxelDrawSystem::Render 0x007178E0, after its 1x draw (native fixup): the three half-pixel passes.
void RB_Hd_Voxel_Passes(Rect const &rect, Vector3 &center, VoxelRenderStruct **render_data)
{
    Surface *grid = VoxelDrawSystem::Get_Surface();
    if (!active || !grid) return;
    Timed timed(0);
    Layer *l = make(grid);
    if (!l || l->w != 256 || l->h != 256 || l->bpp != 1) return;
    l->clear_box();
    // The passes' area: the drawn rectangle and a margin (a pass lands up to a pixel further).
    int x0 = rect.X - 2, y0 = rect.Y - 2, x1 = rect.X + rect.Width + 3, y1 = rect.Y + rect.Height + 3;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 256) x1 = 256;
    if (y1 > 256) y1 = 256;
    if (x0 >= x1 || y0 >= y1) return;
    int w = x1 - x0;
    static Buf<unsigned char> keep_grid, keep_z;
    keep_grid.resize((size_t)w * (y1 - y0));
    keep_z.resize((size_t)w * (y1 - y0));
    for (int y = y0; y < y1; ++y) {
        memcpy(&keep_grid[(size_t)(y - y0) * w], &VoxelDrawBuffer[y * 256 + x0], w);
        memcpy(&keep_z[(size_t)(y - y0) * w], &VoxelDrawZBuffer[y * 256 + x0], w);
    }
    int W = l->w * S;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) l->hd[(size_t)(S * y) * W + S * x] = VoxelDrawBuffer[y * 256 + x];
    for (int pass = 1; pass < S * S; ++pass) {
        int ax = pass % S, ay = pass / S;
        for (int y = y0; y < y1; ++y) {
            memset(&VoxelDrawBuffer[y * 256 + x0], 0, w);
            memset(&VoxelDrawZBuffer[y * 256 + x0], 0, w);
        }
        RB_Hd_Voxel_Dx = -(256 * ax + S / 2) / S;     // 1/N of a pixel, 8.8 fixed point (128; 85, 171)
        RB_Hd_Voxel_Dy = -(256 * ay + S / 2) / S;
        RB_Hd_Voxel_Replay(center, render_data);
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                l->hd[(size_t)(S * y + ay) * W + S * x + ax] = VoxelDrawBuffer[y * 256 + x];
    }
    RB_Hd_Voxel_Dx = RB_Hd_Voxel_Dy = 0;
    // 3x: a sub-pixel no pass covered inside a pixel the 1x render covered takes that pixel's
    // value (the unit's own 1x colour; for a shadow, its mark), so the ground does not stipple
    // through the unit. 2x tiles exactly and is left as it was.
    if (S > 2) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                unsigned char v = keep_grid[(size_t)(y - y0) * w + (x - x0)];
                if (!v) continue;
                for (int j = 0; j < S; ++j)
                    for (int i = 0; i < S; ++i) {
                        uint16_t &q = l->hd[(size_t)(S * y + j) * W + S * x + i];
                        if (!q) {
                            q = v;
                            ++counts.filled;
                        }
                    }
            }
    }
    if (VoxelRenderDataCount == 0 && VoxelShadowRenderDataCount > 0) close_shadow(l, x0, y0, x1, y1);
    for (int y = y0; y < y1; ++y) {
        memcpy(&VoxelDrawBuffer[y * 256 + x0], &keep_grid[(size_t)(y - y0) * w], w);
        memcpy(&VoxelDrawZBuffer[y * 256 + x0], &keep_z[(size_t)(y - y0) * w], w);
        for (int x = x0; x < x1; ++x) {
            size_t i = (size_t)y * 256 + x;
            l->stamp[i] = VoxelDrawBuffer[i];
            l->valid[i] = 1;
            l->kind[i] = (uint8_t)owner;
        }
    }
    l->grow(x0, y0, x1, y1);
    ++counts.renders;
    ++kind_renders[owner];
}

// Bit_Blit 0x00434B40 (the original renamed Bit_Blit_Core_Native by a native fixup).
bool Bit_Blit(Surface &dest, Rect const &destwindow, Rect const &destarea, Surface const &csource, Rect const &sourcewindow,
              Rect const &sourcearea, Blitter const &blitter, int depth, ZGradientType ramp_index, int alpha,
              int unknown)
{
    Surface &source = const_cast<Surface &>(csource);
    bool hd = active && !off_game_thread();
    Layer *sl = hd ? live(&source) : nullptr;
    Layer *dl0 = hd ? live(&dest) : nullptr;
    if (!sl && !dl0)
        return Bit_Blit_Core_Native(dest, destwindow, destarea, source, sourcewindow, sourcearea, blitter, depth, ramp_index,
                                    alpha, unknown);
    // The areas the blit will touch (Prep_For_Blit's clipping).
    Rect d = destarea, s = sourcearea;
    bool clipped = d.Is_Valid() && destwindow.Is_Valid() && s.Is_Valid() && sourcewindow.Is_Valid()
                   && Blit_Clip(d, destwindow, s, sourcewindow);
    if (!clipped)
        return Bit_Blit_Core_Native(dest, destwindow, destarea, source, sourcewindow, sourcearea, blitter, depth, ramp_index,
                                    alpha, unknown);
    int dx = destwindow.X + d.X, dy = destwindow.Y + d.Y, sx = sourcewindow.X + s.X, sy = sourcewindow.Y + s.Y;
    int rows = s.Height < d.Height ? s.Height : d.Height, cols = s.Width;
    if (dx + cols > dest.Get_Width()) cols = dest.Get_Width() - dx;
    if (is_plain(blitter) || !sl) {
        bool ok = Bit_Blit_Core_Native(dest, destwindow, destarea, source, sourcewindow, sourcearea, blitter, depth, ramp_index,
                                       alpha, unknown);
        if (ok && is_plain(blitter)) copy_layer(dest, dx, dy, source, sx, sy, cols, rows);
        return ok;
    }
    // Only the part of the blit over the source's 2x pixels is worked at 2x.
    int ax = sx > sl->x0 ? sx : sl->x0, ay = sy > sl->y0 ? sy : sl->y0;
    int bx = sx + cols < sl->x1 ? sx + cols : sl->x1, by = sy + rows < sl->y1 ? sy + rows : sl->y1;
    if (ax >= bx || ay >= by || dest.Bytes_Per_Pixel() > 2)
        return Bit_Blit_Core_Native(dest, destwindow, destarea, source, sourcewindow, sourcearea, blitter, depth, ramp_index,
                                    alpha, unknown);
    Timed timed(1);
    int ox = dx - sx, oy = dy - sy;            // source to destination
    int w = bx - ax, h = by - ay;
    // The destination before the blit.
    static Buf<uint16_t> before;
    before.resize((size_t)w * h);
    Pixels dp;
    if (!lock(dest, dp))
        return Bit_Blit_Core_Native(dest, destwindow, destarea, source, sourcewindow, sourcearea, blitter, depth, ramp_index,
                                    alpha, unknown);
    for (int y = 0; y < h; ++y) {
        const unsigned char *d1 = dp.base + (size_t)(ay + oy + y) * dp.stride + (size_t)(ax + ox) * dp.bpp;
        uint16_t *b = &before[(size_t)y * w];
        if (dp.bpp == 2) memcpy(b, d1, (size_t)w * 2);
        else for (int x = 0; x < w; ++x) b[x] = d1[x];
    }
    dest.Unlock();
    bool ok = Bit_Blit_Core_Native(dest, destwindow, destarea, source, sourcewindow, sourcearea, blitter, depth, ramp_index,
                                   alpha, unknown);
    if (!ok) return ok;
    Pixels sp;
    if (!lock(source, sp)) return ok;
    if (!lock(dest, dp)) {
        source.Unlock();
        return ok;
    }
    Layer *dl = make(&dest);
    if (!dl) {
        dest.Unlock();
        source.Unlock();
        return ok;
    }
    int dbpp = dp.bpp, sbpp = sp.bpp;
    // The 2x rows: the source's 2x pixels through the same blitter onto the destination's 2x pixels as
    // they were (its own where they counted, else its 1x pixel), every depth test passing (the 1x blit
    // has decided which pixels the unit takes).
    int W2 = S * w;
    src_row.resize((size_t)W2 * 2);
    dst_row.resize((size_t)W2 * 2);
    static Buf<uint16_t> out;
    static Buf<unsigned char> chg;
    out.resize((size_t)W2 * S * h);
    chg.resize((size_t)w * h);
    int SW = sl->w, DW = dl0 ? dl0->w : 0;
    for (int y = 0; y < h; ++y) {
        // This 1x row's 2x pixels, source and destination (as they were), for both 2x rows: a layer's
        // 2x pixel where it still counts for the 1x value, else the 1x value.
        int sy1 = ay + y, dy1 = ay + oy + y;
        const unsigned char *s1 = sp.base + (size_t)sy1 * sp.stride + (size_t)ax * sbpp;
        const uint16_t *b1 = &before[(size_t)y * w];
        bool sin = sy1 >= sl->y0 && sy1 < sl->y1;
        bool din = dl0 && dy1 >= dl0->y0 && dy1 < dl0->y1;
        unsigned short *zrow = nullptr, *arow = nullptr;
        for (int half = 0; half < S; ++half) {
            const uint16_t *shd = &sl->hd[(size_t)(S * sy1 + half) * (SW * S) + S * ax];
            const unsigned char *sval = &sl->valid[(size_t)sy1 * SW + ax];
            const uint16_t *sst = &sl->stamp[(size_t)sy1 * SW + ax];
            // (ax .. bx lies inside the source layer's box, so only the row needs checking.)
            int sx1 = sin ? w : 0;
            if (sbpp == 1) expand_row((unsigned char *)src_row.data(), s1, w, 0, sx1, sval, sst, shd);
            else expand_row((uint16_t *)src_row.data(), (const uint16_t *)s1, w, 0, sx1, sval, sst, shd);
            unsigned char *drow8 = dst_row.data();
            uint16_t *drow16 = dbpp == 2 ? &out[(size_t)(S * y + half) * W2] : nullptr;
            // The destination's own 2x pixels count only inside its layer's box: the columns there.
            int dx0 = 0, dx1 = 0;
            if (din) {
                dx0 = dl0->x0 - (ax + ox);
                dx1 = dl0->x1 - (ax + ox);
                if (dx0 < 0) dx0 = 0;
                if (dx1 > w) dx1 = w;
            }
            const uint16_t *dhd = din ? &dl0->hd[(size_t)(S * dy1 + half) * (DW * S) + S * (ax + ox)] : nullptr;
            const unsigned char *dval = din ? &dl0->valid[(size_t)dy1 * DW + ax + ox] : nullptr;
            const uint16_t *dst_ = din ? &dl0->stamp[(size_t)dy1 * DW + ax + ox] : nullptr;
            if (dbpp == 1) expand_row(drow8, b1, w, dx0, dx1, dval, dst_, dhd);
            else expand_row(drow16, b1, w, dx0, dx1, dval, dst_, dhd);
            void *target = dbpp == 2 ? (void *)drow16 : (void *)drow8;
            // The depth and alpha rows: made once for the 1x row, written again for its other Nx rows
            // (each Nx row's blit starts from the values the 1x blit saw; row_restore puts them back).
            if (half == 0) {
                zrow = row_start(DepthBuffer, ax + ox, dy1, w, keep_depth, values_depth);
                arow = row_start(AlphaBuffer, ax + ox, dy1, w, keep_alpha, values_alpha);
            } else {
                row_again(DepthBuffer, zrow, values_depth, W2);
                row_again(AlphaBuffer, arow, values_alpha, W2);
            }
            blitter.BlitForward(target, src_row.data(), W2, -1, zrow, arow, alpha, 0);
            row_restore(DepthBuffer, zrow, keep_depth, W2);
            row_restore(AlphaBuffer, arow, keep_alpha, W2);
            if (dbpp == 1) {
                uint16_t *o = &out[(size_t)(S * y + half) * W2];
                for (int X = 0; X < W2; ++X) o[X] = drow8[X];
            }
        }
        // Which 1x pixels the blit changed.
        const unsigned char *d1 = dp.base + (size_t)dy1 * dp.stride + (size_t)(ax + ox) * dbpp;
        for (int x = 0; x < w; ++x) {
            uint16_t v = dbpp == 1 ? d1[x] : ((const uint16_t *)d1)[x];
            chg[(size_t)y * w + x] = v != b1[x];
        }
    }
    // The pixels the 1x blit changed, and transparent ones beside them, take their 2x pixels.
    bool any = false;
    int gx0 = 1 << 30, gy0 = 1 << 30, gx1 = -1, gy1 = -1;
    for (int y = 0; y < h; ++y) {
        int ty = ay + oy + y;
        if (ty < 0 || ty >= dl->h) continue;
        const unsigned char *srow = sp.base + (size_t)(ay + y) * sp.stride + (size_t)ax * sbpp;
        const unsigned char *drow = dp.base + (size_t)ty * dp.stride;
        const unsigned char *c0 = &chg[(size_t)y * w];
        const unsigned char *cu = y > 0 ? c0 - w : nullptr, *cd = y + 1 < h ? c0 + w : nullptr;
        size_t drow_i = (size_t)ty * dl->w;
        const uint8_t *skind = &sl->kind[(size_t)(ay + y) * sl->w + ax];
        for (int x = 0; x < w; ++x) {
            int tx = ax + ox + x;
            if (tx < 0 || tx >= dl->w) continue;
            bool take = c0[x];
            if (!take) {
                uint16_t sv = sbpp == 1 ? srow[x] : ((const uint16_t *)srow)[x];
                if (sv == 0)
                    take = (x > 0 && c0[x - 1]) || (x + 1 < w && c0[x + 1]) || (cu && cu[x]) || (cd && cd[x]);
            }
            if (!take) continue;
            uint16_t dv = dbpp == 1 ? drow[tx] : ((const uint16_t *)drow)[tx];
            if (stats && c0[x] && out[(size_t)(S * y) * W2 + S * x] != dv) {
                static int told = 0;
                if (told++ < 20)
                    fprintf(stderr, "hd-vehicles: blit %d->%d bpp, 2x %04x 1x %04x before %04x src %02x src2x %04x vt %p\n", sbpp, dbpp,
                            out[(size_t)(S * y) * W2 + S * x], dv, before[(size_t)y * w + x], sp.at(ax + x, ay + y),
                            hd_at(sl, sp, S * (ax + x), S * (ay + y)), *(void *const *)&blitter);
            }
            size_t di = drow_i + tx;
            dl->valid[di] = 1;
            dl->stamp[di] = dv;
            dl->kind[di] = skind[x];
            for (int j = 0; j < S; ++j) {
                uint16_t *hd = &dl->hd[(size_t)(S * ty + j) * (dl->w * S) + S * tx];
                const uint16_t *o = &out[(size_t)(S * y + j) * W2 + S * x];
                for (int i = 0; i < S; ++i) hd[i] = o[i];
            }
            if (tx < gx0) gx0 = tx;
            if (ty < gy0) gy0 = ty;
            if (tx >= gx1) gx1 = tx + 1;
            if (ty >= gy1) gy1 = ty + 1;
            any = true;
            ++counts.pixels;
        }
    }
    if (any) dl->grow(gx0, gy0, gx1, gy1);
    ++counts.blits;
    dest.Unlock();
    source.Unlock();
    return ok;
}

// DSurface::Copy_From's DirectDraw copy (native fixup): the 2x pixels follow the 1x ones.
void RB_Hd_Copied(Surface &dest, Rect const &destrect, Surface &source, Rect const &sourcerect)
{
    if (!active || off_game_thread()) return;
    int w = destrect.Width < sourcerect.Width ? destrect.Width : sourcerect.Width;
    int h = destrect.Height < sourcerect.Height ? destrect.Height : sourcerect.Height;
    copy_layer(dest, destrect.X, destrect.Y, source, sourcerect.X, sourcerect.Y, w, h);
}

// The host's overlay (platform/sdl/host.cpp): the screen's 2x pixels that still count in the picture
// it shows (pixels: the 16-bit screen, w x h, pitch in bytes) written opaque into argb (Nw x Nh, N from
// ra2_hd_scale,
// 0xAARRGGBB), the rest of each area transparent with the picture's colour (a filtering scale then
// blends the overlay's edge with the right colour). The areas written (1x pixels: x, y, w, h) go into
// areas (at most max; *count of them); 0 when there is nothing (HD off, or no 2x pixels on the
// screen). The caller clears the areas it was given before.
namespace {
// One row of the overlay: a pixel the layer still owns (valid, its stamp the screen's value) shows its
// N x N pixels, opaque; any other is the screen's value, clear. Without branches in the writes.
inline uint32_t rgb_of(uint16_t q)
{
    unsigned r = (q >> 11) & 31, g = (q >> 5) & 63, b = q & 31;
    return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}
template <int N>
void overlay_row(const uint16_t *row, const uint16_t *hd, uint32_t *out, int W, const unsigned char *valid, const uint16_t *stamp,
                 const uint8_t *kind, int x0, int x1, long &shown, long &mismatched, long *by_kind)
{
    for (int x = x0; x < x1; ++x) {
        uint16_t c = row[x];
        bool show = valid[x] && stamp[x] == c;
        uint32_t alpha = show ? 0xFF000000u : 0;
        const uint16_t *h = hd + N * x;
        for (int j = 0; j < N; ++j)
            for (int k = 0; k < N; ++k) out[(size_t)j * W + N * x + k] = alpha | rgb_of(show ? h[(size_t)j * W + k] : c);
        if (show) {
            // The Nx group's top-left pixel is the 1x render's own (pass 0): it must be the 1x pixel.
            if (h[0] != c) ++mismatched;
            ++shown;
            ++by_kind[kind[x]];
        }
    }
}
}  // namespace

extern "C" int ra2_hd_overlay(const void *pixels, int pitch, int w, int h, uint32_t *argb, int (*areas)[4], int max, int *count)
{
    *count = 0;
    if (!active || !VisibleSurface) return 0;
    Timed timed(3);
    Layer *l = live(VisibleSurface);
    if (!l || l->w != w || l->h != h || l->bpp != 2) return 0;
    int W = S * w;
    long shown = 0, mismatched = 0, by_kind[kKinds] = {0, 0, 0, 0};
    for (int k = 0; k < l->areas && *count < max; ++k) {
        int *a = l->area[k];
        for (int y = a[1]; y < a[3]; ++y) {
            const uint16_t *row = (const uint16_t *)((const unsigned char *)pixels + (size_t)y * pitch);
            uint32_t *out0 = argb + (size_t)(S * y) * W;
            const uint16_t *h0 = &l->hd[(size_t)(S * y) * W];
            size_t i0 = (size_t)y * w;
            if (S == 2) overlay_row<2>(row, h0, out0, W, &l->valid[i0], &l->stamp[i0], &l->kind[i0], a[0], a[2], shown, mismatched, by_kind);
            else overlay_row<3>(row, h0, out0, W, &l->valid[i0], &l->stamp[i0], &l->kind[i0], a[0], a[2], shown, mismatched, by_kind);
        }
        areas[*count][0] = a[0];
        areas[*count][1] = a[1];
        areas[*count][2] = a[2] - a[0];
        areas[*count][3] = a[3] - a[1];
        ++*count;
    }
    // A flicker: a picture showing fewer than half the 2x unit pixels of the one before (from at
    // least 2,000), the units falling back to 1x for a picture.
    if (counts.shown >= 2000 && shown < counts.shown / 2) {
        ++counts.drops;
        if (stats)
            fprintf(stderr, "hd-vehicles: drop at frame %d: %ld screen pixels at 2x after %ld (%d areas)\n", ra2port_last_frame(),
                    shown, counts.shown, l->areas);
    }
    counts.shown = shown;
    counts.mismatched = mismatched;
    for (int k = 0; k < kKinds; ++k) kind_shown[k] = by_kind[k];
    static int calls = 0;
    static long long busy_before = 0;
    if (stats && ++calls % 100 == 0) {
        fprintf(stderr, "hd-vehicles: renders %ld blits %ld pixels %ld; shown %ld, mismatched %ld; 2x work %.2f ms a picture; "
                "drops %ld (passes %.2f, blits %.2f, copies %.2f, overlay %.2f)\n", counts.renders, counts.blits, counts.pixels, shown,
                mismatched, (busy_us - busy_before) / 100000.0, counts.drops, stage_us[0] / 100000.0, stage_us[1] / 100000.0,
                stage_us[2] / 100000.0, stage_us[3] / 100000.0);
        fprintf(stderr, "hd-vehicles: at %dx; by kind (renders, shown):", S);
        for (int k = 0; k < kKinds; ++k) fprintf(stderr, " %s %ld %ld", kind_names[k], kind_renders[k], kind_shown[k]);
        fprintf(stderr, "; 3x fill %ld\n", counts.filled);
        busy_before = busy_us;
        stage_us[0] = stage_us[1] = stage_us[2] = stage_us[3] = 0;
    }
    budget_check();
    return shown > 0;
}

// The counts (tests: RA2_NATIVE_HD_STATS=1 logs them each 100 frames, harness_input notes them).
extern "C" void ra2_hd_counts(long *renders, long *blits, long *pixels, long *shown, long *mismatched)
{
    *renders = counts.renders;
    *blits = counts.blits;
    *pixels = counts.pixels;
    *shown = counts.shown;
    *mismatched = counts.mismatched;
}
