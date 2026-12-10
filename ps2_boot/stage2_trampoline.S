.set noreorder
.set noat
.text
.globl _start
.macro mark page
    move $a0,$zero
    move $a1,$zero
    li $a2,\page
    jalr $s4
    addiu $a3,$s0,0x5400
.endm

_start:
    mark 59201
    # RUNNING IN ALLOCATED RAM AT $s0 IN UNCACHED SEGMENT (0xA0000000 | $s0)
    # Inputs: $s0 = buffer, $s4 = RAW_READER, $sp = stack

    # 1. READ BOOT.IRX (31 pages: 59490..59520) into $s0 + 0x800
    li $s7,59490
    addiu $s3,$s0,0x800
read_irx_loop:
    move $a0,$zero
    move $a1,$zero
    move $a2,$s7
    jalr $s4               # RAW_READER
    move $a3,$s3
    bnez $v0,fail_stop
    nop
    addiu $s7,$s7,1
    addiu $s3,$s3,512
    li $t0,59490 + IRX_PAGES
    bne $s7,$t0,read_irx_loop
    nop

    # 2. READ RESTORE PAGES 59540 & 59541 into $s0 + 0x4c00
    li $s7,59540
    addiu $s3,$s0,0x4c00
read_restore_loop:
    move $a0,$zero
    move $a1,$zero
    move $a2,$s7
    jalr $s4               # RAW_READER
    move $a3,$s3
    bnez $v0,fail_stop
    nop
    addiu $s7,$s7,1
    addiu $s3,$s3,512
    li $t0,59542
    bne $s7,$t0,read_restore_loop
    nop

    # 3. RESTORE sysclib memcpy (1024 bytes) at 0x8FE0
    addiu $t0,$s0,0x4c00
    ori $t1,$zero,0x8fe0
    li $t2,256
restore_memcpy_loop:
    lw $t3,0($t0)
    addiu $t0,$t0,4
    sw $t3,0($t1)
    addiu $t2,$t2,-1
    bnez $t2,restore_memcpy_loop
    addiu $t1,$t1,4

    # 4. READ ROMVER TO DECODE EE HOOKS AND DESCRIPTORS
    lui $t0,0xbfc7
    ori $t0,$t0,0xff00
    lbu $t1,0($t0)
    li $t2,0x30
    beq $t1,$t2,rom_found
    nop
    lui $t0,0xbfc0
    lw $t1,0x275c($t0)
    lw $t2,0x276c($t0)
    nop
    addiu $t2,$t2,15
    andi $t2,$t2,0xfff0
    addu $t1,$t1,$t2
    addiu $t1,$t1,0x2740
    addu $t0,$t0,$t1

rom_found:
    lw $t4,0($t0)          # ver[0..3]
    lbu $t5,4($t0)         # ver[4] region
    lbu $t6,8($t0)         # ver[8] year digit

    # 4a. DECODE EE HOOKS
    bal get_ee_table
    nop
ee_table:
    .word 0x30313130,0x0b9812a8  # 0110
    .word 0x30323130,0x0b9822e8  # 0120
    .word 0x30353130,0x11102668  # 0150
    .word 0x30363130,0x11102de0  # 0160
    .word 0x30373130,0x16e0a490  # 0170
    .word 0x30393130,0x16e0d8e8  # 0190
    .word 0x30303230,0x16e0e960  # 0200
    .word 0x30323230,0x16e0f0f0  # 0220
    .word 0x30333230,0x16e0e8f0  # 0230
    .word 0x30353230,0x16e0e930  # 0250

get_ee_table:
    move $t1,$ra
    li $t2,10
search_ee:
    lw $t3,0($t1)
    nop
    beq $t3,$t4,ee_match
    lw $t7,4($t1)
    addiu $t1,$t1,8
    addiu $t2,$t2,-1
    bnez $t2,search_ee
    nop
    b fail_stop
    nop

ee_match:
    li $t2,0x4a            # 'J'
    bne $t5,$t2,decode_ee
    nop
    lui $t2,0x3032
    ori $t2,$t2,0x3130     # 0120
    beq $t4,$t2,j120_adj
    nop
    lui $t2,0x3035
    ori $t2,$t2,0x3130     # 0150
    bne $t4,$t2,decode_ee
    nop
    addiu $t7,$t7,-0x40
    b decode_ee
    nop
j120_adj:
    addiu $t7,$t7,0x200

decode_ee:
    andi $s2,$t7,0xffff
    lui $t2,0x25
    or $s2,$s2,$t2         # $s2 = hook1
    srl $s3,$t7,16
    lui $t2,1
    or $s3,$s3,$t2
    addu $s3,$s3,$s2       # $s3 = hook2

    # Select from the observed raw-reader address.
    li $t0,0x51a9c
    beq $s4,$t0,group_0
    nop
    li $t0,0x5219c
    beq $s4,$t0,group_1
    nop
    li $t0,0x5229c
    beq $s4,$t0,group_2
    nop
    li $t0,0x5355c
    beq $s4,$t0,group_3
    nop
    li $t0,0x53a5c
    beq $s4,$t0,group_4
    nop
    li $t0,0x53d5c
    beq $s4,$t0,group_5
    nop
    li $t0,0x53e5c
    beq $s4,$t0,group_6
    nop
    b fail_stop
    nop
group_0:
    li $s5,0x68f30
    li $s6,0x5ff30
    b grp_done
    nop
group_1:
    li $s5,0x69630
    li $s6,0x60630
    b grp_done
    nop
group_2:
    li $s5,0x69730
    li $s6,0x60730
    b grp_done
    nop
group_3:
    li $s5,0x6aa90
    li $s6,0x61a90
    b grp_done
    nop
group_4:
    li $s5,0x6af90
    li $s6,0x61f90
    b grp_done
    nop
group_5:
    li $s5,0x6b290
    li $s6,0x62290
    b grp_done
    nop
group_6:
    li $s5,0x6b3b0
    li $s6,0x623b0
    b grp_done
    nop
grp_done:
    # Restore the current cluster in its real cache buffer before changing
    # the descriptor pointer. The untouched payload survives on our stack.
    lw $t7,0x60c($sp)
    nop
    subu $t0,$t7,$s5
    sll $t0,$t0,6
    addu $t0,$t0,$s6
    addiu $t1,$sp,0x20
    li $t2,256
copy_cluster:
    lw $t3,0($t1)
    addiu $t1,$t1,4
    sw $t3,0($t0)
    addiu $t2,$t2,-1
    bnez $t2,copy_cluster
    addiu $t0,$t0,4
    # 5. RESTORE MCMAN DESCRIPTOR TABLE
    move $t0,$s5           # DESCRIPTORS
    move $t1,$s6           # BUFFERS
    lw $t7,0x60c($sp)      # original descriptor pointer from raw_reader
    li $t2,32
fix_descriptor_loop:
    sw $t1,4($t0)
    beq $t0,$t7,next_desc
    nop
    li $t3,-1
    sw $t3,0($t0)
    sw $zero,8($t0)
    sw $zero,12($t0)
next_desc:
    addiu $t0,$t0,16
    addiu $t1,$t1,1024
    addiu $t2,$t2,-1
    bnez $t2,fix_descriptor_loop
    nop

    # 6. SET UP SIF DMA AND SEND TO EE
    # Zero 80 words at $s0 + 0x5000
    addiu $t0,$s0,0x5000
    li $t1,80
zero_loop:
    sw $zero,0($t0)
    addiu $t0,$t0,4
    addiu $t1,$t1,-1
    bnez $t1,zero_loop
    nop

    # Set up 4 hooks at $s0 + 0x5000: "j 0x01EF0000; nop"
    lui $t1,0x087b
    ori $t1,$t1,0xc000
    sw $t1,0x5000($s0)
    sw $t1,0x5008($s0)
    sw $t1,0x5010($s0)
    sw $t1,0x5018($s0)

    # Set up args at $s0 + 0x50a4
    addiu $t0,$s0,0x50a4
    li $t1,1
    sw $t1,0($t0)
    lui $t1,0x01f0
    ori $t1,$t1,0x0190
    sw $t1,4($t0)
    sw $zero,8($t0)
    lui $t1,0x3a30
    ori $t1,$t1,0x636d     # "mc0:"
    sw $t1,12($t0)
    lui $t1,0x4f4f
    ori $t1,$t1,0x422f     # "/BOO"
    sw $t1,16($t0)
    lui $t1,0x4f42
    ori $t1,$t1,0x2f54     # "T/BO"
    sw $t1,20($t0)
    lui $t1,0x452e
    ori $t1,$t1,0x544f     # "OT.E"
    sw $t1,24($t0)
    li $t1,0x464c          # "LF\0\0"
    sw $t1,28($t0)

    # Build 4 DMA packets at $s0 + 0x5200
    addiu $t0,$s0,0x5200
    # packet 0: ee_shim (at $s0 + 0x800 + SHIM_OFFSET, size 3584 = 0x0e00)
    addiu $t1,$s0,0x800 + SHIM_OFFSET
    sw $t1,0($t0)
    lui $t1,0x01ef
    sw $t1,4($t0)          # dest = 0x01EF0000
    li $t1,SHIM_BYTES
    sw $t1,8($t0)          # size = 3584
    sw $zero,12($t0)

    # packet 1: args
    addiu $t1,$s0,0x5020
    sw $t1,16($t0)
    lui $t1,0x01f0
    ori $t1,$t1,0x0100
    sw $t1,20($t0)         # dest = 0x01F00100
    li $t1,0xc0
    sw $t1,24($t0)         # size = 192
    sw $zero,28($t0)

    # packet 2: hook1 ($s2)
    addiu $t1,$s0,0x5000
    sw $t1,32($t0)
    sw $s2,36($t0)         # dest = hook1
    li $t1,0x20
    sw $t1,40($t0)
    sw $zero,44($t0)

    # packet 3: hook2 ($s3)
    addiu $t1,$s0,0x5000
    sw $t1,48($t0)
    sw $s3,52($t0)         # dest = hook2
    li $t1,0x20
    sw $t1,56($t0)
    sw $zero,60($t0)

    # Clear stale flag state and submit under the same intrman lock as SIFMAN.
    mark 59202
    lui $a0,0x3000
    ori $a0,$a0,0xffff
    jal 0x176dc
    nop
    li $s6,20000
submit_dma:
    addiu $a0,$sp,0x640
    jal 0x178e0
    nop
    addiu $a0,$s0,0x5200
    li $a1,4
    jal 0x16fc8
    nop
    move $s7,$v0
    lw $a0,0x640($sp)
    nop
    jal 0x178e8
    nop
    bnez $s7,dma_submitted
    nop
    addiu $s6,$s6,-1
    bnez $s6,submit_dma
    nop
    b fail_stop
    nop
dma_submitted:
    bltz $s7,fail_stop
    nop
    li $s6,2000000
dma_wait_loop:
    move $a0,$s7
    jal 0x17170
    nop
    bltz $v0,dma_done
    nop
    addiu $s6,$s6,-1
    bnez $s6,dma_wait_loop
    nop
    b fail_stop
    nop
dma_done:
    mark 59203
    # 0x181e4 is RemoveCmdHandler, NOT FlushIcache.
    jal 0x2f40
    nop
    li $a0,0x80000003
    jal 0x181e4
    nop
    addiu $a0,$s0,0x800
    jal 0x14078
    nop
    blez $v0,fail_stop
    nop
    move $s7,$v0
    mark 59204
    move $a0,$s7
    move $a1,$zero
    move $a2,$zero
    move $a3,$zero
    # O32 fifth argument belongs at sp+16, after four home slots.
    addiu $t0,$sp,0x644
    sw $zero,0($t0)
    sw $t0,16($sp)
    jal 0x14188
    nop
    bltz $v0,fail_stop
    nop
    mark 59205
    lw $ra,0x600($sp)
    lw $s0,0x608($sp)
    lw $s1,0x60c($sp)
    lw $s2,0x610($sp)
    lw $s3,0x614($sp)
    lw $s4,0x618($sp)
    lw $s5,0x61c($sp)
    lw $s6,0x620($sp)
    lw $s7,0x624($sp)
    lw $s8,0x628($sp)
    addiu $sp,$sp,0x800
    move $v0,$zero
    jr $ra
    nop

fail_stop:
    b fail_stop
    nop
