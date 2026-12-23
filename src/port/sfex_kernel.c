/* sfex2p-port: el nucleo del juego, sin BIOS (docs/NATIVO.md, etapa 4).
 *
 * El juego pide a la BIOS unas 40 cosas: eventos, hilos, interrupciones, mandos
 * y tarjeta. Aqui estan esas, hechas en C para este juego; no hay ROM ni codigo
 * de BIOS recompilado. Se registra ante psxrecomp como un "backend" de BIOS
 * (psx_bios_backend.h): las direcciones de abajo no contienen codigo, son nombres
 * con los que el despachador (sfex_kernel_dispatch.c) llega a sfex_kernel_run.
 *
 * El estado vive en los primeros 64 KB de la RAM del juego, asi que savestates y
 * repeticiones lo llevan sin nada extra. Lo que el juego o el runtime leen directo
 * esta donde siempre: 0x100 manejadores, 0x108 proceso, 0x110 hilos, 0x120
 * eventos, 0x150 dispositivos.
 *
 * El comportamiento sigue a OpenBIOS (MIT, (c) PCSX-Redux authors), que fue la
 * BIOS del port hasta esta etapa. */
#include <stdint.h>
#include <string.h>

#include "cpu_state.h"
#include "memcard.h"
#include "psx_cycles.h"
#include "sfex_kernel.h"
#include "sfex_log.h"

int iso_mounted_read_raw(uint32_t lba, uint8_t* buffer);   /* patch 0022 */
extern int g_psx_call_bail;

/* --- mapa ------------------------------------------------------------------- */
#define G_HANDLERS 0x80000100u
#define G_PROCESS  0x80000108u
#define G_THREADS  0x80000110u
#define G_EVENTS   0x80000120u
#define G_DEVICES  0x80000150u

#define K          0x80000500u              /* variables propias */
#define K_TIMERACK (K + 0x00u)              /* 4: atender y volver, por contador; [3] = VBlank */
#define K_PADACK   (K + 0x10u)
#define K_PADON    (K + 0x14u)
#define K_CARDON   (K + 0x18u)
#define K_PADBUF   (K + 0x20u)              /* 2 punteros */
#define K_JMPBUF   (K + 0x28u)              /* 0 = volver de la interrupcion y ya */
#define K_CARDOP   (K + 0x30u)              /* 2 x { cuadros que faltan, aviso, clases } */
#define K_FIND     (K + 0x50u)              /* siguiente entrada, tarjeta, patron de 20 */
#define K_FILES    (K + 0x80u)              /* 8 x FILE */
#define FILE_SIZE  0x10u                    /* { usado|modo, tarjeta << 8 | bloque, posicion, largo } */
#define FILES      8u

#define A_HANDLERS 0x80000600u              /* 4 x { primero, - } */
#define A_NODES    0x80000640u              /* { siguiente, atender, revisar, - } */
#define NODE(n)    (A_NODES + (n) * 16u)
enum { N_SYSCALL, N_T0, N_T1, N_T2, N_T3, N_PAD };
#define A_PROCESS  0x80000700u
#define A_THREADS  0x80000800u
#define THREADS    4u                       /* TCB = 4 y EVENT = 16 en SYSTEM.CNF */
#define TCB_SIZE   0xC0u
#define A_EVENTS   0x80001400u
#define EVENTS     16u
#define EV_SIZE    0x1Cu
#define A_BTABLE   0x80001800u
#define A_CTABLE   0x80001A00u
/* La biblioteca del juego corrige errores de la BIOS de Sony escribiendo sobre su
 * codigo, que ubica por las tablas B0 y C0. Todas las entradas llevan a dos zonas
 * sin uso: ahi las correcciones no hacen nada. */
#define A_BDUMP    0x80002000u
#define A_CDUMP    0x80004000u
#define A_DEVICE   0x80005000u
#define STACK_TOP  0x80008000u

/* Nombres de funciones: "direcciones" de la ROM que no existe. */
#define ROM        0xBFC00000u
#define F_RET      (ROM + 0xF00u)           /* vuelta de una funcion del juego llamada de aqui */
#define F_NODE     (ROM + 0x800u)           /* + 16 * nodo: revisar; + 8: atender */
#define F_FIRST    (ROM + 0x700u)           /* firstfile de "bu" */
#define PAD_START  (A_BDUMP + 0x884u)       /* la biblioteca las deduce de la tabla B0 */
#define PAD_STOP   (A_BDUMP + 0x894u)

#define ENTRY      0x801CA7D8u
#define STACK      0x80200000u              /* STACK en SYSTEM.CNF */
static const char k_exe[] = "SLUS_011.05;1";

#define I_STAT 0x1F801070u
#define I_MASK 0x1F801074u
#define IRQ_VBLANK 0x01u
#define IRQ_PAD    0x80u

enum { AT = 1, V0, V1, A0, A1, A2, A3, T1 = 9, K0 = 26, K1, GP, SP, FP, RA };
#define C0_SR 12
#define C0_CAUSE 13
#define C0_EPC 14

#define EV_FREE    0u
#define EV_OFF     0x1000u
#define EV_ON      0x2000u
#define EV_READY   0x4000u
#define MODE_CALL  0x1000u
#define MODE_MARK  0x2000u
#define EVENT_CARD 0xF0000011u
#define EVENT_BU   0xF4000001u

/* --- memoria ---------------------------------------------------------------- */
static CPUState* s_cpu;
static uint32_t rd(uint32_t a) { return s_cpu->read_word(a); }
static void     wr(uint32_t a, uint32_t v) { s_cpu->write_word(a, v); }
static uint8_t  rb(uint32_t a) { return s_cpu->read_byte(a); }
static void     wb(uint32_t a, uint8_t v) { s_cpu->write_byte(a, v); }
static uint16_t rh(uint32_t a) { return s_cpu->read_half(a); }
static void     wh(uint32_t a, uint16_t v) { s_cpu->write_half(a, v); }
static void     spend(uint32_t cycles) { psx_advance_cycles(cycles); }

/* Llama a una funcion del juego desde aqui. 0 = no volvio (cambio de rumbo: hay
 * que salir de inmediato sin tocar nada). */
static int call(uint32_t fn, uint32_t a0)
{
    s_cpu->gpr[A0] = a0;
    s_cpu->gpr[RA] = F_RET;
    psx_dispatch_call(s_cpu, fn, F_RET);
    return !g_psx_call_bail && s_cpu->pc == 0;
}

/* --- eventos ---------------------------------------------------------------- */
static uint32_t event_at(uint32_t id) { return A_EVENTS + (id & 0xFFFFu) * EV_SIZE; }

static int deliver(uint32_t class, uint32_t spec)
{
    for (uint32_t i = 0; i < EVENTS; i++) {
        const uint32_t e = event_at(i);
        if (rd(e + 4u) != EV_ON || rd(e) != class || rd(e + 8u) != spec) continue;
        if (rd(e + 12u) == MODE_MARK) wr(e + 4u, EV_READY);
        else if (rd(e + 12u) == MODE_CALL && rd(e + 16u))
            if (!call(rd(e + 16u), 0)) return 0;
    }
    return 1;
}
static void undeliver(uint32_t class)
{
    for (uint32_t i = 0; i < EVENTS; i++) {
        const uint32_t e = event_at(i);
        if (rd(e + 4u) == EV_READY && rd(e) == class && rd(e + 12u) == MODE_MARK) wr(e + 4u, EV_ON);
    }
}
static uint32_t open_event(const uint32_t* r)
{
    for (uint32_t i = 0; i < EVENTS; i++) {
        const uint32_t e = event_at(i);
        if (rd(e + 4u) != EV_FREE) continue;
        wr(e, r[A0]);
        wr(e + 4u, EV_OFF);
        wr(e + 8u, r[A1]);
        wr(e + 12u, r[A2]);
        wr(e + 16u, r[A3]);
        return 0xF1000000u | i;
    }
    return 0xFFFFFFFFu;
}
static uint32_t test_event(uint32_t id)
{
    const uint32_t e = event_at(id);
    if (rd(e + 4u) != EV_READY) return 0;
    wr(e + 4u, EV_ON);
    return 1;
}
static void set_event(uint32_t id, uint32_t to)
{
    const uint32_t e = event_at(id);
    if (to == EV_FREE || rd(e + 4u) != EV_FREE) wr(e + 4u, to);
}

/* --- manejadores de interrupcion --------------------------------------------- */
static void enqueue(uint32_t priority, uint32_t node)
{
    const uint32_t head = rd(G_HANDLERS) + priority * 8u;
    wr(node, rd(head));
    wr(head, node);
}
static uint32_t dequeue(uint32_t priority, uint32_t node)
{
    uint32_t at = rd(G_HANDLERS) + priority * 8u;
    for (uint32_t n = rd(at); n; at = n, n = rd(at)) {
        if (n != node) continue;
        wr(at, rd(n));
        return n;
    }
    return 0;
}
static int pending(uint32_t irq) { return (rd(I_MASK) & rd(I_STAT) & irq) != 0; }

/* --- hilos ------------------------------------------------------------------- */
static uint32_t open_thread(uint32_t pc, uint32_t sp, uint32_t gp)
{
    for (uint32_t i = 0; i < THREADS; i++) {
        const uint32_t t = A_THREADS + i * TCB_SIZE;
        if (rd(t) != 0x1000u) continue;
        wr(t, 0x4000u);
        wr(t + 4u, 0x1000u);
        wr(t + 8u + SP * 4u, sp);
        wr(t + 8u + FP * 4u, sp);
        wr(t + 8u + GP * 4u, gp);
        wr(t + 0x88u, pc);
        return 0xFF000000u | i;
    }
    return 0xFFFFFFFFu;
}

/* --- entrar y salir de una interrupcion --------------------------------------- */
static void leave_exception(void)
{
    CPUState* c = s_cpu;
    const uint32_t r = rd(rd(G_PROCESS)) + 8u;
    for (int i = 1; i < 32; i++)
        if (i != K0) c->gpr[i] = rd(r + (uint32_t)i * 4u);
    const uint32_t sr = rd(r + 0x8Cu);
    c->hi = rd(r + 0x84u);
    c->lo = rd(r + 0x88u);
    c->gpr[K0] = rd(r + 0x80u);
    c->cop0[C0_SR] = (sr & 0xFFFFFFF0u) | ((sr >> 2) & 0x0Fu);
    spend(60);
    psx_rfe_mark_escape();
    c->pc = c->gpr[K0];
}

static void read_pads(void);
static int  card_frame(void);

/* Los manejadores propios. 0 = no volver: o ya se salio de la interrupcion, o el
 * juego cambio de rumbo. */
static int own_handler(uint32_t n)
{
    static const uint32_t k_irq[] = { 0, 0x10u, 0x20u, 0x40u, IRQ_VBLANK, IRQ_VBLANK };
    if (n == N_SYSCALL) {
        const uint32_t cause = s_cpu->cop0[C0_CAUSE] & 0x3Cu;
        if (cause == 0) return 1;
        /* EnterCritical, ExitCritical y ChangeThread los resuelve traps.c. */
        const uint32_t r = rd(rd(G_PROCESS)) + 8u;
        sfex_logf("sfex: nucleo: excepcion %u en %08x\n", cause >> 2, rd(r + 0x80u));
        wr(r + 0x80u, rd(r + 0x80u) + 4u);
        leave_exception();
        return 0;
    }
    if (!pending(k_irq[n])) return 1;
    if (n == N_PAD) {
        if (rd(K_PADON)) read_pads();
        if (rd(K_PADACK)) wr(I_STAT, ~IRQ_VBLANK);
        return !rd(K_CARDON) || card_frame();
    }
    if (!deliver(0xF2000000u + (n - N_T0), 2)) return 0;
    if (!rd(K_TIMERACK + (n - N_T0) * 4u)) return 1;
    wr(I_STAT, ~k_irq[n]);
    leave_exception();
    return 0;
}

static void exception(void)
{
    CPUState* c = s_cpu;
    const uint32_t r = rd(rd(G_PROCESS)) + 8u;
    uint32_t epc = c->cop0[C0_EPC];
    for (int i = 1; i < 32; i++)
        if (i != K0) wr(r + (uint32_t)i * 4u, c->gpr[i]);
    /* Interrumpida una orden del GTE, ya se hizo: seguir en la proxima. */
    if (!(c->cop0[C0_CAUSE] & 0x3Cu) && ((rd(epc) >> 24) & 0xFEu) == 0x4Au) epc += 4u;
    wr(r + 0x80u, epc);
    wr(r + 0x84u, c->hi);
    wr(r + 0x88u, c->lo);
    wr(r + 0x8Cu, c->cop0[C0_SR]);
    wr(r + 0x90u, c->cop0[C0_CAUSE]);
    c->gpr[K0] = r;
    c->gpr[GP] = 0;
    c->gpr[SP] = c->gpr[FP] = STACK_TOP;
    spend(120);

    for (uint32_t p = 0; p < 4u; p++) {
        for (uint32_t node = rd(rd(G_HANDLERS) + p * 8u); node; node = rd(node)) {
            const uint32_t check = rd(node + 8u), act = rd(node + 4u);
            if (check - F_NODE < 0x100u) {
                if (!own_handler((check - F_NODE) >> 4)) return;
            } else if (check) {
                if (!call(check, 0)) return;
                if (c->gpr[V0] && act && !call(act, c->gpr[V0])) return;
            }
        }
    }
    /* El resto lo atiende el juego: su biblioteca dejo aqui adonde saltar. */
    const uint32_t j = rd(K_JMPBUF);
    if (!j) { leave_exception(); return; }
    c->gpr[RA] = rd(j);
    c->gpr[SP] = rd(j + 4u);
    c->gpr[FP] = rd(j + 8u);
    for (uint32_t i = 0; i < 8u; i++) c->gpr[16u + i] = rd(j + 12u + i * 4u);
    c->gpr[GP] = rd(j + 44u);
    c->gpr[A0] = j;
    c->gpr[A1] = c->gpr[V0] = 1;
    c->pc = c->gpr[RA];
}

/* --- mandos: se leen una vez por cuadro, en el VBlank -------------------------- */
#define SIO_DATA 0x1F801040u
#define SIO_STAT 0x1F801044u
#define SIO_MODE 0x1F801048u
#define SIO_CTRL 0x1F80104Au
#define SIO_BAUD 0x1F80104Eu

static int pad_wait(uint32_t address, uint32_t bit, uint32_t tries)
{
    while (!(rd(address) & bit)) {
        if (!tries--) return 0;
        spend(16);
    }
    return 1;
}
/* Manda un byte y recibe otro; last = no se espera que el mando pida mas. */
static int pad_byte(uint8_t out, uint8_t* in, int last)
{
    wr(I_STAT, ~IRQ_PAD);
    wb(SIO_DATA, out);
    spend(40);
    wh(SIO_CTRL, (uint16_t)(rh(SIO_CTRL) | 0x10u));
    if (!pad_wait(SIO_STAT, 2u, 400)) return 0;
    *in = rb(SIO_DATA);
    return last || pad_wait(I_STAT, IRQ_PAD, 80);
}
static void read_pad(uint32_t port)
{
    const uint32_t to = rd(K_PADBUF + port * 4u);
    const uint16_t select = port ? 0x2000u : 0;
    uint8_t b = 0, id = 0;
    if (!to) return;
    wb(to, 0xFF);
    wh(SIO_CTRL, select | 0x0002u);
    (void)rb(SIO_DATA);
    spend(80);
    wh(SIO_CTRL, select | 0x1003u);
    int ok = pad_byte(0x01, &b, 0) && pad_byte(0x42, &id, 0);
    if (ok) {
        wb(to + 1u, id);
        ok = pad_byte(0, &b, 0) && b == 0x5A;
    }
    const uint32_t bytes = ((id & 15u) ? (id & 15u) : 16u) * 2u;
    for (uint32_t i = 0; ok && i < bytes; i++) {
        ok = pad_byte(0, &b, i + 1u == bytes);
        if (ok) wb(to + 2u + i, b);
    }
    if (ok) wb(to, 0);
    wh(SIO_CTRL, 0);
    wr(I_STAT, ~IRQ_PAD);
}
static void read_pads(void) { read_pad(0); read_pad(1); }

static void sio_setup(void)
{
    wh(SIO_CTRL, 0x40);
    wh(SIO_BAUD, 0x88);
    wh(SIO_MODE, 13);
    wh(SIO_CTRL, 0);
}
/* El manejador de VBlank propio, puesto de nuevo al frente. */
static void vblank_on(void)
{
    sio_setup();
    dequeue(2, NODE(N_PAD));
    enqueue(2, NODE(N_PAD));
    wr(I_MASK, rd(I_MASK) | IRQ_VBLANK);
    wr(K_PADACK, 1);
    wr(K_TIMERACK + 12u, 0);
}
static void vblank_off(void)
{
    wr(K_TIMERACK + 12u, 1);
    dequeue(2, NODE(N_PAD));
}
static void init_pad(const uint32_t* r)
{
    wr(K_PADBUF, r[A0]);
    wr(K_PADBUF + 4u, r[A2]);
    for (uint32_t i = 0; i < r[A1]; i++) wb(r[A0] + i, 0);
    for (uint32_t i = 0; i < r[A3]; i++) wb(r[A2] + i, 0);
    wr(K_PADON, 1);
}

/* --- memory card: directo a la imagen que mantiene memcard.c -------------------- */
#define FRAME     128u
#define BLOCK     8192u
#define USED      0x51u
#define CLEAR     0xA0u
#define ASYNC     0x8000u
#define CREATE    0x0200u
enum { SPEC_DONE = 0x0004u, SPEC_TIMEOUT = 0x0100u };

typedef struct { uint8_t raw[FRAME]; } Frame;

static int  frame_get(int card, uint32_t n, Frame* f) { return memcard_read_sector(card, (int)n, f->raw) == 0; }
static int  frame_put(int card, uint32_t n, Frame* f, int sign)
{
    if (sign) {
        uint8_t x = 0;
        for (uint32_t i = 0; i < FRAME - 1u; i++) x ^= f->raw[i];
        f->raw[FRAME - 1u] = x;
    }
    return memcard_write_sector(card, (int)n, f->raw) == 0;
}
static uint32_t f_state(const Frame* f) { return f->raw[0]; }
static uint32_t f_size(const Frame* f) { uint32_t v; memcpy(&v, f->raw + 4, 4); return v; }
static uint32_t f_next(const Frame* f) { return (uint32_t)f->raw[8] | (uint32_t)f->raw[9] << 8; }
static void     f_set(Frame* f, uint32_t state, uint32_t size, uint32_t next)
{
    memset(f->raw, 0, 4);
    f->raw[0] = (uint8_t)state;
    memcpy(f->raw + 4, &size, 4);
    f->raw[8] = (uint8_t)next;
    f->raw[9] = (uint8_t)(next >> 8);
}
static int formatted(int card)
{
    Frame f;
    return frame_get(card, 0, &f) && f.raw[0] == 'M' && f.raw[1] == 'C';
}
static int port_of(uint32_t device) { return (int)((device >> 4) & 1u); }

/* El juego pide y despues espera el aviso: llega en el VBlank siguiente. */
static void card_answer(int card, uint32_t spec, int both)
{
    wr(K_CARDOP + (uint32_t)card * 12u, 1);
    wr(K_CARDOP + (uint32_t)card * 12u + 4u, spec);
    wr(K_CARDOP + (uint32_t)card * 12u + 8u, (uint32_t)both);
}
static int card_frame(void)
{
    undeliver(EVENT_CARD);
    for (uint32_t c = 0; c < 2u; c++) {
        const uint32_t op = K_CARDOP + c * 12u;
        if (!rd(op)) continue;
        wr(op, 0);
        if (!deliver(EVENT_CARD, rd(op + 4u))) return 0;
        if (rd(op + 8u) && !deliver(EVENT_BU, rd(op + 4u))) return 0;
    }
    return 1;
}
static int card_busy(int card) { return rd(K_CARDOP + (uint32_t)card * 12u) != 0; }
static uint32_t card_ask(uint32_t device)
{
    const int card = port_of(device);
    if (card_busy(card)) return 0;
    card_answer(card, memcard_is_present(card) ? SPEC_DONE : SPEC_TIMEOUT, 1);
    return 1;
}

/* "bu00:nombre" -> tarjeta; deja el nombre en name. -1 = otra cosa. */
static int path_of(uint32_t path, char name[21])
{
    static const char k_bu[] = "bu";
    for (uint32_t i = 0; i < 2u; i++)
        if (rb(path + i) != (uint8_t)k_bu[i]) return -1;
    const int card = rb(path + 2u) == '1';
    if (rb(path + 4u) != ':') return -1;
    uint32_t i = 0;
    for (; i < 20u && (name[i] = (char)rb(path + 5u + i)); i++) {}
    name[i] = 0;
    return card;
}
static int matches(const char* name, const char* pattern)
{
    for (; *name; name++, pattern++)
        if (*pattern != '?' && *pattern != *name) return 0;
    return !*pattern || *pattern == '?';
}
static int find(int card, uint32_t from, const char* pattern, Frame* f)
{
    for (uint32_t i = from; i < 15u; i++) {
        if (!frame_get(card, i + 1u, f) || f_state(f) != USED) continue;
        char name[21];
        memcpy(name, f->raw + 10, 20);
        name[20] = 0;
        if (name[0] && matches(name, pattern)) return (int)i;
    }
    return -1;
}

static uint32_t file_at(uint32_t fd) { return fd < FILES && rd(K_FILES + fd * FILE_SIZE) ? K_FILES + fd * FILE_SIZE : 0; }

static uint32_t card_create(int card, const char* name, uint32_t blocks)
{
    uint32_t free_at[15], n = 0;
    Frame f;
    for (uint32_t i = 0; i < 15u && n < blocks; i++)
        if (frame_get(card, i + 1u, &f) && (f_state(&f) & 0xF0u) == CLEAR) free_at[n++] = i;
    if (!blocks || n < blocks) return 0;
    for (uint32_t i = 0; i < blocks; i++) {
        const int last = i + 1u == blocks;
        memset(&f, 0, sizeof f);
        f_set(&f, i == 0 ? USED : last ? 0x53u : 0x52u, i == 0 ? blocks * BLOCK : 0,
              last ? 0xFFFFu : free_at[i + 1u]);
        if (i == 0) memcpy(f.raw + 10, name, strlen(name));
        if (!frame_put(card, free_at[i] + 1u, &f, 1)) return 0;
    }
    memcard_flush_sector(card);
    return 1;
}
static uint32_t file_open(uint32_t path, uint32_t mode)
{
    char name[21];
    Frame f;
    const int card = path_of(path, name);
    if (card < 0 || card_busy(card) || !formatted(card)) return 0xFFFFFFFFu;
    if (mode & CREATE) {
        if (find(card, 0, name, &f) >= 0 || !card_create(card, name, mode >> 16)) return 0xFFFFFFFFu;
    }
    const int at = find(card, 0, name, &f);
    if (at < 0) return 0xFFFFFFFFu;
    for (uint32_t fd = 2; fd < FILES; fd++) {        /* 0 y 1 son la consola */
        const uint32_t file = K_FILES + fd * FILE_SIZE;
        if (rd(file)) continue;
        wr(file, 0x10000u | (mode & 0xFFFFu));
        wr(file + 4u, (uint32_t)card << 8 | (uint32_t)at);
        wr(file + 8u, 0);
        wr(file + 12u, f_size(&f));
        return fd;
    }
    return 0xFFFFFFFFu;
}
/* Sector de la tarjeta para una posicion del archivo; 0 = fuera. */
static uint32_t file_sector(int card, uint32_t block, uint32_t sector)
{
    Frame f;
    for (; sector >= 64u; sector -= 64u) {
        if (!frame_get(card, block + 1u, &f) || (block = f_next(&f)) >= 15u) return 0;
    }
    return (block + 1u) * 64u + sector;
}
static uint32_t file_move(uint32_t fd, uint32_t memory, uint32_t bytes, int write)
{
    const uint32_t file = file_at(fd);
    if (!file) return fd < 2u ? bytes : 0xFFFFFFFFu;    /* texto a la consola */
    const uint32_t where = rd(file + 4u), pos = rd(file + 8u);
    const int card = (int)(where >> 8), async = (rd(file) & ASYNC) != 0;
    if (card_busy(card) || (pos & (FRAME - 1u)) || pos >= rd(file + 12u)) return 0xFFFFFFFFu;
    undeliver(EVENT_BU);
    uint32_t done = 0;
    for (; done + FRAME <= bytes; done += FRAME) {
        Frame f;
        const uint32_t sector = file_sector(card, where & 0xFFu, (pos + done) / FRAME);
        if (!sector) break;
        if (write) {
            for (uint32_t i = 0; i < FRAME; i++) f.raw[i] = rb(memory + done + i);
            if (!frame_put(card, sector, &f, 0)) break;
        } else {
            if (!frame_get(card, sector, &f)) break;
            for (uint32_t i = 0; i < FRAME; i++) wb(memory + done + i, f.raw[i]);
        }
    }
    if (write && done) memcard_flush_sector(card);
    wr(file + 8u, pos + done);
    if (!async) return done == bytes ? bytes : 0xFFFFFFFFu;
    card_answer(card, done == (bytes & ~(FRAME - 1u)) ? SPEC_DONE : SPEC_TIMEOUT, 1);
    return 0;
}
static uint32_t file_seek(uint32_t fd, uint32_t offset, uint32_t from)
{
    const uint32_t file = file_at(fd);
    if (!file || from > 1u) return 0xFFFFFFFFu;
    wr(file + 8u, offset + (from ? rd(file + 8u) : 0));
    return rd(file + 8u);
}
static uint32_t next_file(uint32_t entry)
{
    char pattern[24];
    Frame f;
    const int card = (int)rd(K_FIND + 4u);
    for (uint32_t i = 0; i < 24u; i++) pattern[i] = (char)rb(K_FIND + 8u + i);
    const int at = find(card, rd(K_FIND), pattern, &f);
    if (at < 0) { wr(K_FIND, 15); return 0; }
    wr(K_FIND, (uint32_t)at + 1u);
    for (uint32_t i = 0; i < 20u; i++) wb(entry + i, f.raw[10u + i]);
    wr(entry + 0x14u, f_state(&f) & 0xF0u);
    wr(entry + 0x18u, f_size(&f));
    wr(entry + 0x20u, ((uint32_t)at + 1u) * 64u);
    return entry;
}
static uint32_t first_file(uint32_t path, uint32_t entry)
{
    char name[21];
    const int card = path_of(path, name);
    wr(A_DEVICE + 0x34u, F_FIRST);      /* la biblioteca lo cambia antes de llamar */
    if (card < 0 || card_busy(card) || !formatted(card)) return 0;
    int any = !name[0];
    for (uint32_t i = 0; i < 20u; i++) {
        if (!any && name[i] == '*') any = 1;
        wb(K_FIND + 8u + i, any ? '?' : (uint8_t)name[i]);
        if (!any && !name[i]) break;
    }
    wb(K_FIND + 8u + 20u, 0);
    wr(K_FIND, 0);
    wr(K_FIND + 4u, (uint32_t)card);
    return next_file(entry);
}
static uint32_t format(uint32_t path)
{
    char name[21];
    Frame f;
    const int card = path_of(path, name);
    if (card < 0 || card_busy(card) || !memcard_is_present(card)) return 0;
    memset(&f, 0, sizeof f);
    f.raw[0] = 'M';
    f.raw[1] = 'C';
    int ok = frame_put(card, 0, &f, 1);
    for (uint32_t i = 1; ok && i < 36u; i++) {
        memset(&f, 0, sizeof f);
        if (i < 16u) f_set(&f, CLEAR, 0, 0xFFFFu);
        else { memset(f.raw, 0xFF, 4); f.raw[8] = f.raw[9] = 0xFF; }
        ok = frame_put(card, i, &f, 1);
    }
    memcard_flush_sector(card);
    return (uint32_t)ok;
}
static uint32_t raw_write(uint32_t device, uint32_t sector, uint32_t memory)
{
    const int card = port_of(device);
    Frame f;
    if (card_busy(card) || sector > 0x400u) return 0;
    int ok = memcard_is_present(card);
    if (ok && memory) {
        for (uint32_t i = 0; i < FRAME; i++) f.raw[i] = rb(memory + i);
        ok = frame_put(card, sector, &f, 0);
        memcard_flush_sector(card);
    }
    card_answer(card, ok ? SPEC_DONE : SPEC_TIMEOUT, 0);
    return 1;
}

/* --- encendido ------------------------------------------------------------------ */
static int find_exe(uint32_t* lba, uint32_t* bytes)
{
    uint8_t raw[2352];
    const uint8_t* d = raw + 24;
    if (!iso_mounted_read_raw(16, raw) || memcmp(d + 1, "CD001", 5) != 0) return 0;
    uint32_t root, length;
    memcpy(&root, d + 158, 4);
    memcpy(&length, d + 166, 4);
    for (uint32_t s = 0; s < length / 2048u && s < 32u; s++) {
        if (!iso_mounted_read_raw(root + s, raw)) return 0;
        for (uint32_t i = 0; i < 2048u && d[i]; i += d[i]) {
            if (i + 33u + d[i + 32u] > 2048u) break;
            if (d[i + 32u] != sizeof k_exe - 1u || memcmp(d + i + 33u, k_exe, sizeof k_exe - 1u) != 0) continue;
            memcpy(lba, d + i + 2u, 4);
            memcpy(bytes, d + i + 10u, 4);
            return 1;
        }
    }
    return 0;
}
static uint32_t le32(const uint8_t* p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void boot(void)
{
    CPUState* c = s_cpu;
    uint8_t raw[2352];
    uint32_t lba = 0, bytes = 0;

    /* Buses como los deja una consola al encender: el modelo de tiempos los mira. */
    static const uint32_t k_bus[][2] = {
        { 0x1F801010u, 0x0013243Fu }, { 0x1F801060u, 0x00000B88u }, { 0x1F801020u, 0x00031125u },
        { 0x1F801000u, 0x1F000000u }, { 0x1F801004u, 0x1F802000u }, { 0x1F801008u, 0x0013243Fu },
        { 0x1F801014u, 0x200931E1u }, { 0x1F801018u, 0x00020843u }, { 0x1F80100Cu, 0x00003022u },
        { 0x1F80101Cu, 0x00070777u }, { 0xFFFE0130u, 0x0001E988u },
    };
    for (int i = 0; i < 32; i++) c->gpr[i] = 0;
    c->cop0[C0_SR] = 0x40000000u;
    c->cop0[C0_CAUSE] = 0;
    for (uint32_t i = 0; i < sizeof k_bus / sizeof k_bus[0]; i++) wr(k_bus[i][0], k_bus[i][1]);
    wr(I_MASK, 0);
    wr(I_STAT, 0);
    for (uint32_t a = 0x1F801D80u; a < 0x1F801D88u; a += 2u) wh(a, 0);
    wr(0x1F801814u, 0x03000000u);                        /* imagen encendida */

    for (uint32_t a = 0x80000000u; a < 0x80010000u; a += 4u) wr(a, 0);
    wr(0x80000060u, 2);
    for (uint32_t v = 0x80u; v <= 0xC0u; v += 0x10u) {
        if (v == 0x90u) continue;
        const uint32_t reg = v == 0x80u ? K0 : 8u;       /* lui, addiu, jr */
        wr(0x80000000u + v, 0x3C000000u | reg << 16 | ROM >> 16);
        wr(0x80000004u + v, 0x24000000u | reg << 21 | reg << 16 | v);
        wr(0x80000008u + v, 0x00000008u | reg << 21);
    }
    wr(G_HANDLERS, A_HANDLERS);  wr(G_HANDLERS + 4u, 32);
    wr(G_PROCESS, A_PROCESS);    wr(G_PROCESS + 4u, 4);
    wr(G_THREADS, A_THREADS);    wr(G_THREADS + 4u, THREADS * TCB_SIZE);
    wr(G_EVENTS, A_EVENTS);      wr(G_EVENTS + 4u, EVENTS * EV_SIZE);
    wr(G_DEVICES, A_DEVICE);     wr(G_DEVICES + 4u, A_DEVICE + 0x50u);
    wr(A_PROCESS, A_THREADS);
    for (uint32_t i = 0; i < THREADS; i++) wr(A_THREADS + i * TCB_SIZE, i ? 0x1000u : 0x4000u);
    for (uint32_t i = 0; i < 0x60u; i++) wr(A_BTABLE + i * 4u, A_BDUMP);
    for (uint32_t i = 0; i < 0x20u; i++) wr(A_CTABLE + i * 4u, A_CDUMP);
    wr(A_CDUMP + 0x70u, 0x8000u);                        /* puntero que lee _patch_card */
    wr(A_CDUMP + 0x74u, 0x4000u);
    wr(A_DEVICE, A_DEVICE + 0x60u);
    wr(A_DEVICE + 0x34u, F_FIRST);
    wr(A_DEVICE + 0x60u, 'b' | 'u' << 8);
    for (uint32_t n = N_SYSCALL; n <= N_PAD; n++) {
        wr(NODE(n) + 4u, F_NODE + n * 16u + 8u);
        wr(NODE(n) + 8u, F_NODE + n * 16u);
    }
    enqueue(0, NODE(N_SYSCALL));
    for (uint32_t n = N_T0; n <= N_T3; n++) {
        enqueue(1, NODE(n));
        wr(K_TIMERACK + (n - N_T0) * 4u, 1);
    }
    for (uint32_t t = 0; t < 3u; t++)
        for (uint32_t i = 0; i < 12u; i += 4u) wr(0x1F801100u + t * 16u + (i == 0 ? 4u : i == 4u ? 8u : 0), 0);

    for (uint32_t a = 0x80010000u; a < STACK; a += 4u) wr(a, 0);
    if (!find_exe(&lba, &bytes) || !iso_mounted_read_raw(lba, raw) || memcmp(raw + 24, "PS-X EXE", 8) != 0 ||
        le32(raw + 24 + 16) != ENTRY) {
        sfex_logf("sfex: nucleo: no se pudo leer %s del disco\n", k_exe);
        c->pc = 0;
        return;
    }
    const uint32_t to = le32(raw + 24 + 24), size = le32(raw + 24 + 28);
    for (uint32_t s = 0; s < size / 2048u; s++) {
        if (!iso_mounted_read_raw(lba + 1u + s, raw)) break;
        for (uint32_t i = 0; i < 2048u; i += 4u) wr(to + s * 2048u + i, le32(raw + 24 + i));
    }
    sfex_logf("sfex: nucleo propio, sin BIOS: %s, %u bytes en %08x\n", k_exe, size, to);
    c->gpr[SP] = c->gpr[FP] = STACK;
    c->gpr[A0] = 1;
    c->gpr[RA] = F_RET;
    c->pc = ENTRY;
}

/* --- las llamadas ------------------------------------------------------------------ */
static void unknown(uint32_t table, uint32_t fn)
{
    static uint8_t seen[3][256];
    if (seen[table][fn]) return;
    seen[table][fn] = 1;
    sfex_logf("sfex: nucleo: llamada %c0:%02X sin hacer, desde %08x\n", (int)('A' + table), fn, s_cpu->gpr[RA]);
}

/* Devuelve 0 si la llamada decidio adonde sigue el juego. */
static int service(uint32_t table, uint32_t fn)
{
    CPUState* c = s_cpu;
    uint32_t* r = c->gpr;
    spend(30);
    switch (table << 8 | fn) {
    case 0x039:                                          /* InitHeap: nadie pide memoria */
    case 0x03F:                                          /* printf */
    case 0x044: break;                                   /* FlushCache */
    case 0x049: wr(0x1F801810u, r[A0]); break;           /* GPU_cw */
    case 0x070:                                          /* _bu_init */
    case 0x072: break;                                   /* CdRemove */
    case 0x0AB:                                          /* _card_info */
    case 0x0AC: r[V0] = card_ask(r[A0]); break;          /* _card_load */

    case 0x107: {                                        /* DeliverEvent */
        const uint32_t back = r[RA];
        if (!deliver(r[A0], r[A1])) return 0;
        r[RA] = back;
        break;
    }
    case 0x108: r[V0] = open_event(r); break;
    case 0x109: set_event(r[A0], EV_FREE); r[V0] = 1; break;
    case 0x10B: r[V0] = test_event(r[A0]); break;
    case 0x10C: set_event(r[A0], EV_ON); r[V0] = 1; break;
    case 0x10D: set_event(r[A0], EV_OFF); r[V0] = 1; break;
    case 0x10E: r[V0] = open_thread(r[A0], r[A1], r[A2]); break;
    case 0x10F: wr(A_THREADS + (r[A0] & 0xFFFFu) * TCB_SIZE, 0x1000u); r[V0] = 1; break;
    case 0x110:                                          /* ChangeThread: syscall 3 */
        r[A1] = A_THREADS + (r[A0] & 0xFFFFu) * TCB_SIZE;
        r[A0] = 3;
        r[V0] = 1;
        c->pc = c->gpr[RA];
        if (psx_syscall(c, 0)) return 0;
        break;
    case 0x112: init_pad(r); r[V0] = 1; break;
    case 0x113: vblank_on(); wr(I_STAT, ~IRQ_VBLANK); break;
    case 0x114: vblank_off(); break;
    case 0x117: leave_exception(); return 0;
    case 0x118: wr(K_JMPBUF, 0); break;
    case 0x119: wr(K_JMPBUF, r[A0]); break;
    case 0x132: r[V0] = file_open(r[A0], r[A1]); break;
    case 0x133: r[V0] = file_seek(r[A0], r[A1], r[A2]); break;
    case 0x134: r[V0] = file_move(r[A0], r[A1], r[A2], 0); break;
    case 0x135: r[V0] = file_move(r[A0], r[A1], r[A2], 1); break;
    case 0x136: if (file_at(r[A0])) wr(file_at(r[A0]), 0); r[V0] = r[A0]; break;
    case 0x141: r[V0] = format(r[A0]); break;
    case 0x142: r[V0] = first_file(r[A0], r[A1]); break;
    case 0x143: r[V0] = next_file(r[A0]); break;
    case 0x14A: wr(K_PADON, r[A0]); r[V0] = 0; break;    /* InitCard */
    case 0x14B: vblank_on(); wr(K_CARDON, 1); r[V0] = 1; break;
    case 0x14C: vblank_off(); wr(K_CARDON, 0); r[V0] = 1; break;
    case 0x14E: r[V0] = raw_write(r[A0], r[A1], r[A2]); break;
    case 0x150: break;                                   /* _new_card: aqui no hay tarjetas nuevas */
    case 0x156: r[V0] = A_CTABLE; break;
    case 0x157: r[V0] = A_BTABLE; break;
    case 0x15B: r[V0] = rd(K_PADACK); wr(K_PADACK, r[A0]); break;

    case 0x202: enqueue(r[A0], r[A1]); r[V0] = 0; break;
    case 0x203: r[V0] = dequeue(r[A0], r[A1]); break;
    case 0x20A: {                                        /* ChangeClearRCnt */
        const uint32_t at = K_TIMERACK + (r[A0] & 3u) * 4u;
        r[V0] = rd(at);
        wr(at, r[A1]);
        break;
    }
    default: unknown(table, fn); r[V0] = 0; break;
    }
    return 1;
}

int sfex_kernel_run(CPUState* cpu, uint32_t address)
{
    uint32_t phys = address & 0x1FFFFFFFu;
    if (phys >= 0x10000u && phys - 0x1FC00000u >= 0x80000u) return 0;
    if (phys >= 0x1FC00000u && phys - 0x1FC00000u < 0x100u && phys != 0x1FC00000u) phys -= 0x1FC00000u;
    s_cpu = cpu;
    cpu->pc = 0;
    int stay = 1;
    switch (phys) {
    case 0x1FC00000u: boot(); return 1;
    case 0x80u:
    case 0x1FC00180u: exception(); return 1;
    case 0xA0u: case 0xB0u: case 0xC0u:
        stay = service((phys - 0xA0u) >> 4, cpu->gpr[T1] & 0xFFu);
        break;
    case PAD_START & 0x1FFFFFFFu: wr(K_PADON, 1); break;
    case PAD_STOP & 0x1FFFFFFFu: wr(K_PADON, 0); break;
    case F_FIRST & 0x1FFFFFFFu:                          /* (archivo, nombre, entrada) */
        cpu->gpr[V0] = 0;
        break;
    default:
        sfex_logf("sfex: nucleo: salto a %08x, desde %08x\n", address, cpu->gpr[RA]);
        return 0;
    }
    if (stay) cpu->pc = cpu->gpr[RA];
    return 1;
}
