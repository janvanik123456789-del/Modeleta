#pragma once

// SPDX-License-Identifier: MIT
//
// Tools > Options > Part (docs/NASTAVENI.md, the classic Part Infrastructure > Delete): the few choices of Part work that the
// program has as fixed behaviour. More come with the features that need them.

#include <QSettings>

namespace cadcat {

struct NgPartSettings {
    // Ask before deleting a body or several selected elements (classic CAD: Display the Delete dialog box).
    bool confirm_delete = true;

    static NgPartSettings load() {
        QSettings q;
        NgPartSettings s;
        s.confirm_delete = q.value(QStringLiteral("part/confirm_delete"), NgPartSettings().confirm_delete).toBool();
        return s;
    }

    void save() const { QSettings().setValue(QStringLiteral("part/confirm_delete"), confirm_delete); }
};

} // namespace cadcat
