#!/usr/bin/env python3
"""Tests of tools/fall_off_guard.py's final-call rule on 32-bit ARM object text (`llvm-objdump -dr --no-show-raw-insn`).

    python3 tools/fall_off_guard_test.py"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fall_off_guard  # noqa: E402

# itfMesCmdWindowClose of the Vita build at main 9b31e7b (issue 105), shortened: the K_Assert path is the function's last instruction pair.
WINDOW_CLOSE = """
00001bf8 <itfMesCmdWindowClose>:
    1bf8:      	push	{r4, r10, r11, lr}
    1bfc:      	add	r11, sp, #8
    1c00:      	bl	0x1c00 <itfMesCmdWindowClose+0x8>
			00001c00:  R_ARM_CALL	scrGetMesHandleIdx
    1c04:      	cmp	r0, #0
    1c08:      	bmi	0x1c50 <itfMesCmdWindowClose+0x58>
    1c4c:      	pop	{r4, r10, r11, pc}
    1c50:      	mov	r0, #1
    1c54:      	pop	{r4, r10, r11, pc}
    1c78:      	movw	r1, #0x4cb
    1c80:      	mov	lr, pc
    1c84:      	b	0x1c84 <itfMesCmdWindowClose+0x8c>
			00001c84:  R_ARM_JUMP24	K_Assert

00001c88 <itfMesCmdWindowSetValue>:
    1c88:      	push	{r4, r5, r6, r7, r11, lr}
    1c8c:      	pop	{r4, r5, r6, r7, r11, pc}
"""


def scan(text):
    return fall_off_guard.scan(text.splitlines(), check_calls=True, extra_noreturn=[])


class FinalCallRule(unittest.TestCase):
    def test_a_branch_after_mov_lr_pc_is_a_call_that_returns_into_the_next_function(self):
        defects = scan(WINDOW_CLOSE)
        self.assertEqual([name for name, _ in defects], ["itfMesCmdWindowClose"])
        self.assertIn("K_Assert", defects[0][1])

    def test_the_call_of_a_noreturn_function_ends_a_function(self):
        self.assertEqual(scan(WINDOW_CLOSE.replace("R_ARM_JUMP24	K_Assert", "R_ARM_JUMP24	abort")), [])

    def test_a_plain_branch_to_another_function_is_a_tail_call(self):
        self.assertEqual(scan(WINDOW_CLOSE.replace("    1c80:      	mov	lr, pc\n", "")), [])


if __name__ == "__main__":
    unittest.main()
