/**
 * @file ra_agent.c
 * @brief RetroAchievements RDRAM mirror agent loader
 * @ingroup boot
 */
#include <libdragon.h>
#include "boot_io.h"
#include "ra_agent.h"

uint32_t ra_agent_load (void) {
    size_t ram_size = (size_t) (ra_agent_ram_blob_end - ra_agent_ram_blob);
    size_t cart_size = (size_t) (ra_agent_cart_blob_end - ra_agent_cart_blob);
    if (ram_size < 8 || cart_size < 16) {
        return 0;
    }
    io32_t *dst = (io32_t *) (RA_AGENT_RAM_HELPER);
    const uint32_t *src = (const uint32_t *) (ra_agent_ram_blob);
    for (size_t i = 0; i < (ram_size + 3) / 4; i++) {
        cpu_io_write(&dst[i], src[i]);
    }
    // Agent state words (0x800003C0-0x800003FF) start zeroed.
    io32_t *state = (io32_t *) (0x800003C0);
    for (int i = 0; i < 16; i++) {
        cpu_io_write(&state[i], 0);
    }
    data_cache_hit_writeback((void *) (RA_AGENT_RAM_HELPER), 0x50);
    inst_cache_hit_invalidate((void *) (RA_AGENT_RAM_HELPER), 0x50);
    return RA_AGENT_ENTRY;
}
