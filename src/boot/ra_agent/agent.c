/*
 * RA mirror agent — runs on the N64 inside the exception path installed by the
 * N64FlashcartMenu cheat engine. Each exception it gets one chance to:
 *   - consume the completion interrupt of a DMA it started itself;
 *   - if the PI is idle, start ONE 4 KiB PI DMA: either refreshing its copy of the
 *     page bitmap from the cart, or copying the next flagged RDRAM page into the
 *     cart mirror (RDRAM -> SDRAM, needs SC64 ROM_WRITE_ENABLE).
 * Everything is uncached (KSEG1) and self-contained: no libdragon, no stack use
 * beyond what agent.S provides. Layout of the cart control block: see sc64-ra/src/main.c.
 */
#include <stdint.h>

#define MIRROR_BASE_PI   0x13C00000u            /* PI bus address of cart SDRAM 0x03C00000 */
#define CB_PAGES_OFF     0x1000u
#define PAGE_SIZE        0x1000u
#define NUM_PAGES        2048u                  /* 8 MiB / 4 KiB */
#define BITMAP_REFRESH   64u                    /* agent passes between bitmap refreshes */

#define KSEG1(a)         (0xA0000000u | (a))
#define IO(a)            (*(volatile uint32_t *)(KSEG1(a)))
#define PI_DRAM_ADDR     0x04600000u
#define PI_CART_ADDR     0x04600004u
#define PI_RD_LEN        0x04600008u            /* RDRAM -> cart */
#define PI_WR_LEN        0x0460000Cu            /* cart -> RDRAM */
#define PI_STATUS        0x04600010u
#define PI_STATUS_BUSY   0x3u                   /* DMA busy | IO busy */
#define PI_STATUS_INTR   0x8u
#define PI_CLR_INTR      0x2u
#define MI_INTR          0x04300008u
#define MI_INTR_PI       0x10u

/* Shadow of the control block header + bitmap (one 4 KiB DMA from the cart). */
static uint8_t  cb_shadow[0x1000] __attribute__((aligned(16)));
static uint32_t pass;
static uint32_t cursor;        /* next RDRAM page to consider */
static uint32_t slot;          /* mirror slot index matching `cursor` */
static uint32_t dma_pending;   /* 1 = we own the DMA in flight */
static uint32_t dma_is_bitmap;

static inline uint32_t bitmap_has(uint32_t page) {
    return cb_shadow[0x100 + (page >> 3)] & (1u << (page & 7));
}

static inline void cache_writeback_inval(void *addr, uint32_t len) {
    uint8_t *p = addr;
    for (uint32_t i = 0; i < len; i += 16) {
        __asm__ volatile("cache 0x15, 0(%0)" :: "r"(p + i));   /* Hit_Writeback_Invalidate_D */
    }
}

/* Returns 1 when this exception was solely our PI completion and must be swallowed. */
uint32_t ra_agent_tick(void) {
    uint32_t swallow = 0;
    uint32_t pi_status = IO(PI_STATUS);

    if (dma_pending && !(pi_status & PI_STATUS_BUSY)) {
        dma_pending = 0;
        if (IO(MI_INTR) & MI_INTR_PI) {
            IO(PI_STATUS) = PI_CLR_INTR;
            /* Only swallow if nothing else is pending for the game. */
            if ((IO(MI_INTR) & ~MI_INTR_PI) == 0) swallow = 1;
        }
        if (dma_is_bitmap) {
            dma_is_bitmap = 0;
            cache_writeback_inval(cb_shadow, sizeof cb_shadow);   /* DMA wrote behind the cache */
            cursor = 0; slot = 0;
        }
        pi_status = IO(PI_STATUS);
    }

    if (dma_pending || (pi_status & PI_STATUS_BUSY)) return swallow;

    pass++;
    if ((pass % BITMAP_REFRESH) == 1) {
        /* Pull header + bitmap from the cart into our shadow. */
        IO(PI_DRAM_ADDR) = (uint32_t)cb_shadow & 0x1FFFFFFFu;
        IO(PI_CART_ADDR) = MIRROR_BASE_PI;
        IO(PI_WR_LEN)    = sizeof cb_shadow - 1;
        dma_pending = 1; dma_is_bitmap = 1;
        /* tick counter for the PC: single uncached PI word write */
        IO(MIRROR_BASE_PI + 0x0C) = pass;
        return swallow;
    }

    /* Find the next flagged page (bounded scan so we never spin long). */
    for (uint32_t n = 0; n < NUM_PAGES; n++) {
        uint32_t page = cursor;
        uint32_t flagged = bitmap_has(page);
        uint32_t this_slot = slot;
        if (flagged) slot++;
        cursor++;
        if (cursor >= NUM_PAGES) { cursor = 0; slot = 0; }
        if (!flagged) continue;
        uint32_t rdram = page * PAGE_SIZE;             /* physical */
        uint32_t cart  = MIRROR_BASE_PI + CB_PAGES_OFF + this_slot * PAGE_SIZE;
        /* Make sure the CPU's dirty lines reach RDRAM before the PI reads it. */
        cache_writeback_inval((void *)(0x80000000u | rdram), PAGE_SIZE);
        IO(PI_DRAM_ADDR) = rdram;
        IO(PI_CART_ADDR) = cart;
        IO(PI_RD_LEN)    = PAGE_SIZE - 1;
        dma_pending = 1;
        break;
    }
    return swallow;
}
