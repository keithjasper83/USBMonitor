"""Verify command dispatch and redirected output from the unified Windows build."""
import csv
import io
from pathlib import Path
import re
import subprocess
import sys


def main():
    exe = Path(sys.argv[1]).resolve(strict=True)

    def run(*args):
        return subprocess.run(
            [exe, *args], capture_output=True, encoding="utf-8", timeout=15
        )

    default = run()
    assert default.returncode == 0, default.stderr
    explicit = run("/cli", "list")
    assert explicit.returncode == 0 and explicit.stdout == default.stdout, explicit.stderr
    rows = list(csv.DictReader(io.StringIO(default.stdout), delimiter="\t"))
    assert "Est. port type" in default.stdout.splitlines()[0]
    for descending in (False, True):
        result = run("list", "--sort", "instance", *(("--desc",) if descending else ()))
        assert result.returncode == 0, result.stderr
        ordered = list(csv.DictReader(io.StringIO(result.stdout), delimiter="\t"))
        expected = sorted(rows, key=lambda row: row["Instance"].lower(), reverse=descending)
        assert ordered == expected
    assert run("list", "--sort", "receive").returncode == 2
    assert run("watch", "--sort", "link").returncode == 2
    assert run("list", "--desc").returncode == 2
    if rows:
        details = run("details", rows[0]["Instance"])
        assert details.returncode == 0 and "Estimated port type:" in details.stdout
        assert re.search(r"^USB power: (?:configuration data unavailable|\d+ mA advertised max · (?:Self power supported|Bus powered))$", details.stdout, re.MULTILINE)
    missing = run("details", "MISSING-DEVICE")
    assert missing.returncode == 1 and "No connected device" in missing.stderr
    help_text = run("--help")
    assert help_text.returncode == 0 and help_text.stdout.startswith("usb-monitor ")
    assert run("watch", "--samples", "0").returncode == 2
    tui_help = run("/TUI", "--help")
    assert tui_help.returncode == 0 and tui_help.stdout.startswith("usb-monitor /TUI")
    tui_redirected = run("/TUI")
    assert tui_redirected.returncode == 1 and "interactive Windows terminal" in tui_redirected.stderr
    gui_invalid = run("/GUI", "unexpected")
    assert gui_invalid.returncode == 2 and "/GUI" in gui_invalid.stderr
    print(f"Launch and redirection verified against {len(rows)} USB devices.")


if __name__ == "__main__":
    main()
