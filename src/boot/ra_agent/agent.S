/* Exception-context wrapper, executed from the cart. Entered from the cheat-engine
   prologue via lui/ori/jr. Saves caller-saved registers on a private stack in low
   RDRAM, calls ra_agent_tick(), restores, then either swallows the exception (own PI
   DMA completion) or jumps to the relocated game handler at 0x80000120. */
.set noreorder
.set noat
#define STACK_TOP 0x800002F8

.section .text.entry, "ax"
.global ra_agent_entry
ra_agent_entry:
    lui   $k0, %hi(STACK_TOP)
    addiu $k0, $k0, %lo(STACK_TOP)
    sd    $sp, -8($k0)
    addiu $sp, $k0, -0xF0
    sd    $at, 0x00($sp)
    sd    $v0, 0x08($sp)
    sd    $v1, 0x10($sp)
    sd    $a0, 0x18($sp)
    sd    $a1, 0x20($sp)
    sd    $a2, 0x28($sp)
    sd    $a3, 0x30($sp)
    sd    $t0, 0x38($sp)
    sd    $t1, 0x40($sp)
    sd    $t2, 0x48($sp)
    sd    $t3, 0x50($sp)
    sd    $t4, 0x58($sp)
    sd    $t5, 0x60($sp)
    sd    $t6, 0x68($sp)
    sd    $t7, 0x70($sp)
    sd    $t8, 0x78($sp)
    sd    $t9, 0x80($sp)
    sd    $gp, 0x88($sp)
    sd    $fp, 0x90($sp)
    sd    $ra, 0x98($sp)
    mflo  $t0
    mfhi  $t1
    sd    $t0, 0xA0($sp)
    sd    $t1, 0xA8($sp)
    la    $t0, ra_agent_tick
    jalr  $t0
     nop
    ld    $t0, 0xA0($sp)
    ld    $t1, 0xA8($sp)
    mtlo  $t0
    mthi  $t1
    move  $k1, $v0
    ld    $at, 0x00($sp)
    ld    $v0, 0x08($sp)
    ld    $v1, 0x10($sp)
    ld    $a0, 0x18($sp)
    ld    $a1, 0x20($sp)
    ld    $a2, 0x28($sp)
    ld    $a3, 0x30($sp)
    ld    $t0, 0x38($sp)
    ld    $t1, 0x40($sp)
    ld    $t2, 0x48($sp)
    ld    $t3, 0x50($sp)
    ld    $t4, 0x58($sp)
    ld    $t5, 0x60($sp)
    ld    $t6, 0x68($sp)
    ld    $t7, 0x70($sp)
    ld    $t8, 0x78($sp)
    ld    $t9, 0x80($sp)
    ld    $gp, 0x88($sp)
    ld    $fp, 0x90($sp)
    ld    $ra, 0x98($sp)
    ld    $sp, 0xE8($sp)
    bnez  $k1, 1f
     nop
    lui   $k0, 0x8000
    ori   $k0, $k0, 0x0120
    jr    $k0
     nop
1:  eret
    nop

/* RDRAM-resident helper (runs fast, not from the PI): write back one 4 KiB page of
   D-cache so the PI DMA sees current data. a0 = KSEG0 address of the page. */
.section .ramcode, "ax"
.global ra_wb_page
ra_wb_page:
    addiu $t0, $a0, 0x1000
1:  cache 0x19, 0($a0)          /* Hit_Writeback_D */
    addiu $a0, $a0, 16
    bne   $a0, $t0, 1b
     nop
    jr    $ra
     nop
