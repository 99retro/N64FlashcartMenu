/*
 * RA mirror agent (runs from the cart over the PI; state in low RDRAM).
 * Per exception, at most ONE 4 KiB PI DMA: copy the next page listed by the PC into the
 * cart mirror. Layout of the control block at cart SDRAM 0x03800000 (PI 0x13800000):
 *   +0x000 "SC64RA02" magic      +0x008 u32 rom_size (menu)    +0x00C u32 agent_tick (agent)
 *   +0x010 u32 list_gen (PC)     +0x100 u32 page_list[960]: RDRAM page indexes (4 KiB), 0xFFFFFFFF ends
 *   +0x1000 agent code (this)    +0x2000 mirror pages, slot i = page_list[i]
 */
#include <stdint.h>

#define CB_PI            0x13800000u
#define CB_LIST          (CB_PI + 0x100u)
#define CB_PAGES         (CB_PI + 0x2000u)
#define MAX_SLOTS        512u
#define KSEG1(a)         (0xA0000000u | (a))
#define IO(a)            (*(volatile uint32_t *)(KSEG1(a)))
#define PI_DRAM_ADDR     0x04600000u
#define PI_CART_ADDR     0x04600004u
#define PI_RD_LEN        0x04600008u     /* RDRAM -> cart */
#define PI_STATUS        0x04600010u
#define PI_STATUS_BUSY   0x3u
#define PI_CLR_INTR      0x2u
#define MI_INTR          0x04300008u
#define MI_INTR_PI       0x10u

static uint32_t pass, cursor, dma_pending;        /* .bss -> 0x800003C0 */
typedef void (*wb_fn)(uint32_t kseg0_addr);
#define RA_WB_PAGE ((wb_fn)0x80000130u)             /* .ramcode (agent.S) */

uint32_t ra_agent_tick(void) {
    uint32_t swallow = 0;
    uint32_t st = IO(PI_STATUS);
    if (dma_pending && !(st & PI_STATUS_BUSY)) {
        dma_pending = 0;
        if (IO(MI_INTR) & MI_INTR_PI) {
            IO(PI_STATUS) = PI_CLR_INTR;
            if ((IO(MI_INTR) & ~MI_INTR_PI) == 0) swallow = 1;
        }
        st = IO(PI_STATUS);
    }
    if (dma_pending || (st & PI_STATUS_BUSY)) return swallow;

    pass++;
    if ((pass & 31u) == 0) IO(CB_PI + 0x0C) = pass;          /* heartbeat for the PC */

    uint32_t page = IO(CB_LIST + cursor * 4u);
    if (page >= 2048u || cursor >= MAX_SLOTS) { cursor = 0; return swallow; }
    uint32_t slot = cursor++;
    RA_WB_PAGE(0x80000000u | (page << 12));
    IO(PI_DRAM_ADDR) = page << 12;
    IO(PI_CART_ADDR) = CB_PAGES + (slot << 12);
    IO(PI_RD_LEN)    = 0xFFFu;
    dma_pending = 1;
    return swallow;
}
