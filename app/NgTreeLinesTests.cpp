// SPDX-License-Identifier: MIT
//
// The unit test of the tree's connector lines (app/NgTreeLines.hpp). The case that was drawn
// wrong: an expanded branch that is not the last child (Pad.1 above Pocket.1) - the root's line
// must run on beside the branch's children. Runs as ctest `tree.lines`.

#include "NgTreeLines.hpp"

#include <cstdio>

namespace {

int failures = 0;

void expect(const QVector<int> &got, const QVector<int> &wanted, const char *what) {
    if (got != wanted) {
        std::printf("FAIL %s: got %d line(s), wanted %d\n", what, int(got.size()), int(wanted.size()));
        for (int level : got) {
            std::printf("  got level %d\n", level);
        }
        for (int level : wanted) {
            std::printf("  wanted level %d\n", level);
        }
        ++failures;
    }
}

using cadcat::guide_levels;

} // namespace

int main() {
    // Root (depth 0) is the only row of its level: its children's line ends with the last child.
    // Pad.1 (depth 1) is open and not last: the root's line (level 0) runs past its children.
    expect(guide_levels(2, {false, true}), {0}, "a child of an open branch that has a sibling below");
    // Pocket.1 is last: nothing runs on past its children.
    expect(guide_levels(2, {false, false}), {}, "a child of an open last branch");
    // First level rows have only their own parent line.
    expect(guide_levels(1, {false}), {}, "a first-level row");
    // Two levels of branches, both with siblings below: both ancestor lines run on.
    expect(guide_levels(3, {false, true, true}), {0, 1}, "two open branches with siblings");
    // Only the inner branch has a sibling below.
    expect(guide_levels(3, {false, false, true}), {1}, "only the inner branch continues");
    // A short vector (levels not seen yet) must not crash and draws nothing.
    expect(guide_levels(4, {}), {}, "no levels known");

    if (failures == 0) {
        std::printf("tree.lines: all lines hold\n");
    }
    return failures == 0 ? 0 : 1;
}
