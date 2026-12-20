// SPDX-License-Identifier: MIT
// Draws the app's screens to PNG files on a PC, with made-up games and readings, and checks that
// editing does what the buttons say. Run tools/preview.sh.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "draw.h"
#include "ui.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

static uint32_t g_canvas[1920 * 1080];
static int g_saves;

static Game* find(u64 id) {
    for (int i = 0; i < g_game_count; i++) if (g_games[i].id == id) return &g_games[i];
    return NULL;
}
Result beSetProfile(const OvrProfile* p) { find(p->program_id)->profile = *p; g_saves++; return 0; }
Result beClearProfile(u64 id) { memset(&find(id)->profile, 0, sizeof(OvrProfile)); return 0; }
Result beSetEnabled(bool on) { g_status.flags = on ? g_status.flags | 1 : g_status.flags & ~1; return 0; }
Result beSetGlobal(bool on) { g_status.flags = on ? g_status.flags | 8 : g_status.flags & ~8; return 0; }
void beRefresh(void) {}

static void press(u64 key) {
    uiUpdate(&(UiInput){.down = key, .held = key});
    for (int i = 0; i < 30; i++) uiUpdate(&(UiInput){0});
}
static void touchAt(int x, int y) {
    uiUpdate(&(UiInput){.touching = true, .x = x, .y = y});
    uiUpdate(&(UiInput){0});
}
static void shot(const char* dir, const char* name) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.png", dir, name);
    stbi_write_png(path, 1920, 1080, 4, g_canvas, 1920 * 4);
}

int main(int argc, char** argv) {
    assert(argc == 2);
    assert(drawLoadFont(FontRegular, "romfs/regular.ttf") && drawLoadFont(FontBold, "romfs/bold.ttf"));
    drawTarget(g_canvas, 1920, 1080, 1920);
    static const char* names[] = {"Homebrew/other", "Sample Racing World", "Sample Adventure: A Title Too Long For The List",
                                  "Pok\u00e9-style Accents", "Puzzle Sample", "0100ABCDEF012000", "Sample Seven",
                                  "Sample Eight", "Sample Nine", "Sample Ten", "Sample Eleven", "Sample Twelve"};
    static const uint32_t tints[] = {0, 0xff5a4fb8, 0xff3c8a5a, 0xff4a9fd0, 0xff8a5a3c, 0, 0xff6a6a9a, 0xff9a8a4a};
    static uint32_t icons[12][ICON_SIDE * ICON_SIDE];
    for (int i = 0; i < 12; i++) {
        g_games[i].id = i;
        snprintf(g_games[i].name, NAME_SIZE, "%s", names[i]);
        if (i < 8 && tints[i]) {
            for (int p = 0; p < ICON_SIDE * ICON_SIDE; p++) icons[i][p] = tints[i];
            g_games[i].icon = icons[i];
        }
    }
    g_game_count = 12;
    g_range[0] = (OvrRange){300000000, 1702400000};
    g_range[1] = (OvrRange){300000000, 1389000000};
    g_range[2] = (OvrRange){1600000000, 3750000000u};
    g_status = (OvrStatus){.version = 4, .flags = 1 | 2 | 4 | 16, .program_id = 1, .current_hz = {1100800000, 1007250000, 3200000000u},
                           .target_hz = {0, 0, 0}, .soc_temp_dc = 524, .pcb_temp_dc = 431, .cpu_voltage_uv = 640000};
    g_games[2].profile = (OvrProfile){.program_id = 2, .found = 1, .hz = {{1305600000, 816000000, 0}, {1702400000, 1389000000, 3750000000u}}};
    uiInit();
    g_games[0].profile = (OvrProfile){.found = 1, .hz = {{0, 0, 0}, {1702400000, 1389000000, 3750000000u}}};
    // Everything below was written for a list that starts with Homebrew/other: put Global before it.
    memmove(&g_games[1], &g_games[0], g_game_count * sizeof(Game));
    g_games[0] = (Game){.id = OVRCLOCK_GLOBAL_PROFILE, .name = "Global"};
    g_game_count++;
    uiDraw(); shot(argv[1], "0-global-off");
    press(HidNpadButton_A); press(HidNpadButton_AnyRight); press(HidNpadButton_A);
    assert(g_saves == 1 && g_games[0].profile.hz[1][0] == 998400000 && !(g_status.flags & 8));
    press(HidNpadButton_X);
    assert(g_status.flags & 8);
    uiDraw(); shot(argv[1], "0-global-on");
    press(HidNpadButton_AnyDown); press(HidNpadButton_AnyDown); press(HidNpadButton_AnyDown);
    uiDraw(); shot(argv[1], "0-greyed");
    press(HidNpadButton_A); press(HidNpadButton_AnyRight); press(HidNpadButton_A);
    press(HidNpadButton_X); press(HidNpadButton_A); touchAt(600, 300); touchAt(1060, 270); press(HidNpadButton_A);
    assert(g_saves == 1 && find(2)->profile.hz[0][0] == 1305600000);  // greyed out: nothing changes
    touchAt(200, 140);
    press(HidNpadButton_X);
    assert(!(g_status.flags & 8));
    g_saves = 0;
    press(HidNpadButton_AnyDown);
    uiDraw(); shot(argv[1], "1-list");

    press(HidNpadButton_AnyDown);
    uiDraw(); shot(argv[1], "1b-game");
    press(HidNpadButton_A);                     // docked: starts on docked CPU
    press(HidNpadButton_AnyRight); press(HidNpadButton_AnyRight);
    press(HidNpadButton_AnyDown); press(HidNpadButton_AnyRight);
    assert(g_saves == 0 && !g_games[2].profile.found);
    uiDraw(); shot(argv[1], "2-edit");
    press(HidNpadButton_A);
    assert(g_saves == 1 && g_games[2].profile.hz[1][0] == 1100800000 && g_games[2].profile.hz[1][1] == 561000000);
    assert(g_games[2].profile.hz[0][0] == 0 && g_games[2].profile.hz[1][2] == 0);

    press(HidNpadButton_A); press(HidNpadButton_AnyRight); press(HidNpadButton_B);
    assert(g_saves == 1 && g_games[2].profile.hz[1][0] == 1100800000);  // B keeps the saved one
    press(HidNpadButton_A); press(HidNpadButton_X); press(HidNpadButton_A);
    assert(g_saves == 2 && g_games[2].profile.hz[0][0] == 1100800000);  // docked copied to handheld

    press(HidNpadButton_AnyDown);
    g_status.soc_temp_dc = 834; g_status.target_hz[0] = 1702400000; g_status.target_hz[1] = 1389000000;
    g_status.current_hz[0] = 1702400000; g_status.current_hz[1] = 1389000000;
    uiDraw(); shot(argv[1], "3-hot");
    press(HidNpadButton_Y);
    assert(!(g_status.flags & 1));
    press(HidNpadButton_A); press(HidNpadButton_Minus);
    assert(g_games[3].profile.found);           // minus is only for the title homebrew runs in
    press(HidNpadButton_B);
    g_games[3].homebrew = true;
    press(HidNpadButton_A); press(HidNpadButton_Minus);
    assert(!g_games[3].profile.found);          // back on the Homebrew/other clocks
    uiDraw(); shot(argv[1], "3a-homebrew-title");

    touchAt(600, 300);                          // the panel opens the editor
    touchAt(1060, 270);                         // far right of handheld CPU: the top rate
    press(HidNpadButton_A);
    assert(g_games[3].profile.hz[0][0] == 1702400000 && g_saves == 3);
    press(HidNpadButton_X);                     // default clocks: cancelled, then saved
    press(HidNpadButton_B);
    assert(g_games[3].profile.hz[0][0] == 1702400000);
    press(HidNpadButton_X);
    uiDraw(); shot(argv[1], "3b-default-clocks");
    press(HidNpadButton_A);
    assert(g_saves == 4 && g_games[3].profile.found && g_games[3].profile.hz[0][0] == 0);  // kept: default, not Homebrew/other
    g_games[3].homebrew = false;
    press(HidNpadButton_A); press(HidNpadButton_AnyRight); press(HidNpadButton_A);
    assert(g_saves == 5);
    press(HidNpadButton_X); press(HidNpadButton_A);
    assert(g_saves == 5 && !g_games[3].profile.found);  // a game at default clocks needs no profile
    uiDraw(); shot(argv[1], "3c-saved");
    touchAt(200, 130);
    press(HidNpadButton_AnyUp);                 // wraps to the last game
    uiDraw(); shot(argv[1], "4-end-of-list");
    uiDrawError(0xCAFE, false); shot(argv[1], "5-no-plugin");
    uiDrawError(0xCAFE, true); shot(argv[1], "6-old-plugin");
    puts("ok");
    return 0;
}
