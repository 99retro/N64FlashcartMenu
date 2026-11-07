/* RA mirror agent: raw blob linked at a fixed RDRAM address (Expansion Pak area,
   just below the cheat engine default 0x807C5C00). */
OUTPUT_ARCH(mips)
ENTRY(ra_agent_entry)
MEMORY { ram (rwx) : ORIGIN = 0x807C0000, LENGTH = 0x5C00 }
SECTIONS {
  .text : { KEEP(*(.text.entry)) *(.text*) *(.rodata*) *(.data*) } > ram
  .bss (NOLOAD) : { *(.bss*) *(COMMON) } > ram
  /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) }
}
