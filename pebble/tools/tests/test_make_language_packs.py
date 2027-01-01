# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

import re

import make_language_packs as packs
import polib
import pytest
from pbpack import ResourcePack

PO_PATHS = sorted(packs.LANG_DIR.glob("*.po"))


def catalog(path):
    return {e.msgid: e.msgstr for e in polib.pofile(str(path))}


def test_languages_translate_the_same_text():
    msgids = {path.stem: set(catalog(path)) for path in PO_PATHS}
    assert msgids
    assert all(ids == msgids["fr"] for ids in msgids.values())


@pytest.mark.parametrize("path", PO_PATHS, ids=lambda p: p.stem)
def test_catalog(path):
    po = polib.pofile(str(path))
    # Without a region, to go with every pack of the language
    assert po.metadata["Language"] == path.stem
    # The watch has room for 29 bytes
    assert len(po.metadata["Name"].encode()) < 30
    for msgid, msgstr in catalog(path).items():
        assert msgstr, msgid
        formats = r"%(?:%|l*[a-z])"
        assert re.findall(formats, msgstr) == re.findall(formats, msgid)


@pytest.mark.parametrize("path", PO_PATHS, ids=lambda p: p.stem)
def test_pack(path, tmp_path):
    pack_path = tmp_path / "lang.pbl"
    packs.make_pack(path, pack_path)
    with open(pack_path, "rb") as f:
        pack = ResourcePack.deserialize(f, is_system=False)
    mo_path = tmp_path / "strings.mo"
    mo_path.write_bytes(pack.contents[0])
    translated = {e.msgid: e.msgstr for e in polib.mofile(str(mo_path))}
    assert translated == catalog(path)
