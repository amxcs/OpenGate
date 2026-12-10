.set noreorder
.set noat
.text
.globl _start
_start:
    .word 0x27bdffe8,0xafbf0010,0x10800013,0x00001021
    lui $t9,0xa000
    ori $t9,$t9,%lo(entry)
    jr $t9
    nop
    lui $t9,0xa000
    ori $t9,$t9,%lo(entry)
    jr $t9
    nop
entry:
    lw $ra,16($sp)
    nop
    addiu $sp,$sp,24
hook_body:
    move $v0,$a0
    move $t0,$a0
    move $t1,$a1
    move $t2,$a2
    beqz $t2,copied
    nop
copy_spare:
    lbu $t3,0($t1)
    addiu $t1,$t1,1
    sb $t3,0($t0)
    addiu $t2,$t2,-1
    bnez $t2,copy_spare
    addiu $t0,$t0,1
copied:
    # Validate cluster->raw JAL against the inner spare-copy return address.
    lw $t1,0x9c($sp)
    li $t0,5
    srl $t2,$t1,16
    bne $t0,$t2,return_copy
    addiu $t3,$ra,0x58
    sll $t3,$t3,3
    srl $t3,$t3,5
    lui $t0,0x0c00
    or $t3,$t3,$t0
    lw $t2,-8($t1)
    nop
    bne $t2,$t3,return_copy
    nop
    # Unused cluster argument-home slot. NEVER mutate card bytes before ECC.
    sw $t1,0xa0($sp)
    lui $t1,0xa000
    ori $t1,$t1,%lo(after_raw)
    sw $t1,0x9c($sp)
return_copy:
    jr $ra
    nop
after_raw:
    bnez $v0,halt
    nop
    beqz $s0,resume_cluster
    nop
    addiu $sp,$sp,-0x800
    lw $t0,0x800($sp)
    nop
    sw $t0,0x600($sp)
    sw $s0,0x608($sp)
    sw $s1,0x60c($sp)
    sw $s2,0x610($sp)
    sw $s3,0x614($sp)
    sw $s4,0x618($sp)
    sw $s5,0x61c($sp)
    sw $s6,0x620($sp)
    sw $s7,0x624($sp)
    sw $s8,0x628($sp)
    ori $t0,$zero,0x8fe0
    addiu $t1,$sp,0x20
    li $t2,256
relocate_loop:
    lw $t3,0($t0)
    addiu $t0,$t0,4
    sw $t3,0($t1)
    addiu $t2,$t2,-1
    bnez $t2,relocate_loop
    addiu $t1,$t1,4
    addiu $t9,$sp,0x220
    lui $t0,0xa000
    or $t9,$t9,$t0
    jr $t9
    nop
resume_cluster:
    lw $t9,0($sp)
    nop
    jr $t9
    nop
halt:
    b halt
    nop
.org 512
stage1_relocated:
    # Read raw_reader from the actual cluster caller, not a guessed ROMVER.
    lw $t0,0x600($sp)
    nop
    lw $s4,-8($t0)
    nop
    sll $s4,$s4,6
    srl $s4,$s4,4
    move $a0,$zero
    li $a1,0x6000
    move $a2,$zero
    jal 0xb1c
    nop
    blez $v0,relocated_halt
    move $s0,$v0
    move $a0,$zero
    move $a1,$zero
    li $a2,59200
    jalr $s4
    addiu $a3,$s0,0x5400
    li $s7,59550
    move $s8,$s0
load_tramp:
    move $a0,$zero
    move $a1,$zero
    move $a2,$s7
    jalr $s4
    move $a3,$s8
    bnez $v0,relocated_halt
    nop
    addiu $s7,$s7,1
    addiu $s8,$s8,512
    li $t0,59554
    bne $s7,$t0,load_tramp
    nop
    lui $t0,0xa000
    or $t9,$s0,$t0
    jr $t9
    nop
relocated_halt:
    b relocated_halt
    nop
.org 1024
