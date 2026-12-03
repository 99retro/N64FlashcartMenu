/* RA agent, pure asm, lives entirely in the libultra boot area of RDRAM (no Expansion Pak
   needed), in the gaps between the exception vectors; its state is at 0x80000010-0x57.
   The cheat-engine prologue sits at 0x80000360-0x800003BF. */
OUTPUT_ARCH(mips)
ENTRY(ra_agent_entry)
MEMORY {
  parta (rx) : ORIGIN = 0x80000200, LENGTH = 0x100
  partb (rx) : ORIGIN = 0x80000130, LENGTH = 0x50
  diag  (rx) : ORIGIN = 0x80000190, LENGTH = 0x70
  partd (rx) : ORIGIN = 0x80000090, LENGTH = 0x70
}
SECTIONS {
  .agent_a : { KEEP(*(.agent_a)) } > parta
  .agent_b : { KEEP(*(.agent_b)) } > partb
  .agent_c : { KEEP(*(.agent_c)) } > diag
  .agent_d : { KEEP(*(.agent_d)) } > partd
  /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) }
}
