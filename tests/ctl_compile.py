#!/usr/bin/env python3
"""CTL1 wire fixtures and compiler boundaries; run with python3 tests/ctl_compile.py."""
import os
import subprocess
import unittest

from control_compile import ROOT, program
from control_forth import compile_device, device_header


class DeviceCompiler(unittest.TestCase):
    def reject(self, *sources):
        for source in sources:
            with self.subTest(source=source[:120]), self.assertRaises(ValueError):
                compile_device(source)

    def test_wire(self):
        source = program('true if 63 bump else 64 then "hi" numbered-notice',
                         'false if "hi" notice then 4294967295 drop',
                         ': bump ( u -- u ) 1 + ;')
        self.assertEqual(compile_device(source), bytes.fromhex("""
            43 54 4c 31 03 01 01 02
            01 00 01 00 02 c1 44
            00 00 00 00 0f 50 53 04 ff 80 54 06 52 40 00 00 00 55 60 1b
            00 00 00 00 0c 51 53 03 60 1a 55 52 ff ff ff ff 41
        """) + b'hi' + bytes(15))
        self.assertEqual(compile_device(program() + ': dead ( u flag ms ticket text -- '
                                        'u flag ms ticket text ) ;'),
                         b'CTL1\x03\x00\x00\x01' + bytes(10) + b'\xe5\x14\xe5\x14\x00')

    def test_browser_and_abi(self):
        source = (ROOT / 'core/forth/projects.fs').read_text(encoding='ascii')
        self.assertTrue(compile_device(source).startswith(b'CTL1'))
        fixture = device_header() + """
_Static_assert(CONTROL_ROOT_CELLS == 3 && CONTROL_CHILD_CELLS == 4, "arena");
_Static_assert(CF_GATE == 0 && CF_SLOT == 0 && CW_VERSION_SET == 41, "fields");
_Static_assert(sizeof ctl_types == 42 * 4, "native count");
_Static_assert(sizeof control_scan == 7 && sizeof control_resume == 3, "actions");
"""
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-x', 'c', '-fsyntax-only', '-'],
                       input=fixture.replace('#pragma once', ''), text=True, check=True)
        rows = fixture.split('ctl_types[][2] = {\n')[1].split('};')[0].splitlines()
        self.assertEqual(rows[19].strip(), '{ 73, 4 },')
        self.assertEqual(rows[27].strip(), '{ 13, 0 },')

    def test_closed(self):
        self.reject(program().replace('panel midi', 'midi panel'), program(finish='dispatch'),
                    program('1 if then'), program('true if 1 else true then drop'),
                    program('true if 1 true else true 1 then drop drop'),
                    program('false if 0 ack then'), program('true if else else then'),
                    program('now 1 + drop'), program('0 @i drop'), program('4294967296 drop'),
                    program(helpers=': dead ( -- ) dead ;'),
                    program(helpers=': dead ( -- ) later ; : later ( -- ) ;'),
                    program(helpers=': dead ( -- ) 0 ticket! ;'))

    def test_counts(self):
        defs = ''.join(f': w{i} ( -- ) ; ' for i in range(62))
        texts = ''.join(f'"{i}" notice ' for i in range(32))
        image = compile_device(program(texts + 'w61', helpers=defs))
        self.assertEqual(image[4:8], bytes([64, 32, 62, 63]))
        self.assertEqual(image[-544:], b''.join(str(i).encode().ljust(17, b'\0') for i in range(32)))
        compile_device(program('"1234567890123456" notice'))
        self.reject(program(helpers=defs + ': extra ( -- ) ;'), program(texts + '"extra" notice'),
                    program('"12345678901234567" notice'))

    def test_byte_limits(self):
        full = '64 drop ' * 42 + 'consume ' * 3
        compile_device(program(full))
        defs = ''.join(f': w{i} ( -- ) {full} ; ' for i in range(15))
        exact = program('consume ' * 178, helpers=defs)
        self.assertEqual(len(compile_device(exact)), 4096)
        self.reject(program(full + 'consume'), exact.replace(': finish ( -- )', ': finish ( -- ) consume'))

    def test_stack_and_depth(self):
        def signature(n):
            return program(helpers=f': copy ( {"u " * n}-- {"u " * n}) ;')

        def nested(n):
            return program('true if ' * n + 'then ' * n)

        def chain(n):
            defs = ': w0 ( -- ) ; ' + ''.join(f': w{i} ( -- ) w{i-1} ; ' for i in range(1, n))
            return program(f'w{n-1}', helpers=defs)

        def peak(n):
            helper = ': leaf ( u -- ) ' + 'dup ' * 6 + 'drop ' * 7 + ';'
            return program('0 ' * n + 'leaf ' + 'drop ' * (n - 1), helpers=helper)

        for case, limit in [(signature, 5), (nested, 8), (chain, 7), (peak, 2)]:
            compile_device(case(limit))
            self.reject(case(limit + 1))

    def test_fuel(self):
        # 10 actions + 2 returns leave 500 opcodes, including calls and callee returns.
        for branch in ['true if consume else then', 'false if else consume then',
                       'true if consume then', '0 1 + drop', 'leaf']:
            helpers = ': leaf ( -- ) consume consume ;'
            left = 'consume ' * 245 + branch
            right = 'consume ' * 251
            compile_device(program(left, right, helpers))
            self.reject(program(left, right + 'consume', helpers))


if __name__ == '__main__':
    unittest.main()
