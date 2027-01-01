#!/usr/bin/env python
# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0
"""Build the supplemental language packs, see docs/reference/language-packs.md."""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

import polib

PEBBLE_TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(PEBBLE_TOOLS.parents[1] / "tools"))

from pbpack import ResourcePack

LANG_DIR = PEBBLE_TOOLS.parent / "apps/normal/lang"


def compile_catalog(po_path):
    """The watch needs the hash table that msgfmt writes, and polib does not."""
    with tempfile.TemporaryDirectory() as tmp:
        mo_path = Path(tmp) / "strings.mo"
        subprocess.check_call(
            ["msgfmt", "--check-format", "--endianness=little", "-o", mo_path, po_path]
        )
        return mo_path.read_bytes()


def make_pack(po_path, pack_path):
    # Only the resources in the firmware have the larger table of a system pack
    pack = ResourcePack(is_system=False)
    # The strings are the first resource of a language pack. The fonts are left out.
    pack.add_resource(compile_catalog(po_path))
    with open(pack_path, "wb") as f:
        pack.serialize(f)


def find_unused(po_path, pot_path):
    """Translations of text that the firmware does not have anymore."""
    used = {(e.msgctxt, e.msgid) for e in polib.pofile(str(pot_path))}
    return [
        e.msgid for e in polib.pofile(str(po_path)) if (e.msgctxt, e.msgid) not in used
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument(
        "--pot", type=Path, help="pebbleos.pot of a build, to report unused text"
    )
    args = parser.parse_args()

    args.output_dir.mkdir(parents=True, exist_ok=True)
    for po_path in sorted(LANG_DIR.glob("*.po")):
        if args.pot:
            for msgid in find_unused(po_path, args.pot):
                print(f"{po_path.name}: not in the firmware: {msgid!r}")
        pack_path = args.output_dir / f"{po_path.stem}-extra.pbl"
        make_pack(po_path, pack_path)
        print(pack_path)


if __name__ == "__main__":
    main()
