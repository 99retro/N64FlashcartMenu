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

bool ra_mirror_prepare (uint32_t rom_size) {
    // The agent writes RDRAM pages into cart SDRAM through the PI: ROM writes must stay enabled
    // for the whole game session (the PC bridge also forces it from the USB side).
    if (sc64_ll_set_config(CFG_ID_ROM_WRITE_ENABLE, true) != SC64_OK) {
        return false;
    }
    static uint32_t header[0x1000 / 4] __attribute__((aligned(16)));
    memset(header, 0, sizeof(header));
    memcpy(&header[0], "SC64RA01", 8);
    header[2] = rom_size;   // +0x08 rom_size
    header[3] = 0;          // +0x0C agent_tick
    header[4] = 0;          // +0x10 bitmap_gen
    data_cache_hit_writeback(header, sizeof(header));
    dma_write_raw_async(header, ROM_PI_ADDRESS + RA_MIRROR_BASE, sizeof(header));
    dma_wait();
    static uint32_t check[4] __attribute__((aligned(16)));
    data_cache_hit_writeback_invalidate(check, sizeof(check));
    dma_read_raw_async(check, ROM_PI_ADDRESS + RA_MIRROR_BASE, sizeof(check));
    dma_wait();
    bool ok = (memcmp(check, "SC64RA01", 8) == 0);
    sc64_ra_mirror_keep_rom_write(ok);
    return ok;
}
