.include "boot_irx/src/opl_ram_constants.inc"

# The installer is called only AFTER the original x60 data checksum succeeds.
# All original instructions are checked before any patch is written. It only
# uses caller-saved registers; s0/s1, sp, gp and the return address are retained.
.macro opl_release_check offset,value
    lui $t8,0x21f0
    lw $t9,\offset($t8)
    li $at,\value
    bne $t9,$at,opl_install_bad
    nop
.endm
opl_install_hooks:
    opl_release_check 0x1c0,0x01d0001c
    opl_release_check 0x1c4,OPL_EXPECTED_CHECKSUM
    opl_release_check 0x1c8,OPL_SOURCE
    opl_release_check 0x1cc,OPL_CHECKSUM_BYTES
    opl_release_check 0x1e8,OPL_MEMORY_END
    opl_release_check 0x1ec,0
    la $t6,opl_hook_table
    li $t7,6
opl_verify_loop:
    lw $t8,0($t6)
    lw $t9,0($t8)
    lw $at,4($t6)
    bne $t9,$at,opl_install_bad
    nop
    lw $t9,4($t8)
    lw $at,8($t6)
    bne $t9,$at,opl_install_bad
    nop
    addiu $t6,$t6,16
    addiu $t7,$t7,-1
    bnez $t7,opl_verify_loop
    nop
    la $t6,opl_hook_table
    li $t7,6
opl_patch_loop:
    lw $t8,0($t6)
    lw $t9,12($t6)
    srl $t9,$t9,2
    lui $at,0x0800
    or $t9,$t9,$at
    sw $t9,0($t8)
    sw $zero,4($t8)
    addiu $t6,$t6,16
    addiu $t7,$t7,-1
    bnez $t7,opl_patch_loop
    nop
    jr $ra
    move $v0,$zero
opl_install_bad:
    jr $ra
    li $v0,-1

# Scratch registers at/t8/t9 are dead at the selected packer sites. In the
# unpacked entry, only the same caller-saved scratch registers are changed.
# ACK timeout is bounded and resumes the displaced original instructions.
.macro opl_report phase
    lui $t8,0x1000
    ori $t8,$t8,0xf220
    li $t9,0x2000
    sw $t9,16($t8)
    lui $t9,0x0400
    ori $t9,$t9,(\phase<<8)
    sw $t9,0($t8)
    lui $at,0x40
1:  lw $t9,16($t8)
    andi $t9,$t9,0x2000
    bnez $t9,2f
    addiu $at,$at,-1
    bnez $at,1b
    nop
2:
.endm
opl_probe_entry:
    opl_report 1
    lui $v0,0x1d0
    j 0x1d00024
    addiu $v0,$v0,0x2e80
opl_probe_runtime:
    opl_report 2
    lui $v0,0x1d0
    j 0x1d000c0
    addiu $v0,$v0,0x2e80
opl_probe_before_decoder:
    opl_report 3
    # Preserve the exact original decoder return address and delay-slot arg.
    lui $ra,0x1d0
    ori $ra,$ra,0x2b58
    j 0x1d001b8
    lw $a0,8($s0)
opl_probe_after_decoder:
    opl_report 4
    # The decoder's a0/a1/a2 are dead across this call; v0 is preserved.
    move $a0,$v0
    li $a1,8
opl_return_digit:
    li $t9,0x2000
    sw $t9,16($t8)
    andi $a2,$a0,15
    sll $a2,$a2,20
    lui $t9,0x0400
    ori $t9,$t9,0x800
    or $t9,$t9,$a2
    sw $t9,0($t8)
    lui $at,0x40
3:  lw $t9,16($t8)
    andi $t9,$t9,0x2000
    bnez $t9,4f
    addiu $at,$at,-1
    bnez $at,3b
    nop
4:  srl $a0,$a0,4
    addiu $a1,$a1,-1
    bnez $a1,opl_return_digit
    nop
    lw $v1,4($s0)
    nop
    bnez $v1,opl_cleanup_needed
    nop
    j 0x1d02b90
    nop
opl_cleanup_needed:
    j 0x1d02b64
    nop
opl_probe_unpacked:
    # This is before the packer's existing FlushCache(2), FlushCache(0).
    # Verify both unpacked entry words before inserting its temporary hook.
    lui $t8,0x24
    ori $t8,$t8,0x8538
    lw $t9,0($t8)
    lui $at,0x3c02
    ori $at,$at,0x48
    bne $t9,$at,opl_unpacked_mismatch
    nop
    lw $t9,4($t8)
    lui $at,0x3c03
    ori $at,$at,0x48
    bne $t9,$at,opl_unpacked_mismatch
    nop
    la $t9,opl_probe_unpacked_entry
    srl $t9,$t9,2
    lui $at,0x0800
    or $t9,$t9,$at
    sw $t9,0($t8)
    sw $zero,4($t8)
    opl_report 5
    b opl_resume_flush
    nop
opl_unpacked_mismatch:
    opl_report 15
opl_resume_flush:
    lui $ra,0x1d0
    ori $ra,$ra,0x2bc8
    j 0x1d02a60
    li $a0,2
opl_probe_before_exec:
    opl_report 6
    lw $v0,4($s2)
    j 0x1d02bd8
    move $a3,$s4
opl_probe_unpacked_entry:
    opl_report 7
    lui $v0,0x48
    j 0x248540
    lui $v1,0x48

.include "boot_irx/src/opl_ram_table.inc"
