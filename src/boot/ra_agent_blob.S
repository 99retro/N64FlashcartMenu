.section .rodata
.balign 16
.global ra_agent_blob
.global ra_agent_blob_end
ra_agent_blob:
    .incbin "build/ra_agent.bin"
ra_agent_blob_end:
