#!/usr/bin/env python3
"""Writes THIRD_PARTY_LICENSES.md: what the container image ships besides the player's own code.

    docker build -f docker/Dockerfile -t mxl-test-player .
    python3 tools/third_party_licenses.py mxl-test-player

The parts built into the player come from CMakeLists.txt, web/package-lock.json and the sources here;
the Ubuntu packages, with their licences, from the image. Run it for a release, or when a part changes.
"""

import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOC = "/usr/share/doc/mxl-test-player"
# Licence and source of what CMakeLists.txt fetches (FetchContent name: licence, page, note).
FETCHED = {
    "mxl_src": ("MXL", "Apache-2.0", "https://github.com/dmf-mxl/mxl"),
    "fmt": ("fmt", "MIT", "https://github.com/fmtlib/fmt"),
    "spdlog": ("spdlog", "MIT", "https://github.com/gabime/spdlog"),
    "stduuid": ("stduuid (with the GSL headers, MIT)", "MIT", "https://github.com/mariusbancila/stduuid"),
    "picojson": ("picojson", "BSD-2-Clause", "https://github.com/kazuho/picojson"),
}
# One block per package: "@name version source homepage", then its licence names.
PACKAGES = r"""
dpkg-query -W -f '${binary:Package} ${Version} ${source:Package} ${Homepage}\n' | while read -r name rest; do
  echo "@$name $rest"
  file="/usr/share/doc/${name%%:*}/copyright"
  if grep -q '^License:' "$file"; then sed -n 's/^License: *//p' "$file"
  else grep -o 'common-licenses/[A-Za-z0-9.-]*' "$file" | sed 's#.*/##; s#\.$##'; fi
done
"""


def built_in():
    cmake = (ROOT / "CMakeLists.txt").read_text()
    mxl = re.search(r"set\(MXL_TAG (\w+)\)", cmake).group(1)
    rows = []
    for name, body in re.findall(r"FetchContent_Declare\((\w+)(.*?)\n    \)", cmake, re.S):
        title, licence, page = FETCHED[name]  # a new part needs its line above
        version = re.search(r"GIT_TAG (\S+)|/v?([\d.]+)\.tar\.gz", body)
        version = (version.group(1) or version.group(2)).replace("${MXL_TAG}", mxl[:12])
        rows.append((title, version, licence, page))
    stb = re.search(r"stb_image_write - v([\d.]+)", (ROOT / "third_party/stb/stb_image_write.h").read_text()).group(1)
    rows.append(("stb_image_write", stb, "MIT or public domain", "https://github.com/nothings/stb"))
    packages = json.loads((ROOT / "web/package-lock.json").read_text())["packages"]
    for name in ("vue", "@vue/runtime-dom", "@vue/runtime-core", "@vue/reactivity", "@vue/shared"):
        p = packages[f"node_modules/{name}"]
        rows.append((f"{name} (web UI)", p["version"], p.get("license", "?"), "https://github.com/vuejs/core"))
    rows.append(("DejaVu fonts", "2.37", "Bitstream Vera, changes in the public domain", "https://dejavu-fonts.github.io/"))
    return rows


def ubuntu(image):
    out = subprocess.run(["docker", "run", "--rm", "--entrypoint", "sh", image, "-c", PACKAGES], check=True, capture_output=True, text=True).stdout
    sources = {}
    for block in out.split("@")[1:]:
        head, *licences = block.strip().splitlines()
        name, version, source, *page = head.split()
        entry = sources.setdefault(source, {"names": [], "version": version, "page": page[0] if page else "", "licences": set()})
        entry["names"].append(name.split(":")[0])
        entry["licences"].update(licences)
    return sources


def table(head, rows):
    lines = ["| " + " | ".join(head) + " |", "|" + " --- |" * len(head)]
    return "\n".join(lines + ["| " + " | ".join(str(c).replace("|", "\\|") for c in row) + " |" for row in rows])


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    rows = [
        (", ".join(sorted(e["names"])), e["version"], ", ".join(sorted(e["licences"])) or "see its text", e["page"] or f"https://launchpad.net/ubuntu/+source/{source}")
        for source, e in sorted(ubuntu(sys.argv[1]).items())
    ]
    # nlohmann-json is a build package: its headers are in the player, the package is not in the image.
    json_row = ("nlohmann-json", "3.11.3 (Ubuntu 24.04)", "MIT", "https://github.com/nlohmann/json")
    (ROOT / "THIRD_PARTY_LICENSES.md").write_text(f"""# Third-party licences

Written by `tools/third_party_licenses.py`; do not edit by hand.

The sources of mxl-test-player are MIT (`LICENSE`). The container image also ships the parts below under their own licences. FFmpeg in Ubuntu is built with **GPL** parts (x264, x265 and others) and has the licence GPL-2.0-or-later. The player in the image is linked with its libraries and with MXL (Apache-2.0, which goes together with version 3 of the GPL, not with version 2). So **the player binary in the image, as a whole, is distributed under the GPL, version 3**. This does not change the licence of the player's own sources. The sources of the Ubuntu packages are at https://launchpad.net/ubuntu.

In the image, `{DOC}/` has this file, the licence texts of the parts built into the player (`licenses/`) and the exact package versions of that image (`packages.txt`). The texts of the Ubuntu packages are in `/usr/share/doc/<package>/copyright` and `/usr/share/common-licenses/`.

## Built into the player

{table(("Name", "Version", "Licence", "Source"), built_in() + [json_row])}

## Ubuntu 24.04 packages in the image

A package lists every licence of its source, also of files that are not in the image. The versions are those of the day this file was written; an image built later can have newer ones.

{table(("Packages", "Version", "Licences", "Source"), rows)}
""")


if __name__ == "__main__":
    main()
