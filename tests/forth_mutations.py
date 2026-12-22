"""Negative controls for the Forth migration oracle. Run from any directory."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
CORE = """held 90:53 90:57
released 80:53 80:57
EDIT 350:0 351:2 352:2
"""
SAVE = "song saved:0 live:1 acks:0 dirty:1 asked:1\n"


def build_and_check(work):
    def cc(*args):
        subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-O2",
                        "-ffp-contract=off", "-DG1_FORTH=1", "-ffunction-sections",
                        "-fdata-sections", *args], cwd=work, check=True)

    def check(name, expected):
        result = subprocess.run(["./" + name], cwd=work, check=True, timeout=30,
                                stdout=subprocess.PIPE, text=True)
        if result.stdout != expected:
            raise SystemExit(f"{name}: expected {expected!r}, got {result.stdout!r}")

    def mutate(path, old, new):
        file = work / path
        text = file.read_text()
        if text.count(old) != 1:
            raise SystemExit(f"{path}: expected one mutation site for {old!r}")
        file.write_text(text.replace(old, new))

    def storage(name):
        cc("-DG1_FREERTOS=1", "tests/mutations/storage.c", "artforth.o", "ui.o",
           "-Wl,--gc-sections", "-lm", "-o", name)

    sources = sorted(p.relative_to(work) for p in (work / "core").glob("*.c"))
    cc("-c", *sources)
    objects = [p.with_suffix(".o").name for p in sources]
    probe = "tests/mutations/core.c"
    cc(probe, *objects, "-lm", "-o", "baseline")
    storage("save")
    check("baseline", CORE)
    check("save", SAVE)
    print("Core and storage baselines passed")

    # Relink each changed translation unit against pristine baseline objects.
    for name, unit, old, new, expected in [
        ("note-off", "synth", "for (n = 0; n < 128; n++)\n        if (sus_keep",
         "for (n = 127; n >= 0; n--)\n        if (sus_keep",
         CORE.replace("80:53 80:57", "80:57 80:53")),
        ("hold", "ui", "#define HOLD_EDIT 350u", "#define HOLD_EDIT 351u",
         CORE.replace("351:2", "351:0")),
    ]:
        source = f"core/{unit}.c"
        mutate(source, old, new)
        inputs = [source if obj == unit + ".o" else obj for obj in objects]
        cc(probe, *inputs, "-lm", "-o", name)
        check(name, expected)
        if expected == CORE:
            raise SystemExit(f"{name}: mutation must change the reference trace")
        print(f"Detected {name}: {expected.strip()}")

    mutate("app/rtos/storage.h", "if (same) {\n        if (h1_state_asked()",
           "if (storage.durable) {\n        if (h1_state_asked()")
    storage("stale-save")
    expected = "song saved:0 live:1 acks:1 dirty:0 asked:0\n"
    check("stale-save", expected)
    print("Detected stale-save:", expected.strip())


def main():
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build, prefix="forth-mutations-") as tmp:
        work = Path(tmp)
        shutil.copytree(ROOT / "core", work / "core")
        for pattern in ("app/*.h", "app/rtos/*.h", "tests/g1fs.c", "tests/storage.h",
                        "tests/mutations/*.c"):
            for path in ROOT.glob(pattern):
                dest = work / path.relative_to(ROOT)
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(path, dest)
        build_and_check(work)


if __name__ == "__main__":
    main()
