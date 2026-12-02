#!/usr/bin/env python3
"""Collect what the recompiler knows about the image into out/symbols.txt for Ghidra
(tools/ghidra/ImportSymbols.java) and our own scripts:

  - every function ReXGlue recompiles (generated/default/nbajam_register.cpp)
  - import thunks named from the call sites in the generated code
    ("// bl 0x82b1826c" followed by "__imp__XamGetExecutionId(ctx, base);")
  - extra names from tools/names.txt, if present ("0x82246498 main_entry"), which win

Line format: "<hex address> <name> <f|l>" (function or label). Run after `rexglue codegen`.
"""
import glob
import os
import re

GEN = "generated/default"


def main():
    funcs = {}
    for line in open(os.path.join(GEN, "nbajam_register.cpp")):
        m = re.search(r"SetFunction\(0x([0-9A-Fa-f]+),\s*(\w+)\)", line)
        if m:
            funcs[int(m.group(1), 16)] = m.group(2)

    imports = {}
    call = re.compile(r"//\s*bl?\s+0x([0-9a-fA-F]+)\s*$")
    imp = re.compile(r"\b__imp__(\w+)\(ctx, base\)")
    for path in glob.glob(os.path.join(GEN, "*.cpp")):
        target = None
        for line in open(path, errors="replace"):
            m = call.search(line)
            if m:
                target = int(m.group(1), 16)
                continue
            m = imp.search(line)
            if m and target is not None:
                imports.setdefault(target, m.group(1))
                target = None

    names = {a: (n, "f") for a, n in funcs.items()}
    for a, n in imports.items():
        names[a] = (n, "f")
    extra = "tools/names.txt"
    if os.path.exists(extra):
        for line in open(extra):
            line = line.split("#")[0].split()
            if len(line) >= 2:
                names[int(line[0], 16)] = (line[1], line[2] if len(line) > 2 else "f")

    os.makedirs("out", exist_ok=True)
    with open("out/symbols.txt", "w") as f:
        for a in sorted(names):
            n, kind = names[a]
            f.write(f"{a:08X} {n} {kind}\n")
    print(f"out/symbols.txt: {len(funcs)} functions, {len(imports)} named import thunks")


if __name__ == "__main__":
    main()
