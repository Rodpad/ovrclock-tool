// SPDX-License-Identifier: MIT
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "draw.h"

#define BG 0x17181a
#define LINE 0x2e3033
#define ROW 0x292b2e
#define TEXT 0xf0f0ee
#define DIM 0x9a9c9f
#define OFF 0x55585c
#define INK 0x17181a     // on a light row
#define INK_DIM 0x55585c
#define WARM 0xe8a33d
#define HOT 0xf0584a

// The plugin has no temperature limit of its own, so the reading changes colour. 80 is where
// its limiter used to step in.
#define WARM_DC 700
#define HOT_DC 800

#define TOP_H 124
#define FOOT_Y 660
#define LIST_W 448
#define LIST_Y (TOP_H + 1)
#define LIST_H (FOOT_Y - LIST_Y)
#define ROW_H 67
#define PANEL_X 496
#define PANEL_R 1232
#define TRACK_X 606
#define TRACK_R 1060
#define EDIT_ROWS (OvrMode_Count * OvrModule_Count)  // row = mode * 3 + clock

Game g_games[MAX_GAMES + 1];
int g_game_count;
OvrStatus g_status;
OvrRange g_range[OvrModule_Count];

static const char* const g_clock_names[OvrModule_Count] = {"CPU", "GPU", "Memory"};
static const char* const g_mode_names[OvrMode_Count] = {"Handheld", "Docked"};

// Rates offered, in Hz; 0 = leave the clock to the system. Only the ones inside the range the
// plugin reports are shown, and the top of the range is always offered too. These are steps,
// not safety ratings.
static const u32 g_rates[OvrModule_Count][9] = {
    {998400000, 1100800000, 1203200000, 1305600000, 1408000000, 1510400000, 1612800000},
    {561000000, 714000000, 816000000, 918000000, 1007250000, 1108800000, 1209000000, 1305600000},
    {2133000000u, 2400000000u, 2666000000u, 3200000000u, 3500000000u},
};
static struct { u32 hz[12]; int count; } g_steps[OvrModule_Count];

static int g_sel;
static bool g_editing;
static int g_row;
static OvrProfile g_edit;
static bool g_changed;
static float g_scroll, g_scroll_to;
static char g_message[96];
static int g_message_frames;

static struct {
    bool on, moved, on_track;
    int x0, y0, x, y;
    float scroll;
} g_touch;

static void say(const char* text) {
    snprintf(g_message, sizeof(g_message), "%s", text);
    g_message_frames = 240;
}

static void report(Result rc, const char* ok) {
    if (R_SUCCEEDED(rc)) say(ok);
    else {
        snprintf(g_message, sizeof(g_message), "That didn't work (error 0x%08X).", (unsigned)rc);
        g_message_frames = 480;
    }
}

void uiInit(void) {
    for (int m = 0; m < OvrModule_Count; m++) {
        g_steps[m].count = 1;  // hz[0] = 0: system
        for (int i = 0; i < 9 && g_rates[m][i]; i++)
            if (g_rates[m][i] >= g_range[m].min_hz && g_rates[m][i] < g_range[m].max_hz)
                g_steps[m].hz[g_steps[m].count++] = g_rates[m][i];
        if (g_range[m].max_hz) g_steps[m].hz[g_steps[m].count++] = g_range[m].max_hz;
    }
}

static int stepOf(int m, u32 hz) {
    int best = 0;
    for (int i = 0; i < g_steps[m].count; i++)
        if (g_steps[m].hz[i] <= hz) best = i;
    return best;
}

//-----------------------------------------------------------------------------
// Actions
//-----------------------------------------------------------------------------

static float scrollMax(void) {
    float max = (float)g_game_count * ROW_H - LIST_H;
    return max > 0 ? max : 0;
}

static void showSelected(void) {
    float top = (float)g_sel * ROW_H;
    if (g_scroll_to > top) g_scroll_to = top;
    if (g_scroll_to < top + ROW_H - LIST_H) g_scroll_to = top + ROW_H - LIST_H;
    if (g_scroll_to > scrollMax()) g_scroll_to = scrollMax();
}

// A game that isn't set starts at default clocks.
static bool globalOn(void) {
    return g_status.flags & OvrStatusFlag_Global;
}

// While Global is on, the other profiles are greyed out and can't be changed.
static bool greyed(int i) {
    return i && globalOn();
}

static void toggleGlobal(void) {
    const bool on = !globalOn();
    report(beSetGlobal(on), on ? "Global is on. It now sets the clocks for everything."
                               : "Global is off. Each game uses its own clocks again.");
    beRefresh();
}

static void startEditing(void) {
    if (greyed(g_sel)) {
        say("Turn Global off to change this.");
        return;
    }
    g_edit = g_games[g_sel].profile;
    g_edit.program_id = g_games[g_sel].id;
    g_edit.found = 1;
    g_changed = false;
    g_message_frames = 0;
    g_editing = true;
    g_row = (g_status.flags & OvrStatusFlag_Docked) ? OvrModule_Count : 0;
}

// Every clock back to default, shown in the editor so that it can still be cancelled.
static void editDefaults(void) {
    startEditing();
    if (!g_editing) return;
    memset(g_edit.hz, 0, sizeof(g_edit.hz));
    g_changed = true;
}

static void setRate(int row, int step) {
    const int m = row % OvrModule_Count;
    if (step < 0 || step >= g_steps[m].count) return;
    u32* hz = &g_edit.hz[row / OvrModule_Count][m];
    if (*hz == g_steps[m].hz[step]) return;
    *hz = g_steps[m].hz[step];
    g_changed = true;
}

static bool allDefault(const OvrProfile* p) {
    for (int i = 0; i < EDIT_ROWS; i++)
        if (p->hz[i / OvrModule_Count][i % OvrModule_Count]) return false;
    return true;
}

// Without a profile, a title runs at its own clocks, except one that homebrew runs in.
static void save(void) {
    Result rc = allDefault(&g_edit) && !g_games[g_sel].homebrew ? beClearProfile(g_edit.program_id)
                                                                : beSetProfile(&g_edit);
    if (R_SUCCEEDED(rc)) g_editing = false;
    const bool in_use = g_sel ? g_status.program_id && g_edit.program_id == g_status.program_id : globalOn();
    report(rc, in_use ? "Saved and in use now." : g_sel ? "Saved." : "Saved. Press X to turn Global on.");
    beRefresh();
}

static void cancel(void) {
    g_editing = false;
    if (g_changed) say("Changes discarded.");
}

static void removeProfile(void) {
    if (!g_games[g_sel].homebrew || !g_games[g_sel].profile.found) return;
    Result rc = beClearProfile(g_games[g_sel].id);
    if (R_SUCCEEDED(rc)) g_editing = false;
    report(rc, "This game now uses the Homebrew/other clocks.");
    beRefresh();
}

static void copyMode(void) {
    const int from = g_row / OvrModule_Count;
    memcpy(g_edit.hz[!from], g_edit.hz[from], sizeof(g_edit.hz[from]));
    g_changed = true;
}

static void toggleEnabled(void) {
    const bool on = !(g_status.flags & OvrStatusFlag_Enabled);
    report(beSetEnabled(on), on ? "Overclocking is on." : "Overclocking is off. Everything runs at default clocks.");
    beRefresh();
}

//-----------------------------------------------------------------------------
// Input
//-----------------------------------------------------------------------------

static float rowY(int row) {
    return 270.f + row * 46 + (row >= OvrModule_Count ? 58 : 0);
}

// Down, and again while it stays held.
static u64 repeating(const UiInput* in) {
    static int frames;
    static u64 last;
    const u64 arrows = HidNpadButton_AnyUp | HidNpadButton_AnyDown | HidNpadButton_AnyLeft | HidNpadButton_AnyRight;
    const u64 held = in->held & arrows;
    if (held != last) frames = 0;
    last = held;
    if (held && ++frames > 24 && frames % 5 == 0) return in->down | held;
    return in->down;
}

static void tap(int x, int y) {
    if (y < LIST_Y || y >= FOOT_Y) return;
    if (x < LIST_W) {
        int i = (int)((y - LIST_Y + g_scroll) / ROW_H);
        if (i < 0 || i >= g_game_count) return;
        if (g_editing) cancel();
        g_sel = i;
        showSelected();
    } else if (!g_editing) {
        startEditing();
    }
}

// Tracks answer while the finger moves; everything else waits for it to lift.
static bool touch(const UiInput* in) {
    if (in->touching) {
        if (!g_touch.on) {
            g_touch = (typeof(g_touch)){.on = true, .x0 = in->x, .y0 = in->y, .scroll = g_scroll};
            for (int row = 0; g_editing && row < EDIT_ROWS; row++)
                if (in->x >= TRACK_X - 24 && in->x <= TRACK_R + 24 && fabsf(in->y - rowY(row)) < 23) {
                    g_touch.on_track = true;
                    g_row = row;
                }
        }
        g_touch.x = in->x;
        g_touch.y = in->y;
        if (g_touch.on_track) {
            const int last = g_steps[g_row % OvrModule_Count].count - 1;
            int step = (int)lroundf((float)(in->x - TRACK_X) / (TRACK_R - TRACK_X) * last);
            setRate(g_row, step < 0 ? 0 : step > last ? last : step);
        } else {
            if (abs(in->x - g_touch.x0) > 12 || abs(in->y - g_touch.y0) > 12) g_touch.moved = true;
            if (g_touch.moved && g_touch.x0 < LIST_W) {
                g_scroll = g_touch.scroll + g_touch.y0 - in->y;
                if (g_scroll > scrollMax()) g_scroll = scrollMax();
                if (g_scroll < 0) g_scroll = 0;
                g_scroll_to = g_scroll;
            }
        }
        return true;
    }
    if (!g_touch.on) return false;
    g_touch.on = false;
    if (!g_touch.moved && !g_touch.on_track) tap(g_touch.x, g_touch.y);
    return true;
}

bool uiUpdate(const UiInput* in) {
    bool changed = touch(in);
    const u64 keys = repeating(in);
    if (keys) changed = true;

    if (keys & HidNpadButton_Y) toggleEnabled();
    if (g_editing) {
        const int m = g_row % OvrModule_Count;
        const int step = stepOf(m, g_edit.hz[g_row / OvrModule_Count][m]);
        if (keys & HidNpadButton_AnyUp) g_row = (g_row + EDIT_ROWS - 1) % EDIT_ROWS;
        else if (keys & HidNpadButton_AnyDown) g_row = (g_row + 1) % EDIT_ROWS;
        else if (keys & HidNpadButton_AnyLeft) setRate(g_row, step - 1);
        else if (keys & HidNpadButton_AnyRight) setRate(g_row, step + 1);
        if (keys & HidNpadButton_X) copyMode();
        if (keys & HidNpadButton_A) save();
        else if (keys & HidNpadButton_B) cancel();
        else if (keys & HidNpadButton_Minus) removeProfile();
    } else {
        if (keys & HidNpadButton_AnyUp) g_sel = (g_sel + g_game_count - 1) % g_game_count;
        else if (keys & HidNpadButton_AnyDown) g_sel = (g_sel + 1) % g_game_count;
        if (keys & (HidNpadButton_AnyUp | HidNpadButton_AnyDown)) showSelected();
        if ((keys & HidNpadButton_X) && !g_sel) toggleGlobal();
        else if (keys & HidNpadButton_X) editDefaults();
        else if (keys & (HidNpadButton_A | HidNpadButton_AnyRight)) startEditing();
    }

    if (g_scroll != g_scroll_to) {
        g_scroll += (g_scroll_to - g_scroll) * .35f;
        if (fabsf(g_scroll - g_scroll_to) < .5f) g_scroll = g_scroll_to;
        changed = true;
    }
    if (g_message_frames && !--g_message_frames) changed = true;
    return changed;
}

//-----------------------------------------------------------------------------
// Drawing
//-----------------------------------------------------------------------------

static const char* mhz(u32 hz, char out[24]) {
    const u32 tenths = (hz / 10000 + 5) / 10;
    if (tenths % 10) snprintf(out, 24, "%u.%u", (unsigned)(tenths / 10), (unsigned)(tenths % 10));
    else snprintf(out, 24, "%u", (unsigned)(tenths / 10));
    return out;
}

static void reading(float x, const char* label, const char* value, const char* unit, uint32_t color, const char* note) {
    drawText(x, 36, 17, FontRegular, DIM, label);
    float w = drawText(x, 76, 36, FontBold, color, value);
    drawText(x + w + 6, 76, 18, FontRegular, DIM, unit);
    if (note) drawText(x, 102, 15, FontRegular, DIM, note);
}

static void temperature(float x, const char* label, s16 dc, bool graded, const char* note) {
    char text[16] = "--";
    const bool known = dc != OVRCLOCK_TEMP_UNKNOWN;
    if (known) snprintf(text, sizeof(text), "%d", (dc + (dc < 0 ? -5 : 5)) / 10);
    uint32_t color = !known ? DIM : graded && dc >= HOT_DC ? HOT : graded && dc >= WARM_DC ? WARM : TEXT;
    reading(x, label, text, known ? "\u00b0C" : "", color, note);
}

static void drawReadings(void) {
    static const float xs[OvrModule_Count] = {48, 238, 428};
    char text[24], volts[24];
    for (int m = 0; m < OvrModule_Count; m++) {
        const bool known = g_status.current_hz[m] != 0;
        if (known) snprintf(text, sizeof(text), "%u", (unsigned)((g_status.current_hz[m] + 500000) / 1000000));
        reading(xs[m], g_clock_names[m], known ? text : "--", known ? "MHz" : "", known ? TEXT : DIM,
                g_status.target_hz[m] ? "Profile" : "Default");
    }
    const bool hot = g_status.soc_temp_dc != OVRCLOCK_TEMP_UNKNOWN && g_status.soc_temp_dc >= HOT_DC;
    const char* note = NULL;
    if (hot) note = (g_status.flags & OvrStatusFlag_Enabled) ? "Too hot: press Y" : "Too hot";
    else if (g_status.flags & OvrStatusFlag_VoltageKnown) {
        snprintf(volts, sizeof(volts), "CPU at %.3f V", g_status.cpu_voltage_uv / 1e6);
        note = volts;
    }
    temperature(640, "Chip", g_status.soc_temp_dc, true, note);
    temperature(800, "Board", g_status.pcb_temp_dc, false, NULL);

    const bool on = g_status.flags & OvrStatusFlag_Enabled;
    drawTextRight(PANEL_R, 36, 17, FontRegular, DIM, "Overclocking");
    drawTextRight(PANEL_R, 76, 36, FontBold, on ? TEXT : DIM, on ? "On" : "Off");
    if (g_status.flags & OvrStatusFlag_ModeKnown)
        drawTextRight(PANEL_R, 102, 15, FontRegular, DIM,
                      g_mode_names[(g_status.flags & OvrStatusFlag_Docked) ? OvrMode_Docked : OvrMode_Handheld]);
}

static void drawIcon(const Game* g, float x, float y, float size, bool light, bool grey) {
    if (g->icon) {
        drawImage(x, y, size, g->icon, ICON_SIDE, grey ? 70 : 255, BG);
        return;
    }
    drawRect(x, y, size, size, 0, light ? 0xd0d0cd : 0x34373a);
    if (g >= &g_games[FIRST_GAME]) return;
    // Not a game: three bars, for the three clocks.
    for (int i = 0; i < 3; i++)
        drawRect(x + size * .27f, y + size * (.3f + .17f * i), size * (.46f - .1f * i), size * .07f, 0,
                 light ? INK : grey ? OFF : TEXT);
}

static void drawList(void) {
    drawClip(0, LIST_Y, LIST_W, LIST_H);
    for (int i = 0; i < g_game_count; i++) {
        const float y = LIST_Y + i * ROW_H - g_scroll;
        if (y + ROW_H <= LIST_Y || y >= FOOT_Y) continue;
        const Game* g = &g_games[i];
        const bool grey = greyed(i), light = i == g_sel && !g_editing && !grey;
        if (i == g_sel) drawRect(0, y, LIST_W, ROW_H, 0, light ? TEXT : ROW);
        drawIcon(g, 48, y + 10, 47, light, grey);
        drawTextFit(112, i == 1 ? y + 41 : y + 30, 20, FontRegular, light ? INK : grey ? OFF : TEXT, g->name,
                    LIST_W - 112 - 20);
        if (!i)
            drawText(112, y + 52, 15, globalOn() ? FontBold : FontRegular, light ? INK_DIM : globalOn() ? TEXT : DIM,
                     globalOn() ? "On" : "Off");
        if (i < FIRST_GAME) continue;
        const bool own = g->profile.found && !allDefault(&g->profile);
        const char* note = own ? "Own clocks" : g->homebrew && !g->profile.found ? "Homebrew/other clocks"
                                                                                : "Game's default clocks";
        float w = drawText(112, y + 52, 15, FontRegular, light ? INK_DIM : grey ? OFF : own ? TEXT : DIM, note);
        if (g->id && g->id == g_status.program_id)
            drawText(112 + w + 16, y + 52, 15, FontBold, light ? INK : grey ? OFF : TEXT, "Running");
    }
    drawUnclip();
    if (scrollMax() > 0) {
        const float h = LIST_H * (float)LIST_H / (g_game_count * ROW_H);
        drawRect(LIST_W - 4, LIST_Y + g_scroll / scrollMax() * (LIST_H - h), 4, h, 0, OFF);
    }
    drawRect(LIST_W, LIST_Y, 1, LIST_H, 0, LINE);
}

static void drawTrack(int row, u32 hz) {
    const int m = row % OvrModule_Count;
    const float y = rowY(row);
    const bool focus = g_editing && row == g_row;
    const uint32_t color = focus ? TEXT : g_editing ? DIM : OFF;
    char text[24], value[32];
    if (focus) drawRect(PANEL_X - 16, y - 21, PANEL_R - PANEL_X + 32, 42, 0, ROW);
    drawText(PANEL_X, y + 7, 20, FontRegular, focus ? TEXT : greyed(g_sel) ? OFF : DIM, g_clock_names[m]);

    const int last = g_steps[m].count - 1, step = stepOf(m, hz);
    const float gap = last ? (float)(TRACK_R - TRACK_X) / last : 0;
    drawRect(TRACK_X, y - 1, TRACK_R - TRACK_X, 2, 0, focus ? OFF : 0x3c3f43);
    for (int i = 0; i <= last; i++) drawRect(TRACK_X + gap * i - 1, y - 5, 2, 10, 0, focus ? OFF : 0x3c3f43);
    if (step) drawRect(TRACK_X, y - 2, gap * step, 4, 0, color);
    drawRect(TRACK_X + gap * step - 5, y - 11, 10, 22, 2, color);

    if (hz) snprintf(value, sizeof(value), "%s MHz", mhz(hz, text));
    drawTextRight(PANEL_R, y + 7, 20, focus ? FontBold : FontRegular, greyed(g_sel) ? OFF : hz || focus ? TEXT : DIM, hz ? value : "Default");
}

static void drawPanel(void) {
    const Game* g = &g_games[g_sel];
    const OvrProfile* p = g_editing ? &g_edit : &g->profile;
    const bool grey = greyed(g_sel);
    const bool shared = !grey && g->homebrew && !g_editing && !g->profile.found;
    drawTextFit(PANEL_X, 174, 28, FontBold, grey ? OFF : TEXT, g->name, PANEL_R - PANEL_X);
    const char* note;
    if (g_editing) note = g_changed ? "Not saved yet. Press A to save." : "Left and Right change a clock";
    else if (g_sel == 0) note = globalOn() ? "On. Sets the clocks for everything, even with no game open."
                                           : "Off. Press X to use these clocks for everything.";
    else if (grey) note = "Not used while Global is on";
    else if (g_sel == 1) note = "Apps and games not listed here.";
    else note = shared ? "Homebrew opens through this game" : allDefault(p) ? "Game's default clocks" : "Own clocks";
    drawText(PANEL_X, 201, 17, FontRegular, DIM, note);
    if (g_message_frames) drawText(PANEL_X, 617, 18, FontBold, TEXT, g_message);
    if (shared) {
        drawText(PANEL_X, 264, 20, FontRegular, TEXT, "It uses the Homebrew/other clocks, even when you play the game itself.");
        drawText(PANEL_X, 296, 20, FontRegular, TEXT, "Press A to give it, and the homebrew in it, separate clocks.");
        return;
    }
    for (int mode = 0; mode < OvrMode_Count; mode++)
        drawText(PANEL_X, rowY(mode * OvrModule_Count) - 32, 17, FontBold, grey ? OFF : TEXT, g_mode_names[mode]);
    for (int row = 0; row < EDIT_ROWS; row++) drawTrack(row, p->hz[row / OvrModule_Count][row % OvrModule_Count]);
    if (g_message_frames) return;
    drawText(PANEL_X, 606, 16, FontRegular, DIM, "Higher clocks make the console hotter and drain the battery faster.");
    drawText(PANEL_X, 628, 16, FontRegular, DIM, "Nothing lowers them for you if it overheats.");
}

// A button and what it does. Returns where the next one starts.
static float hint(float x, const char* button, const char* text) {
    const float y = FOOT_Y + 30;
    drawRect(x, y - 13, 26, 26, 13, DIM);
    drawText(x + 13 - drawTextWidth(16, FontBold, button) / 2, y + 6, 16, FontBold, BG, button);
    return x + 34 + drawText(x + 34, y + 6, 17, FontRegular, TEXT, text) + 28;
}

static void drawFooter(void) {
    drawRect(0, FOOT_Y, LAYOUT_W, 1, 0, LINE);
    const char* toggle = (g_status.flags & OvrStatusFlag_Enabled) ? "Overclocking off" : "Overclocking on";
    float x = 48;
    if (g_editing) {
        x = hint(x, "A", "Save");
        x = hint(x, "B", "Cancel");
        x = hint(x, "X", g_row < OvrModule_Count ? "Copy to docked" : "Copy to handheld");
        if (g_games[g_sel].homebrew && g_games[g_sel].profile.found) x = hint(x, "\u2212", "Use Homebrew/other");
        x = hint(x, "Y", toggle);
    } else {
        if (!greyed(g_sel)) x = hint(x, "A", "Change clocks");
        if (!g_sel) x = hint(x, "X", globalOn() ? "Turn Global off" : "Turn Global on");
        else if (!greyed(g_sel)) x = hint(x, "X", "Default clocks");
        x = hint(x, "Y", toggle);
        x = hint(x, "+", "Exit");
    }
}

void uiDraw(void) {
    drawClear(BG);
    drawReadings();
    drawRect(0, TOP_H, LAYOUT_W, 1, 0, LINE);
    drawList();
    drawPanel();
    drawFooter();
}

void uiDrawError(Result rc, bool old) {
    char text[64];
    drawClear(BG);
    if (old) {
        drawText(48, 120, 28, FontBold, TEXT, "The overclock plugin is a different version");
        drawText(48, 172, 20, FontRegular, TEXT, "Open KaiHEN Updater and choose Reload kaiHEN, or restart the console.");
        drawText(48, 202, 20, FontRegular, TEXT, "If you still see this, copy the ovrclock.nso that came with this app to /kaihen/plugins.");
    } else {
        drawText(48, 120, 28, FontBold, TEXT, "The overclock plugin isn't running");
        drawText(48, 172, 20, FontRegular, TEXT, "Check that ovrclock.nso is in /kaihen/plugins on the SD card,");
        drawText(48, 202, 20, FontRegular, TEXT, "then restart the console. If kaiHEN is reloading, wait a moment and try again.");
        drawText(48, 252, 17, FontRegular, DIM, "/kaihen/plugin-status.txt says whether it started.");
    }
    snprintf(text, sizeof(text), "Error 0x%08X", (unsigned)rc);
    drawText(48, 280, 17, FontRegular, DIM, text);
    drawRect(0, FOOT_Y, LAYOUT_W, 1, 0, LINE);
    hint(hint(48, "A", "Try again"), "+", "Exit");
}
