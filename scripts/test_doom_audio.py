"""Compile the adapted refill with numeric inputs and a bounds-checked flash stub."""
from pathlib import Path
import re
import subprocess
import tempfile

import doom_engine


def main():
    root = Path(__file__).resolve().parents[1]
    source = doom_engine.REPO / "firmware/src/doom/source/i_audio.c"
    if not source.exists():
        raise SystemExit("Run python3 scripts/doom_engine.py first")
    adapted = doom_engine.adapt(source, source.read_text(encoding="latin1"))
    # Keep the real mixer and PWM definitions. Supply the other engine
    # interfaces locally so the host needs neither a WAD nor the ARM HAL.
    adapted = re.sub(r'^#include "(?!audio_refill.h|pwm_audio.h)[^"]+"$', '',
                     adapted, flags=re.MULTILINE)
    with tempfile.TemporaryDirectory() as work:
        (Path(work) / "i_audio.c").write_text(adapted, encoding="latin1")
        exe = Path(work) / "audio-test"
        subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=undefined,bounds", "-fno-sanitize-recover=all",
                        "-I", work, "-I", doom_engine.ROOT / "src/drivers",
                        "-I", root / "firmware/src/doom",
                        root / "firmware/tests/doom/test_audio.c", "-o", exe], check=True)
        subprocess.run([exe], check=True)


if __name__ == "__main__":
    main()
