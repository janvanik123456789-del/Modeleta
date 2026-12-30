// SPDX-License-Identifier: MIT
//
// A check of what a change of faces did to a body's volume (docs/PLAN-0.5.md): the kernel has reported success with a wrong body
// (an offset that left 11 mm3 of 1921), so the panels compare the volume with what the faces could have done and take a wrong
// result back. The bounds are wide on purpose: the neighbouring faces extend or shorten too.

#pragma once

#include <array>
#include <cmath>
#include <vector>

namespace cadcat {

struct FaceSize {
    double area = 0.0;
    bool plane = false;
    std::array<double, 3> normal{};   // of a plane, out of the material
};

enum class VolumeFault { None, NoChange, WrongWay, Implausible };

// Faces offset along their normals by `distance` (positive adds material).
inline VolumeFault offset_volume_fault(double before, double after, const std::vector<FaceSize> &faces, double distance) {
    double area = 0.0;
    for (const FaceSize &face : faces) {
        area += face.area;
    }
    const double change = after - before;
    if (std::abs(change) <= 1e-9 * std::abs(before)) {
        return VolumeFault::NoChange;
    }
    if (change * distance < 0.0) {
        return VolumeFault::WrongWay;
    }
    const double expected = area * std::abs(distance);
    if (expected > 0.0 && (std::abs(change) < 0.2 * expected || std::abs(change) > 20.0 * expected)) {
        return VolumeFault::Implausible;
    }
    return VolumeFault::None;
}

// Faces moved by `by`. A hole moved inside its body keeps the volume, so no change is no fault here; the way of the change is
// known only when every face is a plane.
inline VolumeFault move_volume_fault(double before, double after, const std::vector<FaceSize> &faces, const std::array<double, 3> &by) {
    const double length = std::hypot(by[0], by[1], by[2]);
    double swept = 0.0;
    double expected = 0.0;
    bool planes = true;
    for (const FaceSize &face : faces) {
        swept += face.area * length;
        expected += face.area * (face.normal[0] * by[0] + face.normal[1] * by[1] + face.normal[2] * by[2]);
        planes = planes && face.plane;
    }
    const double change = after - before;
    if (std::abs(change) > 5.0 * swept + 1e-6 * std::abs(before)) {
        return VolumeFault::Implausible;
    }
    if (planes && std::abs(expected) > 0.01 * swept && change * expected <= 0.0) {
        return VolumeFault::WrongWay;
    }
    return VolumeFault::None;
}

} // namespace cadcat
