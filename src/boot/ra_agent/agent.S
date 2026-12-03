/* RetroAchievements agent (pure asm, RDRAM-resident, no stack, no Expansion Pak).
 *
 * Entered from the cheat-engine prologue on every exception with k0/k1 free. Two jobs:
 *
 *   snapshot  once per video frame, copy the few RDRAM ranges named in a list kept in cart
 *             memory into a snapshot in cart memory, where the Link reads them over USB.
 *   overlay   while the Link has one up (an "achievement unlocked" box), copy its pixels
 *             from cart memory into each frame buffer the game puts on screen.
 *   leave     when the Link asks, jump into code it has put in cart memory and never come
 *             back (it takes the console to the cartridge's menu, see the Link's leave.S).
 *
 * RULE: every cart (PI) access starts and ends inside one exception, and the PI is handed
 * back exactly as it was found. The game never sees a transfer of ours in flight, never
 * sees its completion interrupt, and gets its own address registers back, so a game that
 * was interrupted half way through setting up a transfer just carries on.
 * (The first agent started a DMA and let it finish on its own: when it ended between its
 * check and the game handler's own look at MI_INTR, the game took the completion for its
 * own and used data that had not arrived from the cart yet.)
 *
 *   VI interrupt pending  -> a snapshot is due, but not now: the game is about to put its
 *                            next frame buffer on screen, so wait for the next exception
 *   work to do, PI idle   -> do it, with exceptions still masked
 *   work to do, PI busy   -> leave it, retry on the next exception
 *
 * Time with interrupts masked: about 4 us per range or row plus 0.2 us per byte. That is
 * why the snapshot is byte ranges, why the overlay is small, and why a frame buffer gets
 * the overlay once, when it first shows up in VI_ORIGIN.
 *
 * Layout (RDRAM boot area, unused by retail libultra games):
 *   0x80000090 part D (overlay)  0x80000130 part B (hand back)
 *   0x80000190 part C (entry)    0x80000200 part A (snapshot)     state 0x80000010..0x57
 * Cart control block (PI 0x13800000):
 *   +0x400   u32[256] snapshot ranges: RDRAM address (multiple of 16) | 16-byte blocks - 1;
 *            anything with a non-zero top byte ends the list
 *   +0x800   u32 overlay: offset in this block of the row list in use (0x900, 0xA00), 0: none.
 *            With the top bit set (revision 3): leave the game, running the code at that
 *            offset in this block straight from the cart
 *   +0x804   u32 VI_WIDTH the overlay was laid out for; any other video mode gets none
 *   +0x900.. u32 pairs, 32 at most: byte offset from VI_ORIGIN, length - 1; negative ends
 *   +0x10000 snapshot: the ranges, back to back, in list order
 *   +0x20000 overlay pixels: the rows, back to back, in list order
 * The Link lists the state block (0x80000030, 32 bytes) first and last: a snapshot it reads
 * is whole when both copies are equal, and ST_SEQ in it tells one snapshot from the next.
 */
.set noreorder
.set noat
/* 64-bit register save slots (sd/ld: the game may be mid ld/sd with 64-bit data in them) */
#define ST_T0      0x0010
#define ST_T1      0x0018
#define ST_T2      0x0020
#define ST_T3      0x0028
/* state block, as the Link sees it */
#define ST_DUE     0x0030         /* non-zero: a VI passed since the last snapshot */
#define ST_SEQ     0x0034         /* snapshots taken */
#define ST_PIST    0x003C         /* PI_STATUS as found */
#define ST_VIST    0x0040         /* VI_STATUS at the last snapshot: pixel format */
#define ST_VIW     0x0044         /* VI_WIDTH at the last snapshot */
#define ST_OVL     0x0048         /* overlay row list in use (control block offset), 0: none */
#define ST_ORG     0x004C         /* VI_ORIGIN of the frame buffer that last got the overlay */
/* private */
#define ST_DRAM    0x0050         /* PI_DRAM_ADDR as found */
#define ST_CART    0x0054         /* PI_CART_ADDR as found */

.section .agent_c, "ax"
.global ra_agent_entry
ra_agent_entry:
    lui   $k0, 0x8000
    lui   $k1, 0xA430
    lw    $k1, 0x08($k1)            /* MI_INTR */
    andi  $k1, $k1, 0x08            /* VI */
    bnezl $k1, to_game
     sw   $k1, ST_DUE($k0)
    lw    $k1, ST_DUE($k0)
    bnez  $k1, 1f
     lw   $k1, ST_OVL($k0)
    beqz  $k1, to_game              /* nothing due, no overlay up */
     nop
1:  lui   $k1, 0xA460
    lw    $k1, 0x10($k1)            /* PI_STATUS */
    sw    $k1, ST_PIST($k0)
    andi  $k1, $k1, 3               /* DMA or IO busy: the game owns the PI right now */
    beqz  $k1, work
     nop
.global to_game
to_game:
    ori   $k0, $k0, 0x0120
    jr    $k0                       /* relocated game exception handler */
     nop
leave:                              /* the PI is idle, exceptions are masked; nothing to hand back */
    jr    $t1
     nop

.section .agent_a, "ax"
work:
    sd    $t0, ST_T0($k0)
    sd    $t1, ST_T1($k0)
    sd    $t2, ST_T2($k0)
    sd    $t3, ST_T3($k0)
    lui   $k1, 0xA460
    lw    $t0, 0x00($k1)
    sw    $t0, ST_DRAM($k0)
    lw    $t0, 0x04($k1)
    sw    $t0, ST_CART($k0)
    lw    $t0, ST_DUE($k0)
    beqz  $t0, overlay
     lui  $t0, 0xA440
    lw    $t3, 0x00($t0)            /* VI_STATUS */
    sw    $t3, ST_VIST($k0)
    lw    $t3, 0x08($t0)            /* VI_WIDTH */
    sw    $t3, ST_VIW($k0)
    lui   $t2, 0x1381               /* snapshot (PI address) */
    lui   $t1, 0xB380
    ori   $t1, $t1, 0x0400          /* range list (CPU address) */
next_range:
    lw    $t0, 0($t1)               /* PI read */
    srl   $t3, $t0, 24
    bnez  $t3, snapshot_done        /* end of list (or not a range at all) */
     andi $t3, $t0, 0xF
    xor   $t0, $t0, $t3             /* RDRAM address */
    sll   $t3, $t3, 4
    sw    $t0, 0x00($k1)            /* PI_DRAM_ADDR */
    sw    $t2, 0x04($k1)            /* PI_CART_ADDR */
    or    $t0, $t0, $k0             /* KSEG0 */
    addu  $k0, $t0, $t3             /* last cache line of the range */
    ori   $t3, $t3, 0xF             /* length - 1 */
1:  cache 0x19, 0($t0)              /* Hit_Writeback_D: the DMA reads RDRAM, not the cache */
    bne   $t0, $k0, 1b
     addiu $t0, $t0, 16
    sw    $t3, 0x08($k1)            /* PI_RD_LEN: RDRAM -> cart */
    addu  $t2, $t2, $t3
    addiu $t2, $t2, 1
    addiu $t1, $t1, 4
2:  lw    $t0, 0x10($k1)
    andi  $t0, $t0, 3
    bnez  $t0, 2b                   /* wait it out */
     lui  $k0, 0x8000
    andi  $t0, $t1, 0x3FC           /* 256 entries at most, whatever the cart holds */
    bnez  $t0, next_range
     nop
snapshot_done:
    lui   $t1, 0xB380
    lw    $t0, 0x0800($t1)          /* overlay the Link wants up from now on (PI read) */
    sw    $t0, ST_OVL($k0)
    lw    $t0, ST_SEQ($k0)
    addiu $t0, $t0, 1
    sw    $t0, ST_SEQ($k0)
    j     overlay
     sw   $zero, ST_DUE($k0)
overlay_wait:                       /* second half of the overlay row loop */
    lw    $t0, 0x10($k1)
    andi  $t0, $t0, 3
    bnez  $t0, overlay_wait
     lui  $k0, 0x8000
    andi  $t0, $t1, 0xF8            /* 32 rows at most, whatever the cart holds */
    bnez  $t0, overlay_row
     nop
    j     hand_back
     nop

.section .agent_d, "ax"
overlay:
    lw    $t1, ST_OVL($k0)
    beqz  $t1, hand_back
     lui  $t2, 0xB380
    bltz  $t1, leave                /* top bit: not a row list, code to run */
     or   $t1, $t1, $t2             /* row list, or that code (CPU address) */
    lui   $t0, 0xA440
    lw    $t3, 0x08($t0)            /* VI_WIDTH */
    lw    $t2, 0x0804($t2)          /* the width it was laid out for (PI read) */
    bne   $t3, $t2, hand_back       /* another video mode: the rows would land anywhere */
     lw   $t0, 0x04($t0)            /* VI_ORIGIN */
    beqz  $t0, hand_back            /* no frame buffer on screen */
     lw   $t3, ST_ORG($k0)
    beq   $t0, $t3, hand_back       /* this frame buffer already has it */
     sw   $t0, ST_ORG($k0)
    lui   $t2, 0x1382               /* overlay pixels (PI address) */
overlay_row:
    lw    $t0, 0($t1)               /* offset from VI_ORIGIN (PI read) */
    bltz  $t0, hand_back
     lw   $t3, 4($t1)               /* length - 1 (PI read) */
    lw    $k0, ST_ORG($k0)
    addu  $t0, $t0, $k0
    sw    $t0, 0x00($k1)            /* PI_DRAM_ADDR */
    sw    $t2, 0x04($k1)            /* PI_CART_ADDR */
    sw    $t3, 0x0C($k1)            /* PI_WR_LEN: cart -> RDRAM */
    addu  $t2, $t2, $t3
    addiu $t2, $t2, 1
    j     overlay_wait
     addiu $t1, $t1, 8

.section .agent_b, "ax"
hand_back:
    lui   $k0, 0x8000               /* (the row loop leaves through here with k0 in use) */
    lw    $t0, ST_DRAM($k0)
    sw    $t0, 0x00($k1)
    lw    $t0, ST_CART($k0)
    sw    $t0, 0x04($k1)
    lw    $t0, ST_PIST($k0)
    andi  $t0, $t0, 8               /* a completion the game has not handled yet: keep it */
    bnez  $t0, 3f
     ori  $t0, $zero, 2
    sw    $t0, 0x10($k1)            /* otherwise the interrupt flag is ours: clear it */
3:  ld    $t0, ST_T0($k0)
    ld    $t1, ST_T1($k0)
    ld    $t2, ST_T2($k0)
    j     to_game
     ld   $t3, ST_T3($k0)
