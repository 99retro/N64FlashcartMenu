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
 *        ("SC64RA03", rom_size, empty range list) at RA_MIRROR_BASE.
 */
bool ra_mirror_prepare (uint32_t rom_size);

/**
 * @brief Write a diagnostic record ("SC64RADG" + flags) at RA_MIRROR_BASE so the PC can see
 *        which precondition failed. Always safe to call on an SC64.
 */
void ra_mirror_diag (uint32_t enabled, uint32_t expanded, int64_t rom_size);

/**
 * @brief Let the N64 write to cart memory through the PI, or stop it (SummerCart64).
 *
 * The file commands of usb_comm.c hand data to the SC64 Link that way.
 */
void cart_memory_write_enable (bool enabled);

#endif /* RA_MIRROR_H__ */
