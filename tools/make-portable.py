"""Builds the portable Modeleta: a folder and a zip that run on a machine with nothing installed.

    python tools\\make-portable.py [--build build\\release] [--name Modeleta-0.3.0-portable-2026-12-28]

Takes modeleta.exe (and modeleta-mcp.exe) from the release build, lets windeployqt add Qt and its plugins, then follows
the imports of every program and library to the OpenCASCADE tree and to the Visual C++ runtime, so that only what is
needed goes in. Adds the fonts of the drawings, the licences and a short note.
"""
import argparse
import datetime
import glob
import os
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
QT = os.environ.get("MODELETA_QT", r"C:\dev\Qt\6.12.0\msvc2022_64")
OCCT = os.environ.get("MODELETA_VCPKG_INSTALLED", os.path.join(os.path.dirname(ROOT), "OCCT-094", "installed", "x64-windows"))
CRT = sorted(glob.glob(r"C:\Program Files*\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT"))
PROGRAMS = ("modeleta.exe", "modeleta-mcp.exe")
FONTS = ("liberation", "droid-sans", "noto", "roboto", "plex", "stix")

README = """Modeleta {version} - přenosná verze ({day})

Rozbalte složku kamkoli a spusťte modeleta.exe. Neinstaluje se, nic nezapisuje do systému kromě vlastních nastavení
a záznamů v profilu uživatele.

Potřebuje 64bitové Windows 10 nebo 11 a grafickou kartu s OpenGL.

Licence: soubor LICENSE, licence použitých knihoven ve složce licenses.
Zdrojové kódy: https://github.com/janvanik123456789-del/Modeleta
"""


def imports(path):
    """The names of the libraries a program or a library loads (its import and delay import tables)."""
    with open(path, "rb") as f:
        data = f.read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    sections = struct.unpack_from("<H", data, pe + 6)[0]
    optional = struct.unpack_from("<H", data, pe + 20)[0]
    head = pe + 24
    table = head + (112 if struct.unpack_from("<H", data, head)[0] == 0x20B else 96)
    places = []
    for i in range(sections):
        o = head + optional + 40 * i
        size, address, raw_size, raw = struct.unpack_from("<IIII", data, o + 8)
        places.append((address, max(size, raw_size), raw))

    def offset(rva):
        for address, size, raw in places:
            if address <= rva < address + size:
                return raw + rva - address
        return None

    def name(rva):
        at = offset(rva)
        return data[at:data.index(b"\0", at)].decode("ascii", "replace")

    found = []
    for directory, step, field in ((1, 20, 12), (13, 32, 4)):
        rva = struct.unpack_from("<I", data, table + 8 * directory)[0]
        at = offset(rva) if rva else None
        while at is not None:
            value = struct.unpack_from("<I", data, at + field)[0]
            if not value:
                break
            found.append(name(value))
            at += step
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", default=os.path.join("build", "release"))
    parser.add_argument("--name")
    args = parser.parse_args()
    build = os.path.join(ROOT, args.build)
    day = datetime.date.today().isoformat()
    with open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8") as f:
        import re
        version = re.search(r"project\([^)]*?VERSION\s+([\d.]+)", f.read(), re.S).group(1)
    name = args.name or "Modeleta-%s-portable-%s" % (version, day)
    out = os.path.join(os.path.dirname(ROOT), "Portable", name)
    if os.path.exists(out):
        print("already there:", out)
        return 1
    missing = [p for p in PROGRAMS if not os.path.exists(os.path.join(build, p))]
    if missing or not CRT:
        print("missing:", missing or "the Visual C++ runtime folder")
        return 1
    os.makedirs(out)
    for program in PROGRAMS:
        shutil.copy2(os.path.join(build, program), out)
    subprocess.run([os.path.join(QT, "bin", "windeployqt.exe"), "--release", "--no-compiler-runtime",
                    "--no-system-d3d-compiler", "--no-translations", os.path.join(out, "modeleta.exe")],
                   check=False, stdout=subprocess.DEVNULL)

    # the program loads Qt's texts as qtbase_<language>, which windeployqt merges under another name
    texts = os.path.join(out, "translations")
    shutil.rmtree(texts, ignore_errors=True)
    os.makedirs(texts)
    shutil.copy2(os.path.join(QT, "translations", "qtbase_cs.qm"), texts)

    # what the programs and plugins import, followed to the end
    sources = [os.path.join(OCCT, "bin"), os.path.join(QT, "bin"), CRT[-1], build]
    have = {f.lower() for f in os.listdir(out)}
    queue = [os.path.join(d, f) for d, _, fs in os.walk(out) for f in fs if f.lower().endswith((".exe", ".dll"))]
    unresolved = set()
    system = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32")
    while queue:
        for wanted in imports(queue.pop()):
            low = wanted.lower()
            if low in have or low.startswith(("api-ms-", "ext-ms-")):
                continue
            source = next((os.path.join(d, wanted) for d in sources if os.path.exists(os.path.join(d, wanted))), None)
            if source is None:
                if not os.path.exists(os.path.join(system, wanted)):
                    unresolved.add(wanted)
                continue
            have.add(low)
            queue.append(shutil.copy2(source, out))
    if unresolved:
        print("not found anywhere:", sorted(unresolved))
        return 1

    fonts = os.path.join(out, "fonts")
    os.makedirs(fonts, exist_ok=True)
    licences = os.path.join(out, "licenses")
    os.makedirs(licences, exist_ok=True)
    for folder in FONTS:
        source = os.path.join(ROOT, "third_party", "fonts", folder)
        for item in os.listdir(source):
            path = os.path.join(source, item)
            if item.lower().endswith(".ttf"):
                shutil.copy2(path, fonts)
            elif os.path.isfile(path):
                shutil.copy2(path, os.path.join(licences, "font-%s-%s" % (folder, item)))
    for notice in glob.glob(os.path.join(OCCT, "share", "*", "copyright")):
        shutil.copy2(notice, os.path.join(licences, os.path.basename(os.path.dirname(notice)) + ".txt"))
    shutil.copy2(os.path.join(ROOT, "LICENSE"), out)
    guide = os.path.join(ROOT, "docs", "NAVOD-%s.md" % version.rsplit(".", 1)[0])
    if os.path.exists(guide):
        with open(guide, encoding="utf-8") as source, open(os.path.join(out, "NAVOD.txt"), "w", encoding="utf-8-sig", newline="\r\n") as copy:
            copy.write(source.read())
    with open(os.path.join(out, "README.txt"), "w", encoding="utf-8-sig", newline="\r\n") as f:
        f.write(README.format(version=version, day=day))

    shutil.make_archive(out, "zip", os.path.dirname(out), name)
    size = sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(out) for f in fs)
    print("made %s (%d MB) and %s.zip (%d MB)" % (out, size >> 20, name, os.path.getsize(out + ".zip") >> 20))
    return 0


sys.exit(main())
