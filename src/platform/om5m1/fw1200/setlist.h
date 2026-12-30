/* The settings om5m1.settings writes and reads (omk_om5m1.h; drv.c): the picture settings of the stock picture modes
 * and white balance, each with the values its stock descriptor allows (table 0x6050a2a0, 1439 entries, static; E144 1.2).
 * Color/Mono Profiles 1..3 (904..1029) are excluded because OM-5 Mk1 lacks them (910 and 1026 have no descriptor).
 * The camera saves its settings to flash itself: only values the stock firmware can produce go in. Plain C. */
#ifndef SETLIST_H
#define SETLIST_H

#include "omk_types.h"

#define SL_WRITE_MAX 32

/* White balance (E144 v1.2 descriptor table 0x6050a2a0):
 * WB mode 1550 (Still) / 1551 (Movie): 13 values (typ=6)
 * WB A-B / G-M shifts 1552..1603: Still A-B 1552..1564, Still G-M 1565..1577,
 *   Movie A-B 1578..1590, Movie G-M 1591..1603, all -7..7 (typ=4)
 * Kelvin 1604 (Still) / 1605 (Movie): 56 values 2000..14000 (typ=5) */
static const u16 sl_wb_modes[] = {0, 6, 8, 7, 1, 3, 18, 17, 13, 14, 15, 16, 9};
static const u16 sl_kelvin[] = {
    2000, 2050, 2100, 2150, 2200, 2250, 2300, 2350, 2400, 2450, 2500, 2550, 2600, 2650, 2700, 2750, 2800, 2900, 3000,
    3100, 3200, 3300, 3400, 3500, 3600, 3700, 3800, 3900, 4000, 4200, 4400, 4600, 4800, 5000, 5200, 5400, 5600, 5800,
    6000, 6200, 6400, 6600, 6800, 7000, 7400, 7800, 8200, 8600, 9000, 9400, 9800, 10000, 11000, 12000, 13000, 14000};
#define SL_WB_MODE 1550
#define SL_WB_MODE_MOV 1551
#define SL_WB_SHIFT_LO 1552
#define SL_WB_SHIFT_HI 1603
#define SL_WB_KELVIN 1604
#define SL_WB_KELVIN_MOV 1605

static inline int sl_in(const u16 *list, u32 n, s32 v)
{
    u32 i;

    for (i = 0; i < n; i++)
        if ((s32)list[i] == v)
            return 1;
    return 0;
}

/* The stock picture modes' own settings (E144 v1.2, descriptor table 0x6050a2a0).
 * Bleach Bypass I/II and Instant Film are 1425..1426 and 1439 on E144 (shifted from om5m2's 1461..1462 and 1475). */
static const struct { u16 first, last; s16 lo, hi; u16 set; } sl_stock[] = {
    {117, 125, -2, 2, 0}, {126, 127, -2, 2, 0}, {181, 183, -2, 2, 0}, {295, 297, -2, 2, 0},
    {310, 315, 0, 3, 0}, {298, 298, -1, 1, 0}, {128, 129, 0, 4, 0}, {460, 463, 0, 4, 0}, {882, 885, 0, 4, 0},
    {369, 369, 0, 9, 0xff}, {868, 868, 0, 9, 0xff},             /* Pop Art I, II */
    {373, 373, 0, 9, 0x31},                                       /* Soft Focus */
    {374, 374, 0, 9, 0xdf}, {869, 869, 0, 9, 0xdf},             /* Pale & Light Color I, II */
    {377, 377, 0, 9, 0xc9},                                       /* Light Tone */
    {370, 370, 0, 9, 0x1d}, {870, 870, 0, 9, 0x1d},             /* Grainy Film I, II */
    {371, 371, 0, 9, 0x09}, {871, 872, 0, 9, 0x09},             /* Pin Hole I, II, III */
    {378, 378, 0, 9, 0x09}, {873, 873, 0, 9, 0x09},             /* Diorama I, II */
    {375, 375, 0, 9, 0xdd}, {874, 874, 0, 9, 0xdd},             /* Cross Process I, II */
    {376, 376, 0, 9, 0xdf},                                       /* Gentle Sepia */
    {372, 372, 0, 9, 0xfd}, {875, 875, 0, 9, 0xfd},             /* Dramatic Tone I, II */
    {379, 379, 0, 9, 0x3f}, {876, 876, 0, 9, 0x3f},             /* Key Line I, II */
    {466, 466, 0, 9, 0x1f}, {877, 877, 0, 9, 0x1f},             /* Watercolor I, II */
    {659, 659, 0, 9, 0x3ff}, {878, 879, 0, 9, 0x3ff},           /* Vintage I, II, III */
    {661, 661, 0, 9, 0xff}, {880, 881, 0, 9, 0xff},             /* Partial Color I, II, III */
    {1425, 1426, 0, 9, 0x3ff}, {1439, 1439, 0, 9, 0x3ff},       /* Bleach Bypass I, II; Instant Film */
};

/* 1 - `cell` is a stock mode's own setting; with v, also 1 only if v is one of its values */
static inline int sl_stock_cell(u32 cell, const s32 *v)
{
    u32 i;

    for (i = 0; i < sizeof(sl_stock) / sizeof(sl_stock[0]); i++)
        if (cell >= sl_stock[i].first && cell <= sl_stock[i].last) {
            if (!v)
                return 1;
            if (*v < sl_stock[i].lo || *v > sl_stock[i].hi)
                return 0;
            return !sl_stock[i].set || (sl_stock[i].set >> *v & 1);
        }
    return 0;
}

/* 1 - the cell is one om5m1.settings knows (any value) */
static inline int sl_cell_known(u32 cell)
{
    return sl_stock_cell(cell, 0) ||
           cell == SL_WB_MODE || cell == SL_WB_MODE_MOV ||
           cell == SL_WB_KELVIN || cell == SL_WB_KELVIN_MOV ||
           (cell >= SL_WB_SHIFT_LO && cell <= SL_WB_SHIFT_HI);
}

static inline int sl_cell_ok(u32 cell, s32 v)
{
    if (cell == SL_WB_MODE || cell == SL_WB_MODE_MOV)
        return sl_in(sl_wb_modes, sizeof(sl_wb_modes) / sizeof(sl_wb_modes[0]), v);
    if (cell == SL_WB_KELVIN || cell == SL_WB_KELVIN_MOV)
        return sl_in(sl_kelvin, sizeof(sl_kelvin) / sizeof(sl_kelvin[0]), v);
    if (cell >= SL_WB_SHIFT_LO && cell <= SL_WB_SHIFT_HI)
        return v >= -7 && v <= 7;
    if (sl_stock_cell(cell, 0))
        return sl_stock_cell(cell, &v);
    return 0;
}

/* 0 - every pair may be written; -1 - none may (no pairs, too many, or one cell or value outside the list) */
static inline int sl_cells_ok(const u16 *cells, const s16 *values, u32 n)
{
    u32 i;

    if (!cells || !values || !n || n > SL_WRITE_MAX)
        return -1;
    for (i = 0; i < n; i++)
        if (!sl_cell_ok(cells[i], values[i]))
            return -1;
    return 0;
}

/* 1 - one of the pairs is a stock mode's own setting */
static inline int sl_cells_stock(const u16 *cells, u32 n)
{
    u32 i;

    for (i = 0; i < n; i++)
        if (sl_stock_cell(cells[i], 0))
            return 1;
    return 0;
}

#endif
