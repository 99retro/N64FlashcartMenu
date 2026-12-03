/**
 * @file ra_agent.h
 * @brief RetroAchievements RDRAM mirror agent loader
 * @ingroup boot
 */
#ifndef RA_AGENT_H__
#define RA_AGENT_H__

#include <stdbool.h>
#include <stdint.h>

/** @brief Cart SDRAM offset of the control block shared with the SC64 Link (layout: ra_agent/agent.S). */
#define RA_AGENT_REVISION (3)           /**< told to the Link at control block +0x0C; 2: draws overlays, 3: leaves the game when asked */
#define RA_MIRROR_BASE (0x03800000)
/** @brief Final RDRAM addresses (libultra boot area, unused by retail games). */
#define RA_AGENT_PART_A (0x80000200)   /**< entry, <= 256 bytes */
#define RA_AGENT_PART_B (0x80000130)   /**< DMA helper, <= 80 bytes */
#define RA_AGENT_STATE  (0x80000010)   /**< 8 state words (TLB refill vector slack) */
#define RA_AGENT_PART_C (0x80000190)   /**< diagnostics block, <= 112 bytes (0x188-0x18F is preamble-copy slack) */
#define RA_AGENT_PART_D (0x80000090)   /**< overlay, <= 112 bytes (between the XTLB and cache error vectors) */
#define RA_AGENT_ENTRY  RA_AGENT_PART_C   /**< entry (register save + ring log) lives in part C */

/** @brief Where the blobs wait for the post-IPL3 patcher to copy them into place. */
typedef struct {
    uint32_t stage_a; /**< staging address of part A */
    uint32_t size_a;  /**< bytes, multiple of 4 */
    uint32_t stage_b; /**< staging address of part B */
    uint32_t size_b;  /**< bytes, multiple of 4 */
    uint32_t stage_c; /**< staging address of the diag block */
    uint32_t size_c;  /**< bytes, multiple of 4 */
    uint32_t stage_d; /**< staging address of part D */
    uint32_t size_d;  /**< bytes, multiple of 4 */
    uint32_t entry;   /**< RA_AGENT_ENTRY */
    uint32_t flags;   /**< bit0: route the vector through the diag block, bit1: engine tail jumps to the agent */
} ra_agent_info_t;

/**
 * @brief Stage the agent blobs in high RDRAM (the IPL3 wipes the boot area, so the
 *        cheat-engine patcher copies them to their final place afterwards).
 */
bool ra_agent_load (ra_agent_info_t *info);

#endif /* RA_AGENT_H__ */
