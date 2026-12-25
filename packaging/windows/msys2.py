#!/usr/bin/env python3
"""Windows libraries for the cross build (packaging/windows/Dockerfile): MSYS2's clang64 packages of what OpenRave links
(Qt, libmpv, FFmpeg), with everything they depend on, unpacked into a folder. They're built with clang, libc++ and the
UCRT, as llvm-mingw builds, so they link with it.

    python3 msys2.py <folder> <package>...     e.g. msys2.py /sysroot qt6-base qt6-declarative qt6-svg mpv ffmpeg

Unpacks into <folder>/clang64 and writes the Qt version to <folder>/qt-version (the host Qt must match it). Needs curl
and bsdtar. Standard library only.
"""
import os
import re
import subprocess
import sys
import tempfile

REPO = "https://repo.msys2.org/mingw/clang64/"
PREFIX = "mingw-w64-clang-x86_64-"


def read_db(path):
    """Every package in the repository's index: name -> {version, filename, depends, provides}."""
    work = tempfile.mkdtemp()
    subprocess.run(["bsdtar", "-xf", path, "-C", work], check=True)
    packages = {}
    for entry in os.listdir(work):
        fields, key = {}, None
        for line in open(os.path.join(work, entry, "desc"), encoding="utf-8"):
            line = line.strip()
            if line.startswith("%") and line.endswith("%"):
                key = line.strip("%")
                fields[key] = []
            elif line and key:
                fields[key].append(line)
        name = fields["NAME"][0]
        packages[name] = {"version": fields["VERSION"][0], "filename": fields["FILENAME"][0],
                          "depends": [bare(d) for d in fields.get("DEPENDS", [])],
                          "provides": [bare(p) for p in fields.get("PROVIDES", [])]}
    return packages


def bare(dependency):
    """A dependency's package name, without its version condition ("zlib>=1.3" -> "zlib")."""
    return re.split(r"[<>=]", dependency, maxsplit=1)[0]


def resolve(packages, wanted):
    """The wanted packages and all they depend on, by name."""
    provided = {p: name for name, info in packages.items() for p in info["provides"]}
    out, todo = [], [PREFIX + w for w in wanted]
    while todo:
        name = todo.pop()
        name = name if name in packages else provided.get(name, name)
        if name in out or not name.startswith(PREFIX):  # not prefixed: MSYS2's own shell tools, not Windows libraries
            continue
        if name not in packages:
            sys.exit("msys2.py: no package %s" % name)
        out.append(name)
        todo += packages[name]["depends"]
    return out


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    folder, wanted = sys.argv[1], sys.argv[2:]
    os.makedirs(folder, exist_ok=True)
    db = os.path.join(folder, "clang64.db")
    subprocess.run(["curl", "-fsSLo", db, REPO + "clang64.db"], check=True)
    packages = read_db(db)
    names = resolve(packages, wanted)
    print("%d packages" % len(names), flush=True)
    for name in sorted(names):
        archive = os.path.join(folder, packages[name]["filename"])
        subprocess.run(["curl", "-fsSLo", archive, REPO + packages[name]["filename"]], check=True)
        subprocess.run(["bsdtar", "-xf", archive, "-C", folder, "--exclude", ".*"], check=True)
        os.remove(archive)
    os.remove(db)
    with open(os.path.join(folder, "qt-version"), "w") as f:
        f.write(packages[PREFIX + "qt6-base"]["version"].split("-")[0])


if __name__ == "__main__":
    main()
