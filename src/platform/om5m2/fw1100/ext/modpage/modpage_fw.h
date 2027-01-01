/* MODPAGE's description of one firmware: where its menu tables are, how long, their CRC-32, the ids that are free in it,
 * and the code words that hold the tables' addresses and lengths. This one: E148 1.100 as the maker ships it. Another
 * build of the same firmware whose tables were moved or made longer takes its own copy of this file and of
 * res/claims.txt (src/ext/Makefile EXTDIR). A wrong one changes nothing: core checks every claimed word before the
 * extension runs, the extension every table's CRC. tests/host/test_modpage.c compares this file with res/claims.txt */
#ifndef MODPAGE_FW_H
#define MODPAGE_FW_H

/* Free ids: in no page record, screen, row ids list, builder, transition, sub-list or value table */
#define PAGE 0x180u                         /* page id and screen id */
#define ROW_CODE 0x1f0u                     /* the page's row code */
#define ROW_ID 0x170bu                      /* its rows, PAGE_MAX from here */
#define LIST_SCREEN 0x181u                  /* the list's screen */
#define LIST_ID 0x1710u                     /* its rows, LIST_MAX from here */
#define LIST_KEY 12u                        /* its key: the next after the stock ones */
#define ARG_CHOOSE 0x3f1u                   /* the transition's argument that opens it */
/* The modules with settings, and the settings of one: as the list above, each */
#define MODS_SCREEN 0x182u
#define MODS_ID 0x1720u                     /* LIST_MAX from here */
#define MODS_KEY 13u
#define ARG_MODS 0x3f2u
#define SETS_SCREEN 0x183u
#define SETS_ID 0x1730u                     /* SET_MAX from here */
#define SETS_KEY 14u
#define ARG_SETS 0x3f3u
#define ARG_NONE 0x3f0u                     /* one no transition has: OK only calls our function */
/* The lists' row ids: entries of the sub-lists' table whose codes no screen has, taken over; their codes and stock values */
#define LIST_ENTRY 125u
#define LIST_CODE 0x176u
#define LIST_IDS_STOCK 0x61193b90u
#define LIST_N_STOCK 2u
#define MODS_ENTRY 124u
#define MODS_CODE 0x175u
#define MODS_IDS_STOCK 0x61193b8cu
#define MODS_N_STOCK 2u
#define SETS_ENTRY 126u
#define SETS_CODE 0x177u
#define SETS_IDS_STOCK 0x61193b94u
#define SETS_N_STOCK 2u

/* {screen, factory, row code, -> items, n, 0, 0, -> actions, n} */
#define SCREENS 0x6117c1b8u
#define NSCREENS 182u
#define CRC_SCREENS 0xc58ca6dfu
/* {u16 code, u16 1, -> {u16 0, u16 n, -> u16 ids}} */
#define ROW_IDS 0x611938ccu
#define NROW_IDS 38u
#define CRC_ROW_IDS 0x1c8f9661u
/* {u16 code, u16 0, -> builder} */
#define BUILDERS 0x6119441cu
#define NBUILDERS 113u
#define CRC_BUILDERS 0xf35d8a06u
/* {u32 page, u16 kind, u16 title, strings, -> row list} */
#define RECORDS 0x611eb09cu
#define NRECORDS 43u
#define CRC_RECORDS 0xc7cf40e6u
/* the Gear tab's pages, and for each the setting that keeps its cursor's row, u16 each */
#define GEAR_IDS 0x611e46dau
#define GEAR_ROWS 0x611e4730u
#define NGEAR 5u
#define CRC_GEAR_IDS 0xa592b503u
#define CRC_GEAR_ROWS 0x8d6d581du
/* {arg, type, ...}; a plain sub-list: {arg, 0x3f, key, 0x58, key, 0} */
#define TRANS 0x6122afb4u
#define NTRANS 139u
#define CRC_TRANS 0xc294a679u
/* {u16 key, u16 screen} */
#define LIST_SCREENS 0x611ddc74u
#define NLISTS 12u
#define CRC_LIST_SCREENS 0xebc5a2e0u
/* {key, u16 kind, u16 title, strings, u32, -> rows} */
#define LIST_RECORDS 0x611deb70u
#define CRC_LIST_RECORDS 0x5116a389u

/* The aligned code words that hold a table's address or length, whole */
#define CODE_WORDS \
    {0x60e1a230, 0x6117c1b8}, {0x60e1a270, 0xb6c9fa1d}, {0x60e1a274, 0x0180d400}, {0x60e1a2bc, 0xc1b8d2fc}, \
    {0x60e1a2c0, 0xf1726117}, {0x60e1a308, 0xb6cafa1e}, {0x60e1a30c, 0x0180d400}, {0x60e1c7b8, 0xb8d2fcea}, \
    {0x60e1c7bc, 0x7a6117c1}, {0x60e1c800, 0x80d4b6b0}, {0x60e1d594, 0x6117c1b8}, {0x60e1d5e0, 0xb6c9fa1d}, \
    {0x60e1d5e4, 0x0180d400}, {0x60e1d680, 0xc1b8d2fc}, {0x60e1d684, 0xf1726117}, {0x60e1d6d0, 0xd400b6c9}, \
    {0x60e1e604, 0x6117c1b8}, {0x60e1e650, 0xb6c9fa1d}, {0x60e1e654, 0x0180d400}, {0x60e29ca8, 0x441cd1fc}, \
    {0x60e29cac, 0x61f06119}, {0x60e29cbc, 0x72d471aa}, {0x60e2a3b0, 0x38ccd2fc}, {0x60e2a3b4, 0x62f06119}, \
    {0x60e2a40c, 0x26aa1e89}, {0x60e76bfc, 0x74d0fce0}, {0x60e76c00, 0xf0611ddc}, {0x60e76c10, 0xd40caa1e}, \
    {0x60e76d0c, 0x1deb70d0}, {0x60e76d10, 0xa360f061}, {0x60e76d20, 0x2400d40c}
#endif
