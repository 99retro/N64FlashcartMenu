.section .rodata
.balign 16
.global ra_agent_cart_blob
.global ra_agent_cart_blob_end
.global ra_agent_ram_blob
.global ra_agent_ram_blob_end
ra_agent_cart_blob:
    .incbin "build/ra_agent_cart.bin"
ra_agent_cart_blob_end:
.balign 16
ra_agent_ram_blob:
    .incbin "build/ra_agent_ram.bin"
ra_agent_ram_blob_end:
