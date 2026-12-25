#pragma once

// SPDX-License-Identifier: MIT
//
// Tools > Options > Tree (the classic Tree Customization): what the specification tree does by itself.

#include <QSettings>

namespace cadcat {

struct NgTreeSettings {
    // A product's tree opens fully each time it is rebuilt (classic CAD: Automatic expand).
    bool expand_product = false;

    static NgTreeSettings load() {
        NgTreeSettings s;
        s.expand_product = QSettings().value(QStringLiteral("tree/expand_product"), s.expand_product).toBool();
        return s;
    }

    void save() const { QSettings().setValue(QStringLiteral("tree/expand_product"), expand_product); }
};

} // namespace cadcat
