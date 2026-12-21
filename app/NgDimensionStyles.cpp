// SPDX-License-Identifier: MIT

#include "NgDimensionStyles.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>

namespace cadcat {

namespace {

QJsonObject style(double text, const char *terminator, double size, double beyond, double gap, double text_gap, int decimals, bool comma,
                  const char *standard = "iso") {
    return QJsonObject{{"text_height", text},         {"terminator", QString::fromLatin1(terminator)},
                       {"terminator_size", size},     {"extension_beyond", beyond},
                       {"extension_gap", gap},        {"text_gap", text_gap},
                       {"decimals", decimals},        {"decimal_comma", comma},
                       {"standard", QString::fromLatin1(standard)}};
}

} // namespace

QList<NgDimensionStyle> built_in_dimension_styles() {
    const auto name = [](const char *text) { return QCoreApplication::translate("cadcat", text); };
    return {
        {name(QT_TRANSLATE_NOOP("cadcat", "ISO mechanical")), style(3.5, "filled", 3.0, 2.0, 1.0, 1.0, 2, true), true},
        {name(QT_TRANSLATE_NOOP("cadcat", "ISO fine")), style(2.5, "filled", 2.5, 1.5, 1.0, 0.7, 2, true), true},
        {name(QT_TRANSLATE_NOOP("cadcat", "ASME")), style(3.0, "filled", 3.0, 3.0, 1.5, 1.0, 3, false, "asme"), true},
        {name(QT_TRANSLATE_NOOP("cadcat", "Building")), style(2.5, "tick", 2.0, 2.0, 2.0, 1.0, 0, true), true},
        {name(QT_TRANSLATE_NOOP("cadcat", "Metalwork")), style(3.5, "filled", 3.0, 1.5, 1.5, 1.0, 1, true), true},
        {name(QT_TRANSLATE_NOOP("cadcat", "Joinery")), style(3.5, "tick", 2.5, 1.5, 1.0, 1.0, 1, true), true},
    };
}

QList<NgDimensionStyle> dimension_styles() {
    QList<NgDimensionStyle> all = built_in_dimension_styles();
    const QSettings settings;
    const QJsonArray own = QJsonDocument::fromJson(settings.value(QStringLiteral("drawing/dimension_styles")).toString().toUtf8()).array();
    for (const QJsonValue &value : own) {
        const QJsonObject row = value.toObject();
        const QString name = row.value(QStringLiteral("name")).toString();
        if (!name.isEmpty()) {
            all.append({name, row.value(QStringLiteral("values")).toObject(), false});
        }
    }
    return all;
}

QString current_dimension_style_name() {
    const QList<NgDimensionStyle> all = dimension_styles();
    const QString chosen = QSettings().value(QStringLiteral("drawing/dimension_style")).toString();
    for (const NgDimensionStyle &style : all) {
        if (style.name == chosen) {
            return chosen;
        }
    }
    return all.first().name;
}

QJsonObject current_dimension_style() {
    const QString name = current_dimension_style_name();
    for (const NgDimensionStyle &style : dimension_styles()) {
        if (style.name == name) {
            return style.values;
        }
    }
    return {};
}

void store_dimension_styles(const QList<NgDimensionStyle> &styles, const QString &current) {
    QJsonArray own;
    QJsonObject chosen;
    for (const NgDimensionStyle &style : styles) {
        if (!style.built_in) {
            own.append(QJsonObject{{"name", style.name}, {"values", style.values}});
        }
        if (style.name == current) {
            chosen = style.values;
        }
    }
    QSettings settings;
    settings.setValue(QStringLiteral("drawing/dimension_styles"), QString::fromUtf8(QJsonDocument(own).toJson(QJsonDocument::Compact)));
    settings.setValue(QStringLiteral("drawing/dimension_style"), current);
    // For modeleta-mcp, which draws without the program: its drawings take the same style.
    QDir home = QDir::home();
    if (!chosen.isEmpty() && home.mkpath(QStringLiteral(".modeleta"))) {
        QFile file(home.filePath(QStringLiteral(".modeleta/dimension-style.json")));
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(QJsonDocument(chosen).toJson());
        }
    }
}

} // namespace cadcat
