/* RA mirror agent, pure asm, lives entirely in the libultra boot area of RDRAM
   (no Expansion Pak needed): part A at 0x80000200 (<=256 B), part B at 0x80000130 (<=80 B),
   7 state words at 0x800003C0. The cheat-engine prologue sits at 0x80000360-0x800003BF. */
OUTPUT_ARCH(mips)
ENTRY(ra_agent_entry)
MEMORY {
  parta (rx) : ORIGIN = 0x80000200, LENGTH = 0x100
  partb (rx) : ORIGIN = 0x80000130, LENGTH = 0x50
  diag  (rx) : ORIGIN = 0x80000190, LENGTH = 0x70
}
SECTIONS {
  .agent_a : { KEEP(*(.agent_a)) } > parta
  .agent_b : { KEEP(*(.agent_b)) } > partb
  .agent_c : { KEEP(*(.agent_c)) } > diag
  /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) }
}
