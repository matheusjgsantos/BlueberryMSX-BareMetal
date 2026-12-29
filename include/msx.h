#ifndef MSX_H
#define MSX_H

#include "msx_types.h"
#include "bus.h"
#include "msx_host.h"
#include "msx_cpu.h"
#include "msx_memory.h"
#include "msx_rtc.h"

typedef enum {
    MSX_MACHINE_MSX1 = 0,
    MSX_MACHINE_MSX2 = 1,
    MSX_MACHINE_COLECOVISION = 2
} MSX_MachineType;

typedef struct MSX_Machine {
    MSX_Bus bus;
    /* CPU context (include/msx_cpu.h): execution, master-tick clock and the
     * interrupt line. Machines must use this, not a concrete CPU type. */
    MSX_CPU *cpu;
    /* Compatibility alias: msx_cpu_native_handle(cpu), i.e. the R800* the
     * Circle app and old host tests still read registers from. */
    void *z80;
    void *vdp;
    MSX_MachineType machineType;
    UInt8 expandedSlotMask;
    UInt8 subslotReg[NUM_SLOTS];
    void *sound;
    void *ppi;
    /* MSX2 RP5C01-compatible real-time clock (NULL for other profiles).
     * The host supplies the current time in rtc_now (Unix seconds, UTC);
     * the core has no clock of its own. */
    MSX_RTC *rtc;
    int64_t rtc_now;
    /* Optional National-style WD2793 disk interface (opaque MSX_FDC). */
    void *disk;
    int diskSlot;
    int diskSubSlot;
    /* Time-driven WD2793/DRQ emulation; disabled by direct unit tests that
     * drive the register window without a running CPU clock. */
    int diskTiming;
    UInt8 *coleco_memory;
    UInt8 coleco_joystick;
    UInt8 coleco_keypad;
    UInt8 coleco_fire2;
    UInt8 coleco_joystick_mode;
    MSX_Slot slots[NUM_SLOTS];
    UInt8 slotReg;        // Current slot selection (from port 0xA8)
    int activeSlot[4];    // Active slot+subslot for each 16KB region

    /* Live RPMC cartridge bus. Set by the app when msxbus is enabled: a
     * subslot whose busSlot >= 0 routes its memory accesses here. The
     * function pointers keep the core host-testable (no link dependency on
     * the bare-metal GPIO driver): when NULL, bus-backed subslots read 0xFF
     * and ignore writes. */
    void *bus_ref;
    UInt8 (*bus_read)(void *ref, int nBusSlot, UInt16 addr);
    void (*bus_write)(void *ref, int nBusSlot, UInt16 addr, UInt8 val);
    UInt8 (*bus_read_io)(void *ref, UInt16 port);
    void (*bus_write_io)(void *ref, UInt16 port, UInt8 val);

    /* Optional diagnostic line logger. When non-NULL, core emits
     * CHKRAM-related messages through this hook (which on the app side is
     * bridged to CKernel::LogLine -> UART serial + log ring buffer).
     * Must not allocate or lock in the callback; one line per invocation. */
    void (*diag_log)(const char *line, void *opaque);
    void *diag_user;
    int   diag_log_count;   /* number of lines emitted (used to cap output)  */
    int   diag_log_budget;  /* hard cap; 0 = uncapped                        */

} MSX_Machine;

enum {
    MSX_EC_NONE = 0,
    MSX_EC_F1 = 1,
    MSX_EC_F2 = 2,
    MSX_EC_F3 = 3,
    MSX_EC_F4 = 4,
    MSX_EC_F5 = 5,
    MSX_EC_STOP = 6,
    MSX_EC_CLS = 7,
    MSX_EC_SELECT = 8,
    MSX_EC_INS = 9,
    MSX_EC_DEL = 10,
    MSX_EC_ESC = 11,
    MSX_EC_1 = 12,
    MSX_EC_2 = 13,
    MSX_EC_3 = 14,
    MSX_EC_4 = 15,
    MSX_EC_5 = 16,
    MSX_EC_6 = 17,
    MSX_EC_7 = 18,
    MSX_EC_8 = 19,
    MSX_EC_9 = 20,
    MSX_EC_0 = 21,
    MSX_EC_NEG = 22,
    MSX_EC_CIRCFLX = 23,
    MSX_EC_BKSLASH = 24,
    MSX_EC_BKSPACE = 25,
    MSX_EC_TAB = 26,
    MSX_EC_Q = 27,
    MSX_EC_W = 28,
    MSX_EC_E = 29,
    MSX_EC_R = 30,
    MSX_EC_T = 31,
    MSX_EC_Y = 32,
    MSX_EC_U = 33,
    MSX_EC_I = 34,
    MSX_EC_O = 35,
    MSX_EC_P = 36,
    MSX_EC_AT = 37,
    MSX_EC_LBRACK = 38,
    MSX_EC_RETURN = 39,
    MSX_EC_CTRL = 40,
    MSX_EC_A = 41,
    MSX_EC_S = 42,
    MSX_EC_D = 43,
    MSX_EC_F = 44,
    MSX_EC_G = 45,
    MSX_EC_H = 46,
    MSX_EC_J = 47,
    MSX_EC_K = 48,
    MSX_EC_L = 49,
    MSX_EC_SEMICOL = 50,
    MSX_EC_COLON = 51,
    MSX_EC_RBRACK = 52,
    MSX_EC_LSHIFT = 53,
    MSX_EC_Z = 54,
    MSX_EC_X = 55,
    MSX_EC_C = 56,
    MSX_EC_V = 57,
    MSX_EC_B = 58,
    MSX_EC_N = 59,
    MSX_EC_M = 60,
    MSX_EC_COMMA = 61,
    MSX_EC_PERIOD = 62,
    MSX_EC_DIV = 63,
    MSX_EC_UNDSCRE = 64,
    MSX_EC_RSHIFT = 65,
    MSX_EC_CAPS = 66,
    MSX_EC_GRAPH = 67,
    MSX_EC_TORIKE = 68,
    MSX_EC_SPACE = 69,
    MSX_EC_JIKKOU = 70,
    MSX_EC_CODE = 71,
    MSX_EC_PAUSE = 72,
    MSX_EC_LEFT = 73,
    MSX_EC_UP = 74,
    MSX_EC_DOWN = 75,
    MSX_EC_RIGHT = 76,
    MSX_EC_NUM7 = 77,
    MSX_EC_NUM8 = 78,
    MSX_EC_NUM9 = 79,
    MSX_EC_NUMDIV = 80,
    MSX_EC_NUM4 = 81,
    MSX_EC_NUM5 = 82,
    MSX_EC_NUM6 = 83,
    MSX_EC_NUMMUL = 84,
    MSX_EC_NUM1 = 85,
    MSX_EC_NUM2 = 86,
    MSX_EC_NUM3 = 87,
    MSX_EC_NUMSUB = 88,
    MSX_EC_NUM0 = 89,
    MSX_EC_NUMPER = 90,
    MSX_EC_NUMCOM = 91,
    MSX_EC_NUMADD = 92,
    MSX_EC_PRINT = 93
};

#ifdef __cplusplus
extern "C" {
#endif

MSX_Machine* msx_create();
MSX_Machine* msx_create_profile(MSX_MachineType type);
void msx_destroy(MSX_Machine *machine);

/* Install the host expansion/diagnostic callbacks as one unit. Existing
 * direct MSX_Machine callback assignment remains supported for compatibility.
 * Passing NULL clears the host callbacks and diagnostic budget. */
void msx_set_host_callbacks(MSX_Machine *machine,
                            const MSX_HostCallbacks *callbacks);

/* Install or clear only the expansion-bus transport (bus_ref plus the four
 * bus callbacks), leaving the diagnostic sink and its budget untouched.
 *
 * Unclaimed I/O ports are forwarded to bus_read_io/bus_write_io whenever those
 * pointers are installed, independent of any slot routing. A host must
 * therefore install them only once the physical bus is initialized - never at
 * machine creation. Passing NULL detaches the bus again. */
void msx_set_bus_callbacks(MSX_Machine *machine,
                           const MSX_HostCallbacks *callbacks);
/* Non-blocking: run the CPU for one video frame's worth of R800 master-clock
 * time (frame_ticks, see MSX_FRAME_TICKS) and fire the sync IRQ + render hook
 * once. For cooperative schedulers (e.g. Circle). Returns the number of
 * instructions executed. Driving by time (not a fixed instruction count)
 * matches the reference blueMSX MSX board and keeps CPU-bound games at the
 * correct speed. */
#define MSX_FRAME_TICKS 357954   /* R800_MASTER_FREQUENCY (21477270) / 60 */
#define MSX_FRAME_TICKS_PAL 429545 /* R800_MASTER_FREQUENCY (21477270) / 50 */
int msx_step_frame(MSX_Machine *machine, int frame_ticks);

/* Frame duration for the machine's current video timing. MSX2 uses PAL
 * (50 Hz) when R#9 bit 1 is set; all other profiles/modes use NTSC (60 Hz).
 * The host frame pacer uses this to match the emulated VDP timing. */
unsigned msx_frame_ticks(const MSX_Machine *machine);

/* Report how far the CPU is into the current frame (elapsed and total in R800
 * master ticks). msx_step_frame() keeps this up to date; an alternative
 * scheduler (or a host harness with its own frame loop) must call it as it
 * runs the CPU so time-stamped device writes -- the VDP's per-raster-line
 * display split and the PSG's sub-frame write log -- stay correctly placed. */
void msx_set_frame_position(unsigned elapsed, unsigned total);

/* AY-3-8910 PSG. Master clock is 3579545 Hz; one MSX frame (1/60 s) is
 * 59659 clocks. Render nSamples mono samples for the given number of master
 * clocks and return the sample count written (0 on failure). */
#define MSX_PSG_MASTER_CLOCK 3579545
#define MSX_PSG_CLOCKS_PER_FRAME (MSX_PSG_MASTER_CLOCK / 60)
unsigned msx_psg_render(MSX_Machine *machine, Int16 *out, unsigned nSamples,
                        unsigned nMasterCycles);

/* PSG port activity, for the serial diagnostics. */
extern unsigned g_psg_writes;
extern unsigned g_psg_last_reg;
extern unsigned g_psg_last_val;
void msx_set_slot(MSX_Machine *machine, int slot, int sslot, uint8_t *data, int size);
void msx_load_data(MSX_Machine *machine, int slot, int sslot, UInt16 offset, uint8_t *data, int size);
void msx_load_rom_image(MSX_Machine *machine, int slot, int sslot, uint8_t *pImage, unsigned nSize, MSX_MapperType mapper);
/* Set mapper for an emulated subslot (applied at load/reset time). */
void msx_set_mapper(MSX_Machine *machine, int slot, int sslot, MSX_MapperType type);

/* Install an MSX2 memory-mapper RAM device in a subslot. Size must be a
 * multiple of 16 KiB between 16 KiB and 4 MiB. The device answers I/O ports
 * 0xFC-0xFF and maps its segments into the four 16 KiB address regions. */
int msx_memory_mapper_install(MSX_Machine *machine, int slot, int sslot,
                              unsigned size);

/* Heuristic mapper detection for ROM images, following openMSX's own guesser:
 * scan for LD (nn),A bank-select idioms to the known mapper register windows.
 * Returns MSX_MAPPER_NONE for images smaller than 64KB and a best-guess
 * MegaROM mapper otherwise (defaulting to ASCII8 when nothing stands out). */
MSX_MapperType msx_guess_mapper(const uint8_t *pImage, unsigned nSize);

/* Slot/MFR event log for the on-SD diagnostic dump: records page-1 slot
 * transitions (port 0xA8) and every write to the MegaFlashROM current-slot
 * markers 0xE200/0xE210, each with the store PC. Shows how often the cartridge
 * INIT runs and which page 1 selects. Port tag: 0=A8, 1=0xE200, 2=0xE210. */
#define MSX_SLOT_EVT_MAX 512
unsigned msx_slot_event_count(void);
int msx_slot_event_get(unsigned nIndex, unsigned *nPc, unsigned *nPort, unsigned *nVal);

/* Route a whole (slot, subslot) to a physical RPMC board connector:
 * nBusSlot 0 = connector 1, 1 = connector 3; -1 restores the emulated buffer.
 * All four 16KB regions of that subslot then live on the bus, so the caller
 * must not have loaded ROM/RAM into it. */
void msx_slot_set_bus(MSX_Machine *machine, int slot, int sslot, int nBusSlot);

/* Emit one diagnostic line through diag_log (when set). Respects the budget. */
void msx_diag(MSX_Machine *machine, const char *fmt, ...);

/* PPI keyboard interface */
void msx_ppi_init(MSX_Machine *machine);
void msx_ppi_set_ec(MSX_Machine *machine, int ecCode, int pressed);
// Remote input layer: a second, independent active-low matrix (ANDed with
// the USB HID matrix when the CPU reads PPI port B). Used by the control
// channel so remote keys and physical keys cannot race on the same byte.
void msx_ppi_set_remote_ec(MSX_Machine *machine, int ecCode, int pressed);
void msx_coleco_set_keypad(MSX_Machine *machine, int code, int pressed);
#define MSX_COLECO_KEY_0 0x0A
#define MSX_COLECO_KEY_1 0x0D
#define MSX_COLECO_KEY_2 0x07
#define MSX_COLECO_KEY_3 0x0C
#define MSX_COLECO_KEY_4 0x02
#define MSX_COLECO_KEY_5 0x03
#define MSX_COLECO_KEY_6 0x0E
#define MSX_COLECO_KEY_7 0x05
#define MSX_COLECO_KEY_8 0x01
#define MSX_COLECO_KEY_9 0x0B
#define MSX_COLECO_KEY_STAR 0x09
#define MSX_COLECO_KEY_HASH 0x06

#ifdef __cplusplus
}
#endif

#endif // MSX_H
