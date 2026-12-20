// SPDX-License-Identifier: MIT
// The app's one screen: live readings on top, games on the left, the selected game's clocks on
// the right. It reaches the plugin only through the be* functions, which main.c implements for
// the console and tools/preview.c fakes on a PC.
#pragma once
#include <stdbool.h>
#include "ovrclock_ipc.h"

#define MAX_INSTALLED 256
#define MAX_GAMES (MAX_INSTALLED + 32)
#define NAME_SIZE 128
#define ICON_SIDE 96

typedef struct {
    u64 id;             // OVRCLOCK_DEFAULT_PROFILE for the first entry
    char name[NAME_SIZE];
    uint32_t* icon;     // ICON_SIDE squared, or NULL
    OvrProfile profile; // as saved; found = 0 when it has none of its own
    bool homebrew;      // homebrew runs in this title, so without a profile it uses g_games[0]'s
} Game;

extern Game g_games[MAX_GAMES + 1];
extern int g_game_count;
extern OvrStatus g_status;
extern OvrRange g_range[OvrModule_Count];

Result beSetProfile(const OvrProfile* profile);
Result beClearProfile(u64 program_id);
Result beSetEnabled(bool enabled);
void beRefresh(void);   // reads g_status and every game's profile again

typedef struct {
    u64 down, held;     // HidNpadButton_*
    bool touching;
    int x, y;           // layout pixels, valid while touching
} UiInput;

void uiInit(void);               // after g_games and g_range are filled in
bool uiUpdate(const UiInput* in); // true: the screen changed
void uiDraw(void);
void uiDrawError(Result rc, bool old);  // the plugin can't be reached, or is another version
