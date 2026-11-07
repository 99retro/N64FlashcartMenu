/* RA mirror agent, Expansion-Pak-free layout.
   .text runs straight from the cart (PI, uncached) at SDRAM 0x03801000;
   a 7-instruction cache-writeback helper and 64 bytes of state live in low RDRAM
   that retail libultra games leave alone (0x80000130-0x8000017F, 0x800003C0-0x800003FF).
   Stack: 0x80000208-0x800002F8 (set up by agent.S). */
OUTPUT_ARCH(mips)
ENTRY(ra_agent_entry)
MEMORY {
  cart    (rx)  : ORIGIN = 0xB3801000, LENGTH = 0x1000
  ramcode (rx)  : ORIGIN = 0x80000130, LENGTH = 0x50
  ramdata (rw)  : ORIGIN = 0x800003C0, LENGTH = 0x40
}
SECTIONS {
  .text    : { KEEP(*(.text.entry)) *(.text*) *(.rodata*) *(.data*) } > cart
  .ramcode : { KEEP(*(.ramcode)) } > ramcode
  .bss (NOLOAD) : { *(.bss*) *(COMMON) } > ramdata
  /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) }
}
