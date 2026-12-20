// SPDX-License-Identifier: MIT
// CPU drawing into an RGBA8888 canvas. Coordinates are a 1280x720 layout, drawn at the canvas's
// real resolution. No Switch calls here, so tools/preview.c can render the same screens on a PC.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LAYOUT_W 1280
#define LAYOUT_H 720

typedef enum { FontRegular, FontBold, FontCount } FontId;

bool drawLoadFont(FontId font, const char* path);
bool drawCanShow(const char* utf8);  // the fonts have every character of this text
void drawTarget(uint32_t* pixels, int width, int height, int stride_pixels);
void drawClip(float x, float y, float w, float h);
void drawUnclip(void);

// Colours are 0xRRGGBB.
void drawClear(uint32_t color);
void drawRect(float x, float y, float w, float h, float radius, uint32_t color);
// Text stands on a baseline at y. Returns its width.
float drawText(float x, float y, float size, FontId font, uint32_t color, const char* utf8);
float drawTextRight(float right, float y, float size, FontId font, uint32_t color, const char* utf8);
// Cut with "..." to fit max_w.
float drawTextFit(float x, float y, float size, FontId font, uint32_t color, const char* utf8, float max_w);
float drawTextWidth(float size, FontId font, const char* utf8);
// A square picture in canvas byte order, smoothly scaled.
// keep: 255 as it is, less to fade it towards back.
void drawImage(float x, float y, float size, const uint32_t* pixels, int side, int keep, uint32_t back);
