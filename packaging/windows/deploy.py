#!/usr/bin/env python3
"""Puts what openrave.exe needs beside it, for the Windows cross build (packaging/windows/Dockerfile): Qt's plugins and
the QML modules the app imports, then every DLL any of them loads that the sysroot has (Qt, libmpv, FFmpeg, libc++...),
found by reading their import tables. System DLLs (KERNEL32, USER32...) aren't in the sysroot, so they're left out.

    python3 deploy.py <folder with openrave.exe> <sysroot>/clang64

Needs llvm-objdump (llvm-mingw has it). Standard library only.
"""
import os
import re
import shutil
import subprocess
import sys

# Qt's plugins the app uses: windows, images and icons (SVG), library.db (SQLite), HTTPS, and network changes.
PLUGINS = {"platforms": ["qwindows.dll"], "imageformats": ["qsvg.dll", "qjpeg.dll", "qgif.dll", "qico.dll"],
           "iconengines": ["qsvgicon.dll"], "sqldrivers": ["qsqlite.dll"], "tls": None, "networkinformation": None}
# The QML modules the app imports (src/qml), and what they import in turn (Dialogs uses the folder list model).
QML = ["QtQuick", "QtQml", "QtCore", "Qt/labs/folderlistmodel"]


def imports(path):
    """The DLL names a Windows binary loads."""
    out = subprocess.run(["llvm-objdump", "-p", path], capture_output=True, text=True).stdout
    return re.findall(r"DLL Name: (\S+)", out)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    app, root = sys.argv[1], sys.argv[2]
    qt = os.path.join(root, "share", "qt6")
    for folder, names in PLUGINS.items():
        source = os.path.join(qt, "plugins", folder)
        os.makedirs(os.path.join(app, "plugins", folder), exist_ok=True)
        for name in names or os.listdir(source):
            shutil.copy2(os.path.join(source, name), os.path.join(app, "plugins", folder, name))
    for module in QML:
        shutil.copytree(os.path.join(qt, "qml", module), os.path.join(app, "qml", module), dirs_exist_ok=True)
    with open(os.path.join(app, "qt.conf"), "w") as f:
        f.write("[Paths]\nPrefix = .\nPlugins = plugins\nQmlImports = qml\n")

    available = {n.lower(): n for n in os.listdir(os.path.join(root, "bin")) if n.lower().endswith(".dll")}
    todo = [os.path.join(d, n) for d, _, files in os.walk(app) for n in files if n.lower().endswith((".exe", ".dll"))]
    copied = set()
    while todo:
        for name in imports(todo.pop()):
            key = name.lower()
            if key in available and key not in copied:
                copied.add(key)
                target = os.path.join(app, available[key])
                shutil.copy2(os.path.join(root, "bin", available[key]), target)
                todo.append(target)
    print("deploy.py: %d DLLs" % len(copied))
    if "qt6core.dll" not in copied or "libmpv-2.dll" not in copied:
        sys.exit("deploy.py: Qt or libmpv is missing: is %s the clang64 sysroot?" % root)


if __name__ == "__main__":
    main()
