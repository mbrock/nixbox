#!/usr/bin/env python3
"""Prepare a Windows bun.exe for the Xbox package and list what it imports.

  xboxify.py IN.exe OUT.exe IMPORTS.txt

OUT.exe is IN.exe with the GUI subsystem at 6.2 and the AppContainer flag, so
the console starts it without a console host. IMPORTS.txt has one line per
imported function, "eager|delay DLL NAME" (NAME is #ORDINAL for ordinals),
grouped by DLL, from llvm-readobj on the PATH.
"""
import re
import struct
import subprocess
import sys

source, target, imports = sys.argv[1:]
image = bytearray(open(source, "rb").read())
pe = struct.unpack_from("<I", image, 0x3C)[0]
assert image[pe:pe + 4] == b"PE\0\0", "not a PE image"
optional = pe + 24
assert struct.unpack_from("<H", image, optional)[0] == 0x20B, "not PE32+"
struct.pack_into("<HH", image, optional + 48, 6, 2)  # Major/MinorSubsystemVersion
struct.pack_into("<H", image, optional + 68, 2)  # IMAGE_SUBSYSTEM_WINDOWS_GUI
characteristics = struct.unpack_from("<H", image, optional + 70)[0]
struct.pack_into("<H", image, optional + 70, characteristics | 0x1000)  # APPCONTAINER
open(target, "wb").write(image)

listing = subprocess.run(["llvm-readobj", "--coff-imports", source], check=True,
                         capture_output=True, text=True).stdout
rows, kind, dll = [], None, None
for line in listing.splitlines():
    if m := re.match(r"(Import|DelayImport) \{", line):  # top level only
        kind = "eager" if m[1] == "Import" else "delay"
    elif m := re.match(r"\s*Name: (\S+)", line):
        dll = m[1]
    elif m := re.match(r"\s*Symbol: (\S*) \((\d+)\)", line):
        rows.append(f"{kind} {dll} {m[1] or '#' + m[2]}\n")
open(imports, "w").writelines(rows)
print(f"{target}: GUI 6.2, AppContainer; {len(rows)} imports in {imports}")
