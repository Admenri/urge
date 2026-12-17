#!/usr/bin/env python3
"""Run Win32API signature regressions in isolated RGSS1/2/3 games."""
import argparse
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
pack_script = runpy.run_path(str(HERE.parent / "network/run.py"))["pack_script"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    engine = parser.parse_args().engine.resolve(strict=True)
    script = pack_script((HERE / "probe.rb").read_bytes())
    for version, suffix in enumerate(("rxdata", "rvdata", "rvdata2"), 1):
        with tempfile.TemporaryDirectory(prefix="urge-win32api-") as temp:
            game = Path(temp)
            target = shutil.copy2(engine, game)
            for dll in engine.parent.glob("*.dll"):
                shutil.copy2(dll, game)
            (game / "Data").mkdir()
            path = f"Data/Scripts.{suffix}"
            (game / path).write_bytes(script)
            (game / "Game.ini").write_text(
                f"[Game]\nTitle=Win32API test\nRGSS={version}\nScripts={path}\nRTP=\n",
                encoding="utf-8")
            result = subprocess.run(
                [target], cwd=game, timeout=30, capture_output=True,
                env=dict(os.environ, SDL_AUDIO_DRIVER="dummy", URGE_CRASH_DIALOG="0"))
            report = game / "win32api-results.txt"
            if result.returncode or not report.exists() or report.read_text() != "PASS":
                output = (result.stdout + result.stderr).decode(errors="replace")
                raise SystemExit(f"RGSS{version} failed (exit {result.returncode})\n{output}")
            print(f"RGSS{version} Win32API PASS")


if __name__ == "__main__":
    main()
