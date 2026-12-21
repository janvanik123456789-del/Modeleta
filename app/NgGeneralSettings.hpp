#pragma once

// SPDX-License-Identifier: MIT
//
// Tools > Options > General (the classic General): what the program remembers.

#include <QSettings>
#include <QString>

#include <algorithm>

namespace cadcat {

struct NgGeneralSettings {
    static constexpr int kRecentMax = 9;

    // How many recently opened files File and the start page list (0 keeps none).
    int recent_count = 5;

    // The language of the program's texts: "" = English (as written in the source), else the name of a
    // translation (translations/cadcat_<name>.ts). Read at the start of the program.
    QString language;

    static NgGeneralSettings load() {
        NgGeneralSettings s;
        s.recent_count = std::clamp(QSettings().value(QStringLiteral("general/recent_count"), s.recent_count).toInt(), 0, kRecentMax);
        s.language = QSettings().value(QStringLiteral("general/language")).toString();
        return s;
    }

    void save() const {
        QSettings().setValue(QStringLiteral("general/recent_count"), recent_count);
        QSettings().setValue(QStringLiteral("general/language"), language);
    }
};

} // namespace cadcat
