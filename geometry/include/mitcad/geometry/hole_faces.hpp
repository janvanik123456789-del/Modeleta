// SPDX-License-Identifier: MIT
#pragma once

// The faces of a hole, from one of them (Modeleta, Remove Face): the walls
// round one axis with the material outside them (cylinders, cones, tori), the
// steps of a counterbore and the bottom between them. The mouth is not taken:
// a plane belongs to the hole only when everything round it is a wall of it.

#include <string>
#include <vector>

#include "mitcad/geometry/shape.hpp"

namespace mitcad::geometry {

struct HoleFaces {
  // Indices of `body.face(i)`, increasing: the faces to remove.
  std::vector<int> faces;
  // The faces round them, which extend to close the gap.
  std::vector<int> into;
};

// Grows the hole from `seed` without ever taking a face of `stop`. A seed
// that is no wall of a hole stands alone.
HoleFaces hole_faces(const Shape& body, int seed, const std::vector<int>& stop);

} // namespace mitcad::geometry
