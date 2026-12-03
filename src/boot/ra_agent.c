/**
 * @file ra_agent.c
 * @brief RetroAchievements RDRAM mirror agent loader
 * @ingroup boot
 */
#include <libdragon.h>
#include "boot_io.h"
#include "ra_agent.h"

extern const uint8_t ra_agent_a_blob[];
extern const uint8_t ra_agent_a_blob_end[];
extern const uint8_t ra_agent_b_blob[];
extern const uint8_t ra_agent_b_blob_end[];
extern const uint8_t ra_agent_c_blob[];
extern const uint8_t ra_agent_c_blob_end[];
extern const uint8_t ra_agent_d_blob[];
extern const uint8_t ra_agent_d_blob_end[];

static void copy_words (uint32_t dst_addr, const uint8_t *src, size_t size) {
    io32_t *dst = (io32_t *) (dst_addr);
    const uint32_t *s = (const uint32_t *) (src);
    for (size_t i = 0; i < (size + 3) / 4; i++) {
        cpu_io_write(&dst[i], s[i]);
    }
    data_cache_hit_writeback((void *) (dst_addr), size + 16);
}

bool ra_agent_load (ra_agent_info_t *info) {
    size_t a_size = (size_t) (ra_agent_a_blob_end - ra_agent_a_blob);
    size_t b_size = (size_t) (ra_agent_b_blob_end - ra_agent_b_blob);
    size_t c_size = (size_t) (ra_agent_c_blob_end - ra_agent_c_blob);
    size_t d_size = (size_t) (ra_agent_d_blob_end - ra_agent_d_blob);
    if (a_size < 16 || a_size > 0x100 || b_size < 8 || b_size > 0x50 || c_size < 8 || c_size > 0x70 || d_size < 8 || d_size > 0x70) {
        return false;
    }
    bool expanded = (get_memory_size() > 0x400000);
    info->stage_a = expanded ? 0x80718000 : 0x803F8000;
    info->stage_b = info->stage_a + 0x1000;
    info->size_a = (uint32_t) ((a_size + 3) & ~3);
    info->size_b = (uint32_t) ((b_size + 3) & ~3);
    info->stage_c = info->stage_a + 0x2000;
    info->size_c = (uint32_t) ((c_size + 3) & ~3);
    info->stage_d = info->stage_a + 0x3000;
    info->size_d = (uint32_t) ((d_size + 3) & ~3);
    info->entry = RA_AGENT_ENTRY;
    info->flags = 3;
    copy_words(info->stage_a, ra_agent_a_blob, a_size);
    copy_words(info->stage_b, ra_agent_b_blob, b_size);
    copy_words(info->stage_c, ra_agent_c_blob, c_size);
    copy_words(info->stage_d, ra_agent_d_blob, d_size);
    return true;
}
