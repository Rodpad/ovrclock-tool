// SPDX-License-Identifier: MIT
// The temperature record: while a title runs or the global profile is on, a line every 10 s in
// sdmc:/ovrclock/temps.csv, about 20 KB an hour. A full file becomes
// temps-old.csv, replacing the one before it. Included by main.c only.
#pragma once

#define TEMPS_PATH "/ovrclock/temps.csv"
#define TEMPS_OLD_PATH "/ovrclock/temps-old.csv"
#define TEMPS_MAX_SIZE (512 * 1024)
#define TEMPS_EVERY 5  // sensor reads (2 s each) to a line

static const char g_temps_header[] =
    "uptime_s,chip_c,chip_peak_c,board_c,cpu_mhz,gpu_mhz,mem_mhz,mode,title\n";

typedef struct {
    u32 reads;
    s16 peak;  // highest chip reading since the last line
} TempRecord;

static int formatTemp(char* out, size_t size, s16 dc) {
    if (dc == OVRCLOCK_TEMP_UNKNOWN) return snprintf(out, size, ",");
    const int abs_dc = dc < 0 ? -dc : dc;
    return snprintf(out, size, "%s%d.%d,", dc < 0 ? "-" : "", abs_dc / 10, abs_dc % 10);
}

static void writeTemps(FsFileSystem* sd, const char* line, size_t len) {
    fsFsCreateFile(sd, TEMPS_PATH, 0, 0);
    FsFile file;
    if (R_FAILED(fsFsOpenFile(sd, TEMPS_PATH, FsOpenMode_Write | FsOpenMode_Append, &file))) return;
    s64 size = 0;
    if (R_SUCCEEDED(fsFileGetSize(&file, &size))) {
        if (size == 0 && R_SUCCEEDED(fsFileWrite(&file, 0, g_temps_header, sizeof(g_temps_header) - 1, 0)))
            size = sizeof(g_temps_header) - 1;
        fsFileWrite(&file, size, line, len, FsWriteOption_Flush);
        size += len;
    }
    fsFileClose(&file);
    if (size >= TEMPS_MAX_SIZE) {
        fsFsDeleteFile(sd, TEMPS_OLD_PATH);
        fsFsRenameFile(sd, TEMPS_PATH, TEMPS_OLD_PATH);
    }
}

// Call after every sensor read. sd: NULL without an SD card.
static void recordTemps(TempRecord* r, FsFileSystem* sd, u64 uptime_s, s16 chip, s16 board,
                        const u32 hz[OvrModule_Count], const char* mode, u64 title, bool always) {
    if (!title && !always) {
        *r = (TempRecord){0};
        return;
    }
    if (r->reads == 0 || chip > r->peak) r->peak = chip;  // unknown is the lowest value
    if (++r->reads < TEMPS_EVERY) return;
    const s16 peak = r->peak;
    r->reads = 0;
    if (!sd) return;
    char line[160];
    int n = snprintf(line, sizeof(line), "%lu,", uptime_s);
    n += formatTemp(line + n, sizeof(line) - n, chip);
    n += formatTemp(line + n, sizeof(line) - n, peak);
    n += formatTemp(line + n, sizeof(line) - n, board);
    n += snprintf(line + n, sizeof(line) - n, "%u,%u,%u,%s,%016lX\n", hz[OvrModule_Cpu] / 1000000,
                  hz[OvrModule_Gpu] / 1000000, hz[OvrModule_Mem] / 1000000, mode, title);
    writeTemps(sd, line, n);
}
