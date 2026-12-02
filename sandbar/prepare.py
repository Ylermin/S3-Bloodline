"""Apply the native S3 presentation bridge to a pristine, pinned SandBar checkout."""
import argparse
from pathlib import Path
import subprocess
PIN = "e8d65e5a41141d50a6d680f08487af5ad26371ce"
HOST = "crates/victory-gpu/src/host.rs"
MODULE = "crates/victory-gpu/src/host/s3_native.rs"
ANCHOR = "            p.menu.draw(self, copy, &back, (width, height), format);"
ADD = """            s3_native::draw(self, copy, &back, format, (width, height),
                GetForegroundWindow() == p.hwnd
                    && !crate::SETTINGS_MENU_OPEN.load(Ordering::Relaxed));"""
def git(repo, *args):
    return subprocess.check_output(["git", "-C", str(repo), *args], text=True).strip()
def patch(raw):
    text = raw.decode("utf-8")
    nl = "\r\n" if "\r\n" in text else "\n"
    for anchor in ("mod overlay;" + nl, ANCHOR + nl):
        if text.count(anchor) != 1:
            raise ValueError("Expected exactly one anchor: " + anchor.strip())
    if "mod s3_native;" in text or "s3_native::draw(" in text:
        raise ValueError("Already patched")
    text = text.replace("mod overlay;" + nl, "mod overlay;" + nl + "mod s3_native;" + nl)
    return text.replace(ANCHOR + nl, ANCHOR + nl + ADD.replace("\n", nl) + nl).encode("utf-8")
def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--sandbar", required=True, type=Path)
    a = p.parse_args(); repo = a.sandbar.resolve()
    if git(repo, "rev-parse", "HEAD") != PIN or git(repo, "status", "--porcelain"):
        raise SystemExit("Refusing: expected a clean checkout at " + PIN)
    host = repo / HOST; module = repo / MODULE
    if module.exists(): raise SystemExit("Refusing to overwrite the bridge")
    old = host.read_bytes(); new = patch(old)
    data = (Path(__file__).parent / "s3_native.rs").read_bytes()
    try:
        with module.open("xb") as f: f.write(data)
        host.write_bytes(new)
    except BaseException:
        host.write_bytes(old); module.unlink(missing_ok=True); raise
    print("Patched SandBar at", PIN)
if __name__ == "__main__": main()
