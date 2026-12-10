# Called only after the original x52 ready flag is published.
# s7=entry Count, s5=pre-ready Count. CP0 Count is read, never reset.
# All 24 nibble reads are AFTER the third Count sample.
ready_timing_report:
    move $s4,$ra
ready_observer_wait:
    lw $t5,16($t4)
    andi $t5,$t5,0x800
    beqz $t5,ready_observer_wait
    nop
    mfc0 $s6,$9          # Count when EE observes IOP's ready ACK
    sw $t5,16($t4)
    move $t0,$zero      # word index
ready_word:
    move $t1,$s7
    beqz $t0,ready_digits
    nop
    move $t1,$s5
    li $t2,1
    beq $t0,$t2,ready_digits
    nop
    move $t1,$s6
ready_digits:
    li $t2,8
ready_digit:
    andi $t3,$t1,15
    sll $t3,$t3,20
    lui $t5,0x4000
    or $t5,$t5,$t3
    sw $t5,0($t4)
ready_digit_wait:
    lw $t5,16($t4)
    andi $t5,$t5,0x2000
    beqz $t5,ready_digit_wait
    nop
    sw $t5,16($t4)
    srl $t1,$t1,4
    addiu $t2,$t2,-1
    bnez $t2,ready_digit
    nop
    addiu $t0,$t0,1
    li $t2,3
    bne $t0,$t2,ready_word
    nop
    # Restore the original waiting-for-release marker and publish completion.
    lui $t5,0x0110
    sw $t5,0($t4)
    jr $s4
    nop
