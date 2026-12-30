// SPDX-License-Identifier: MIT
#include "bridge/hole_faces.hpp"

#include <stdexcept>
#include <string>
#include <vector>

#include "mitcad/geometry/hole_faces.hpp"
#include "mitcad_bridge/kernel/hole_faces.h"

namespace mitcad::bridge {

HoleFaceNames hole_faces(const geometry::Shape& shape, rust::Str seed, const rust::Vec<rust::String>& stop) {
  const std::vector<int> seeds = shape.find_faces(std::string(seed));
  if (seeds.empty()) {
    throw std::invalid_argument("the body has no face " + std::string(seed));
  }
  std::vector<int> stopped;
  for (const rust::String& name : stop) {
    for (const int f : shape.find_faces(std::string(name))) {
      stopped.push_back(f);
    }
  }
  const geometry::HoleFaces found = geometry::hole_faces(shape, seeds.front(), stopped);
  HoleFaceNames named;
  for (const int f : found.faces) {
    if (!shape.face_names(f).empty()) {
      named.faces.push_back(rust::String(shape.face_names(f).front()));
    }
  }
  for (const int f : found.into) {
    if (!shape.face_names(f).empty()) {
      named.into.push_back(rust::String(shape.face_names(f).front()));
    }
  }
  return named;
}

} // namespace mitcad::bridge
