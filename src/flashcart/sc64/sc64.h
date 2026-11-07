/**
 * @file sc64.h
 * @brief SC64 flashcart support
 * @ingroup flashcart 
 */

#ifndef FLASHCART_SC64_H__
#define FLASHCART_SC64_H__


#include "../flashcart.h"


/**
 * @addtogroup sc64
 * @{
 */

flashcart_t *sc64_get_flashcart (void);

/** @} */ /* sc64 */


/**
 * @brief Keep ROM_WRITE_ENABLE on across deinit (RetroAchievements mirror agent).
 */
void sc64_ra_mirror_keep_rom_write (bool keep);

#endif
