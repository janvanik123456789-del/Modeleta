// SPDX-License-Identifier: MIT
#include "NgPropertiesTabs.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>

namespace cadcat {
namespace {

QString number(double value, int digits = 2) {
    return QString::number(value, 'f', digits);
}

QString point_text(const QJsonValue &value) {
    const QJsonArray a = value.toArray();
    if (a.size() < 3) {
        return QString();
    }
    return QStringLiteral("%1, %2, %3").arg(number(a.at(0).toDouble())).arg(number(a.at(1).toDouble())).arg(number(a.at(2).toDouble()));
}

QString iso_to_local(const QJsonValue &value) {
    if (!value.isString()) {
        return QStringLiteral("-");
    }
    const QDateTime time = QDateTime::fromString(value.toString(), Qt::ISODate).toLocalTime();
    return time.isValid() ? time.toString(QStringLiteral("dd.MM.yyyy HH:mm:ss")) : value.toString();
}

} // namespace

QString size_text(qint64 bytes) {
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    if (bytes < 1024 * 1024) {
        return QCoreApplication::translate("cadcat", "%1 kB").arg(number(bytes / 1024.0, 1));
    }
    return QCoreApplication::translate("cadcat", "%1 MB").arg(number(bytes / (1024.0 * 1024.0), 1));
}

NgPropertyTab feature_tab(const QString &name, bool editable, const QJsonObject &design_properties) {
    NgPropertyTab tab;
    tab.title = QCoreApplication::translate("cadcat", "Feature Properties");
    tab.editable_name = editable;
    const QJsonObject statistics = design_properties.value(QStringLiteral("statistics")).toObject();
    const auto date = [&statistics](const char *key) {
        const QJsonValue value = statistics.value(QString::fromLatin1(key));
        if (!value.isString()) {
            return QStringLiteral("-");
        }
        const QDateTime time = QDateTime::fromString(value.toString(), Qt::ISODate).toLocalTime();
        return time.isValid() ? time.toString(QStringLiteral("dd.MM.yyyy   HH:mm")) : value.toString();
    };
    tab.rows.append({QCoreApplication::translate("cadcat", "Feature Name"), name});
    tab.rows.append({QCoreApplication::translate("cadcat", "Creation Date"), date("created")});
    tab.rows.append({QCoreApplication::translate("cadcat", "Last Modification"), date("last_saved")});
    return tab;
}

NgPropertyTab document_tab(const QString &path, const QString &kind, const QJsonObject &design_properties) {
    NgPropertyTab tab;
    tab.title = QCoreApplication::translate("cadcat", "Document");
    const QString kind_text = kind == QLatin1String("product") ? QCoreApplication::translate("cadcat", "Product") : QCoreApplication::translate("cadcat", "Part");
    if (path.isEmpty()) {
        tab.rows.append({QCoreApplication::translate("cadcat", "Name"), QCoreApplication::translate("cadcat", "not saved yet (%1)").arg(kind_text)});
    } else {
        const QFileInfo info(path);
        tab.rows.append({QCoreApplication::translate("cadcat", "Name"), QStringLiteral("%1  (%2)").arg(info.fileName(), kind_text)});
        tab.rows.append({QCoreApplication::translate("cadcat", "Path"), QDir::toNativeSeparators(info.absolutePath())});
        tab.rows.append({QCoreApplication::translate("cadcat", "Size"), info.exists() ? size_text(info.size()) : QStringLiteral("-")});
        tab.rows.append({QCoreApplication::translate("cadcat", "Last Change"),
                         info.exists() ? info.lastModified().toString(QStringLiteral("dd.MM.yyyy HH:mm:ss")) : QStringLiteral("-")});
        tab.rows.append({QCoreApplication::translate("cadcat", "Attributes"),
                         info.exists() && !info.isWritable() ? QCoreApplication::translate("cadcat", "Read only") : QCoreApplication::translate("cadcat", "Read Write")});
    }
    // What the kernel records of the saves; a new document has none (classic CAD shows no version either).
    const QJsonObject statistics = design_properties.value(QStringLiteral("statistics")).toObject();
    if (!statistics.value(QStringLiteral("created")).isNull() && statistics.contains(QStringLiteral("created"))) {
        tab.rows.append({QCoreApplication::translate("cadcat", "Created"), iso_to_local(statistics.value(QStringLiteral("created")))});
    }
    if (!statistics.value(QStringLiteral("last_saved")).isNull() && statistics.contains(QStringLiteral("last_saved"))) {
        tab.rows.append({QCoreApplication::translate("cadcat", "Last saved"), iso_to_local(statistics.value(QStringLiteral("last_saved")))});
        tab.rows.append({QCoreApplication::translate("cadcat", "Saved by"), statistics.value(QStringLiteral("last_saved_by")).toString(QStringLiteral("-"))});
        tab.rows.append({QCoreApplication::translate("cadcat", "Saved with"), statistics.value(QStringLiteral("last_saved_with")).toString(QStringLiteral("-"))});
    }
    // The summary the file carries.
    const QJsonObject summary = design_properties.value(QStringLiteral("summary")).toObject();
    const struct { const char *key; const char *label; } fields[] = {
        {"title", "Title"}, {"subject", "Subject"}, {"author", "Author"}, {"keywords", "Keywords"}, {"comments", "Comments"}};
    for (const auto &field : fields) {
        const QString value = summary.value(QString::fromLatin1(field.key)).toString();
        if (!value.isEmpty()) {
            tab.rows.append({QString::fromLatin1(field.label), value});
        }
    }
    return tab;
}

NgMassData mass_data(const QJsonObject &properties) {
    NgMassData data;
    data.valid = properties.contains(QStringLiteral("volume"));
    data.volume = properties.value(QStringLiteral("volume")).toDouble() / 1000.0;           // mm³ -> cm³
    data.mass = properties.value(QStringLiteral("mass")).toDouble();
    data.surface = properties.value(QStringLiteral("area")).toDouble();
    data.density = properties.value(QStringLiteral("density")).toDouble() * 1000.0;         // g/cm³ -> kg/m³
    const QJsonArray center = properties.value(QStringLiteral("center_of_mass")).toArray();
    for (int i = 0; i < 3 && i < center.size(); ++i) {
        data.center[i] = center.at(i).toDouble();
    }
    const QJsonArray inertia = properties.value(QStringLiteral("inertia")).toArray();
    for (int r = 0; r < 3 && r < inertia.size(); ++r) {
        const QJsonArray row = inertia.at(r).toArray();
        for (int c = 0; c < 3 && c < row.size(); ++c) {
            data.inertia[r][c] = row.at(c).toDouble() * 1e-6;                                // kg·mm² -> kg·m²
        }
    }
    return data;
}

QString quantity_text(double value, const char *unit) {
    return QString::number(value, 'g', 6) + QString::fromLatin1(unit);
}

} // namespace cadcat
