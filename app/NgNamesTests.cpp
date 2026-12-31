// SPDX-License-Identifier: MIT
//
// The short display forms of persistent names (NgNames.hpp). Runs as ctest `names.short`.

#include "NgNames.hpp"

#include <cstdio>

namespace {

int failures = 0;

void expect(const char *name, const char *want) {
    const QString got = cadcat::short_name(QString::fromUtf8(name));
    if (got != QString::fromUtf8(want)) {
        std::printf("FAIL %s\n  want %s\n  got  %s\n", name, want, got.toUtf8().constData());
        ++failures;
    }
}

} // namespace

int main() {
    expect("V{F1:bottom|F1:side0|F1:side1}", "F1:bottom & F1:side0 & F1:side1");
    expect("E{F2:end(r{c2[c5,c3],c3[c2,c4]})|F2:side(c5[c4,c2])}", "F2:end & F2:side(c5)");
    expect("E{F1:bottom|F1:side0}#2", "F1:bottom & F1:side0 #2");
    expect("V{F17:inst1(F2:side(c5[c4,c2]))|F17:inst1(F4:end(r{c1[c4+b{E{F2:end(r{c2[c5,c3]})|F2:side(c5[c4,c2])}},c2]}))|F2:top}",
           "F17:inst1(F2:side(c5)) & F17:inst1(F4:end) & F2:top");
    expect("F4:hole0.wall", "F4:hole0.wall");
    expect("F2:side(c2[c5,c3])", "F2:side(c2)");
    expect("", "");
    expect("V{F1:import(26)|F1:import(29)|F1:import(27)}", "F1:26 & F1:29 & F1:27");
    expect("F1:import(26)", "F1:26");
    {
        const QString got = cadcat::short_text(QStringLiteral("a vertex V{F1:bottom|F1:side0(c1[c2,c3])|F1:top} is gone, E{F1:a|F1:b}#2 too; DEV{x}"));
        const QString want = QStringLiteral("a vertex F1:bottom & F1:side0(c1) & F1:top is gone, F1:a & F1:b #2 too; DEV{x}");
        if (got != want) {
            std::printf("FAIL short_text: %s\n", got.toUtf8().constData());
            ++failures;
        }
    }
    if (failures == 0) {
        std::printf("names: all passed\n");
    }
    return failures == 0 ? 0 : 1;
}
