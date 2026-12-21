# Modeleta

A parametric 3D CAD based on the [Mitcad](https://github.com/mitcad/Mitcad) project, without the Fusion 360
modelling philosophy: parts, assemblies and drawings in a Qt / OpenCASCADE desktop application (`app/`) on a
Rust / C++ modelling kernel (`core/`, `geometry/`).

**Version 0.1: viewer and drawing.** Open Modeleta files, import STEP, IGES, BREP, STL and designs of Fusion 360,
Inventor, FreeCAD and SolidCraft, measure, section, and make drawings with views, dimensions and texts, exported to
PDF, SVG, DXF and DWG. The interface is in English and Czech.

Measuring a mesh (a scan) goes by its vertices. **Ctrl** + clicks on vertices put a plane through them, a second
Ctrl group a parallel one, with the dimension between the two and a tolerance from how flat the picked points are
(Ctrl+Shift: a second plane with a direction of its own). The envelope of a part for a blank - the smallest box or
cylinder however the part lies, or the cylinder coaxial with its outer arc - is shown as a wireframe or a
see-through body and can be exported to STL.

## Build (Windows)

Needed: Visual Studio with the C++ tools, Qt 6.12 (MSVC), vcpkg, Rust (stable) and OpenCASCADE 8 built by
vcpkg with the overlay ports in `third_party/vcpkg-ports`. So far the program has been built on one machine only.

The scripts take the places from `MODELETA_QT`, `MODELETA_VCPKG` and `MODELETA_VCPKG_INSTALLED` (the installed
tree, e.g. `...\vcpkg_installed\x64-windows`).

    .\configure-cadcat.ps1
    .\build-cadcat.ps1
    .\run-cadcat.ps1

## Licence

MIT, see `LICENSE`. The kernel started as a changed copy of Mitcad (MIT). Third-party parts in `third_party/`
and `resources/icons/` keep their own licences.
