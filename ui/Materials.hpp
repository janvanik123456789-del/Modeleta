// SPDX-License-Identifier: MIT
#pragma once

// Modeleta's basic materials for the mass properties: typical densities (g/cm³, orientation values - the exact density of
// a grade or a wood is on its data sheet). Names are translated (context "ui").

#include <QString>

#include <vector>

namespace modeleta {

struct BasicMaterial {
    const char *id;        // stable, for the part's material: "modeleta_<id>"
    const char *group;     // "Metals", "Plastics" ...
    const char *name;      // English; shown translated
    double density;        // g/cm³
};

const std::vector<BasicMaterial> &basic_materials();

} // namespace modeleta
