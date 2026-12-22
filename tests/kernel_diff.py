"""Compare frozen K4 host core with the current tree, without artwork tolerances."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import tempfile

import artbench

root = artbench.ROOT


def build(tree):
    exe = tree/'samples'
    subprocess.run([*artbench.CC, '-std=c11', '-O2', '-ffp-contract=off',
                    '-DG1_FORTH=1', '-DG1_TYPED_FRAMES=1', *sorted((tree/'core').glob('*.c')),
                    tree/'tests/kernel_diff.c', '-lm', '-o', exe],check=True)
    return exe


with tempfile.TemporaryDirectory(dir=root/'build') as d:
    ref = Path(d)/'before'
    ref.mkdir()
    subprocess.run(['tar','-x','-C',ref],input=subprocess.check_output(
        ['git','archive','9d5952a','core','tests/artbench.c'],cwd=root),check=True)
    (ref/'tests/kernel_diff.c').write_bytes((root/'tests/kernel_diff.c').read_bytes())
    candidate = Path(d)/'after'
    candidate.mkdir()
    for folder in ('core','tests'):
        (candidate/folder).symlink_to(root/folder)
    with ThreadPoolExecutor(2) as pool:
        before, after = pool.map(build,[ref,candidate])
        with subprocess.Popen([before],stdout=subprocess.PIPE) as a, \
             subprocess.Popen([after],stdout=subprocess.PIPE) as b:
            pos = 0
            while True:
                x, y = a.stdout.read(65536), b.stdout.read(65536)
                if x != y:
                    a.kill()
                    b.kill()
                    raise ValueError(f'PCM/stems/LED/frame/state mismatch in block at byte {pos}')
                if not x:
                    break
                pos += len(x)
            assert a.wait() == b.wait() == 0 and pos
            print(f'129 starts: {pos} exact bytes of PCM, stems, LEDs, frames and state',flush=True)
    exes = [ref/'art',candidate/'art']
    for tree, exe in zip((ref,root),exes):
        artbench.ROOT = tree
        artbench.build(exe,True,128)
    artbench.compare(exes,{(name,a):128 for name,n in artbench.ALGOS.items() for a in range(n)},[])
