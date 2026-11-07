/* Exception-context wrapper. Entered via `j ra_agent_entry` emitted by the cheat
   engine after its own work. Saves every caller-saved register the C code may
   touch on a private stack, calls ra_agent_tick(), then jumps to the relocated
   game exception handler (0x80000120) exactly like the cheat engine does. */
.set noreorder
.set noat
.section .text.entry, "ax"
.global ra_agent_entry
ra_agent_entry:
    la    $k0, ra_agent_stack_top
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
    jal   ra_agent_tick
     nop
    /* v0 = 1 → our own PI DMA interrupt was consumed: return to the game directly */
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

.section .bss
.align 4
ra_agent_stack:
    .space 0x400
.global ra_agent_stack_top
ra_agent_stack_top:
