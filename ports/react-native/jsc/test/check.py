import os
from pathlib import Path
import re
import subprocess
import sys


def render(bundle, name, buttons):
    frame = Path(name + ".ppm")
    result = subprocess.run(
        ["./app-host", bundle, buttons, "60"],
        env=dict(os.environ, RNX_HOST_FRAME=str(frame), RNX_DUMP="1", RNX_DUMP_INPUTS="1"),
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=30,
    )
    if result.returncode or re.search(r"JS error:|bundle failed|Uncaught |Unhandled promise rejection:|^error:", result.stdout, re.M):
        sys.exit(f"{name}: host exited {result.returncode}\n{result.stdout}")
    return frame.read_bytes(), result.stdout


signal, t3 = sys.argv[1:]
for name, buttons, color in [
    ("sine", "", "62e6c2"),
    ("square", "10:right,20:a", "ff966e"),
    ("triangle", "10:right,20:a,30:right,40:a", "b6a0ff"),
]:
    frame, log = render(signal, name, buttons)
    # Count the waveform itself, excluding the colored selection buttons.
    pixels = frame.split(b"\n", 3)[3]
    count = pixels[90 * 1280 * 3 : 450 * 1280 * 3].count(bytes.fromhex(color))
    print(f"Signal {name}: {count} waveform pixels")
    if count < 6000:
        sys.exit(f"Expected {name} waveform (#{color})\n{log}")

# Fresh device with no saved server or session. No network calls needed.
pairing = Path("pairing.js")
pairing.write_bytes(b"""globalThis.__xpo = {
  storageRoot: () => 'app/', storageSharedRoot: () => 'shared/',
  storageInfo: async () => ({exists: false}),
  deviceConstants: () => ({videoMode: {standard: 0}})
};
""" + Path(t3).read_bytes())
for index, buttons in enumerate(["", "10:down"]):
    _, log = render(pairing, f"pairing-{index}", buttons)
    inputs = re.findall(r"input #(\d+) focusable=1 editable=1 hidden=0", log)
    if len(inputs) != 2 or not log.rstrip().endswith("focused=" + inputs[index]):
        sys.exit(f"Expected focus on pairing field {index + 1}\n{log}")
    print(f"T3 pairing: focused field {index + 1}")
