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
#define SAVE_AFTER 40  // frames without a change before a slider's new rate is saved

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


// Where the controller is: the Overclocking switch in the top bar, the list, or an item in the
// right-hand panel. A slider that has been picked with A takes Left and Right until A again.
typedef enum { FocusSwitch, FocusList, FocusPanel } Focus;

// The panel's items, in order, for the selected entry. Up and Down go from row to row; the
// buttons share one row, and Left and Right go between them. Left from the first item of a row
// goes back to the list.
typedef enum {
    ItemGlobal,      // Global's own on/off switch
    ItemSlider,      // arg: row
    ItemDefaults,    // every clock back to default
    ItemCopyDocked,  // handheld clocks to docked
    ItemCopyHandheld,
    ItemSeparate,    // a title that homebrew runs in: clocks of its own
    ItemShared,      // and back to the Homebrew/other clocks
} ItemKind;
typedef struct {
    ItemKind kind;
    int arg, line;   // line: items on the same line share a row for Up and Down
    float x, y, w, h;
} Item;
#define MAX_ITEMS 16

static Focus g_focus = FocusList;
static int g_sel;            // the list entry
static int g_item;           // the panel item, while the panel has the focus
static bool g_grabbed;       // the focused slider takes Left and Right
static OvrProfile g_edit;    // the selected entry's clocks, as shown and changed
static int g_save_in;        // frames until g_edit is saved; 0: nothing waiting
static float g_scroll, g_scroll_to;
static char g_message[96];
static int g_message_frames;
static Item g_items[MAX_ITEMS];
static int g_item_count;

static struct {
    bool on, moved;
    int slider;  // the slider being dragged, or -1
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

static bool globalOn(void) {
    return g_status.flags & OvrStatusFlag_Global;
}

// While Global is on, the other entries are greyed out and can't be changed.
static bool greyed(int i) {
    return i && globalOn();
}

static bool allDefault(const OvrProfile* p) {
    for (int i = 0; i < EDIT_ROWS; i++)
        if (p->hz[i / OvrModule_Count][i % OvrModule_Count]) return false;
    return true;
}

// A title that homebrew runs in, without clocks of its own: it uses Homebrew/other's.
static bool shared(const Game* g) {
    return g->homebrew && !g->profile.found;
}

//-----------------------------------------------------------------------------
// Changes. Every change is saved straight away; a slider's after a moment, so that stepping
// through the rates doesn't write the settings file at each one.
//-----------------------------------------------------------------------------

static void loadEdit(void) {
    g_edit = g_games[g_sel].profile;
    g_edit.program_id = g_games[g_sel].id;
    g_save_in = 0;
}

// Without a profile, a game runs at its default clocks, Global and Homebrew/other set nothing,
// and a title that homebrew runs in uses Homebrew/other's. So only that title keeps a profile
// that is all default.
static void save(void) {
    g_save_in = 0;
    const Game* g = &g_games[g_sel];
    Result rc = allDefault(&g_edit) && !g->homebrew ? beClearProfile(g_edit.program_id)
                                                    : (g_edit.found = 1, beSetProfile(&g_edit));
    if (R_FAILED(rc)) report(rc, NULL);
    beRefresh();
    loadEdit();
}

void uiFlush(void) {
    if (g_save_in) save();
}

static void setRate(int row, int step) {
    const int m = row % OvrModule_Count;
    if (step < 0 || step >= g_steps[m].count) return;
    u32* hz = &g_edit.hz[row / OvrModule_Count][m];
    if (*hz == g_steps[m].hz[step]) return;
    *hz = g_steps[m].hz[step];
    g_save_in = SAVE_AFTER;
}

static void selectEntry(int i) {
    uiFlush();
    g_sel = i;
    loadEdit();
}

static void toggleEnabled(void) {
    const bool on = !(g_status.flags & OvrStatusFlag_Enabled);
    report(beSetEnabled(on), on ? "Overclocking is on." : "Overclocking is off. Everything runs at default clocks.");
    beRefresh();
}

static void toggleGlobal(void) {
    const bool on = !globalOn();
    report(beSetGlobal(on), on ? "Global is on. It sets the clocks for everything."
                               : "Global is off. Each profile works again.");
    beRefresh();
}

//-----------------------------------------------------------------------------
// The panel's items
//-----------------------------------------------------------------------------

static float rowY(int row) {
    return 262.f + row * 40 + (row >= OvrModule_Count ? 48 : 0);
}

#define BUTTON_Y 562
#define BUTTON_H 40

static float buttonWidth(const char* label) {
    return drawTextWidth(17, FontRegular, label) + 36;
}

static const char* itemLabel(const Item* it) {
    switch (it->kind) {
    case ItemDefaults: return "Default clocks";
    case ItemCopyDocked: return "Copy handheld to docked";
    case ItemCopyHandheld: return "Copy docked to handheld";
    case ItemSeparate: return "Give it separate clocks";
    case ItemShared: return "Use Homebrew/other";
    default: return "";
    }
}

static void addItem(ItemKind kind, int arg, int line, float x, float y, float w, float h) {
    if (g_item_count < MAX_ITEMS) g_items[g_item_count++] = (Item){kind, arg, line, x, y, w, h};
}

static void addButtons(int line, const ItemKind* kinds, int count, float y) {
    float x = PANEL_X;
    for (int i = 0; i < count; i++) {
        Item it = {.kind = kinds[i]};
        const float w = buttonWidth(itemLabel(&it));
        addItem(kinds[i], 0, line, x, y, w, BUTTON_H);
        x += w + 12;
    }
}

static void buildItems(void) {
    g_item_count = 0;
    const Game* g = &g_games[g_sel];
    if (greyed(g_sel)) return;
    int line = 0;
    if (g_sel == 0) addItem(ItemGlobal, 0, line++, PANEL_R - 96, 150, 96, 40);
    if (shared(g)) {
        const ItemKind b[] = {ItemSeparate};
        addButtons(line, b, 1, 320);
        return;
    }
    for (int row = 0; row < EDIT_ROWS; row++)
        addItem(ItemSlider, row, line++, PANEL_X - 16, rowY(row) - 20, PANEL_R - PANEL_X + 32, 40);
    const ItemKind with_shared[] = {ItemDefaults, ItemCopyDocked, ItemCopyHandheld, ItemShared};
    addButtons(line, with_shared, g->homebrew ? 4 : 3, BUTTON_Y);
}

static Item* focused(void) {
    return g_focus == FocusPanel && g_item < g_item_count ? &g_items[g_item] : NULL;
}

static void press(Item* it) {
    switch (it->kind) {
    case ItemGlobal: toggleGlobal(); break;
    case ItemSlider:
        g_grabbed = !g_grabbed;
        if (!g_grabbed) uiFlush();
        break;
    case ItemDefaults:
        memset(g_edit.hz, 0, sizeof(g_edit.hz));
        save();
        say("Every clock is back to default.");
        break;
    case ItemCopyDocked:
    case ItemCopyHandheld: {
        const int to = it->kind == ItemCopyDocked ? OvrMode_Docked : OvrMode_Handheld;
        memcpy(g_edit.hz[to], g_edit.hz[!to], sizeof(g_edit.hz[to]));
        save();
        say(to == OvrMode_Docked ? "Docked now has the handheld clocks." : "Handheld now has the docked clocks.");
        break;
    }
    case ItemSeparate:
        memset(g_edit.hz, 0, sizeof(g_edit.hz));
        save();
        say("It has separate clocks now, starting at default.");
        g_item = 0;
        break;
    case ItemShared:
        report(beClearProfile(g_edit.program_id), "It uses the Homebrew/other clocks again.");
        beRefresh();
        loadEdit();
        g_item = 0;
        break;
    }
}

// The item on the next line up or down, nearest across.
static int itemOnLine(int from, int dir) {
    const Item* f = &g_items[from];
    int best = -1;
    for (int i = 0; i < g_item_count; i++) {
        if (g_items[i].line != f->line + dir) continue;
        if (best < 0 || fabsf(g_items[i].x - f->x) < fabsf(g_items[best].x - f->x)) best = i;
    }
    return best;
}

//-----------------------------------------------------------------------------
// Input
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

static void enterPanel(void) {
    buildItems();
    if (!g_item_count) {
        if (greyed(g_sel)) say("Turn Global off to change this.");
        return;
    }
    g_focus = FocusPanel;
    g_item = 0;
}

static void leavePanel(void) {
    g_grabbed = false;
    uiFlush();
    g_focus = FocusList;
}

static void keysList(u64 keys) {
    if (keys & HidNpadButton_AnyUp) {
        if (g_sel == 0) g_focus = FocusSwitch;
        else selectEntry(g_sel - 1);
    } else if (keys & HidNpadButton_AnyDown) {
        if (g_sel + 1 < g_game_count) selectEntry(g_sel + 1);
    } else if (keys & (HidNpadButton_A | HidNpadButton_AnyRight)) {
        enterPanel();
    }
    showSelected();
}

static void keysPanel(u64 keys) {
    buildItems();
    if (!g_item_count) {
        leavePanel();
        return;
    }
    if (g_item >= g_item_count) g_item = g_item_count - 1;
    Item* it = &g_items[g_item];
    if (g_grabbed) {
        const int m = it->arg % OvrModule_Count, step = stepOf(m, g_edit.hz[it->arg / OvrModule_Count][m]);
        if (keys & HidNpadButton_AnyLeft) setRate(it->arg, step - 1);
        else if (keys & HidNpadButton_AnyRight) setRate(it->arg, step + 1);
        else if (keys & (HidNpadButton_A | HidNpadButton_B | HidNpadButton_AnyUp | HidNpadButton_AnyDown)) {
            g_grabbed = false;
            uiFlush();
        }
        return;
    }
    if (keys & HidNpadButton_A) press(it);
    else if (keys & HidNpadButton_B) leavePanel();
    else if (keys & (HidNpadButton_AnyUp | HidNpadButton_AnyDown)) {
        int next = itemOnLine(g_item, (keys & HidNpadButton_AnyUp) ? -1 : 1);
        if (next >= 0) g_item = next;
    } else if (keys & HidNpadButton_AnyLeft) {
        if (g_item > 0 && g_items[g_item - 1].line == it->line) g_item--;
        else leavePanel();
    } else if (keys & HidNpadButton_AnyRight) {
        if (g_item + 1 < g_item_count && g_items[g_item + 1].line == it->line) g_item++;
    }
}

static bool inside(const Item* it, int x, int y) {
    return x >= it->x && x < it->x + it->w && y >= it->y && y < it->y + it->h;
}

static bool onSwitch(int x, int y) {
    return x >= PANEL_R - 160 && y < TOP_H;
}

static void sliderTo(int row, int x) {
    const int last = g_steps[row % OvrModule_Count].count - 1;
    int step = (int)lroundf((float)(x - TRACK_X) / (TRACK_R - TRACK_X) * last);
    setRate(row, step < 0 ? 0 : step > last ? last : step);
}

static void tap(int x, int y) {
    if (onSwitch(x, y)) {
        g_focus = FocusSwitch;
        toggleEnabled();
        return;
    }
    if (y < LIST_Y || y >= FOOT_Y) return;
    if (x < LIST_W) {
        int i = (int)((y - LIST_Y + g_scroll) / ROW_H);
        if (i < 0 || i >= g_game_count) return;
        leavePanel();
        selectEntry(i);
        showSelected();
        return;
    }
    buildItems();
    for (int i = 0; i < g_item_count; i++)
        if (inside(&g_items[i], x, y) && g_items[i].kind != ItemSlider) {
            g_focus = FocusPanel;
            g_grabbed = false;
            g_item = i;
            press(&g_items[i]);
            return;
        }
    if (!g_item_count && greyed(g_sel)) say("Turn Global off to change this.");
}

// Sliders follow the finger; everything else answers when it lifts.
static bool touch(const UiInput* in) {
    if (in->touching) {
        if (!g_touch.on) {
            g_touch = (typeof(g_touch)){.on = true, .slider = -1, .x0 = in->x, .y0 = in->y, .scroll = g_scroll};
            buildItems();
            for (int i = 0; i < g_item_count; i++)
                if (g_items[i].kind == ItemSlider && inside(&g_items[i], in->x, in->y) && in->x >= TRACK_X - 24) {
                    g_touch.slider = g_items[i].arg;
                    g_focus = FocusPanel;
                    g_item = i;
                    g_grabbed = false;
                }
        }
        g_touch.x = in->x;
        g_touch.y = in->y;
        if (g_touch.slider >= 0) sliderTo(g_touch.slider, in->x);
        else {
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
    if (g_touch.slider >= 0) uiFlush();
    else if (!g_touch.moved) tap(g_touch.x, g_touch.y);
    return true;
}

bool uiUpdate(const UiInput* in) {
    static bool started;
    if (!started) {
        started = true;
        loadEdit();
    }
    bool changed = touch(in);
    const u64 keys = repeating(in);
    if (keys) changed = true;

    if (g_focus == FocusSwitch) {
        if (keys & HidNpadButton_A) toggleEnabled();
        else if (keys & (HidNpadButton_AnyDown | HidNpadButton_B)) g_focus = FocusList;
    } else if (g_focus == FocusList) {
        keysList(keys);
    } else {
        keysPanel(keys);
    }

    if (g_save_in && !g_grabbed && !g_touch.on && !--g_save_in) {
        save();
        changed = true;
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
    if (hot) note = (g_status.flags & OvrStatusFlag_Enabled) ? "Too hot: turn overclocking off" : "Too hot";
    else if (g_status.flags & OvrStatusFlag_VoltageKnown) {
        snprintf(volts, sizeof(volts), "CPU at %.3f V", g_status.cpu_voltage_uv / 1e6);
        note = volts;
    }
    temperature(640, "Chip", g_status.soc_temp_dc, true, note);
    temperature(800, "Board", g_status.pcb_temp_dc, false, NULL);

    const bool on = g_status.flags & OvrStatusFlag_Enabled, focus = g_focus == FocusSwitch;
    if (focus) drawRect(PANEL_R - 148, 14, 164, 98, 0, TEXT);
    drawTextRight(PANEL_R, 36, 17, FontRegular, focus ? INK_DIM : DIM, "Overclocking");
    drawTextRight(PANEL_R, 76, 36, FontBold, focus ? INK : on ? TEXT : DIM, on ? "On" : "Off");
    if (g_status.flags & OvrStatusFlag_ModeKnown)
        drawTextRight(PANEL_R, 102, 15, FontRegular, focus ? INK_DIM : DIM,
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
        const bool grey = greyed(i), light = i == g_sel && g_focus == FocusList;
        if (i == g_sel) drawRect(0, y, LIST_W, ROW_H, 0, light ? TEXT : ROW);
        drawIcon(g, 48, y + 10, 47, light, grey && !light);
        const uint32_t name = light ? INK : grey ? OFF : TEXT, sub = light ? INK_DIM : grey ? OFF : DIM;
        const bool hb_running = i == 1 && (g_status.flags & OvrStatusFlag_HomebrewRunning);
        if (hb_running) drawText(112, y + 52, 15, FontBold, light ? INK : grey ? OFF : TEXT, "Running");
        drawTextFit(112, i == 1 && !hb_running ? y + 41 : y + 30, 20, FontRegular, name, g->name, LIST_W - 112 - 20);
        if (!i)
            drawText(112, y + 52, 15, globalOn() ? FontBold : FontRegular, globalOn() && !light ? TEXT : sub,
                     globalOn() ? "On" : "Off");
        if (i < FIRST_GAME) continue;
        const bool own = g->profile.found && !allDefault(&g->profile);
        const char* note = own ? "Own clocks" : shared(g) ? "Homebrew/other clocks" : "Game's default clocks";
        float w = drawText(112, y + 52, 15, FontRegular, own && !light && !grey ? TEXT : sub, note);
        if (g->id == g_status.program_id && !(g_status.flags & OvrStatusFlag_HomebrewRunning))
            drawText(112 + w + 16, y + 52, 15, FontBold, light ? INK : grey ? OFF : TEXT, "Running");
    }
    drawUnclip();
    if (scrollMax() > 0) {
        const float h = LIST_H * (float)LIST_H / (g_game_count * ROW_H);
        drawRect(LIST_W - 4, LIST_Y + g_scroll / scrollMax() * (LIST_H - h), 4, h, 0, OFF);
    }
    drawRect(LIST_W, LIST_Y, 1, LIST_H, 0, LINE);
}

static void drawSlider(const Item* it, bool focus) {
    const int row = it->arg, m = row % OvrModule_Count;
    const u32 hz = g_edit.hz[row / OvrModule_Count][m];
    const float y = rowY(row);
    const bool grab = focus && g_grabbed, grey = greyed(g_sel);
    char text[24], value[32];
    if (focus) drawRect(it->x, it->y, it->w, it->h, 0, grab ? 0x3a3d41 : ROW);
    drawText(PANEL_X, y + 7, 20, FontRegular, focus ? TEXT : grey ? OFF : DIM, g_clock_names[m]);

    const int last = g_steps[m].count - 1, step = stepOf(m, hz);
    const float gap = last ? (float)(TRACK_R - TRACK_X) / last : 0;
    const uint32_t color = grab ? TEXT : focus ? DIM : grey ? 0x3c3f43 : OFF, groove = focus ? OFF : 0x3c3f43;
    drawRect(TRACK_X, y - 1, TRACK_R - TRACK_X, 2, 0, groove);
    for (int i = 0; i <= last; i++) drawRect(TRACK_X + gap * i - 1, y - 5, 2, 10, 0, groove);
    if (step) drawRect(TRACK_X, y - 2, gap * step, 4, 0, color);
    const float knob = grab ? 7 : 5;
    drawRect(TRACK_X + gap * step - knob, y - 11 - (grab ? 2 : 0), knob * 2, grab ? 26 : 22, 2, color);

    if (hz) snprintf(value, sizeof(value), "%s MHz", mhz(hz, text));
    drawTextRight(PANEL_R, y + 7, 20, grab ? FontBold : FontRegular, grey ? OFF : hz || focus ? TEXT : DIM,
                  hz ? value : "Default");
}

static void drawButton(const Item* it, bool focus) {
    drawRect(it->x, it->y, it->w, it->h, 6, focus ? TEXT : ROW);
    drawText(it->x + 18, it->y + 26, 17, FontRegular, focus ? INK : TEXT, itemLabel(it));
}

static void drawGlobalSwitch(const Item* it, bool focus) {
    const bool on = globalOn();
    drawRect(it->x, it->y, it->w, it->h, 6, focus ? TEXT : ROW);
    drawText(it->x + it->w / 2 - drawTextWidth(17, FontBold, on ? "On" : "Off") / 2, it->y + 26, 17, FontBold,
             focus ? INK : on ? TEXT : DIM, on ? "On" : "Off");
}

static void drawPanel(void) {
    const Game* g = &g_games[g_sel];
    const bool grey = greyed(g_sel);
    buildItems();
    drawTextFit(PANEL_X, 174, 28, FontBold, grey ? OFF : TEXT, g->name, PANEL_R - PANEL_X - (g_sel ? 0 : 120));
    const char* note;
    if (g_sel == 0) note = globalOn() ? "Sets the clocks for everything, even with no game open." : "Off. Turn it on to use these clocks for everything.";
    else if (grey) note = "Not used while Global is on";
    else if (g_sel == 1) note = "Apps and games not listed here.";
    else note = shared(g) ? "Homebrew opens through this game" : allDefault(&g_edit) ? "Game's default clocks" : "Own clocks";
    drawText(PANEL_X, 201, 17, FontRegular, DIM, note);
    if (g_message_frames) drawText(PANEL_X, 640, 18, FontBold, TEXT, g_message);
    if (shared(g) && !grey) {
        drawText(PANEL_X, 262, 20, FontRegular, TEXT, "It uses the Homebrew/other clocks, even when you play the game itself.");
        drawText(PANEL_X, 292, 20, FontRegular, TEXT, "It and the homebrew in it can have their own instead:");
    } else {
        for (int mode = 0; mode < OvrMode_Count; mode++)
            drawText(PANEL_X, rowY(mode * OvrModule_Count) - 26, 17, FontBold, grey ? OFF : TEXT, g_mode_names[mode]);
        if (grey)  // nothing to pick, but the clocks are still shown
            for (int row = 0; row < EDIT_ROWS; row++) {
                Item it = {ItemSlider, row, 0, PANEL_X - 16, rowY(row) - 20, PANEL_R - PANEL_X + 32, 40};
                drawSlider(&it, false);
            }
        if (!g_message_frames)
            drawText(PANEL_X, 640, 16, FontRegular, DIM, "Higher clocks make the console hotter. Nothing lowers them for you if it overheats.");
    }
    for (int i = 0; i < g_item_count; i++) {
        const Item* it = &g_items[i];
        const bool focus = it == focused();
        if (it->kind == ItemSlider) drawSlider(it, focus);
        else if (it->kind == ItemGlobal) drawGlobalSwitch(it, focus);
        else drawButton(it, focus);
    }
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
    float x = 48;
    const Item* it = focused();
    if (g_focus == FocusSwitch) x = hint(x, "A", (g_status.flags & OvrStatusFlag_Enabled) ? "Turn overclocking off" : "Turn overclocking on");
    else if (g_focus == FocusList) x = hint(x, "A", greyed(g_sel) ? "Show" : "Open");
    else if (it && it->kind == ItemSlider) x = hint(x, "A", g_grabbed ? "Done (Left and Right change it)" : "Change");
    else x = hint(x, "A", "Select");
    hint(x, "+", "Exit");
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
