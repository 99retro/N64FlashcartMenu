/**
 * @file ra_agent.c
 * @brief RetroAchievements RDRAM mirror agent loader
 * @ingroup boot
 */
#include <libdragon.h>
#include "boot_io.h"
#include "ra_agent.h"

extern const uint8_t ra_agent_blob[];
extern const uint8_t ra_agent_blob_end[];

uint32_t ra_agent_load (void) {
    size_t size = (size_t) (ra_agent_blob_end - ra_agent_blob);
    if (size < 16) {
        return 0;
    }
    io32_t *dst = (io32_t *) (RA_AGENT_ADDRESS);
    const uint32_t *src = (const uint32_t *) (ra_agent_blob);
    for (size_t i = 0; i < (size + 3) / 4; i++) {
        cpu_io_write(&dst[i], src[i]);
    }
    // Zero the agent .bss / stack area up to the cheat engine default address.
    for (size_t i = (size + 3) / 4; i < (0x5C00 / 4); i++) {
        cpu_io_write(&dst[i], 0);
    }
    data_cache_hit_writeback((void *) (RA_AGENT_ADDRESS), 0x5C00);
    inst_cache_hit_invalidate((void *) (RA_AGENT_ADDRESS), 0x5C00);
    return RA_AGENT_ADDRESS; // entry is the first instruction of the blob (.text.entry)
}
