"""Interactive Windows smoke test. Requires the test-only pywinpty and pyte packages."""

from pathlib import Path
import sys
import time

import pyte
from winpty import PtyProcess


def verify_table(exe, width):
    height = 22
    terminal = PtyProcess.spawn([str(exe), "/TUI"], dimensions=(height, width))
    terminal.fileobj.settimeout(10)
    screen = pyte.Screen(width, height)
    stream = pyte.Stream(screen)

    def wait_for(condition):
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            stream.feed(terminal.read(8192))
            if result := condition():
                return result
        raise AssertionError("Expected screen state was not rendered")

    def selection():
        for index, line in enumerate(screen.display):
            if line.startswith(("│ >[ ]", "│ >[x]")):
                cells = screen.buffer[index]
                if all(cells[col].reverse for col in (0, 10, width - 2)):
                    assert not screen.buffer[0][0].reverse
                    return index

    try:
        first = wait_for(selection)
        header = screen.display[first - 2]
        labels = ["Device", "Est. port"]
        if width >= 105:
            labels.append("Location")
        assert [part.strip() for part in header.split("│")[1:-1]] == labels + ["Link", "Use", "Receive", "Send"]
        dividers = [column for column, char in enumerate(header) if char == "│"]
        assert dividers == [column for column, char in enumerate(screen.display[first])
                            if char == "│"]
        for line, junctions in ((screen.display[first - 3], "┌┬┐"),
                                (screen.display[first - 1], "├┼┤")):
            assert dividers == [column for column, char in enumerate(line) if char in junctions]
        bottom = next(line for line in screen.display if line.startswith("└"))
        assert dividers == [column for column, char in enumerate(bottom) if char in "└┴┘"]
        if screen.display[first + 1].startswith("│  [ ]"):
            terminal.write("\x1b[B")
            wait_for(lambda: selection() == first + 1 and not screen.buffer[first][0].reverse)

        selected_row = next(line for line in screen.display if line.startswith("│ >[ ]")).split("│")[1]
        terminal.write("\x1b[C")
        wait_for(lambda: any("Device ↑" in line for line in screen.display) and
                 any(line.split("│")[1] == selected_row for line in screen.display if line.startswith("│ >[ ]")))
        terminal.write("s")
        wait_for(lambda: any("Device ↓" in line for line in screen.display) and
                 any(line.split("│")[1] == selected_row for line in screen.display if line.startswith("│ >[ ]")))
        terminal.write("\x1b[D")
        wait_for(lambda: any("Send ↑" in line for line in screen.display))

        terminal.write(" ")
        wait_for(lambda: any(line.startswith("── Traffic") for line in screen.display))
        assert any(line.startswith("│ >[x]") for line in screen.display)
        terminal.write("\r")
        wait_for(lambda: "Port details and history" in screen.display[1] and
                 screen.display[2].startswith("─" * 20) and
                 any(line.startswith("USB power:") for line in screen.display))
        assert not any(cells[0].reverse for cells in screen.buffer.values())
        terminal.write("q")
        deadline = time.monotonic() + 10
        while terminal.isalive() and time.monotonic() < deadline:
            time.sleep(0.05)
        assert not terminal.isalive() and terminal.exitstatus == 0
    finally:
        terminal.close(force=True)

if __name__ == "__main__":
    exe = Path(sys.argv[1]).resolve(strict=True)
    for width in (80, 110):
        verify_table(exe, width)
    print("Verified aligned table borders, column dividers and selection at 80 and 110 columns.")
