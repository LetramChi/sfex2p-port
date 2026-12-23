/* sfex_input.c - controles sin imitar el puerto serie de la consola.
 *
 * Reemplaza sio.c de psxrecomp (3.700 lineas: el puerto, el control de PS1, el
 * multitap, el mouse, la pistola, el JogCon y el protocolo de la memory card).
 * Aqui queda lo que el juego usa: botones y palancas de dos jugadores, que el
 * nucleo propio (sfex_kernel.c) copia a la memoria del juego en cada VBlank.
 * El juego nunca toca el puerto; solo escribe un 0 al iniciar.
 *
 * Se conservan los nombres sio_* porque psxrecomp entrega por ahi lo que leyo de
 * los controles, del teclado, de una repeticion o de los mods. */
#include "sfex_input.h"

#include "digital_pad_snapshot.h"
#include "sio.h"

#include <string.h>

#define PADS 2
#define VALID(slot) ((slot) >= 0 && (slot) < PADS)

typedef struct Pad {
    uint16_t buttons;               /* 0 = apretado */
    uint8_t  stick[4];              /* izquierda X Y, derecha X Y; 0x80 = centro */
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

void (*g_sio_pad_read_hook)(uint16_t* buttons, uint8_t sticks[4], uint8_t type) = NULL;

int sfex_input_read(uint32_t port, uint8_t out[7])
{
    const uint32_t slot = (port ^ (uint32_t)s_swapped) & 1u;
    const Pad* p = &s_pad[slot];
    if (!p->connected) return 0;
    uint16_t buttons = p->buttons;
    uint8_t stick[4];
    memcpy(stick, p->stick, 4);
    if (g_sio_pad_read_hook && slot == 0) g_sio_pad_read_hook(&buttons, stick, p->type);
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

/* --- lo que entrega y consulta psxrecomp ----------------------------------------- */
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

/* El tipo cambia entre dos lecturas, que ahora son de una vez: no hay nada que
 * aplazar. NeGcon y JogCon no se ofrecen en este juego. */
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
void sio_set_pad_analog(int slot, int on, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry)
{
    sio_set_pad_type(slot, on ? SIO_PAD_DUALSHOCK : SIO_PAD_DIGITAL, lx, ly, rx, ry);
}
int sio_toggle_pad_mode(int slot)
{
    if (!VALID(slot) || !s_pad[slot].connected || !s_pad[slot].config) return 0;
    sio_request_pad_type(slot, s_pad[slot].type ? SIO_PAD_DIGITAL : SIO_PAD_DUALSHOCK);
    return 1;
}
int      sio_get_pad_analog(int slot) { return VALID(slot) ? s_pad[slot].type : 0; }
uint64_t sio_pad_host_type_generation(void) { return s_type_changes; }

void sio_set_pad_connected(int slot, int connected)
{
    if (!VALID(slot) || s_pad[slot].connected == !!connected) return;
    s_pad[slot].connected = !!connected;
    digital_pad_history_reset(&s_pad[slot].history, s_pad[slot].buttons);
}
void sio_connect_pad(int slot) { if (VALID(slot)) s_pad[slot].connected = 1; }
int  sio_get_pad_connected(int slot) { return VALID(slot) && s_pad[slot].connected; }

void sio_set_pad_config_capable(int slot, int on) { if (VALID(slot)) s_pad[slot].config = !!on; }
int  sio_get_pad_config_capable(int slot) { return VALID(slot) && s_pad[slot].config; }

void sio_reset_dualshock(int slot)
{
    if (!VALID(slot)) return;
    s_pad[slot].buttons = 0xFFFF;
    s_pad[slot].config = 1;
    sio_set_pad_analog(slot, 0, 0x80, 0x80, 0x80, 0x80);
}
int sio_get_resolved_digital_pad(int slot, PSXResolvedDigitalPad* out)
{
    if (!out || !VALID(slot) || !s_pad[slot].connected || s_pad[slot].type) return 0;
    *out = s_pad[slot].history;
    return 1;
}
void sio_set_pads_swapped(int on) { s_swapped = !!on; }
int  sio_get_pads_swapped(void) { return s_swapped; }

void sio_netplay_canonicalize_session_pads(int count)
{
    (void)count;                    /* siempre dos jugadores */
    s_swapped = 0;
    for (int i = 0; i < PADS; i++) {
        sio_connect_pad(i);
        sio_reset_dualshock(i);
    }
}

/* --- estados guardados -------------------------------------------------------------
 * El mismo tamano y los mismos lugares que escribia sio.c, con el puerto en reposo:
 * asi los estados y repeticiones ya hechos abren. */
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
    extern int g_psx_render_pass_active;
    if (!sio_snapshot_validate(p, len)) return 0;
    for (int i = 0; i < PADS; i++) {
        s_pad[i].type = p[SNAP_TYPE + i] == SIO_PAD_DUALSHOCK;
        s_pad[i].connected = p[SNAP_CONNECTED] >> i & 1u;
        if (!g_psx_render_pass_active)
            digital_pad_history_reset(&s_pad[i].history, s_pad[i].buttons);
    }
    return 1;
}

/* --- lo que ya no hay --------------------------------------------------------------- */
uint32_t sio_read(uint32_t addr)
{
    const uint32_t reg = addr & 0xCu;       /* datos vacios; siempre listo para enviar */
    return reg == 0 ? 0xFFu : reg == 4u ? 5u : 0u;
}
void     sio_write(uint32_t addr, uint32_t value) { (void)addr; (void)value; }
void     sio_tick(int cycles) { (void)cycles; }
void     sio_advance(uint32_t cycles) { (void)cycles; }
uint32_t sio_cycles_to_irq(uint32_t mask) { (void)mask; return 0xFFFFFFFFu; }

int      sio_card_protocol_active(void) { return 0; }
int      sio_hold_present_for_card(void) { return 0; }
uint32_t sio_mc_sector_count(void) { return 0; }
void     sio_cards_replaced(void) {}
void     sio_card_handoff_on_imask(uint32_t before, uint32_t now) { (void)before; (void)now; }

uint32_t sio_get_seq(void) { return 0; }
int      sio_get_mc_max_state(void) { return 0; }
int      sio_get_tx_writes(void) { return 0; }
void sio_get_freeze_diag(int* irq, int* countdown, uint16_t* stat, uint16_t* ctrl, int* card)
{
    if (irq) *irq = 0;
    if (countdown) *countdown = 0;
    if (stat) *stat = 5;
    if (ctrl) *ctrl = 0;
    if (card) *card = 0;
}

void sio_set_multitap(int on) { (void)on; }
int  sio_get_multitap(void) { return 0; }
void sio_set_multitap_port(int port) { (void)port; }
void sio_set_multitap_analog(int on) { (void)on; }
int  sio_get_multitap_analog(void) { return 0; }
int  sio_pad_on_multitap(int slot) { (void)slot; return 0; }
void sio_set_legacy_cfg(int on) { (void)on; }
int  sio_get_pad_config_mode(int slot) { (void)slot; return 0; }

/* El juego no maneja la vibracion: usa la lectura simple del nucleo. */
void sio_get_pad_rumble(int slot, uint8_t* small, uint8_t* large)
{
    (void)slot;
    if (small) *small = 0;
    if (large) *large = 0;
}
void sio_get_pad_jogcon_motor(int slot, uint8_t* command, uint8_t* strength)
{
    sio_get_pad_rumble(slot, command, strength);
}
void sio_set_pad_negcon(int slot, uint8_t a, uint8_t b, uint8_t l)
{
    (void)slot; (void)a; (void)b; (void)l;
}
void sio_set_port_device(int slot, int kind) { (void)slot; (void)kind; }
int  sio_get_port_device(int slot) { (void)slot; return SIO_DEVICE_PAD; }
void sio_set_guncon_state(int slot, uint16_t b, uint16_t x, uint16_t y)
{
    (void)slot; (void)b; (void)x; (void)y;
}
void sio_mouse_add_motion(int slot, int dx, int dy) { (void)slot; (void)dx; (void)dy; }
void sio_set_mouse_buttons(int slot, int left, int right) { (void)slot; (void)left; (void)right; }
void sio_mouse_latch_press(int slot, int left, int right) { (void)slot; (void)left; (void)right; }
void sio_mouse_clear_input(int slot) { (void)slot; }
