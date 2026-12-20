// SPDX-License-Identifier: MIT
#include "draw.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_truetype.h"
#pragma GCC diagnostic pop

static uint32_t* g_px;
static int g_w, g_h, g_stride;
static float g_s = 1.f;
static int g_cx0, g_cy0, g_cx1, g_cy1;

static struct {
    unsigned char* data;
    stbtt_fontinfo info;
    bool ok;
} g_fonts[FontCount];

typedef struct {
    uint32_t cp;
    uint16_t px;
    uint8_t font, used;
    int w, h, xoff, yoff;
    float advance;
    unsigned char* bits;
} Glyph;
#define GLYPHS 2048
static Glyph g_glyphs[GLYPHS];

bool drawLoadFont(FontId font, const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    unsigned char* data = size > 0 ? malloc(size) : NULL;
    bool ok = data && fread(data, 1, size, f) == (size_t)size;
    fclose(f);
    ok = ok && stbtt_InitFont(&g_fonts[font].info, data, stbtt_GetFontOffsetForIndex(data, 0));
    if (!ok) {
        free(data);
        return false;
    }
    g_fonts[font].data = data;
    g_fonts[font].ok = true;
    return true;
}

void drawTarget(uint32_t* pixels, int width, int height, int stride_pixels) {
    g_px = pixels;
    g_w = width;
    g_h = height;
    g_stride = stride_pixels;
    g_s = (float)width / LAYOUT_W;
    drawUnclip();
}

void drawUnclip(void) {
    g_cx0 = g_cy0 = 0;
    g_cx1 = g_w;
    g_cy1 = g_h;
}

void drawClip(float x, float y, float w, float h) {
    drawUnclip();
    int x0 = lroundf(x * g_s), y0 = lroundf(y * g_s), x1 = lroundf((x + w) * g_s), y1 = lroundf((y + h) * g_s);
    if (x0 > g_cx0) g_cx0 = x0;
    if (y0 > g_cy0) g_cy0 = y0;
    if (x1 < g_cx1) g_cx1 = x1;
    if (y1 < g_cy1) g_cy1 = y1;
}

static uint32_t pack(uint32_t c) {
    return 0xff000000u | ((c & 0xff) << 16) | (c & 0xff00) | (c >> 16 & 0xff);
}

static inline void mix(uint32_t* dst, uint32_t src, int a) {
    if (a >= 255) { *dst = src; return; }
    if (a <= 0) return;
    uint32_t d = *dst;
    uint32_t rb = ((src & 0xff00ff) * a + (d & 0xff00ff) * (255 - a) + 0x800080) >> 8 & 0xff00ff;
    uint32_t g = ((src & 0xff00) * a + (d & 0xff00) * (255 - a) + 0x8000) >> 8 & 0xff00;
    *dst = 0xff000000u | rb | g;
}

void drawClear(uint32_t color) {
    uint32_t c = pack(color);
    for (int y = 0; y < g_h; y++)
        for (int x = 0; x < g_w; x++) g_px[y * g_stride + x] = c;
}

// Edges land on whole pixels; only the corners are blended.
void drawRect(float x, float y, float w, float h, float radius, uint32_t color) {
    int x0 = lroundf(x * g_s), y0 = lroundf(y * g_s), x1 = lroundf((x + w) * g_s), y1 = lroundf((y + h) * g_s);
    if (w > 0 && x1 == x0) x1++;
    if (h > 0 && y1 == y0) y1++;
    float r = radius * g_s;
    if (r > (x1 - x0) / 2.f) r = (x1 - x0) / 2.f;
    if (r > (y1 - y0) / 2.f) r = (y1 - y0) / 2.f;
    uint32_t c = pack(color);
    for (int py = y0 < g_cy0 ? g_cy0 : y0; py < y1 && py < g_cy1; py++) {
        float cy = py + .5f, dy = 0;
        if (cy < y0 + r) dy = y0 + r - cy;
        else if (cy > y1 - r) dy = cy - (y1 - r);
        for (int px = x0 < g_cx0 ? g_cx0 : x0; px < x1 && px < g_cx1; px++) {
            float cx = px + .5f, dx = 0;
            if (cx < x0 + r) dx = x0 + r - cx;
            else if (cx > x1 - r) dx = cx - (x1 - r);
            int a = 255;
            if (dx > 0 && dy > 0) {
                float cover = r - sqrtf(dx * dx + dy * dy) + .5f;
                a = cover >= 1 ? 255 : cover <= 0 ? 0 : (int)(cover * 255);
            }
            mix(&g_px[py * g_stride + px], c, a);
        }
    }
}

static uint32_t nextChar(const char** s) {
    const unsigned char* p = (const unsigned char*)*s;
    uint32_t c = *p++;
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if (more) c &= 0x3f >> more;
    while (more-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f);
    *s = (const char*)p;
    return c;
}

bool drawCanShow(const char* s) {
    if (!g_fonts[FontRegular].ok) return false;
    while (*s)
        if (!stbtt_FindGlyphIndex(&g_fonts[FontRegular].info, (int)nextChar(&s))) return false;
    return true;
}

static Glyph* glyph(FontId font, int px, uint32_t cp) {
    if (!g_fonts[font].ok) return NULL;
    uint32_t slot = (cp * 2654435761u ^ (uint32_t)px * 40503u ^ (uint32_t)font << 9) % GLYPHS;
    Glyph* g = NULL;
    for (int i = 0; i < 8; i++) {
        g = &g_glyphs[(slot + i) % GLYPHS];
        if (!g->used) break;
        if (g->cp == cp && g->px == px && g->font == font) return g;
    }
    if (g->used) stbtt_FreeBitmap(g->bits, NULL);
    stbtt_fontinfo* f = &g_fonts[font].info;
    float scale = stbtt_ScaleForMappingEmToPixels(f, px);
    int index = stbtt_FindGlyphIndex(f, (int)cp), advance, bearing;
    if (!index) index = stbtt_FindGlyphIndex(f, '?');
    stbtt_GetGlyphHMetrics(f, index, &advance, &bearing);
    *g = (Glyph){.cp = cp, .px = px, .font = font, .used = 1, .advance = advance * scale};
    g->bits = stbtt_GetGlyphBitmap(f, scale, scale, index, &g->w, &g->h, &g->xoff, &g->yoff);
    return g;
}

// Real pixels. stop: end of the part to draw, or NULL.
static float run(float x, int base, int px, FontId font, uint32_t color, const char* s, const char* stop, bool paint) {
    float start = x;
    uint32_t c = pack(color);
    while (*s && (!stop || s < stop)) {
        Glyph* g = glyph(font, px, nextChar(&s));
        if (!g) continue;
        int gx = lroundf(x) + g->xoff, gy = base + g->yoff;
        if (paint && g->bits)
            for (int j = 0; j < g->h; j++) {
                if (gy + j < g_cy0 || gy + j >= g_cy1) continue;
                for (int i = 0; i < g->w; i++)
                    if (gx + i >= g_cx0 && gx + i < g_cx1)
                        mix(&g_px[(gy + j) * g_stride + gx + i], c, g->bits[j * g->w + i]);
            }
        x += g->advance;
    }
    return x - start;
}

float drawTextWidth(float size, FontId font, const char* s) {
    return run(0, 0, lroundf(size * g_s), font, 0, s, NULL, false) / g_s;
}

float drawText(float x, float y, float size, FontId font, uint32_t color, const char* s) {
    return run(x * g_s, lroundf(y * g_s), lroundf(size * g_s), font, color, s, NULL, true) / g_s;
}

float drawTextRight(float right, float y, float size, FontId font, uint32_t color, const char* s) {
    return drawText(right - drawTextWidth(size, font, s), y, size, font, color, s);
}

float drawTextFit(float x, float y, float size, FontId font, uint32_t color, const char* s, float max_w) {
    if (drawTextWidth(size, font, s) <= max_w) return drawText(x, y, size, font, color, s);
    int px = lroundf(size * g_s);
    float room = max_w * g_s - run(0, 0, px, font, 0, "...", NULL, false), used = 0;
    const char *p = s, *cut = s;
    while (*p) {
        Glyph* g = glyph(font, px, nextChar(&p));
        if (g) used += g->advance;
        if (used > room) break;
        cut = p;
    }
    while (cut > s && cut[-1] == ' ') cut--;
    float w = run(x * g_s, lroundf(y * g_s), px, font, color, s, cut, true);
    w += run(x * g_s + w, lroundf(y * g_s), px, font, color, "...", NULL, true);
    return w / g_s;
}

void drawImage(float x, float y, float size, const uint32_t* pixels, int side, int keep, uint32_t back) {
    const uint32_t under = pack(back);
    int x0 = lroundf(x * g_s), y0 = lroundf(y * g_s), n = lroundf(size * g_s);
    float step = (float)side / n;
    for (int j = 0; j < n; j++) {
        int py = y0 + j;
        if (py < g_cy0 || py >= g_cy1) continue;
        float v = (j + .5f) * step - .5f;
        if (v < 0) v = 0;
        int v0 = (int)v, v1 = v0 + 1 < side ? v0 + 1 : v0, fv = (int)((v - v0) * 255);
        for (int i = 0; i < n; i++) {
            int px = x0 + i;
            if (px < g_cx0 || px >= g_cx1) continue;
            float u = (i + .5f) * step - .5f;
            if (u < 0) u = 0;
            int u0 = (int)u, u1 = u0 + 1 < side ? u0 + 1 : u0, fu = (int)((u - u0) * 255);
            uint32_t top = pixels[v0 * side + u0], low = pixels[v1 * side + u0];
            mix(&top, pixels[v0 * side + u1], fu);
            mix(&low, pixels[v1 * side + u1], fu);
            mix(&top, low, fv);
            if (keep < 255) mix(&top, under, 255 - keep);
            g_px[py * g_stride + px] = top;
        }
    }
}
