/* The lens of the look's stills (core/lens.c): lens types with their variants, their tables on the card, the image
 * engine's programs, the look owner's choice (API 21). The effect itself is the optics layer's (opticsdrv.c's worker,
 * the DSP service). */
#ifndef OMK_LENS_H
#define OMK_LENS_H

#include "omk_api.h"

/* A lens table (OLNS, little-endian): a head of 32 bytes {"OLNS", u16 version 1, u16 records, char name[16], u16 N0 x 10,
 * u16 flags, u32 CRC-32 of the records}, then the records - one f-number at one layer width each, a multiple of 16
 * bytes: {u16 bytes, u16 N x 10, u16 the layer's width, u8 mode (0 layer, 1 attenuate, 2 replace, 3 raw), u8 levels L,
 * u8 bases J, u8 flags, u16 0, i32 k[3] (the lateral colour, Q24)}, the halo's weights i16 [3][J][L + 1] and their sums
 * i16 [3][J] (Q15), the loss u16 [17] and the blurred copy's share u16 [3][17] (Q16), the taps u16 [3][5] (Q16), for
 * replace a kernel i16 [3][9][9] (Q15), for flag 8 a tile bank. A record of mode raw (the lens on the mosaic, its
 * layer's width 1312; omk_fxlens.h) has no bases and at most 3 levels: after the head u16 sigma[4], u8 grid[4] (0, 1, 2
 * - cells of 16, 64, 256 pixels; 255 none), u8 0[4], the levels' weights u16 [3][L][17], the loss u16 [17], the share
 * u16 [3][17] and the taps u16 [3][5] (Q16). The table's whole file is the head and the records */
#define LENS_HEAD 32
#define LENS_REC_HEAD 24
#define LENS_NODES 17
#define LENS_RECS 32                        /* records a table may have */
#define LENS_MODE_RAW 3                     /* a record's mode: the lens on the mosaic (omk_fxlens.h) */
#define LENS_FILE_MAX 0x4000u               /* a table's file: 4 variants of M1 at one layer width 1.3 KB, at three 3.9 KB */

typedef struct {
    u32 off, bytes;                         /* the record in the file */
    u32 n10, width;                         /* N x 10, the layer's width */
    u32 mode, levels, bases, flags;
} lens_rec;

typedef struct {
    char name[17];                          /* the archetype's, as the file says */
    u32 n0;                                 /* N0 x 10 */
    u32 n;
    lens_rec rec[LENS_RECS];
} lens_table;

enum {
    LENS_OK = 0,
    LENS_E_SHORT,                           /* shorter than the head, or the records do not end where the file does */
    LENS_E_MAGIC,                           /* not "OLNS" of version 1 */
    LENS_E_COUNT,                           /* no records, or more than LENS_RECS */
    LENS_E_CRC,
    LENS_E_REC                              /* a record's length or fields do not hold its parts */
};

/* Check a table in memory: LENS_OK and *t, or a LENS_E_* code. Plain C (the host test runs it) */
int lens_table_parse(const u8 *b, u32 len, lens_table *t);
const char *lens_table_error(int e);
/* The record of N x 10 at the layer's width: its index, -1 - none */
int lens_table_find(const lens_table *t, u32 n10, u32 width);
/* The lens on the mosaic (the phase `raw`, core/fxphase.c; both build kinds). lens_raw_read - at start, before
 * lens_setup: every type's variants' records of mode raw, checked, into the arena: rec[set - 1] their addresses and
 * crc[set - 1] their CRC-32s for n sets (0 - none), the number read; the types are then listed to the look's owner and
 * lens_setup does nothing. lens_raw_find - the set of a type's name and variant 1..OMK_LENS_VARIANTS, 0 none;
 * lens_raw_now - the set the stills get now (0 none); lens_set_name - "type variant" of a set ("" for 0). A debug
 * build's lens_raw_force - that set whatever the owner chooses ([debug] fx_lens_set; 0 - the choice) */
u32 lens_raw_read(u32 *rec, u32 *crc, u32 n);
u32 lens_raw_find(const char *type, u32 variant);
u32 lens_raw_now(void);
void lens_set_name(u32 set, char *s, u32 n);
#ifdef OMK_DEBUG
void lens_raw_force(u32 set);
#endif

/* Core task. lens_setup - at start, after optics_setup ([optics] lens, the optics layer on): the tables and the programs
 * read, the DSP service started; lens_service - the core loop: the look's choice to the driver, its line in the log */
void lens_setup(void);
void lens_service(void);
/* optics.c, before the layer's buffer is made: the bytes of the lens's containers for the optics pool (omk_drv.h), 0 -
 * no lens can be made (the buffer as without the lens) */
u32 lens_pool_bytes(void);
int lens_active(void);                      /* 1 - the look's stills get a lens now (grain.c: the mask route) */
struct omk_mod;
u32 lens_list(struct omk_mod *m, char (*names)[OMK_LENS_NAME], u32 max);   /* API 21 */
int lens_look(u32 entry, u32 type, u32 variant);   /* look.c checks the owner: 0, -1 bad, -2 no service */
void lens_now(void);                        /* look.c: the choice to the driver at once (as optics_strength_now) */
/* 1 - the look's stills get a lens and its grain program: grain.c gives the grain to the lens (the driver's
 * drv_optics_lens_grain) and none to the route */
int lens_grain(void);

#endif
