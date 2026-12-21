# The kernel contract

CADCAT's GUI (`app/`) and the model kernel (`core/`, `geometry/`) are
separated by one narrow door. The whole rule fits in this file.

## What app/ may use

1. **NgDocument** (`app/NgDocument.*`) - the only kernel door:
   * document factories and `save_design` from the generated bridge,
     `mitcad_bridge/lib.h` (corrosion/cxxbridge over the Rust crates);
   * `command(json)` / `query(json)` on the document - the JSON language
     of the kernel's `core/model-api/src/commands.md`. Kernel errors
     arrive as `cadcat::KernelError`.
2. **The 3D view exception** (P0b): the display meshes
   (`mitcad/io/mesh.hpp`) and OCCT itself (`V3d_View`, AIS). The view
   shows what the kernel meshes; it never models.

## What app/ must never do

* link, include or copy anything from Mitcad's `app/` (the old GUI);
* reach into `core/` Rust crates or the kernel's C++ internals directly;
* keep model state the kernel does not know about (the specification
  tree shows the kernel's `query`, not a parallel model).

## Swapping the kernel

Replace `core/`, `geometry/`, `cmake/`, `third_party/`, `tools/testrun`
with the new version, replay the change list in `SOURCE.md`, rebuild.
Only `NgDocument.*` may need an edit - if any other file of `app/`
does, the contract broke and that is a bug to fix, not to work around.
