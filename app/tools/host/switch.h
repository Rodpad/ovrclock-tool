// Just enough of libnx to build the screen code on a PC (tools/preview.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int16_t s16; typedef int32_t s32; typedef u32 Result;
#define BIT(n) (1U << (n))
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)
enum {
    HidNpadButton_A = BIT(0), HidNpadButton_B = BIT(1), HidNpadButton_X = BIT(2), HidNpadButton_Y = BIT(3),
    HidNpadButton_Plus = BIT(10), HidNpadButton_Minus = BIT(11), HidNpadButton_AnyLeft = BIT(12),
    HidNpadButton_AnyUp = BIT(13), HidNpadButton_AnyRight = BIT(14), HidNpadButton_AnyDown = BIT(15),
};
