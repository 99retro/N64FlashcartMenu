/* RetroAchievements RDRAM mirror agent (pure asm, RDRAM-resident, no stack, no Expansion Pak).
 *
 * Entered from the cheat-engine prologue on every exception with k0/k1 free.
 * RULE: the cart (PI bus) is touched ONLY inside a PI-completion interrupt. libultra's
 * DMA/IO sequence is "spin until PI idle, then write PI registers"; a PI access from an
 * interrupt landing in between corrupts the game's transfer and hangs it. At a PI
 * completion the game either just finished its own transfer (its next one will re-check
 * idle) or ours finished, so issuing our DMA here is safe.
 *
 * Layout (RDRAM boot area, unused by retail libultra games):
 *   0x80000130 part B  (DMA issue)         0x80000190 part C (entry: save regs, ring log)
 *   0x80000200 part A  (main logic)        state 0x80000010..0x43, ring 0x44..0x63, ring idx 0x64, mode 0x68
 * Cart control block (PI 0x13800000): +0x18 usb_lock (PC), +0x100 page list (u32, >=2048 ends), +0x2000 mirror slots.
 */
.set noreorder
.set noat
/* 64-bit register save slots (sd/ld: the game may be mid ld/sd with 64-bit data in t0-t2) */
#define ST_T0      0x0010
#define ST_T1      0x0018
#define ST_T2      0x0020
#define ST_PENDING 0x0028
#define ST_SWALLOW 0x002C
#define ST_PASS    0x0030         /* DMAs issued */
#define ST_CURSOR  0x0034
#define ST_BUDGET  0x0038         /* chained DMAs allowed after a game DMA completion */
#define ST_EXC     0x003C         /* exceptions seen */
#define ST_PIINT   0x0040         /* PI completion interrupts seen */
#define RING       0x0044         /* 8 x packed ExcCode<<27 | EPC[28:2] */
#define RING_IDX   0x0064
#define ST_MODE    0x0068         /* debug: non-zero = log only, skip the PI logic */
#define CHAIN      0          /* never chain: the game PI thread spins on our DMA and writes PI regs right when it ends */

.section .agent_c, "ax"
.global ra_agent_entry
ra_agent_entry:
    lui   $k0, 0x8000
    sd    $t0, ST_T0($k0)
    sd    $t1, ST_T1($k0)
    sd    $t2, ST_T2($k0)
    lw    $t0, ST_EXC($k0)
    addiu $t0, $t0, 1
    sw    $t0, ST_EXC($k0)
    mfc0  $t1, $13                  /* Cause */
    andi  $t1, $t1, 0x7C
    sll   $t1, $t1, 25
    mfc0  $t2, $14                  /* EPC */
    sll   $t2, $t2, 7
    srl   $t2, $t2, 9               /* EPC[24:2] -> bits 22:0 */
    or    $t1, $t1, $t2
    lui   $t2, 0xA460
    lw    $t2, 0x10($t2)            /* PI_STATUS */
    andi  $t2, $t2, 0xF
    sll   $t2, $t2, 23              /* PI_STATUS[3:0] -> bits 26:23 */
    or    $t1, $t1, $t2             /* packed: ExcCode<<27 | PI_STATUS<<23 | EPC[24:2] */
    lw    $t2, RING_IDX($k0)
    sll   $t0, $t2, 2
    addu  $t0, $t0, $k0
    sw    $t1, RING($t0)            /* ring[idx] = packed (RDRAM only) */
    addiu $t2, $t2, 1
    andi  $t2, $t2, 7
    j     agent_main
     sw   $t2, RING_IDX($k0)

.section .agent_a, "ax"
.global ra_tramp_a
agent_main:
    lui   $k1, 0xA430
    lw    $t0, 0x08($k1)            /* MI_INTR */
    andi  $t0, $t0, 0x10            /* PI completion pending? */
    beqz  $t0, exit_restore
     lui  $k1, 0xA460
    lw    $t0, ST_PIINT($k0)
    addiu $t0, $t0, 1
    sw    $t0, ST_PIINT($k0)
    lw    $t1, ST_PENDING($k0)
    beqz  $t1, game_dma_done
     nop
    /* our own DMA finished */
    sw    $zero, ST_PENDING($k0)
    ori   $t2, $zero, 2
    sw    $t2, 0x10($k1)            /* PI_STATUS: clear interrupt */
    lui   $t2, 0xA430
    lw    $t2, 0x08($t2)
    andi  $t2, $t2, 0x2F            /* other MI interrupts still pending? */
    bnez  $t2, 1f
     nop
    ori   $t2, $zero, 1
    sw    $t2, ST_SWALLOW($k0)      /* only ours: swallow this exception */
1:  lw    $t1, ST_BUDGET($k0)
    beqz  $t1, exit_restore
     addiu $t1, $t1, -1
    j     start_dma
     sw   $t1, ST_BUDGET($k0)
game_dma_done:
    ori   $t1, $zero, CHAIN
    sw    $t1, ST_BUDGET($k0)
start_dma:
    lw    $t0, 0x10($k1)            /* PI_STATUS must be idle */
    andi  $t0, $t0, 3
    bnez  $t0, exit_restore
     lui  $t2, 0xB380
    lw    $t0, 0x18($t2)            /* USB lock set by the PC while it reads the mirror */
    bnez  $t0, exit_restore
     lw   $t1, ST_CURSOR($k0)       /* t1 = cursor (slot) */
    sll   $t0, $t1, 2
    addu  $t2, $t2, $t0
    lw    $t0, 0x100($t2)           /* page_list[cursor] (PI read, safe here) */
    sltiu $t2, $t0, 2048
    beqz  $t2, wrap
     sltiu $t2, $t1, 512
    beqz  $t2, wrap
     nop
    addiu $t2, $t1, 1
    sw    $t2, ST_CURSOR($k0)
    sll   $t0, $t0, 12              /* RDRAM physical page address */
    j     do_dma
     sll  $t1, $t1, 12              /* slot * 4 KiB */
wrap:
    sw    $zero, ST_CURSOR($k0)
exit_restore:
    ld    $t0, ST_T0($k0)
    ld    $t1, ST_T1($k0)
    ld    $t2, ST_T2($k0)
    lw    $k1, ST_SWALLOW($k0)
    beqz  $k1, to_game
     sw   $zero, ST_SWALLOW($k0)
    eret
    nop
to_game:
    lui   $k0, 0x8000
    ori   $k0, $k0, 0x0120
    jr    $k0                       /* relocated game exception handler */
     nop

.section .agent_b, "ax"
do_dma:
    lui   $t2, 0x8000
    or    $t2, $t2, $t0             /* KSEG0 address of the page */
    addiu $k1, $t2, 0x1000
2:  cache 0x19, 0($t2)              /* Hit_Writeback_D */
    addiu $t2, $t2, 16
    bne   $t2, $k1, 2b
     nop
    lui   $k1, 0xA460
    sw    $t0, 0x00($k1)            /* PI_DRAM_ADDR */
    lui   $t2, 0x1380
    ori   $t2, $t2, 0x2000
    addu  $t2, $t2, $t1
    sw    $t2, 0x04($k1)            /* PI_CART_ADDR = mirror slot */
    ori   $t2, $zero, 0xFFF
    sw    $t2, 0x08($k1)            /* PI_RD_LEN: RDRAM -> cart, 4 KiB */
    lw    $t2, ST_PASS($k0)
    addiu $t2, $t2, 1
    sw    $t2, ST_PASS($k0)
    j     exit_restore
     sw   $t2, ST_PENDING($k0)      /* pending = pass (non-zero) */
