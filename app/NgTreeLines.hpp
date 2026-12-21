#pragma once

// SPDX-License-Identifier: MIT
//
// Which connector lines the specification tree draws, as pure functions (tested without a
// window in NgTreeLinesTests.cpp, ctest `tree.lines`). NgTreeOverlay.cpp only turns the answers
// into pixels.
//
// A row at depth d hangs on the vertical line of its parent: the line of "level" d-1. When a row
// that has open children is NOT the last child of its parent, the line of the level above it keeps
// running past its whole subtree - otherwise the tree looks broken beside every expanded branch.

#include <QVector>

namespace cadcat {

// `continues[d]`: the open row at depth d is not the last child of its parent, so the line of
// level d-1 runs on past its subtree. Returns the levels whose lines run past a row at `depth`
// (not counting the row's own parent line, level depth-1, which the row draws itself).
inline QVector<int> guide_levels(int depth, const QVector<bool> &continues) {
    QVector<int> levels;
    for (int d = 1; d < depth; ++d) {
        if (d < continues.size() && continues.at(d)) {
            levels.append(d - 1);
        }
    }
    return levels;
}

} // namespace cadcat
