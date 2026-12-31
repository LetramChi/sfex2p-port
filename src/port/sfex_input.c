/* sfex_input.c - controllers without imitating the console's serial port.
 *
 * It replaces psxrecomp's sio.c (3,700 lines: the port, the PS1 controller, the
 * multitap, the mouse, the light gun, the JogCon and the memory card protocol).
 * What stays here is what the game uses: buttons and sticks of two players, which our
 * own core (sfex_kernel.c) copies to the game's memory at each VBlank.
 * The game never touches the port; it only writes a 0 at the start.
 *
 * The sio_* names are kept because psxrecomp delivers through there what it read from
 * the controllers, the keyboard, a replay or the mods. */
#include "sfex_input.h"

#include "sfex_console.h"

#include <string.h>

typedef struct PSXResolvedDigitalPad {
    uint32_t held, generation, press[16];
} PSXResolvedDigitalPad;
static void digital_pad_history_reset(PSXResolvedDigitalPad *s,uint16_t active_low) {
    uint32_t generation=s->generation+1u;
    memset(s,0,sizeof *s);s->generation=generation?generation:1u;
    s->held=(uint16_t)~active_low;
}
static void digital_pad_history_record(PSXResolvedDigitalPad *s,uint16_t active_low) {
    uint32_t held=(uint16_t)~active_low,pressed=held & ~s->held;
    for(unsigned i=0;i<16;++i)if(pressed & (1u<<i))++s->press[i];
    s->held=held;
}

#define PADS 2
#define VALID(slot) ((slot) >= 0 && (slot) < PADS)

typedef struct Pad {
    uint16_t buttons;               /* 0 = pressed */
    uint8_t  stick[4];              /* left X Y, right X Y; 0x80 = center */
    uint8_t  type;                  /* SIO_PAD_DIGITAL o SIO_PAD_DUALSHOCK */
    uint8_t  connected, config;
    PSXResolvedDigitalPad history;
} Pad;

static Pad      s_pad[PADS] = {
    { 0xFFFF, { 0x80, 0x80, 0x80, 0x80 }, 0, 0, 1, { 0 } },
    { 0xFFFF, { 0x80, 0x80, 0x80, 0x80 }, 0, 0, 1, { 0 } },
};
static int      s_swapped;
static uint64_t s_type_changes;


int sfex_input_read(uint32_t port, uint8_t out[7])
{
    const uint32_t slot = (port ^ (uint32_t)s_swapped) & 1u;
    const Pad* p = &s_pad[slot];
    if (!p->connected) return 0;
    uint16_t buttons = p->buttons;
    uint8_t stick[4];
    memcpy(stick, p->stick, 4);
    out[0] = p->type ? 0x73 : 0x41;
    out[1] = (uint8_t)buttons;
    out[2] = (uint8_t)(buttons >> 8);
    if (!p->type) return 3;
    out[3] = stick[2];
    out[4] = stick[3];
    out[5] = stick[0];
    out[6] = stick[1];
    return 7;
}

/* --- what psxrecomp delivers and asks ------------------------------------------------ */
void sio_init(void)
{
    for (int i = 0; i < PADS; i++) {
        Pad* p = &s_pad[i];
        p->buttons = 0xFFFF;
        memset(p->stick, 0x80, 4);
        p->type = p->connected = 0;
        p->config = 1;
        digital_pad_history_reset(&p->history, p->buttons);
    }
}

void sio_set_pad_state_slot(int slot, uint16_t buttons)
{
    if (!VALID(slot)) return;
    digital_pad_history_record(&s_pad[slot].history, buttons);
    s_pad[slot].buttons = buttons;
}
uint16_t sio_get_pad_buttons_slot(int slot) { return VALID(slot) ? s_pad[slot].buttons : 0xFFFF; }

void sio_set_pad_sticks(int slot, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry)
{
    if (!VALID(slot)) return;
    uint8_t* s = s_pad[slot].stick;
    s[0] = lx; s[1] = ly; s[2] = rx; s[3] = ry;
}
void sio_get_pad_sticks(int slot, uint8_t out[4])
{
    if (!out) return;
    if (VALID(slot)) memcpy(out, s_pad[slot].stick, 4);
    else memset(out, 0x80, 4);
}

/* The type changes between two reads, which are now done in one go: there is nothing to
 * put off. NeGcon and JogCon are not offered in this game. */
void sio_request_pad_type(int slot, int type)
{
    if (!VALID(slot)) return;
    const uint8_t t = type == SIO_PAD_DUALSHOCK;
    if (s_pad[slot].type == t) return;
    s_type_changes++;
    s_pad[slot].type = t;
    digital_pad_history_reset(&s_pad[slot].history, s_pad[slot].buttons);
}
void sio_set_pad_type(int slot, int type, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry)
{
    sio_request_pad_type(slot, type);
    sio_set_pad_sticks(slot, lx, ly, rx, ry);
}
int      sio_get_pad_analog(int slot) { return VALID(slot) ? s_pad[slot].type : 0; }
uint64_t sio_pad_host_type_generation(void) { return s_type_changes; }

void sio_set_pad_connected(int slot, int connected)
{
    if (!VALID(slot) || s_pad[slot].connected == !!connected) return;
    s_pad[slot].connected = !!connected;
    digital_pad_history_reset(&s_pad[slot].history, s_pad[slot].buttons);
}
int  sio_get_pad_connected(int slot) { return VALID(slot) && s_pad[slot].connected; }

void sio_set_pad_config_capable(int slot, int on) { if (VALID(slot)) s_pad[slot].config = !!on; }
int  sio_get_pad_config_capable(int slot) { return VALID(slot) && s_pad[slot].config; }

void sio_set_pads_swapped(int on) { s_swapped = !!on; }

/* --- save states ----------------------------------------------------------------------
 * The same size and the same places sio.c wrote, with the port at rest:
 * that way states and replays already made open. */
enum { SNAP_SIZE = 655, SNAP_TYPE = 16, SNAP_CONNECTED = 18, SNAP_REQUEST = 40, SNAP_MIN = 44 };

uint32_t sio_snapshot_bytes(void) { return SNAP_SIZE; }
void sio_snapshot_section_ends(uint32_t out[5])
{
    static const uint32_t k_ends[5] = { 16, 44, 481, 539, SNAP_SIZE };
    memcpy(out, k_ends, sizeof(k_ends));
}
void sio_snapshot_write(uint8_t* p)
{
    memset(p, 0, SNAP_SIZE);
    p[1] = 0xFF;
    p[2] = 5;
    memset(p + SNAP_REQUEST, 0xFF, 4);
    for (int i = 0; i < PADS; i++) {
        p[SNAP_TYPE + i] = s_pad[i].type;
        p[SNAP_CONNECTED] |= (uint8_t)(s_pad[i].connected << i);
    }
}
int sio_snapshot_validate(const uint8_t* p, uint32_t len)
{
    return p && len >= SNAP_MIN && len <= SNAP_SIZE;
}
int sio_snapshot_read(const uint8_t* p, uint32_t len)
{
    if (!sio_snapshot_validate(p, len)) return 0;
    for (int i = 0; i < PADS; i++) {
        s_pad[i].type = p[SNAP_TYPE + i] == SIO_PAD_DUALSHOCK;
        s_pad[i].connected = p[SNAP_CONNECTED] >> i & 1u;
        digital_pad_history_reset(&s_pad[i].history, s_pad[i].buttons);
    }
    return 1;
}

/* --- what is no longer there ---------------------------------------------------------- */
uint32_t sio_read(uint32_t addr)
{
    const uint32_t reg = addr & 0xCu;       /* empty data; always ready to send */
    return reg == 0 ? 0xFFu : reg == 4u ? 5u : 0u;
}
void     sio_write(uint32_t addr, uint32_t value) { (void)addr; (void)value; }

/* The game does not handle vibration: it uses the core's simple read. */
void sio_get_pad_rumble(int slot, uint8_t* small, uint8_t* large)
{
    (void)slot;
    if (small) *small = 0;
    if (large) *large = 0;
}
