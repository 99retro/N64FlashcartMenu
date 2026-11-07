/**
 * @file ra_mirror.h
 * @brief RetroAchievements mirror control block setup (SummerCart64 only)
 * @ingroup menu
 */
#ifndef RA_MIRROR_H__
#define RA_MIRROR_H__

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Enable ROM writes on the SC64 and write the control block header
 *        ("SC64RA01", rom_size, zeroed tick/bitmap) at RA_MIRROR_BASE.
 */
bool ra_mirror_prepare (uint32_t rom_size);

/**
 * @brief Write a diagnostic record ("SC64RADG" + flags) at RA_MIRROR_BASE so the PC can see
 *        which precondition failed. Always safe to call on an SC64.
 */
void ra_mirror_diag (uint32_t enabled, uint32_t expanded, int64_t rom_size);

#endif /* RA_MIRROR_H__ */
