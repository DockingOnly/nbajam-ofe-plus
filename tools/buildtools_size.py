"""Measures what the launcher's Build Tools install costs, from Microsoft's own package catalog.

Downloads the Visual Studio channel for the launcher's major version, resolves the
dependencies of the components the launcher asks for (launcher/Toolchain.cs) the way the
installer does for Build Tools on x64 in English, and prints the install and download sizes.
Nothing is installed. Compare sets by naming extra components or workloads:

  python tools/buildtools_size.py
      the launcher's components alone, against the same plus the C++ workload
  python tools/buildtools_size.py --add Microsoft.VisualStudio.Component.VC.ATL
      what one more component would add
  python tools/buildtools_size.py --catalog VisualStudio.vsman
      use a catalog already downloaded

Sizes are what the catalog states. A real install takes less where a shared part (the
Windows SDK, WebView2, a .NET runtime) is already on the PC, and the installer's download
cache adds the download size again unless the install runs with --nocache.
"""

import argparse
import json
import re
import urllib.request
from collections import defaultdict
from pathlib import Path

CHANNEL = "https://aka.ms/vs/{major}/stable/channel"
PRODUCT = "Microsoft.VisualStudio.Product.BuildTools"
WORKLOAD = "Microsoft.VisualStudio.Workload.VCTools"
TOOLCHAIN_CS = Path(__file__).resolve().parent.parent / "launcher" / "Toolchain.cs"
ARCH_OK = ("x64", "neutral")


def launcher_components():
    """The component ids in Toolchain.cs's Components array."""
    text = TOOLCHAIN_CS.read_text(encoding="utf-8")
    block = re.search(r"string\[\] Components\s*=\s*\[(.*?)\];", text, re.S)
    if not block:
        raise SystemExit(f"No Components array in {TOOLCHAIN_CS}")
    return re.findall(r'"([^"]+)"', block.group(1))


def load_catalog(path, major):
    if path:
        return json.loads(Path(path).read_text(encoding="utf-8-sig"))
    with urllib.request.urlopen(CHANNEL.format(major=major)) as r:
        channel = json.load(r)
    manifest = next(i for i in channel["channelItems"] if i.get("type") == "Manifest")
    print(f"Catalog: {channel['info'].get('productDisplayVersion', '?')} ({channel['info']['id']})")
    with urllib.request.urlopen(manifest["payloads"][0]["url"]) as r:
        return json.loads(r.read().decode("utf-8-sig"))


class Catalog:
    def __init__(self, manifest):
        self.by_id = defaultdict(list)
        for p in manifest["packages"]:
            self.by_id[p["id"].lower()].append(p)

    def variants(self, pid):
        """The package's variants that an English x64 install would take."""
        out = []
        for p in self.by_id.get(pid.lower(), []):
            lang = p.get("language")
            if lang and lang.lower() not in ("neutral", "en-us"):
                continue
            if any(p.get(k) and p[k].lower() not in ARCH_OK for k in ("chip", "machineArch", "productArch")):
                continue
            out.append(p)
        return out

    def dependencies(self, package):
        for did, spec in (package.get("dependencies") or {}).items():
            if isinstance(spec, dict):
                if spec.get("type", "Required") in ("Optional", "Recommended"):
                    continue
                if spec.get("when") and PRODUCT not in spec["when"]:
                    continue
                if any(spec.get(k) and spec[k].lower() not in ARCH_OK for k in ("chip", "machineArch")):
                    continue
                did = spec.get("id", did)
            yield did

    def closure(self, roots):
        seen, stack = set(), list(roots)
        while stack:
            pid = stack.pop()
            if pid.lower() in seen:
                continue
            seen.add(pid.lower())
            for p in self.variants(pid):
                stack.extend(self.dependencies(p))
        return seen

    def size(self, ids):
        install = download = 0
        for pid in ids:
            for p in self.variants(pid):
                install += sum((p.get("installSizes") or {}).values())
                download += sum(x.get("size", 0) for x in p.get("payloads") or [])
        return install, download


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--catalog", help="a downloaded VisualStudio.vsman")
    ap.add_argument("--major", type=int, default=18, help="Visual Studio major version (18 = 2026)")
    ap.add_argument("--add", action="append", default=[], help="another component or workload to compare")
    ap.add_argument("--top", type=int, default=12, help="how many of the largest packages to list")
    args = ap.parse_args()

    cat = Catalog(load_catalog(args.catalog, args.major))
    components = launcher_components()
    lean = cat.closure([PRODUCT, *components])
    sets = [("launcher's components", lean),
            ("the same + C++ workload", cat.closure([PRODUCT, WORKLOAD, *components]))]
    sets += [(f"the same + {a}", cat.closure([PRODUCT, *components, a])) for a in args.add]

    for name, ids in sets:
        inst, dl = cat.size(ids)
        print(f"{name:40s} {len(ids):4d} packages  {inst / 1e9:5.2f} GB installed  {dl / 1e9:5.2f} GB download")

    print(f"\nLargest packages in the launcher's set:")
    rows = sorted(((cat.size([k]), k) for k in lean), reverse=True)[: args.top]
    for (inst, dl), k in rows:
        print(f"  {inst / 1e6:7.0f} MB installed  {dl / 1e6:6.0f} MB download  {k}")


if __name__ == "__main__":
    main()
