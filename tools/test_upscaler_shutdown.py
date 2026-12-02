"""Exercise the editor's normal close path and time it after a vendor's upscaler has rendered (argv[2]: dlss, fsr, xess;
dlss by default). The close must end within 2 s of the request (NGX's release waited for NVIDIA's telemetry)."""

import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path



def main(engine, ups="dlss"):
    # (the log in a temporary folder; the user's own settings, as upscaler_<u>: a temporary APPDATA had no scene and Native)
    with tempfile.TemporaryDirectory(prefix="rivora-ups-", dir=Path.cwd()) as appdata:
        env = os.environ.copy()
        env.pop("REALENGINE_NO_VENDOR_UPSCALERS", None)
        env.update(REALENGINE_BACKGROUND="1", REALENGINE_NO_UPDATE_CHECK="1")

        log_path = Path(appdata) / "editor.log"
        with log_path.open("wb") as log, log_path.open("rb") as reader:
            with subprocess.Popen(
                # (the upscaler_<u> test's run: --quit-after's editor loads no scene and runs no upscaler; the bench's end
                # goes through the same shutdown: from its measure to the process's end)
                [engine, "--validation", "--no-intro", "--scene", "house", "--bench", "3", "--upscaler", ups],
                env=env, stdout=log, stderr=subprocess.STDOUT,
            ) as editor:
                output = b""
                marker = b"[RealEngine] Measure:"
                startup_deadline = time.monotonic() + 60
                try:
                    while marker not in output and editor.poll() is None and time.monotonic() < startup_deadline:
                        output += reader.read()
                        if marker not in output:
                            time.sleep(0.01)
                    output += reader.read()
                    if marker not in output:
                        raise RuntimeError("the bench did not end within 60 s")
                    started = time.monotonic()
                    try:
                        code = editor.wait(timeout=2)
                    except subprocess.TimeoutExpired as exc:
                        raise RuntimeError("editor did not exit within 2 s of requesting close") from exc
                    elapsed = time.monotonic() - started
                    output += reader.read()
                    if code or re.search(rb"FAIL:|VUID-|DEVICE_LOST", output):
                        raise RuntimeError(f"editor close failed (exit code {code})")
                    before_close = output.split(marker, 1)[0]
                    if not re.search(rb"Upscaler: [^\n]*active", before_close):
                        raise RuntimeError(f"{ups} did not render before close")
                    print(f"{ups} active, editor exited in {elapsed:.3f} s after close request")
                    if b"DLSS: NGX shutdown did not complete" in output:
                        print("NGX shutdown deadline reached")
                except RuntimeError as exc:
                    if editor.poll() is None:
                        editor.kill()
                        editor.wait()
                    output += reader.read()
                    print(output.decode(errors="replace"), end="")
                    print(f"FAIL: {exc}", file=sys.stderr)
                    return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "dlss"))
