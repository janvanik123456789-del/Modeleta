// SPDX-License-Identifier: MIT
#pragma once

// C++ half of core/ffi/src/kernel/hole_faces.rs.

#include "bridge/shape.hpp"
#include "mitcad/geometry/shape.hpp"
#include "rust/cxx.h"

namespace mitcad::bridge {

// Shared with Rust; defined in the generated mitcad_bridge/kernel/hole_faces.h.
struct HoleFaceNames;

// geometry::hole_faces by the faces' first names.
HoleFaceNames hole_faces(const geometry::Shape& shape, rust::Str seed, const rust::Vec<rust::String>& stop);

} // namespace mitcad::bridge
