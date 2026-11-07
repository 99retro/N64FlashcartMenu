/**
 * @file ra_mirror.c
 * @brief RetroAchievements mirror control block setup (SummerCart64 only)
 * @ingroup menu
 */
#include <libdragon.h>
#include <string.h>
#include "boot/ra_agent.h"
#include "flashcart/sc64/sc64.h"
#include "flashcart/sc64/sc64_ll.h"
#include "ra_mirror.h"

#define ROM_PI_ADDRESS (0x10000000)

void ra_mirror_diag (uint32_t enabled, uint32_t expanded, int64_t rom_size) {
    static uint32_t diag[8] __attribute__((aligned(16)));
    sc64_error_t err = sc64_ll_set_config(CFG_ID_ROM_WRITE_ENABLE, true);
    uint32_t rw = 0xFFFFFFFF;
    sc64_ll_get_config(CFG_ID_ROM_WRITE_ENABLE, &rw);
    memcpy(&diag[0], "SC64RADG", 8);
    diag[2] = enabled;
    diag[3] = expanded;
    diag[4] = (uint32_t) (rom_size);
    diag[5] = (uint32_t) (err);
    diag[6] = rw;
    diag[7] = 0x600D600D;
    data_cache_hit_writeback(diag, sizeof(diag));
    dma_write_raw_async(diag, ROM_PI_ADDRESS + RA_MIRROR_BASE + 0x40, sizeof(diag));
    dma_wait();
    // Also poke a single word with io_write (different PI path than DMA)
    io_write(ROM_PI_ADDRESS + RA_MIRROR_BASE + 0x80, 0x10BADA55);
}

bool ra_mirror_prepare (uint32_t rom_size) {
    // The agent writes RDRAM pages into cart SDRAM through the PI: ROM writes must stay enabled
    // for the whole game session (the PC bridge also forces it from the USB side).
    sc64_error_t err = sc64_ll_set_config(CFG_ID_ROM_WRITE_ENABLE, true);
    if (err != SC64_OK) {
        return false;
    }
    // Control block: 4 KiB header area (magic, rom_size, tick, list_gen, empty page list).
    static uint32_t header[0x1000 / 4] __attribute__((aligned(16)));
    memset(header, 0, sizeof(header));
    memcpy(&header[0], "SC64RA02", 8);
    header[2] = rom_size;   // +0x08 rom_size
    header[3] = 0;          // +0x0C agent_tick
    header[4] = 0;          // +0x10 list_gen
    header[0x100 / 4] = 0xFFFFFFFF; // empty page list terminator
    data_cache_hit_writeback(header, sizeof(header));
    dma_write_raw_async(header, ROM_PI_ADDRESS + RA_MIRROR_BASE, sizeof(header));
    dma_wait();
    // Agent code, executed in place by the N64 from KSEG1 (RA_AGENT_ENTRY).
    size_t cart_size = (size_t) (ra_agent_cart_blob_end - ra_agent_cart_blob);
    static uint8_t code[0x1000] __attribute__((aligned(16)));
    memset(code, 0, sizeof(code));
    memcpy(code, ra_agent_cart_blob, cart_size > sizeof(code) ? sizeof(code) : cart_size);
    data_cache_hit_writeback(code, sizeof(code));
    dma_write_raw_async(code, ROM_PI_ADDRESS + RA_AGENT_CART_OFFSET, sizeof(code));
    dma_wait();
    static uint32_t check[8] __attribute__((aligned(16)));
    data_cache_hit_writeback_invalidate(check, sizeof(check));
    dma_read_raw_async(check, ROM_PI_ADDRESS + RA_MIRROR_BASE, 16);
    dma_wait();
    data_cache_hit_writeback_invalidate(&check[4], 16);
    dma_read_raw_async(&check[4], ROM_PI_ADDRESS + RA_AGENT_CART_OFFSET, 16);
    dma_wait();
    bool ok = (memcmp(check, "SC64RA02", 8) == 0) && (memcmp(&check[4], ra_agent_cart_blob, 16) == 0);
    sc64_ra_mirror_keep_rom_write(ok);
    return ok;
}
