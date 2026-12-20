// SPDX-License-Identifier: MIT
// Installed games, their names and icons (ns), as local-update-tool reads them.
#pragma once
#include "ui.h"

void gamesOpen(void);
int gamesInstalledCount(void);
u64 gamesInstalledId(int index);
void gamesRead(Game* game);  // fills in the name and icon, if the console has them
void gamesClose(void);       // may be called twice
