// SPDX-License-Identifier: MIT
//
// The rows and numbers of the Properties window from the kernel's answers (app/NgPropertiesTabs.hpp).
// ctest `properties.tabs`.

#include "NgPropertiesTabs.hpp"

#include <QJsonDocument>

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;

void expect(bool value, const char *what) {
    if (!value) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

bool near(double a, double b) {
    return std::abs(a - b) < 1e-9 * (1 + std::abs(b));
}

QString value_of(const cadcat::NgPropertyTab &tab, const char *label) {
    for (const cadcat::NgPropertyRow &row : tab.rows) {
        if (row.label == QLatin1String(label)) {
            return row.value;
        }
    }
    return QStringLiteral("<missing>");
}

} // namespace

int main() {
    // The mass tab in the classic units: a steel box 30 x 20 x 10 mm.
    const QJsonObject steel = QJsonDocument::fromJson(
        R"({"area":2200,"volume":6000,"mass":0.0471,"density":7.85,"material":"steel",
            "center_of_mass":[15,10,5],"inertia":[[1.9625,0,0],[0,3.925,0],[0,0,5.1025]]})").object();
    const cadcat::NgMassData mass = cadcat::mass_data(steel);
    expect(mass.valid && near(mass.volume, 6.0), "the volume is in cm³");
    expect(near(mass.density, 7850.0), "the density is in kg/m³");
    expect(near(mass.mass, 0.0471) && near(mass.surface, 2200.0), "mass in kg, surface in mm²");
    expect(near(mass.center[0], 15) && near(mass.center[2], 5), "the center of gravity in mm");
    expect(near(mass.inertia[1][1], 3.925e-6) && near(mass.inertia[2][2], 5.1025e-6), "the inertia matrix is in kg·m²");
    expect(cadcat::quantity_text(6.0, "cm3") == QLatin1String("6cm3") && cadcat::quantity_text(0.0471, "kg") == QLatin1String("0.0471kg"),
           "a quantity as classic CAD writes it");

    const QJsonObject bare = QJsonDocument::fromJson(R"({"area":10,"volume":5,"no_material":true,"material":null})").object();
    const cadcat::NgMassData none = cadcat::mass_data(bare);
    expect(none.valid && none.mass == 0.0 && none.density == 0.0 && near(none.volume, 0.005), "no material, no mass: as in classic CAD");
    expect(!cadcat::mass_data(QJsonObject()).valid, "nothing answered, nothing shown");

    const QJsonObject design = QJsonDocument::fromJson(
        R"({"statistics":{"created":"2026-11-21T10:00:00Z","last_saved":"2026-11-21T11:00:00Z",
            "last_saved_by":"jan","last_saved_with":"MitCad 0.18.0"},"summary":{"title":"Plate","author":"Jan","subject":"","keywords":"","comments":""}})").object();
    const cadcat::NgPropertyTab fresh = cadcat::document_tab(QString(), QStringLiteral("part"), QJsonObject());
    expect(value_of(fresh, "Name").startsWith(QLatin1String("not saved yet")), "a new document has no file yet");
    expect(value_of(fresh, "Path") == QLatin1String("<missing>"), "and no path");
    const cadcat::NgPropertyTab saved = cadcat::document_tab(QStringLiteral("/nowhere/plate.mitpart"), QStringLiteral("product"), design);
    expect(value_of(saved, "Name") == QLatin1String("plate.mitpart  (Product)"), "the name carries the kind");
    expect(value_of(saved, "Saved by") == QLatin1String("jan") && value_of(saved, "Saved with") == QLatin1String("MitCad 0.18.0"),
           "what the kernel records of the saves");
    expect(value_of(saved, "Title") == QLatin1String("Plate") && value_of(saved, "Subject") == QLatin1String("<missing>"),
           "the summary shows what is filled in");
    const cadcat::NgPropertyTab feature = cadcat::feature_tab(QStringLiteral("PartBody"), true, design);
    expect(feature.editable_name && value_of(feature, "Feature Name") == QLatin1String("PartBody"), "the name comes first and can be changed");
    expect(value_of(feature, "Creation Date").contains(QLatin1String("21.11.2026")), "the creation date is the design's");
    expect(value_of(cadcat::feature_tab(QStringLiteral("x"), false, QJsonObject()), "Creation Date") == QLatin1String("-"),
           "no date known: a dash");
    expect(cadcat::size_text(500) == QLatin1String("500 B") && cadcat::size_text(2048) == QLatin1String("2.0 kB"), "sizes");

    if (failures == 0) {
        std::printf("properties.tabs: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
