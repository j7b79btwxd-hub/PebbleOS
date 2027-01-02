# SPDX-FileCopyrightText: 2027 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

import os
import subprocess
import sys

import pytest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import gitinfo


@pytest.fixture
def version_file(tmp_path, monkeypatch):
    path = tmp_path / "VERSION.txt"
    monkeypatch.setattr(gitinfo, "VERSION_FILE", str(path))
    return path


def test_version_file(version_file):
    version_file.write_text("v104.48.0-exp12\n")
    revision = gitinfo.get_git_revision()
    assert revision["TAG"] == "v104.48.0-exp12"
    assert revision["MAJOR_MINOR_PATCH_STRING"] == "104.48.0"
    assert revision["PATCH_VERBOSE_STRING"] == "0-exp12"


def test_invalid_version_file(version_file):
    version_file.write_text("4.48.0\n")
    with pytest.raises(ValueError):
        gitinfo.get_git_revision()


def test_no_version_file_or_tag(version_file, monkeypatch):
    def git(*args):
        if args[0] == "describe":
            raise subprocess.CalledProcessError(128, "git")
        return "1\nabcdef0"

    monkeypatch.setattr(gitinfo, "_git", git)
    assert gitinfo.get_git_revision()["TAG"] == "v9.9.9-dev"
