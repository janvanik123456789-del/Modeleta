// SPDX-License-Identifier: MIT
//
// Which solids a STEP product owns (app/NgStepNames.hpp), over the structure of SESTAVA.stp. Runs as
// ctest `step.names`.

#include "NgStepNames.hpp"

#include <cstdio>

int main() {
    const QString text = QStringLiteral(
        "ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\n"
        "#5=PRODUCT('SESTAVA','','',(#2)) ;\n"
        "#26=PRODUCT('Kvadr_s_dirou','','',(#2)) ;\n"
        "#291=PRODUCT('Valec','','',(#2)) ;\n"
        "#750=PRODUCT('Koule','','',(#2)) ;\n"
        "#6=PRODUCT_DEFINITION_FORMATION_WITH_SPECIFIED_SOURCE('',' ',#5,.NOT_KNOWN.) ;\n"
        "#27=PRODUCT_DEFINITION_FORMATION_WITH_SPECIFIED_SOURCE('',' ',#26,.NOT_KNOWN.) ;\n"
        "#292=PRODUCT_DEFINITION_FORMATION_WITH_SPECIFIED_SOURCE('',' ',#291,.NOT_KNOWN.) ;\n"
        "#751=PRODUCT_DEFINITION_FORMATION_WITH_SPECIFIED_SOURCE('',' ',#750,.NOT_KNOWN.) ;\n"
        "#13=PRODUCT_DEFINITION('',' ',#6,#3) ;\n"
        "#28=PRODUCT_DEFINITION('',' ',#27,#3) ;\n"
        "#293=PRODUCT_DEFINITION('',' ',#292,#3) ;\n"
        "#752=PRODUCT_DEFINITION('',' ',#751,#3) ;\n"
        "#16=PRODUCT_DEFINITION_SHAPE(' ',' ',#13) ;\n"
        "#29=PRODUCT_DEFINITION_SHAPE(' ',' ',#28) ;\n"
        "#294=PRODUCT_DEFINITION_SHAPE(' ',' ',#293) ;\n"
        "#753=PRODUCT_DEFINITION_SHAPE(' ',' ',#752) ;\n"
        "#15=SHAPE_REPRESENTATION(' ',(#271),#21) ;\n"
        "#24=SHAPE_REPRESENTATION(' ',(#272),#23) ;\n"
        "#289=SHAPE_REPRESENTATION(' ',(#739),#288) ;\n"
        "#748=SHAPE_REPRESENTATION(' ',(#846),#747) ;\n"
        "#30=MANIFOLD_SOLID_BREP('Kvadr',#39) ;\n"
        "#295=MANIFOLD_SOLID_BREP('Valec_1',#297) ;\n"
        "#393=MANIFOLD_SOLID_BREP('Valec_2',#395) ;\n"
        "#754=MANIFOLD_SOLID_BREP('Koule_R40',#756) ;\n"
        "#258=ADVANCED_BREP_SHAPE_REPRESENTATION('NONE',(#30),#23) ;\n"
        "#391=ADVANCED_BREP_SHAPE_REPRESENTATION('NONE',(#295,#393),#288) ;\n"
        "#832=ADVANCED_BREP_SHAPE_REPRESENTATION('NONE',(#754),#747) ;\n"
        "#259=SHAPE_REPRESENTATION_RELATIONSHIP(' ',' ',#24,#258) ;\n"
        "#392=SHAPE_REPRESENTATION_RELATIONSHIP(' ',' ',#289,#391) ;\n"
        "#833=SHAPE_REPRESENTATION_RELATIONSHIP(' ',' ',#748,#832) ;\n"
        "#14=SHAPE_DEFINITION_REPRESENTATION(#16,#15) ;\n"
        "#25=SHAPE_DEFINITION_REPRESENTATION(#29,#24) ;\n"
        "#290=SHAPE_DEFINITION_REPRESENTATION(#294,#289) ;\n"
        "#749=SHAPE_DEFINITION_REPRESENTATION(#753,#748) ;\n"
        "ENDSEC;\nEND-ISO-10303-21;\n");
    const QHash<QString, QStringList> names = cadcat::step_solid_names_of(text);
    int failures = 0;
    const auto expect = [&failures](bool value, const char *what) {
        if (!value) {
            std::printf("FAIL %s\n", what);
            ++failures;
        }
    };
    expect(names.value(QStringLiteral("Kvadr_s_dirou")) == QStringList{QStringLiteral("Kvadr")},
           "a part of one solid carries the solid's name, not the part's");
    expect(names.value(QStringLiteral("Valec")) == (QStringList{QStringLiteral("Valec_1"), QStringLiteral("Valec_2")}),
           "a part of two solids lists both, in the order written");
    expect(names.value(QStringLiteral("Koule")) == QStringList{QStringLiteral("Koule_R40")},
           "Koule's solid is Koule_R40");
    expect(!names.contains(QStringLiteral("SESTAVA")), "an assembly owns no solid");
    if (failures == 0) {
        std::printf("step.names: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
