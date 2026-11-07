/**
 * @file ra_agent.h
 * @brief RetroAchievements RDRAM mirror agent loader
 * @ingroup boot
 */
#ifndef RA_AGENT_H__
#define RA_AGENT_H__

#include <stdint.h>

/** @brief Cart SDRAM offset of the mirror control block (shared with the PC bridge sc64-ra). */
#define RA_MIRROR_BASE (0x03800000)
/** @brief Cart SDRAM offset of the agent code (runs in place over the PI). */
#define RA_AGENT_CART_OFFSET (RA_MIRROR_BASE + 0x1000)
/** @brief KSEG1 address the N64 executes the agent from. */
#define RA_AGENT_ENTRY (0xB0000000 | RA_AGENT_CART_OFFSET)
/** @brief RDRAM address of the tiny cache-writeback helper (libultra boot area, unused). */
#define RA_AGENT_RAM_HELPER (0x80000130)

extern const uint8_t ra_agent_cart_blob[];
extern const uint8_t ra_agent_cart_blob_end[];
extern const uint8_t ra_agent_ram_blob[];
extern const uint8_t ra_agent_ram_blob_end[];

/**
 * @brief Install the RDRAM helper and return the agent entry point (cart code was
 *        already placed in SDRAM by ra_mirror_prepare()).
 */
uint32_t ra_agent_load (void);

#endif /* RA_AGENT_H__ */
