# EE-only handoff, linked at 0x01ef0000. Release at 0x21f001c0:
# entry, checksum, source, checksum_bytes, tail_addr, tail_bytes, tail[16], source_end, final_dest.
.set noreorder
.set noat
.include "sdk_loader_size.inc"
.macro early_mark upper
    lui $t6,0x1000
    ori $t6,$t6,0xf220
    lui $t7,\upper
    sw $t7,0($t6)
.endm
.text
.globl _start
_start:
    mfc0 $s7,$9          # EE CP0 Count at the actual shim entry
    nop
    li $v1,0x2f
    syscall
    nop
    move $a0,$v0
    move $a1,$zero
    li $v1,0x29
    syscall
    nop
    li $s4,0x15
    bal intc_channels
    nop
    move $a0,$zero
    li $v1,0x64
    syscall
    nop
    lui $t4,0x1000
    ori $t4,$t4,0xf220
    # Clear stale early-protocol ACKs before publishing readiness. These
    # bits are otherwise used only by the much later final SDK handshake.
    li $t5,0x2800
    sw $t5,16($t4)
    early_mark 0x10 # published before ready, so IOP can clear old nibble bits
    mfc0 $s5,$9
    lui $t5,0x3000
    ori $t5,$t5,0xa000
    sw $t5,0($t4)
    lw $t5,0($t4)
    lui $sp,0x01ff
    bal ready_timing_report
    nop
wait_release:
    lw $t5,16($t4)
    andi $t5,$t5,0x8000
    beqz $t5,wait_release
    nop
    sw $t5,16($t4)
    early_mark 0x20 # release consumed
    bal install_tail
    nop
    bnez $v0,tail_failed
    nop
    early_mark 0x40 # tail installed
    lui $t4,0x21f0
    lw $s0,0x1c8($t4)
    lw $s1,0x1cc($t4)
    lui $t6,0x2000
    or $s0,$s0,$t6
    nop
    move $a0,$s0
    li $t8,0x10
    li $t9,0x20020     # error bit + reason 2 in bits 18:16
    bal checksum
    nop
    bnez $v0,verified
    nop
halt:
    b halt
    nop
verified:
    early_mark 0x80 # checksum matched
    bal validate_copy
    nop
    bnez $v0,copy_failed
    nop
    early_mark 0x100 # copy descriptor validated
    # x62 same-size patch: bypass all OPL RAM-hook installation.
    # Keep dormant code/data so layout matches the x61 hardware control.
    move $v0,$zero
    nop
    bnez $v0,opl_guard_failed
    nop
    # Preserve one argv in SDK's protected argument area below 1 MiB.
    lui $t0,0x0008
    ori $t0,$t0,0x8000
    li $t1,1
    sw $t1,0($t0)
    addiu $t1,$t0,68
    sw $t1,4($t0)
    sw $zero,8($t0)
    lui $t2,0x01f0
    ori $t2,$t2,0x0190
    li $t3,20
sdk_arg_copy:
    lbu $t5,0($t2)
    addiu $t2,$t2,1
    sb $t5,0($t1)
    addiu $t3,$t3,-1
    bnez $t3,sdk_arg_copy
    addiu $t1,$t1,1
    early_mark 0x200 # argv prepared, before FlushCache(0)
    move $a0,$zero
    li $v1,0x64
    syscall
    nop
    early_mark 0x400 # FlushCache(0) returned
    li $a0,2
    li $v1,0x64
    syscall
    nop
    early_mark 0x800 # FlushCache(2) returned
    lui $t4,0x1000
    ori $t4,$t4,0xf220
    li $t5,0x100
    sw $t5,0($t4)
    la $a0,sdk_entry
    move $a1,$zero
    move $a2,$zero
    move $a3,$zero
    # x41 keeps the terminal intermediate-ExecPS2 error marker; its old
    # 64-nibble return dump makes room for final payload-entry telemetry.
    li $v1,7
    syscall
    nop
    b exec_failed
    nop

# Adapted from PS2SDK elf-loader2 elf_loader_ldr_entrypoint:
# SetupThread with a 16 KiB scratchpad stack, then VU1 data-memory heap.
.globl sdk_entry
sdk_entry:
    lui $t4,0x1000
    ori $t4,$t4,0xf220
    li $t5,0x200
    sw $t5,0($t4)
    move $a0,$zero
    lui $a1,0x7000
    li $a2,0x4000
    lui $a3,0x01f0
    ori $a3,$a3,0x0200  # protected 1024-byte args_storage; argc=0 here
    la $t0,sdk_exit
    move $gp,$zero
    li $v1,60
    syscall
    nop
    move $sp,$v0
    lui $a0,0x1100
    ori $a0,$a0,0xc000
    li $a1,0x4000
    li $v1,61
    syscall
    nop
    # One checked MOVE of the already zero-filled envelope, then EXEC.
    lui $t0,0x1100
    ori $t0,$t0,0x4000
    move $t1,$t0
    li $t2,105          # sizeof(elf_loader_loaderinfo_t) / 4
sdk_clear_info:
    sw $zero,0($t1)
    addiu $t2,$t2,-1
    bnez $t2,sdk_clear_info
    addiu $t1,$t1,4
    lui $t4,0x21f0
    lw $t1,0x1ec($t4)
    beqz $t1,sdk_exec_item
    nop
    sw $t1,0($t0)
    lw $t1,0x1c8($t4)
    lui $t2,0x2000      # source through uncached alias after IOP DMA
    or $t1,$t1,$t2
    sw $t1,4($t0)
    lw $t1,0x1cc($t4)
    nop
    sw $t1,8($t0)
    addiu $t0,$t0,12
sdk_exec_item:
    lw $t1,0x1c0($t4)
    nop
    sw $t1,0($t0)      # src=NULL (GP=0), size=0 => EXEC
    la $t0,sdk_blob
    lui $t1,0x0008
    ori $t1,$t1,0x4000
    li $t2,SDK_LOADER_BYTES/4
sdk_install_code:
    lw $t3,0($t0)
    addiu $t0,$t0,4
    sw $t3,0($t1)
    addiu $t2,$t2,-1
    bnez $t2,sdk_install_code
    addiu $t1,$t1,4
    move $a0,$zero
    li $v1,0x64
    syscall
    nop
    li $a0,2
    li $v1,0x64
    syscall
    nop
    lui $t4,0x1000
    ori $t4,$t4,0xf220
    li $t5,0x400
    sw $t5,0($t4)
    lui $t9,0x0008
    ori $t9,$t9,0x4000
    jr $t9
    nop
sdk_exit:
    li $v1,35          # ExitThread, root for SDK SetupThread
    syscall
    nop
    b halt
    nop
# Publish error and reason together, so IOP cannot sample a partial error.
# Reason = bits 18:16; bit 5 remains the terminal EE-error signal.
tail_failed:
    li $t5,0x10020
    b report_failed
    nop #          # reason 1: tail metadata rejected
exec_failed:
    li $t5,0x30020
    b report_failed
    nop #          # reason 3: intermediate ExecPS2 returned
copy_failed:
    li $t5,0x40020         # reason 4: copy metadata rejected
report_failed:
    lui $t4,0x1000
    ori $t4,$t4,0xf220
    sw $t5,0($t4)
    b halt
    lw $t5,0($t4)

install_tail:
    lui $t4,0x21f0
    lw $t0,0x1d4($t4)
    beqz $t0,tail_ok
    sltiu $t1,$t0,16
    beqz $t1,tail_bad
    nop
    lw $t2,0x1d0($t4)
    nop
    lw $t1,0x1e8($t4)
    addu $t3,$t2,$t0
    bne $t1,$t3,tail_bad
    nop
    lw $t1,0x1c8($t4)
    nop
    sltu $t3,$t2,$t1
    bnez $t3,tail_bad
    nop
    andi $t1,$t2,15
    bnez $t1,tail_bad
    lui $t1,0x0100
    sltu $t3,$t2,$t1
    bnez $t3,tail_bad
    lui $t1,0x01ef
    sltu $t3,$t2,$t1
    beqz $t3,tail_bad
    subu $t1,$t1,$t2
    sltu $t1,$t1,$t0
    bnez $t1,tail_bad
    nop
    lui $t1,0x2000
    or $t2,$t2,$t1
    addiu $t1,$t4,0x1d8
tail_loop:
    lbu $t3,0($t1)
    addiu $t1,$t1,1
    sb $t3,0($t2)
    addiu $t0,$t0,-1
    bnez $t0,tail_loop
    addiu $t2,$t2,1
tail_ok:
    jr $ra
    move $v0,$zero
tail_bad:
    jr $ra
    li $v0,-1

validate_copy:
    lui $t4,0x21f0
    lw $t1,0x1ec($t4)
    beqz $t1,validate_done
    lw $t0,0x1c8($t4)
    lw $t2,0x1cc($t4)
    nop
    beqz $t2,copy_bad
    andi $t5,$t0,15
    bnez $t5,copy_bad
    lui $t4,0x0100
    sltu $t5,$t0,$t4
    bnez $t5,copy_bad
    lui $t4,0x0010
    sltu $t5,$t1,$t4
    bnez $t5,copy_bad
    lui $t4,0x01ef
    sltu $t5,$t0,$t4
    beqz $t5,copy_bad
    subu $t5,$t4,$t0
    sltu $t5,$t5,$t2
    bnez $t5,copy_bad
    nop
    sltu $t5,$t1,$t4
    beqz $t5,copy_bad
    subu $t5,$t4,$t1
    sltu $t5,$t5,$t2
    bnez $t5,copy_bad
    nop
    addu $t3,$t0,$t2
    addu $t6,$t1,$t2
    lui $t4,0x21f0
    lw $t5,0x1e8($t4)
    nop
    bne $t5,$t3,copy_bad
    nop
    lw $t7,0x1c0($t4)
    nop
    andi $t5,$t7,3
    bnez $t5,copy_bad
    nop
    sltu $t5,$t7,$t1
    bnez $t5,copy_bad
    nop
    sltu $t5,$t7,$t6
    beqz $t5,copy_bad
    nop
    # Require disjoint source and destination spans; forward copying is then safe.
    sltu $t5,$t1,$t3
    beqz $t5,validate_done
    nop
    sltu $t5,$t0,$t6
    bnez $t5,copy_bad
    nop
validate_done:
    jr $ra
    move $v0,$zero
copy_bad:
    jr $ra
    li $v0,-1
checksum:
    lui $t4,0x21f0
    lw $t0,0x1c4($t4)
    move $t1,$a0
    srl $t2,$s1,2
    sll $t2,$t2,2
    addu $t2,$t1,$t2
    move $t3,$zero
    beq $t1,$t2,checksum_bytes
    andi $t6,$s1,3
checksum_words:
    lw $t5,0($t1)
    addiu $t1,$t1,4
    bne $t1,$t2,checksum_words
    addu $t3,$t3,$t5
checksum_bytes:
    beqz $t6,checksum_compare
    move $t7,$zero
checksum_byte_loop:
    lbu $t5,0($t1)
    addiu $t1,$t1,1
    sllv $t5,$t5,$t7
    addu $t3,$t3,$t5
    addiu $t6,$t6,-1
    bnez $t6,checksum_byte_loop
    addiu $t7,$t7,8
checksum_compare:
    lui $t4,0x1000
    ori $t4,$t4,0xf220
    move $v0,$zero
    bne $t3,$t0,checksum_flag
    move $t5,$t9
    move $t5,$t8
    li $v0,1
checksum_flag:
    sw $t5,0($t4)
    jr $ra
    lw $t5,0($t4)

intc_channels:
    li $s6,3
intc_loop:
    move $a0,$s6
    move $v1,$s4
    syscall
    nop
    addiu $s6,$s6,-1
    bgez $s6,intc_loop
    nop
    jr $ra
    nop

opl_guard_failed:
    li $t5,0x50020
    b report_failed
    nop

.include "boot_irx/src/opl_ram_probe.S"

.include "boot_irx/src/ready_timing.S"

    .balign 16
sdk_blob:
    .incbin "sdk_loader.bin"
    .balign 16
