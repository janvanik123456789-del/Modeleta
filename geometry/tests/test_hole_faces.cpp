// SPDX-License-Identifier: MIT
// The faces of a hole grown from one of them (Modeleta, Remove Face): the
// whole hole is taken, the mouth and the outside never.

#include <algorithm>
#include <string>
#include <vector>

#include "check.hpp"
#include "mitcad/geometry/boolean.hpp"
#include "mitcad/geometry/primitive.hpp"
#include "mitcad/geometry/shape.hpp"
#include "mitcad/geometry/tool.hpp"
#include "mitcad/geometry/faceops.hpp"
#include "mitcad/geometry/hole_faces.hpp"

namespace test {
namespace {

using namespace mitcad::geometry;

ShapePtr cylinder_at(const std::string& feature, double x, double y, double z, double radius, double height) {
  PrimitiveSpec spec;
  spec.feature = feature;
  spec.frame.origin = gp_Pnt(x, y, z);
  spec.kind = PrimitiveKind::Cylinder;
  spec.a = radius;
  spec.c = height;
  return primitive(spec);
}

ShapePtr less(const Shape& target, const Shape& tool) {
  const BooleanResult result = boolean(BooleanOp::Cut, {&target}, tool);
  CHECK(result.pieces.size() == 1);
  return result.pieces.front().shape;
}

// The faces of the hole from each of its faces are all of them.
void check_hole(const Shape& body, const std::string& feature, std::size_t count) {
  std::vector<int> own;
  for (int f = 0; f < body.face_count(); ++f) {
    const NameList& names = body.face_names(f);
    if (!names.empty() && names.front().rfind(feature + ":", 0) == 0) {
      own.push_back(f);
    }
  }
  CHECK(own.size() == count);
  for (const int seed : own) {
    const HoleFaces found = hole_faces(body, seed, {});
    CHECK(found.faces == own);
  }
}

// A round disc of radius 30 with a counterbored through hole in its axis:
// bore 5, counterbore 10 deep 4. Neither the flat ends nor the rim go along.
void test_counterbore_in_a_disc() {
  ShapePtr body = cylinder_at("F1", 0, 0, 0, 30, 10);
  body = less(*body, *cylinder_at("F2", 0, 0, -1, 5, 12));
  body = less(*body, *cylinder_at("F2b", 0, 0, 6, 10, 6));
  std::vector<int> walls;
  int bore = -1;
  for (int f = 0; f < body->face_count(); ++f) {
    const NameList& names = body->face_names(f);
    if (!names.empty() && names.front().rfind("F2", 0) == 0) {
      walls.push_back(f);
      if (names.front().rfind("F2:", 0) == 0) {
        bore = f;
      }
    }
  }
  CHECK(walls.size() == 3);   // the bore, the step and the counterbore
  CHECK(bore >= 0);
  const HoleFaces found = hole_faces(*body, bore, {});
  CHECK(found.faces == walls);
  CHECK(found.into.size() == 2);   // the two flat ends
  // A face named to close into is never taken.
  const HoleFaces stopped = hole_faces(*body, bore, {walls.back()});
  CHECK(std::find(stopped.faces.begin(), stopped.faces.end(), walls.back()) == stopped.faces.end());
}

// The disc's rim is no hole: it stands alone.
void test_the_outside_stands_alone() {
  ShapePtr body = cylinder_at("F1", 0, 0, 0, 30, 10);
  body = less(*body, *cylinder_at("F2", 0, 0, -1, 5, 12));
  for (int f = 0; f < body->face_count(); ++f) {
    const NameList& names = body->face_names(f);
    if (!names.empty() && names.front().rfind("F1:", 0) == 0) {
      CHECK(hole_faces(*body, f, {}).faces == std::vector<int>{f});
    }
  }
}

// A blind hole off the middle: its wall and its bottom.
void test_blind_hole() {
  ShapePtr body = cylinder_at("F1", 0, 0, 0, 30, 10);
  body = less(*body, *cylinder_at("F2", 12, 0, 4, 3, 8));
  check_hole(*body, "F2", 2);
}

} // namespace

void hole_faces_tests() {
  guarded("counterbore in a disc", test_counterbore_in_a_disc);
  guarded("the outside stands alone", test_the_outside_stands_alone);
  guarded("blind hole", test_blind_hole);
}

} // namespace test
