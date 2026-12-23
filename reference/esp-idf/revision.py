# SPDX-License-Identifier: GPL-3.0-only
"""Identify the actual checkouts used by the two diagnostic images."""
from pathlib import Path
import re
import subprocess
import sys


def revision(root):
    if not (root / ".git").exists():
        return "unknown"

    def git(*args):
        return subprocess.check_output(["git", "-C", root, *args], text=True).strip()

    try:
        commit = git("rev-parse", "HEAD")
        if re.fullmatch("[0-9a-f]{40}", commit):
            return commit + ("-dirty" if git("status", "--porcelain", "--untracked-files=normal") else "")
    except (OSError, subprocess.CalledProcessError):
        pass
    return "unknown"


if __name__ == "__main__":
    image = Path(sys.argv[1]).resolve()
    output = Path(sys.argv[2])
    app = revision(image.parent)
    protocol = revision(Path(__file__).resolve().parents[2])
    text = f'#define RR_APP_REV "{app}"\n#define RR_PROTOCOL_REV "{protocol}"\n'
    if not output.exists() or output.read_text() != text:
        output.write_text(text)
