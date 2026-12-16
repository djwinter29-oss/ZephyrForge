#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Ji Dong

"""Normalize ZIP and tar.gz metadata without changing archived file contents."""

from copy import copy
import gzip
import os
from pathlib import Path
import sys
import tarfile
import zipfile


EPOCH = 315532800
ZIP_EPOCH = (1980, 1, 1, 0, 0, 0)


def normalize_zip(path: Path) -> None:
    temporary = path.with_name(path.name + ".normalized")
    with zipfile.ZipFile(path) as source, zipfile.ZipFile(
        temporary, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9
    ) as target:
        for original in sorted(source.infolist(), key=lambda item: item.filename):
            entry = zipfile.ZipInfo(original.filename, ZIP_EPOCH)
            entry.create_system = 3
            entry.external_attr = original.external_attr
            with source.open(original) as contents:
                target.writestr(
                    entry,
                    contents.read(),
                    compress_type=zipfile.ZIP_DEFLATED,
                    compresslevel=9,
                )
    os.replace(temporary, path)


def normalize_tar_gz(path: Path) -> None:
    temporary = path.with_name(path.name + ".normalized")
    with tarfile.open(path, "r:gz") as source:
        with temporary.open("wb") as output:
            with gzip.GzipFile(filename="", mode="wb", fileobj=output, mtime=0) as compressed:
                with tarfile.open(fileobj=compressed, mode="w", format=tarfile.PAX_FORMAT) as target:
                    for original in sorted(source.getmembers(), key=lambda item: item.name):
                        info = copy(original)
                        info.uid = info.gid = 0
                        info.uname = info.gname = ""
                        info.mtime = EPOCH
                        info.pax_headers = {}
                        if info.isfile():
                            contents = source.extractfile(original)
                            if contents is None:
                                raise ValueError(f"could not read archive member {original.name}")
                            with contents:
                                target.addfile(info, contents)
                        else:
                            target.addfile(info)
        os.replace(temporary, path)


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in {"zip", "tar.gz"}:
        raise SystemExit("Usage: normalize-archive.py zip|tar.gz ARCHIVE")
    archive = Path(sys.argv[2])
    if sys.argv[1] == "zip":
        normalize_zip(archive)
    else:
        normalize_tar_gz(archive)
