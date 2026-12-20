// SPDX-License-Identifier: MIT
// ovrclock companion app: shows the clocks and edits the per-game profiles of
// the ovrclock kaiHEN plugin, through the plugin's IPC service.
//
// Service lookups: ldr:ro (kaiHEN's RO, to reach HEN and the plugin), ns:am2
// and set (installed games and their names, as local-update-tool uses them),
// and what every hbmenu app uses (display, input, SD). The app never asks for
// a service that might not exist on Switch 2; see the plugin's header comment.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <kaihen.h>
#include "draw.h"
#include "games.h"
#include "ui.h"

#define FB_W 1920
#define FB_H 1080
#define STATUS_REFRESH_NS 500000000ULL

static Service g_plugin;

//-----------------------------------------------------------------------------
// Plugin
//-----------------------------------------------------------------------------

static Result connectPlugin(void) {
    Service ro = {}, hen = {};
    Result rc = kaihenGetRoSession(&ro);
    if (R_SUCCEEDED(rc)) rc = kaihenOpenHomebrewSession(&ro, &hen);
    if (R_SUCCEEDED(rc)) {
        HenPluginName name = {};
        memcpy(name.name, OVRCLOCK_SERVICE_NAME, sizeof(OVRCLOCK_SERVICE_NAME));
        rc = henOpenPlugin(&hen, &name, &g_plugin);
    }
    if (serviceIsActive(&hen)) serviceClose(&hen);
    return rc;
}

static Result readStatus(void) {
    OvrStatus s = {};
    Result rc = serviceDispatchOut(&g_plugin, OvrCmd_GetStatus, s);
    if (R_SUCCEEDED(rc)) g_status = s;
    return rc;
}

Result beSetProfile(const OvrProfile* p) {
    return serviceDispatchIn(&g_plugin, OvrCmd_SetProfile, *p);
}

Result beClearProfile(u64 program_id) {
    return serviceDispatchIn(&g_plugin, OvrCmd_ClearProfile, program_id);
}

Result beSetEnabled(bool enabled) {
    u32 in = enabled;
    return serviceDispatchIn(&g_plugin, OvrCmd_SetEnabled, in);
}

Result beSetGlobal(bool on) {
    u32 in = on;
    return serviceDispatchIn(&g_plugin, OvrCmd_SetGlobal, in);
}

static void readProfile(Game* g) {
    OvrProfile p = {};
    if (R_SUCCEEDED(serviceDispatchInOut(&g_plugin, OvrCmd_GetProfile, g->id, p))) g->profile = p;
}

void beRefresh(void) {
    readStatus();
    for (int i = 0; i < g_game_count; i++) readProfile(&g_games[i]);
}

static void addGame(u64 id) {
    for (int i = 0; i < g_game_count; i++)
        if (g_games[i].id == id) return;
    if (g_game_count > MAX_GAMES) return;
    Game* g = &g_games[g_game_count++];
    g->id = id;
    snprintf(g->name, sizeof(g->name), "%016lX", id);  // until its name is read
    readProfile(g);
}

// Global, Homebrew/other, then the plugin's games (recently played, then profiled), then the
// rest of the installed games.
static void listGames(void) {
    addGame(OVRCLOCK_GLOBAL_PROFILE);
    strcpy(g_games[0].name, "Global");
    addGame(OVRCLOCK_DEFAULT_PROFILE);
    strcpy(g_games[1].name, "Homebrew/other");
    for (u32 i = 0; i < MAX_GAMES; i++) {
        u64 id = 0;
        if (R_FAILED(serviceDispatchInOut(&g_plugin, OvrCmd_GetGame, i, id))) break;
        if (id) addGame(id);
    }
    for (int i = 0; i < gamesInstalledCount(); i++) addGame(gamesInstalledId(i));
}

//-----------------------------------------------------------------------------
// Main loop
//-----------------------------------------------------------------------------

// Homebrew runs in the place of a game, and to the plugin it is that game. This app is homebrew,
// so when the title that runs is this process, the plugin learns which one that is.
static void findHomebrew(void) {
    if (g_status.flags & OvrStatusFlag_HomebrewKnown) return;  // kaiHEN tells the plugin itself
    u64 own = 0;
    if (g_status.program_id && R_SUCCEEDED(svcGetInfo(&own, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0)) &&
        own == g_status.program_id)
        serviceDispatchIn(&g_plugin, OvrCmd_AddHomebrew, own);
    for (u32 i = 0;; i++) {
        u64 id = 0;
        if (R_FAILED(serviceDispatchInOut(&g_plugin, OvrCmd_GetHomebrew, i, id))) break;
        for (int g = FIRST_GAME; g < g_game_count; g++)
            if (g_games[g].id == id) g_games[g].homebrew = true;
    }
}

static bool g_old_plugin;

static Result openPlugin(void) {
    g_old_plugin = false;
    Result rc = connectPlugin();
    if (R_FAILED(rc)) return rc;
    rc = readStatus();
    if (R_SUCCEEDED(rc) && g_status.version != OVRCLOCK_PROTOCOL_VERSION) {
        g_old_plugin = true;
        rc = MAKERESULT(Module_Libnx, LibnxError_IncompatSysVer);
    }
    if (R_FAILED(rc)) {
        serviceClose(&g_plugin);
        return rc;
    }
    for (u32 m = 0; m < OvrModule_Count; m++)
        serviceDispatchInOut(&g_plugin, OvrCmd_GetRange, m, g_range[m]);
    if (g_game_count) beRefresh();
    else {
        gamesOpen();
        listGames();
    }
    findHomebrew();
    uiInit();
    return rc;
}

static void readInput(PadState* pad, UiInput* in) {
    padUpdate(pad);
    *in = (UiInput){.down = padGetButtonsDown(pad), .held = padGetButtons(pad)};
    HidTouchScreenState touch = {};
    if (hidGetTouchScreenStates(&touch, 1) && touch.count > 0) {
        in->touching = true;
        in->x = touch.touches[0].x;  // the touch screen counts in 1280x720, like the layout
        in->y = touch.touches[0].y;
    }
}

int main(void) {
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();

    Framebuffer fb;
    if (R_FAILED(framebufferCreate(&fb, nwindowGetDefault(), FB_W, FB_H, PIXEL_FORMAT_RGBA_8888, 2))) return 1;
    framebufferMakeLinear(&fb);
    romfsInit();
    drawLoadFont(FontRegular, "romfs:/regular.ttf");
    drawLoadFont(FontBold, "romfs:/bold.ttf");

    Result rc = openPlugin();
    bool connected = R_SUCCEEDED(rc);

    int named = FIRST_GAME;  // games whose name and icon have been read; the ones before aren't games
    bool redraw = true;
    u64 last_refresh = armGetSystemTick();
    while (appletMainLoop()) {
        UiInput in;
        readInput(&pad, &in);
        if (in.down & HidNpadButton_Plus) break;
        if (connected) {
            if (uiUpdate(&in)) redraw = true;
            if (named < g_game_count) {  // one a frame, so the screen answers while they come in
                gamesRead(&g_games[named++]);
                redraw = true;
                if (named == g_game_count) gamesClose();
            }
            if (armTicksToNs(armGetSystemTick() - last_refresh) >= STATUS_REFRESH_NS) {
                rc = readStatus();
                if (R_FAILED(rc)) {  // the plugin stopped: don't leave old readings on screen
                    serviceClose(&g_plugin);
                    connected = false;
                }
                last_refresh = armGetSystemTick();
                redraw = true;
            }
        }
        else if (in.down & HidNpadButton_A) {
            rc = openPlugin();
            connected = R_SUCCEEDED(rc);
            redraw = true;
        }
        if (!redraw) {
            svcSleepThread(16000000);
            continue;
        }
        redraw = false;
        u32 stride;
        u32* pixels = framebufferBegin(&fb, &stride);
        drawTarget(pixels, FB_W, FB_H, stride / sizeof(u32));
        if (connected) uiDraw();
        else uiDrawError(rc, g_old_plugin);
        framebufferEnd(&fb);
    }

    if (connected) uiFlush();
    gamesClose();
    if (connected) serviceClose(&g_plugin);
    romfsExit();
    framebufferClose(&fb);
    return 0;
}
