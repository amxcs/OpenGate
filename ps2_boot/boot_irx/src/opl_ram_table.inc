.balign 4
opl_hook_table:
    .word 0x1d0001c,0x3c0201d0,0x24422e80,opl_probe_entry
    .word 0x1d000b8,0x3c0201d0,0x24422e80,opl_probe_runtime
    .word 0x1d02b50,0x0c74006e,0x8e040008,opl_probe_before_decoder
    .word 0x1d02b58,0x8e030004,0x1060000c,opl_probe_after_decoder
    .word 0x1d02bc0,0x0c740a98,0x24040002,opl_probe_unpacked
    .word 0x1d02bd0,0x8e420004,0x02803825,opl_probe_before_exec
