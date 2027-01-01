/* MODPAGE's firmware address that the platform's fw.ld does not have (E148 1.100), linked with it (src/ext/Makefile) */
f_gui_post = 0x60f10ba8;                /* the GUI task's PostEvent: d0 code, d1 data (imaging.md) */
/* The closing menu's code that keeps the page in setting 1910 (modpage.s) */
menu_keep_write = 0x60e780ed;           /* it is another: the write */
menu_keep_same = 0x60e78117;            /* it is the same: past the write */
menu_keep_on = 0x60e780fc;              /* in the write, past the displaced instructions */
menu_opens_on = 0x60e77b0c;             /* the opening menu, by the settings: past the displaced ones */
