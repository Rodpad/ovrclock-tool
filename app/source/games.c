// SPDX-License-Identifier: MIT
#include "games.h"
#include <stdlib.h>
#include <string.h>
#include "draw.h"
#include "title_name.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma GCC diagnostic pop

// local-update-tool: Switch 2 control data needs more than
// sizeof(NsApplicationControlData); 0x5010 asks for a bigger buffer.
#define CONTROL_DATA_SIZE 0x36000u
#define CONTROL_DATA_MAX_SIZE 0x80000u
#define NS_CONTROL_BUFFER_TOO_SMALL 0x5010u

static NsApplicationRecord g_records[MAX_INSTALLED];
static s32 g_record_count;
static bool g_open;
static unsigned g_language;
static void* g_buffer;
static size_t g_size;

// NACP language slot for the system language; English (slot 0) otherwise.
static unsigned nacpLanguageSlot(void) {
    unsigned slot = 0;
    if (R_FAILED(setInitialize())) return slot;
    u64 code = 0;
    SetLanguage language;
    if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &language))) {
        // SetLanguage order differs from NACP slot order.
        static const u8 slots[] = {2, 0, 3, 4, 7, 6, 14, 12, 8, 10, 11, 13, 1, 9, 5, 14, 13, 15};
        if ((unsigned)language < sizeof(slots)) slot = slots[language];
    }
    setExit();
    return slot;
}

void gamesOpen(void) {
    if (R_FAILED(nsInitialize())) return;
    g_open = true;
    if (R_FAILED(nsListApplicationRecord(g_records, MAX_INSTALLED, 0, &g_record_count)) ||
        g_record_count < 0 || g_record_count > MAX_INSTALLED)
        g_record_count = 0;
    g_language = nacpLanguageSlot();
    g_size = CONTROL_DATA_SIZE;
    g_buffer = calloc(1, g_size);
}

void gamesClose(void) {
    if (g_open) nsExit();
    g_open = false;
    free(g_buffer);
    g_buffer = NULL;
}

int gamesInstalledCount(void) {
    return g_record_count;
}

u64 gamesInstalledId(int index) {
    return g_records[index].application_id;
}

// The icon follows the NACP. Averages it down to ICON_SIDE.
static u32* readIcon(const u8* data, size_t size) {
    size_t at = sizeof(NacpStruct);
    while (at + 3 < size && !(data[at] == 0xFF && data[at + 1] == 0xD8 && data[at + 2] == 0xFF)) at++;
    if (at + 3 >= size) return NULL;
    int w = 0, h = 0, n = 0;
    u8* rgba = stbi_load_from_memory(data + at, (int)(size - at), &w, &h, &n, 4);
    if (!rgba) return NULL;
    u32* icon = w >= ICON_SIDE && h >= ICON_SIDE ? malloc(ICON_SIDE * ICON_SIDE * sizeof(u32)) : NULL;
    for (int y = 0; icon && y < ICON_SIDE; y++)
        for (int x = 0; x < ICON_SIDE; x++) {
            const int x0 = x * w / ICON_SIDE, x1 = (x + 1) * w / ICON_SIDE;
            const int y0 = y * h / ICON_SIDE, y1 = (y + 1) * h / ICON_SIDE;
            u32 sum[3] = {0}, count = (x1 - x0) * (y1 - y0);
            for (int j = y0; j < y1; j++)
                for (int i = x0; i < x1; i++)
                    for (int c = 0; c < 3; c++) sum[c] += rgba[((size_t)j * w + i) * 4 + c];
            icon[y * ICON_SIDE + x] = 0xFF000000u | (sum[2] / count) << 16 | (sum[1] / count) << 8 | sum[0] / count;
        }
    stbi_image_free(rgba);
    return icon;
}

void gamesRead(Game* game) {
    if (!g_open || !g_buffer) return;
    for (int attempt = 0; attempt < 2; attempt++) {
        Result rc;
        u64 actual = 0;
        for (;;) {
            memset(g_buffer, 0, g_size);
            u32 unused = 0;
            rc = attempt == 0
                ? nsGetApplicationControlData2(NsApplicationControlSource_Storage, game->id, g_buffer,
                                               g_size, 0, 0, &actual, &unused)
                : nsGetApplicationControlData(NsApplicationControlSource_Storage, game->id, g_buffer,
                                              g_size, &actual);
            if (rc != NS_CONTROL_BUFFER_TOO_SMALL || g_size >= CONTROL_DATA_MAX_SIZE) break;
            void* larger = realloc(g_buffer, CONTROL_DATA_MAX_SIZE);
            if (!larger) break;
            g_buffer = larger;
            g_size = CONTROL_DATA_MAX_SIZE;
        }
        if (R_FAILED(rc) || actual > g_size) continue;
        char name[NAME_SIZE], english[NAME_SIZE];
        if (labReadTitleName(name, sizeof(name), g_buffer, actual, g_language, NULL) != LabTitle_Ok) continue;
        // The app's font has no Japanese, Chinese or Korean: prefer the English name then, and
        // keep the program ID if that can't be shown either.
        if (drawCanShow(name)) strcpy(game->name, name);
        else if (labReadTitleName(english, sizeof(english), g_buffer, actual, 0, NULL) == LabTitle_Ok &&
                 drawCanShow(english))
            strcpy(game->name, english);
        game->icon = readIcon(g_buffer, actual);
        return;
    }
}
