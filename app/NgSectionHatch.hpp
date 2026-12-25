// SPDX-License-Identifier: MIT
#pragma once

#include <TopoDS_Shape.hxx>
#include <gp_Ax3.hxx>

namespace cadcat {

// Lines at 45 degrees across the cut faces `caps` (in `plane`), `spacing` mm apart, as Mitcad hatches its sections.
TopoDS_Shape section_hatch(const TopoDS_Shape &caps, const gp_Ax3 &plane, double spacing);

}   // namespace cadcat
