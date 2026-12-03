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
#define RA_MIRROR_MAGIC "SC64RA03" /* control block layout the Link expects, see boot/ra_agent/agent.S */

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

void cart_memory_write_enable (bool enabled) {
    sc64_ll_set_config(CFG_ID_ROM_WRITE_ENABLE, enabled);
}

bool ra_mirror_prepare (uint32_t rom_size) {
    // The agent writes RDRAM ranges into cart SDRAM through the PI: ROM writes must stay enabled
    // for the whole game session (the PC bridge also forces it from the USB side).
    sc64_error_t err = sc64_ll_set_config(CFG_ID_ROM_WRITE_ENABLE, true);
    if (err != SC64_OK) {
        return false;
    }
    // Control block: 4 KiB header area (magic, rom_size, list_gen, empty range list), see agent.S.
    static uint32_t header[0x1000 / 4] __attribute__((aligned(16)));
    memset(header, 0, sizeof(header));
    memcpy(&header[0], RA_MIRROR_MAGIC, 8);
    header[2] = rom_size;   // +0x08 rom_size
    header[3] = RA_AGENT_REVISION; // +0x0C what this agent can do
    header[4] = 0;          // +0x10 list_gen (the Link's)
    memset(&header[0x400 / 4], 0xFF, 0x400); // +0x400 range list: empty, the agent copies nothing
    data_cache_hit_writeback(header, sizeof(header));
    dma_write_raw_async(header, ROM_PI_ADDRESS + RA_MIRROR_BASE, sizeof(header));
    dma_wait();
    static uint32_t check[8] __attribute__((aligned(16)));
    data_cache_hit_writeback_invalidate(check, sizeof(check));
    dma_read_raw_async(check, ROM_PI_ADDRESS + RA_MIRROR_BASE, 16);
    dma_wait();
    bool ok = (memcmp(check, RA_MIRROR_MAGIC, 8) == 0);
    sc64_ra_mirror_keep_rom_write(ok);
    return ok;
}
