.section .rodata
.balign 16
.global ra_agent_a_blob
.global ra_agent_a_blob_end
.global ra_agent_b_blob
.global ra_agent_b_blob_end
.global ra_agent_c_blob
.global ra_agent_c_blob_end
.global ra_agent_d_blob
.global ra_agent_d_blob_end
ra_agent_a_blob:
    .incbin "build/ra_agent_a.bin"
ra_agent_a_blob_end:
.balign 16
ra_agent_b_blob:
    .incbin "build/ra_agent_b.bin"
ra_agent_b_blob_end:
.balign 16
ra_agent_c_blob:
    .incbin "build/ra_agent_c.bin"
ra_agent_c_blob_end:
.balign 16
ra_agent_d_blob:
    .incbin "build/ra_agent_d.bin"
ra_agent_d_blob_end:
