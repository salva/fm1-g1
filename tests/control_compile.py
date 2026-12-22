#!/usr/bin/env python3
"""Synthetic Control sources only; run with python3 tests/control_compile.py."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from control_forth import compile_source


MANIFEST = """
: app.scan ( -- ) tick encoders dispatch panel midi master render ;
: app.resume-services ( -- ) feedback storage finish ;
"""


def program(dispatch='', finish='', helpers=''):
    return f'{helpers}\n: dispatch ( -- ) {dispatch} ;\n: finish ( -- ) {finish} ;\n' + MANIFEST


class Compiler(unittest.TestCase):
    def reject(self, sources):
        for source in sources:
            with self.subTest(source=source[:120]), self.assertRaises(ValueError):
                compile_source(source)

    def test_manifest(self):
        self.reject(program().replace(old, new) for old, new in [
            ('tick ', ''), ('encoders', 'encoders encoders'), ('panel midi', 'midi panel'),
            ('storage finish', 'finish storage'), ('render', 'render consume'),
            ('app.scan ( -- )', 'app.scan ( u -- u )'), ('dispatch ( -- )', 'dispatch ( u -- u )'),
            (': finish ( -- )  ;', ''), (MANIFEST, ''), (MANIFEST, MANIFEST * 2)])
        self.reject(program(action) for action in ('tick', 'storage', 'app.scan', 'dispatch'))
        self.reject([program(finish='dispatch')])

    def test_closed(self):
        self.reject(program(token) for token in [
            'br:again', 'again: true bz:again', 'begin repeat', 'exit', 'g0 drop', 'a1 drop',
            'l@0 drop', 'vis drop', 'null drop', '0 @i drop', '0 +sizeof(int) drop',
            '#EDIT drop', '0 1 / drop', '.stop', '-1 drop', '4294967296 drop', '0xff drop',
            '"12345678901234567" drop', '"line\nbreak" drop', '"hi"notice', '"hi"junk drop',
            '"incomplete', '"tab\t" drop', '"é" drop', '1 "x" numbered-notice ; raw',
            'then', 'else', 'true if', 'true if else else then', 'true if false if then'])
        self.reject(program(helpers=definition) for definition in [
            ': x ;', ': x ( u ) ;', ': x ( ptr -- ptr ) ;', ': x ( -- -- ) ;',
            ': x ( -- ) x ;', ': x ( -- ) y ; : y ( -- ) ;', ': x ( -- ) ; : x ( -- ) ;',
            ': x ( -- ) : y ( -- ) ; ;', ': x ( -- ) 1 ;', ': x ( u -- flag ) ;',
            ': x ( -- ) drop ;', ': tick ( -- ) ;', ': keys ( -- ) ;', ': + ( -- ) ;',
            ': true ( -- ) ;', ': and ( -- ) ;', ': LOAD ( -- ) ;', ': if ( -- ) ;'])
        self.reject([program() + ': bad ( -- )', program() + ' consume'])

    def test_types(self):
        self.reject(program(body) for body in [
            'swap', 'drop', 'dup', '1 over', '1 +', '1', 'true if 1 then drop',
            'true if 1 else true then drop', '1 if then', 'true gate! 1 gate!',
            'now 1 + drop', '1 now elapsed drop', 'now now - drop', 'true false < drop',
            'ticket@ 0= drop', '0 ack', '0 ticket!', 'ticket@ ticket@ and drop',
            'result-ticket 0 = drop', 'ticket@ ticket@ u> drop', '1 2 true submit drop',
            '0 notice', '"test" 1 numbered-notice', '"a" "b" or drop', 'true 1 xor drop'])
        self.reject([program('now test drop', helpers=': test ( u -- u ) ;')])
        compile_source(program("""
            COPY slot@ version@ submit dup valid? if ticket! else drop then
            result-ticket ticket@ = if result-ticket ack then
            SAVE EDIT or keys and 0= true xor false and gate!
            delta 0 < delta 1 > or delta 3 u> or drop
            "a" "b" <> drop now confirmed-at@ elapsed 3000 u> drop
        """))

    def test_bounds(self):
        empty = compile_source(program())
        self.assertIn('#define CONTROL_FUEL 16u', empty)
        self.assertIn('#define CONTROL_DATA 1\n', empty)
        header = compile_source(program('busy? if add-one else consume then',
                                        helpers=': add-one ( -- ) 4 1 + drop ;'))
        # 10 actions, CALL/RET/STOP twice, test + BZ + CALL + literal/INC/DROP/RET + BR.
        self.assertIn('#define CONTROL_FUEL 24u', header)
        self.assertIn('#define CONTROL_RET 2\n', header)
        self.assertIn('#define CONTROL_FUEL 20u',
                      compile_source(program('busy? if else 1 drop then')))
        chain = ': w0 ( -- ) consume ;\n' + ''.join(
            f': w{i} ( -- ) w{i-1} w{i-1} ;\n' for i in range(1, 31))
        with self.assertRaisesRegex(ValueError, 'turn fuel 2684354574 exceeds host limit 512'):
            compile_source(program('w29', helpers=chain))
        self.reject([program('0 ' * 33 + 'drop ' * 33),
                     program('w30', helpers=chain), program('consume ' * 33000)])

    def test_whole_turn_limit(self):
        half = 'consume ' * 248
        self.assertIn('#define CONTROL_FUEL 512u', compile_source(program(half, half)))
        with self.assertRaisesRegex(ValueError, 'turn fuel 513 exceeds host limit 512'):
            compile_source(program(half, half + 'consume'))

    def test_entry_reachability(self):
        def sizes(left, right, unused):
            helpers = f"""
                : left-leaf ( -- ) {'consume ' * left} ;
                : left-path ( -- ) left-leaf left-leaf ;
                : right-leaf ( -- ) {'consume ' * right} ;
                : right-path ( -- ) right-leaf ;
                : dead ( -- ) {'consume ' * unused} ;
            """
            header = compile_source(program('left-path', 'right-path', helpers))
            return tuple(header.split(f'control_{name}[] = {{')[1].split('};')[0].count(',')
                         for name in ('dispatch', 'finish'))

        # Each native is two bytes. A repeated call must share its leaf.
        d, f = sizes(1, 1, 0)
        self.assertEqual(sizes(101, 1, 50), (d + 200, f))
        self.assertEqual(sizes(1, 51, 100), (d, f + 100))
        self.reject([program(helpers=': dead ( -- ) 4294967296 drop ;'),
                     program(helpers=': dead ( -- ) ' + '0 ' * 33 + 'drop ' * 33 + ';')])

    def test_cli_and_vm(self):
        source = program(r'''
            \ This comment contains " ; then
            busy? if now confirmed-at@ elapsed else 4294967295 then
            bump 7 swap over + swap drop "hi \ ??/" numbered-notice
        ''', '0 bump slot!', ': bump ( u -- u ) 1 + ;')
        fixture = r'''
#include "artforth.h"
#include "image.h"
#include <assert.h>
#include <string.h>
static unsigned busy, notices, writes;
static void native(unsigned id, ArtCell *s) {
    switch (id) {
    case CW_BUSY_Q: s->u = busy; break;
    case CW_NOW: s->u = 2; break;
    case CW_CONFIRMED_AT_GET: s->u = 0xfffffffeu; break;
    case CW_NUMBERED_NOTICE:
        assert(s[0].u == (busy ? 12u : 7u));
        assert(!strcmp(control_text[s[1].u], "hi \\ \?\?/"));
        ++notices; break;
    case CW_SLOT_SET: assert(s->u == 1); ++writes; break;
    default: assert(0);
    }
}
int main(void) {
    ArtCell data[CONTROL_DATA];
    const uint8_t *ret[CONTROL_RET];
    assert(CONTROL_DATA == 3 && CONTROL_RET == 2);
    assert(CF_GATE == 0 && CF_SLOT == 0 && CONTROL_ROOT_CELLS == 3 && CONTROL_CHILD_CELLS == 4);
    assert(sizeof control_scan == 7 && control_scan[2] == CA_DISPATCH);
    assert(sizeof control_resume == 3 && control_resume[2] == CA_FINISH);
    for (busy = 0; busy < 2; ++busy) {
        panel_run(control_dispatch, NULL, native, NULL, data, ret);
        panel_run(control_finish, NULL, native, NULL, data, ret);
    }
    assert(notices == 2 && writes == 2);
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            fs, image, exe = (Path(tmp) / name for name in ('test.fs', 'image.h', 'run'))
            cmd = [sys.executable, ROOT / 'tools/control_forth.py', fs, image]
            fs.write_text(source)
            subprocess.run(cmd, check=True)
            self.assertEqual(image.read_text(), compile_source(source))
            subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-DG1_FORTH=1',
                            '-DART_STANDALONE', '-Icore', '-I', tmp, 'core/artforth.c',
                            '-x', 'c', '-', '-o', exe], cwd=ROOT, input=fixture, text=True, check=True)
            subprocess.run([exe], check=True, timeout=5)
            fs.write_text(program('danger'))
            failed = subprocess.run(cmd, capture_output=True, text=True)
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn('danger', failed.stderr)
            self.assertEqual(image.read_text(), compile_source(source))


if __name__ == '__main__':
    unittest.main()
