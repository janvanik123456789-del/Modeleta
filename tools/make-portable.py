"""Builds a portable CADCAT (a folder and a zip) from build\\dev, with the file list of an earlier portable folder.

    python tools\\make-portable.py <earlier portable folder> <new name> [--list]

The earlier folder says which files belong in (the exe, the Qt and OpenCASCADE DLLs, the sample parts, README.txt,
LICENSE); each is taken fresh from build\\dev when it is there, else from the earlier folder. SOURCE.md is taken from
the project. --list only prints what would be done. Run build-cadcat.ps1 first: this takes what is built.
"""
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))            # ...\CADCAT
PORTABLE = os.path.join(os.path.dirname(ROOT), "Portable")
BUILD = os.path.join(ROOT, "build", "dev")


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    old = argv[0] if os.path.isabs(argv[0]) else os.path.join(PORTABLE, argv[0])
    name = argv[1]
    new = os.path.join(PORTABLE, name)
    files = sorted(os.path.relpath(os.path.join(d, x), old) for d, _, fs in os.walk(old) for x in fs)
    # Modeleta's program file: an earlier CADCAT portable's cadcat.exe is taken from the build as modeleta.exe.
    files = sorted({"modeleta.exe" if f.lower() == "cadcat.exe" else f for f in files})
    missing = [f for f in files if not os.path.exists(os.path.join(BUILD, f)) and not os.path.exists(os.path.join(old, f))]
    built_dlls = {x.lower() for x in os.listdir(BUILD) if x.lower().endswith(".dll")}
    new_dlls = sorted(built_dlls - {f.lower() for f in files})
    print("%d files from %s; DLLs in the build that the earlier portable lacks: %s" % (len(files), old, new_dlls or "none"))
    if "--list" in argv or missing:
        print("missing:", missing or "none")
        return 0 if not missing else 1
    if os.path.exists(new):
        print("already there:", new)
        return 1
    for f in files:
        source = os.path.join(BUILD, f)
        if not os.path.exists(source):             # the notes and the sample part are not build products
            source = os.path.join(old, f)
        target = os.path.join(new, f)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copy2(source, target)
    shutil.copy2(os.path.join(ROOT, "SOURCE.md"), os.path.join(new, "SOURCE.md"))
    shutil.make_archive(new, "zip", PORTABLE, name)
    print("made %s and %s.zip (%d MB)" % (new, new, os.path.getsize(new + ".zip") // 1024 // 1024))
    print("Start it once with a clean PATH (only System32) to prove that nothing is taken from the machine.")
    return 0


sys.exit(main(sys.argv[1:]))
