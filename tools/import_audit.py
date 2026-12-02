"""Lists the game's imports and how the ReXGlue runtime provides each one.

Imports come from the generated code (every __imp__ name the recompiled functions call).
Each is looked up in the SDK's kernel sources and in src/ (this project's own exports):
  implemented  REX_EXPORT(__imp__X, ...) or REX_HOOK_RAW(__imp__X)
  stub         REX_EXPORT_STUB / _STUB_RETURN     logs "STUB" and returns
  project      exported from src/ (kernel_stubs.cpp etc.)
  missing      not exported anywhere (would fail to link)

usage: python tools/import_audit.py [--sdk E:/Dev/rexglue-sdk] [--all] [--md out.md]
"""
import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
EXPORT_RE = re.compile(r"\b(REX_EXPORT(?:_STUB(?:_RETURN)?)?|REX_HOOK_RAW)\s*\(\s*(__imp__\w+)\s*(?:,\s*([^)]*))?\)")


def scan_exports(paths):
    found = {}
    for base in paths:
        for f in base.rglob("*.cpp"):
            text = f.read_text(errors="replace")
            for m in EXPORT_RE.finditer(text):
                macro, name, arg = m.groups()
                kind = {"REX_EXPORT": "implemented", "REX_HOOK_RAW": "implemented", "REX_EXPORT_STUB": "stub",
                        "REX_EXPORT_STUB_RETURN": "stub"}[macro]
                found[name] = (kind, f, (arg or "").strip())
    return found


def library_of(path):
    s = str(path).replace("\\", "/")
    for lib in ("xboxkrnl", "xam", "xbdm", "crt"):
        if f"/{lib}/" in s:
            return lib
    return "?"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sdk", default="E:/Dev/rexglue-sdk")
    ap.add_argument("--all", action="store_true", help="list implemented imports too")
    ap.add_argument("--md", help="write a Markdown table")
    args = ap.parse_args()

    imports = set()
    for f in (ROOT / "generated" / "default").glob("*.h"):
        imports.update(re.findall(r"__imp__\w+", f.read_text(errors="replace")))
    if not imports:
        sys.exit("no imports found: run codegen first")

    sdk = scan_exports([pathlib.Path(args.sdk) / "src" / "kernel"])
    ours = scan_exports([ROOT / "src"])

    rows = []
    for name in sorted(imports):
        if name in ours:
            kind, f, arg = ours[name]
            rows.append((name, "project", "src", arg))
        elif name in sdk:
            kind, f, arg = sdk[name]
            rows.append((name, kind, library_of(f), arg if kind == "stub" else ""))
        else:
            rows.append((name, "missing", "", ""))

    counts = {}
    for r in rows:
        counts[r[1]] = counts.get(r[1], 0) + 1
    print(f"{len(rows)} imports: " + ", ".join(f"{v} {k}" for k, v in sorted(counts.items())))
    for name, kind, lib, arg in rows:
        if kind != "implemented" or args.all:
            ret = f" -> {arg}" if arg else ""
            print(f"  {kind:11} {lib:8} {name[7:]}{ret}")

    if args.md:
        with open(args.md, "w") as out:
            out.write("| Import | Status | Library | Stub returns |\n|---|---|---|---|\n")
            for name, kind, lib, arg in rows:
                out.write(f"| `{name[7:]}` | {kind} | {lib} | {arg} |\n")


if __name__ == "__main__":
    main()
