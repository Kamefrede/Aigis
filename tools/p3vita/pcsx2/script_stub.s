# What the step `script` and the trace of the script commands need on the original: play.py --scripts puts these words at SCRIPT_STUB.
# After a change, put the words of this command in play.py:
#   llvm-mc -triple=mips64el -mcpu=mips3 -filetype=obj script_stub.s | llvm-objcopy -O binary -j .text - /dev/stdout | od -An -v -tx4
# service: the pad stub jumps here when the player has asked for a call of a game function, and goes on waiting afterwards.
# begin, done: CodeFunc_Comm before it calls a command, and after a command that has finished (src/platform/p3_script_run.c does the same).
    .set noreorder
    .set noat
    .set WAIT, 0x005119fc               # the waiting loop of the pad stub
    .set RESUME_BEGIN, 0x0035cfcc
    .set RESUME_DONE, 0x0035cff0

service:                                # $11: the function
    addiu $29, $29, -32
    sd    $31, 0($29)
    sd    $6, 8($29)
    lui   $8, 0x10
    lw    $4, -0x40($8)                 # CALL_ARGUMENTS
    lw    $5, -0x3c($8)
    lw    $6, -0x38($8)
    jalr  $11
    lw    $7, -0x34($8)
    lui   $8, 0x10
    sw    $2, -0x30($8)                 # CALL_RESULT
    sw    $0, -0x74($8)                 # CALL
    ld    $31, 0($29)
    ld    $6, 8($29)
    addiu $29, $29, 32
    j     WAIT
    lw    $9, -0x80($8)

begin:                                  # $16: pc, $18: ScrData, $17: 8 * command, $19: the command's function
    lw    $16, 0x18($18)
    sw    $18, -0x4748($28)
    lui   $8, 0xf
    lw    $9, 4($8)                     # TRACE_SEED, 0 for none
    beqz  $9, begun
    srl   $10, $17, 3
    lui   $11, 0x10
    addu  $10, $10, $11
    lbu   $10, -0x7e00($10)             # TRACE_REQUESTS
    beqz  $10, seeded
    lw    $10, 8($8)                    # TRACE_COUNT
    lw    $9, 12($8)                    # TRACE_ASKS
    bnez  $9, still
    nop
    sw    $18, 12($8)
still:                                  # the command is a request: in its place runs one that never finishes
    lui   $19, 0xf
    b     begun
    ori   $19, $19, 0x9000 + (waits - service)
seeded:
    lui   $11, 0x9e37
    ori   $11, $11, 0x79b1
    multu $10, $11
    mflo  $10
    xor   $9, $9, $10
    lui   $10, 0x7d
    lw    $10, -0x1888($10)             # the offset of RpRandomGlobals
    lui   $11, 0x96
    addiu $11, $11, 0x70
    addu  $11, $11, $10
    lw    $12, 0($11)
    beqz  $12, begun
    addiu $13, $12, 12
    sw    $13, 4($11)
    sw    $12, 8($11)
    addiu $13, $12, 124
    lui   $14, 0x41c6
    ori   $14, $14, 0x4e6d
fill:
    multu $9, $14
    mflo  $9
    addiu $9, $9, 12345
    srl   $15, $9, 16
    xor   $15, $15, $9
    sw    $15, 0($12)
    addiu $12, $12, 4
    bne   $12, $13, fill
    nop
    li    $9, 1000
    lui   $10, 0x7d
    sw    $9, -0x1af0($10)              # sPrevPercentRand
begun:
    j     RESUME_BEGIN
    nop

waits:
    jr    $31
    move  $2, $0

done:
    lui   $8, 0xf
    lw    $9, 0($8)                     # TRACE_NEXT
    addiu $10, $9, 1
    sw    $10, 0($8)
    lw    $10, 8($8)
    addiu $10, $10, 1
    sw    $10, 8($8)
    andi  $9, $9, 511
    sll   $9, $9, 6
    addu  $9, $9, $8
    lw    $10, 0xb0($18)
    lw    $10, 0x28($10)
    sw    $10, 0x100($9)                # the number of instructions of the script
    sw    $16, 0x104($9)
    srl   $10, $17, 3
    sw    $10, 0x108($9)
    lw    $10, 0xa8($18)
    sw    $10, 0x10c($9)                # the result
    lw    $10, 0x1c($18)
    sw    $10, 0x118($9)
    sw    $18, 0x11c($9)
    addu  $12, $18, $10
    sll   $13, $10, 2
    addu  $13, $13, $18
    move  $11, $9
    li    $14, 8
arguments:                              # from the top of the stack: the last argument first
    lbu   $15, 0x1f($12)
    sb    $15, 0x110($11)
    lw    $15, 0x38($13)
    sw    $15, 0x120($9)
    addiu $12, $12, -1
    addiu $13, $13, -4
    addiu $11, $11, 1
    addiu $9, $9, 4
    addiu $14, $14, -1
    bnez  $14, arguments
    nop
    lui   $2, 0x7c
    j     RESUME_DONE
    addiu $2, $2, -27980
