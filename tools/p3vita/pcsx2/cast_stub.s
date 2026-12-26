# The hero's next action on the original, as P4PC_TEST_SKILLS does on the port (config/mirror_fixes_late.txt, btlAction.c): play.py puts these
# words at CAST_STUB and the two entries at the READY row of the game's action states. After a change, put the words of this command in play.py:
#   llvm-mc -triple=mips64el -mcpu=mips3 -filetype=obj cast_stub.s | llvm-objcopy -O binary -j .text - /dev/stdout | od -An -v -tx4
# CAST_NEXT (0x000fff00) holds a skill, or 0x10000 + a persona, or -1 for the player's own choice. The stub writes -1 when it has taken it.
    .set noreorder
    .set CAST, 0x506                    # BTLMESSAGE_PACKET_CAST
    .set END, 31                        # BTLACTION_STATE_END
    .set COUNT_PACKETS, 0x0027e470      # btlPacketCountById(id)
    .set UPDATE_READY, 0x0028dbf0       # btlActionUpdateStateReady(action)
    .set SET_STATE, 0x00299d60          # btlActionSetState(action, state)
    .set COLLECT, 0x002bfcb0            # btlTargetSelectionCollectUnits(action, selection, sides, filter, statusMask)

init:                                   # $4: the action that starts
    lui   $8, 0x10
    lw    $9, -0x100($8)                # CAST_NEXT
    lw    $10, 0x30($4)                 # unit
    lbu   $11, 0xa2($10)                # genus: 0 for the party
    lhu   $12, 0xa4($10)                # charId: 1 for the hero
    bltz  $9, out
    xori  $12, $12, 1
    or    $11, $11, $12
    bnez  $11, out
    addiu $11, $0, -1
    sw    $11, -0x100($8)
    srl   $11, $9, 16
    beqz  $11, skill
    addiu $12, $0, 5                    # BTL_COMMAND_PERSONA_CHANGED
    sh    $12, 0x6c($4)                 # target.commandId
    jr    $31
    sh    $9, 0x74($4)                  # target.personaId
skill:
    addiu $29, $29, -32
    sd    $31, 0($29)
    sd    $16, 8($29)
    sd    $17, 16($29)
    addu  $16, $4, $0
    lui   $11, 0x7d
    lw    $11, -0x1c08($11)             # gBtlSkillTable
    addiu $12, $0, 0x2c
    mult  $9, $12
    mflo  $17
    addu  $17, $17, $11
    addiu $12, $0, 2                    # BTL_COMMAND_SKILL
    sh    $12, 0x6c($16)
    sh    $9, 0x6e($16)                 # target.specificId
    addiu $5, $16, 0x88                 # selection
    lbu   $6, 9($17)                    # targetKind
    lbu   $7, 10($17)                   # targetFilterFlags: only the actor, or all but him
    andi  $7, $7, 3
    jal   COLLECT
    addu  $8, $0, $0
    lhu   $9, 0xc0($16)                 # selection.count
    bnez  $9, found
    addu  $4, $16, $0
    addiu $5, $16, 0x88
    addu  $6, $0, $0
    addiu $7, $0, 1
    jal   COLLECT
    addu  $8, $0, $0
    lhu   $9, 0xc0($16)
found:
    lbu   $10, 8($17)                   # kind: 0 for one target
    bnez  $10, count
    nop
    addiu $9, $0, 1
count:
    sh    $9, 0x6a($16)                 # target.targetedCount
    addiu $10, $16, 48
    addu  $11, $16, $0
copy:
    lw    $12, 0x88($11)
    sw    $12, 0x38($11)                # target.targetedActions
    addiu $11, $11, 4
    bne   $11, $10, copy
    nop
    ld    $31, 0($29)
    ld    $16, 8($29)
    ld    $17, 16($29)
    jr    $31
    addiu $29, $29, 32
out:
    jr    $31
    nop

update:                                 # every turn but the hero's ends at once
    lw    $10, 0x30($4)
    lbu   $11, 0xa2($10)
    lhu   $12, 0xa4($10)
    xori  $12, $12, 1
    or    $11, $11, $12
    bnez  $11, other
    nop
    j     UPDATE_READY
    nop
other:
    addiu $29, $29, -16
    sd    $31, 0($29)
    sd    $16, 8($29)
    addu  $16, $4, $0
    jal   COUNT_PACKETS
    addiu $4, $0, CAST
    bnez  $2, wait
    addu  $4, $16, $0
    jal   SET_STATE
    addiu $5, $0, END
wait:
    ld    $31, 0($29)
    ld    $16, 8($29)
    jr    $31
    addiu $29, $29, 16
