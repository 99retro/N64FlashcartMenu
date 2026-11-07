/**
 * @file ra_agent.h
 * @brief RetroAchievements RDRAM mirror agent loader
 * @ingroup boot
 */
#ifndef RA_AGENT_H__
#define RA_AGENT_H__

#include <stdint.h>

/** @brief RDRAM address the agent blob is linked at (Expansion Pak area, below the cheat engine). */
#define RA_AGENT_ADDRESS (0x807C0000)
/** @brief Cart SDRAM offset of the mirror control block (shared with the PC bridge sc64-ra). */
#define RA_MIRROR_BASE (0x03C00000)

/**
 * @brief Copy the agent blob to RA_AGENT_ADDRESS and return its entry point.
 * @return entry address, or 0 when the blob is empty.
 */
uint32_t ra_agent_load (void);

#endif /* RA_AGENT_H__ */
