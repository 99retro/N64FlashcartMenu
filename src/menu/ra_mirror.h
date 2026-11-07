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

#endif /* RA_MIRROR_H__ */
