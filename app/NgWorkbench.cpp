// SPDX-License-Identifier: MIT

#include "NgWorkbench.hpp"

namespace cadcat {
namespace {

// The workbenches this program ships. P1 brings Part Design, P3
// Assembly Design; Surfaces (P4) and CAM and FEM are new rows here -
// no shell code changes for any of them.
constexpr NgWorkbench kWorkbenches[] = {
    {"part.solid", "Part Design"},
    {"product.assembly", "Assembly Design"},
};

} // namespace

const NgWorkbench *workbench(const QString &id) {
    if (id.isEmpty()) {
        return nullptr;
    }
    for (const NgWorkbench &workbench : kWorkbenches) {
        if (id == QString::fromLatin1(workbench.id)) {
            return &workbench;
        }
    }
    return nullptr;
}

} // namespace cadcat
