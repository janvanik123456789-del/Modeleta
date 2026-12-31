# Modeleta

A parametric 3D CAD based on the [Mitcad](https://github.com/mitcad/Mitcad) project, without the Fusion 360
modelling philosophy: parts, assemblies and drawings in a Qt / OpenCASCADE desktop application (`app/`) on a
Rust / C++ modelling kernel (`core/`, `geometry/`).

**Version 0.6: curves and basic surfaces** (in progress). Open Modeleta files, import STEP, IGES, BREP, STL and designs of Fusion 360,
Inventor, FreeCAD and SolidCraft. The interface is in English and Czech.

- **Parts:** sketches with constraints and dimensions, extrude, extruded cut, revolve and revolved cut (solid or
  thin-walled), planes and axes; holes with threads, fillets, chamfers, draft, shell, rectangular and circular patterns, mirror,
  material and mass.
- **Editing imported bodies (no history):** remove faces and whole holes, move faces, thicken, split, Boolean
  operations, copy bodies between the parts of an assembly (also linked), geometry check, healing and joining of
  surfaces.
- **Curves and surfaces:** points, lines, polylines, circles, splines, helix and spiral, projection, intersection and
  boundary curves; extruded, revolved and filled surfaces, extract, join, split, trim two surfaces or curves by each
  other, and make a solid from surfaces; STEP and IGES export.
- **Assemblies:** insert parts, hold them with coincidence, contact, offset and angle constraints (faces, axes, points,
  origin planes), move them in their free directions, check interference and degrees of freedom.
- **Drawings:** a document of its own (`.mldrw`) linked to the model, views, sections, dimensions, texts, tables and
  balloons, hole callouts and thread marks, a sheet for every part of an assembly; export to PDF, SVG, DXF and DWG.
- **Analysis:** measuring, section analysis with hatched cut faces, zebra, draft, curvature, minimum radius, mass
  properties.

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
