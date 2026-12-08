/* The debug service (core/debug.c, core 1.40): a log and state snapshots in RAM that outlives a reset, read over USB
 * with vendor operations of PTP; optionally no card writes by core, and files of the OMKit folder written over USB.
 * Off unless [debug] enabled = on. A debug build only: a release build has no debug service at all, and core_card_ok
 * is always 1 there. */
#ifndef OMK_DEBUG_H
#define OMK_DEBUG_H

#include "omk_types.h"

/* The protocol (the computer's side: tools/omkdebug.py) */
#define DBG_OP_CMD 0x9e00                   /* no data */
#define DBG_OP_GET 0x9e01                   /* data to the computer */
#define DBG_OP_PUT 0x9e02                   /* data from the computer */
#define DBG_PROTOCOL 1
#define DBG_MAGIC 0x444b4d4fu               /* 'OMKD': HELLO's p1 */
#define DBG_RESTART_KEY 0x21544252u         /* 'RBT!': RESTART's p2 */

enum {                                      /* DBG_OP_CMD: p1 */
    DBG_HELLO = 1, DBG_STATUS = 2, DBG_LEVEL = 3, DBG_MARK = 4, DBG_SNAP = 5, DBG_READ = 0x10, DBG_LIST = 0x11,
    DBG_WBEGIN = 0x20, DBG_WCOMMIT = 0x22, DBG_WABORT = 0x23, DBG_RESTART = 0x30, DBG_SHOOT = 0x31, DBG_DSP = 0x32,
    DBG_CONTROL_FIRST = 0x40, DBG_CONTROL_LAST = 0x4f   /* camera control: kept free, not done */
};
enum { DBG_SHOOT_STATUS, DBG_SHOOT_START, DBG_SHOOT_STOP };   /* DBG_SHOOT: p2 */
/* DBG_DSP: a probe of the image engine (the DSP service), with writes on. p1 = mode | probe number << 8, p2 = slot (bit 0) |
 * DBG_DSP_RESET (the setter resets the slot before the program) | our wait in ms << 16 (0 - 1000, at most 10000), p3 = the data buffer: its bytes (DBG_DSP_BUF_BYTES: 0 - none, else a
 * multiple of 64 up to 256 KB) | fill << 20 (0 a byte, 1 the pattern) | the byte or the pattern's seed << 24, p4 = the
 * parameter words (bit i - word i) the buffer's address is added to. Modes: our setter of job 13 put in place and taken
 * back, nothing posted; the safe program posted (job 13's stock program: the firmware's harness alone); the image at PUT
 * PATH posted, with the parameters of PUT DSP_PAR (exactly the image's param_bytes; for this probe only).
 * The job's data (GET XFER): DBG_DSP_HEAD words - the service's code (0 or <0), the outcome, the firmware's result, the
 * setter's reason, the request's number, us since the post to the setter, to the callback and to the wait's end, the
 * result's words n, the buffer's address and bytes (0 - none; it stays for GET MEM until the next probe), the parameters'
 * bytes, the slot's reset (0 not asked, else the status reads, DRV_DSP_RESET_FAILED set if it did not end) and its us -
 * then n words of the engine's local memory (the image's result area). The pattern: byte i =
 * (i & 0xff) ^ ((i >> 8) * 0x9d & 0xff) ^ (seed * 0x5b & 0xff).
 * DBG_DSP_CYCLE: p4 cycles back to back (1..DBG_DSP_CYCLES_MAX) of our setter put in, with DBG_DSP_CYCLE_POST in p3 the
 * safe program posted through it (one request of the engine, as a run's first request makes it after the change), and
 * the stub back; the slot and the wait of p2 as above. One log line for the job, one for its first failure. Its data:
 * DBG_DSP_HEAD words - the first failure's code (0 none), its step (DBG_DSP_AT_*), the cycles done, the posts answered,
 * the last request's number, outcome and result, us of the job, of the slowest post's answer, the rest 0 */
enum { DBG_DSP_TABLE, DBG_DSP_SAFE, DBG_DSP_IMAGE, DBG_DSP_CYCLE };
enum { DBG_DSP_AT_INSTALL = 1, DBG_DSP_AT_POST, DBG_DSP_AT_OUTCOME, DBG_DSP_AT_RESTORE };
#define DBG_DSP_CYCLES_MAX 200
#define DBG_DSP_CYCLE_POST 1u
#define DBG_DSP_HEAD 14
#define DBG_DSP_RESET 2u
#define DBG_DSP_BUF_BYTES 0xfffffu
#define DBG_DSP_BUF_FILL_SHIFT 20
#define DBG_DSP_BUF_SEED_SHIFT 24
enum { DBG_BANKS = 1, DBG_BANK = 2, DBG_MEM = 3, DBG_HIST = 4, DBG_XFER = 5, DBG_INFO = 6 };   /* DBG_OP_GET: p1 */
enum { DBG_PATH = 1, DBG_TEXT = 2, DBG_DSP_PAR = 3, DBG_WDATA = 0x21 };    /* DBG_OP_PUT: p1 */
enum { DBG_J_IDLE, DBG_J_QUEUED, DBG_J_RUNNING, DBG_J_DONE, DBG_J_FAILED };   /* job states (STATUS p1 bits 8..15) */
enum {                                      /* job results (STATUS p2) */
    DBG_E_OK, DBG_E_PATH, DBG_E_OPEN, DBG_E_IO, DBG_E_SIZE, DBG_E_CRC, DBG_E_RENAME, DBG_E_STATE, DBG_E_TIMEOUT,
    DBG_E_CARD, DBG_E_RESTART, DBG_E_STEPS, DBG_E_BUSY   /* DBG_E_RESTART: kept (core 1.40-1.42: no restart) */
};
enum {                                      /* HELLO's p4 */
    DBG_F_RING = 1, DBG_F_PREV = 2, DBG_F_WRITE = 4, DBG_F_NO_CARD = 8, DBG_F_PTP = 16, DBG_F_BUFFERS = 32,
    DBG_F_RESTART = 64,                     /* RESTART restarts the camera */
    DBG_F_SHOOT = 128,                      /* SHOOT: the test scenario over USB */
    DBG_F_INFO = 256,                       /* GET INFO: the build, the run */
    DBG_F_HANDS_FREE = 512,                 /* SHOOT.RUN's hands_free = on: USB held as charge only, a restart at the end */
    DBG_F_DSP = 1024,                       /* DSP: the image engine's service started */
    DBG_F_USB_MTP = 2048                    /* after RESTART the next start answers the camera's USB dialog with MTP */
};
#define DBG_STAGE 16384                     /* the most a GET of BANK or MEM sends */
#define DBG_XFER_SIZE 65536                 /* the job buffer: READ, LIST, SNAP, WDATA pieces */
#define DBG_PATH_MAX 63
#define DBG_TEXT_MAX 255                    /* PUT TEXT: the steps of SHOOT START */
#define DBG_INFO_MAX 512                    /* GET INFO: key=value lines */
#define DBG_LIST_REC 64                     /* LIST: {u32 attributes, u32 size, u32 made, u32 changed (DOS date << 16 | time),
                                               char name[48]} */
#define DBG_SNAP_TASK 92                    /* SNAP: a task, the fields of drv_task in their order */
#define DBG_SNAP_OBJ 16
#define DBG_SNAP_HEAD 36

/* core */
#ifndef OMK_DEBUG
#define dbg_setup(run) ((void)0)
#define dbg_start() ((void)0)
#define dbg_service(now) ((void)0)
#define dbg_tick(tick) (tick)
#define dbg_ended() ((void)0)
#define core_card_ok() 1
#define dbg_event(what, arg) ((void)0)
#define dbg_where(where) ((void)0)
#define dbg_mem_dump(why) ((void)0)
#else
void dbg_setup(const char *run);            /* after the config, before the log's first line */
void dbg_start(void);                       /* after the log and the store: buffers, the run before, PTP */
void dbg_service(u32 now);                  /* core loop, every pass while the camera runs */
u32 dbg_tick(u32 tick);                     /* the core loop's next wait: shorter while a window or a job is on */
void dbg_ended(void);                       /* the run reached the end of a power-off */
/* The start after core's RESTART (handsfree.c, hf_setup, once): 1 - the run before asked for the restart over USB at
 * most DBG_RESTART_MTP_S ago by the subprocessor clock (or the clock gives no age), so the USB dialog gets MTP; 0 - no
 * such request; -1 - one too old (its restart did not come: an ordinary start). The request is taken once: cleared
 * here. *age: its seconds, or DBG_AGE_UNKNOWN */
#define DBG_RESTART_MTP_S 300
/* 2 - the run before ended without a power-off in a session over USB ([debug] session_mtp), its last job at most
 * DBG_SESSION_MTP_S ago: the dialog gets MTP too (a crash the session hunts) */
#define DBG_SESSION_MTP_S 120
#define DBG_AGE_UNKNOWN 0xffffffffu
int dbg_restart_mtp(u32 *age);
int core_card_ok(void);                     /* 0 - core writes nothing to the card ([debug] card_writes = off) */
/* A mark, a snapshot of the watched tasks and the window of snapshots after it (core task; nothing while the service is
 * off): for another service's moments worth a look after a reset */
void dbg_event(const char *what, const char *arg);
/* Where the core task is (DBG_W_*): before every service of its loop, in a card write, at each snapshot's task - one
 * word of the bank header past the cache (DH_SPARE: where << 24 | ms & 0xffffff). A core task that stops (card159: its
 * heartbeat stopped 4 s before the worker task's) leaves the place in RAM, read at the next start and over USB */
enum {
    DBG_W_NONE, DBG_W_WAIT, DBG_W_POWER, DBG_W_PROF, DBG_W_SHOOT, DBG_W_STORE, DBG_W_MEM, DBG_W_STACK, DBG_W_EV,
    DBG_W_LOOK, DBG_W_ISP, DBG_W_GRAIN, DBG_W_OPTICS, DBG_W_MODULES, DBG_W_TASKDUMP, DBG_W_DEBUG, DBG_W_LOG,
    DBG_W_CARD_BEGIN, DBG_W_CARD_END, DBG_W_SNAPSHOT,  /* a card write by core began, ended; a snapshot */
    DBG_W_TASK = 0x40                       /* + n: a snapshot reads its n-th watched task */
};
void dbg_where(u32 where);
/* [debug] stuck_mem's words into the log now (core task; nothing without the key): why - the reason in the log line */
void dbg_mem_dump(const char *why);
#endif

#endif
