// mzmon: UART RAM monitor for the 88MZ100. Loaded by the boot ROM (tools/mzmon.py), never touches flash.
// Runs on the clock and UART2 pin setup the ROM left (RC32M, GPIO4/6). FAULTMASK + BFHFNMIGN are set around probe
// accesses, so a bus fault is recorded in CFSR and reported per word instead of crashing.
// All fields little endian. Every reply ends with sum16 over the reply.
//  'i'                         -> "MZM1" cpuid(4) dll(2) stack(4)
//  'r' width(1) addr(4) n(2)   -> n*4 bytes, fault bitmap (n+7)/8
//  'w' width(1) addr(4) val(4) -> fault(1)
//  'L' addr(4) n(2) data sum16 -> ok(1)          bulk load, bytes
//  'c' addr(4) r0..r3          -> r0(4)          call; the code may print, so replies start with 0xA5 0x5A
//  'b' div(2)                  -> ok(1) at the old rate, then switches
#include <stdint.h>
#define R32(a) (*(volatile uint32_t *)(a))
#define U 0x48020000u
#define LSR R32(U + 0x14)
static uint16_t sum;
static void tx(uint8_t c) { while (!(LSR & 0x20)); R32(U) = c; sum += c; }
static uint8_t rx(void) { while (!(LSR & 1)); return R32(U); }
static void tx32(uint32_t v) { for (int i = 0; i < 4; i++) tx(v >> (8 * i)); }
static uint32_t rxn(int n) { uint32_t v = 0; for (int i = 0; i < n; i++) v |= (uint32_t)rx() << (8 * i); return v; }
static void end(void) { uint16_t s = sum; tx(s); tx(s >> 8); }
#define CCR R32(0xE000ED14)
#define CFSR R32(0xE000ED28)
#define HFSR R32(0xE000ED2C)
static inline void guard(void) { __asm volatile("cpsid f"); CCR |= 1 << 8; CFSR = 0xffffffff; __asm volatile("dsb"); }
static inline int unguard(void) {
    __asm volatile("dsb\n isb"); uint32_t f = CFSR; CFSR = 0xffffffff; HFSR = 0xffffffff;
    CCR &= ~(1u << 8); __asm volatile("cpsie f"); return f != 0;
}
static uint32_t peek(int w, uint32_t a, int *f) {
    uint32_t v = 0xDEADFA17; guard();
    if (w == 1) v = *(volatile uint8_t *)a; else if (w == 2) v = *(volatile uint16_t *)a; else v = R32(a);
    if ((*f = unguard())) v = 0xDEADFA17;
    return v;
}
static int poke(int w, uint32_t a, uint32_t v) {
    guard();
    if (w == 1) *(volatile uint8_t *)a = v; else if (w == 2) *(volatile uint16_t *)a = v; else R32(a) = v;
    return unguard();
}
static uint16_t dll(void) { R32(U + 0xC) |= 0x80; uint16_t d = (R32(U) & 0xff) | (R32(U + 4) & 0xff) << 8; R32(U + 0xC) &= ~0x80u; return d; }
extern uint32_t _bss, _ebss;
__attribute__((noreturn)) void cmain(void) {
    static uint8_t bm[512];
    for (uint32_t *p = &_bss; p < &_ebss; p++) *p = 0;
    R32(0xE000ED08) = 0x20100000;
    for (;;) {
        uint8_t c = rx(); sum = 0;
        if (c == 'i') { tx('M'); tx('Z'); tx('M'); tx('1'); tx32(R32(0xE000ED00)); uint16_t d = dll(); tx(d); tx(d >> 8); tx32((uint32_t)__builtin_frame_address(0)); end(); }
        else if (c == 'r') {
            int w = rx(), f; uint32_t a = rxn(4); int n = rxn(2); if (n > 4096) n = 4096;
            for (int i = 0; i < (n + 7) / 8; i++) bm[i] = 0;
            for (int i = 0; i < n; i++) { tx32(peek(w, a + i * w, &f)); if (f) bm[i >> 3] |= 1 << (i & 7); }
            for (int i = 0; i < (n + 7) / 8; i++) tx(bm[i]);
            end();
        } else if (c == 'w') { int w = rx(); uint32_t a = rxn(4), v = rxn(4); tx(poke(w, a, v)); end(); }
        else if (c == 'L') {
            uint8_t *a = (uint8_t *)rxn(4); int n = rxn(2); uint16_t s = 0;
            for (int i = 0; i < n; i++) { uint8_t b = rx(); a[i] = b; s += b; }
            tx(s == (uint16_t)rxn(2)); end();
        } else if (c == 'c') {
            uint32_t a = rxn(4), p[4]; for (int i = 0; i < 4; i++) p[i] = rxn(4);
            uint32_t r = ((uint32_t(*)(uint32_t, uint32_t, uint32_t, uint32_t))(a | 1))(p[0], p[1], p[2], p[3]);
            sum = 0; tx(0xA5); tx(0x5A); sum = 0; tx32(r); end();
        } else if (c == 'b') {
            uint16_t d = rxn(2); tx(1); end(); while (!(LSR & 0x40));
            R32(U + 0xC) |= 0x80; R32(U) = d & 0xff; R32(U + 4) = d >> 8; R32(U + 0xC) &= ~0x80u; R32(U + 8) = 7;
        }
    }
}
static void fault(void);
__attribute__((naked)) void start(void) { __asm volatile("cpsid i\n ldr r0,=0x20104000\n mov sp,r0\n b cmain\n"); }
__attribute__((section(".vec"), used)) static const uint32_t vec[16] = {0x20104000, (uint32_t)start, (uint32_t)fault, (uint32_t)fault, (uint32_t)fault, (uint32_t)fault, (uint32_t)fault};
static void fault(void) { for (const char *p = "\r\n!FAULT\r\n"; *p; p++) tx(*p); for (;;); }
