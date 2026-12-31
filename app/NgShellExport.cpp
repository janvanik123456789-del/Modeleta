// SPDX-License-Identifier: MIT
//
// File > Export STEP...: the version of the STEP schema, the length unit and the file. The kernel writes AP214 (the default) and AP242; the other
// versions OCCT can write (AP203, AP214 CD and DIS) are in the list, grey, until the kernel's writer takes them (it passes the schema as a flag: docs/SKELETON.md).

#include "NgShell.hpp"

#include "NgDocument.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QJsonArray>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardItemModel>
#include <QVBoxLayout>

namespace cadcat {

QString NgShell::export_step_file(Doc &doc, const QString &path, const QString &schema, const QString &unit) {
    return export_file(doc, path, QStringLiteral("step"), schema, unit, false);
}

// The part (or the whole design) written to a STEP or IGES file: "" when it worked, else what the kernel said.
// The wireframe of the part as it is drawn: its points, its lines (a line of a length as long as it is, else the kernel's drawn part), the planes
// (a rectangle as large as the view draws it) and the axis systems (three lines of 20 mm).
QJsonArray NgShell::wireframe_items(Doc &doc) {
    QJsonArray items;
    if (doc.document->is_product()) {
        return items;
    }
    const auto ask = [&doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json.toStdString())));
    };
    const auto three = [](const QJsonValue &value, double *out) {
        const QJsonArray a = value.toArray();
        if (a.size() != 3) {
            return false;
        }
        for (int i = 0; i < 3; ++i) {
            out[i] = a.at(i).toDouble();
        }
        return true;
    };
    const auto vec = [](const double *p) { return QJsonArray{p[0], p[1], p[2]}; };
    try {
        QHash<QString, QJsonObject> rows;
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
            rows.insert(row.toObject().value(QStringLiteral("uid")).toString(), row.toObject());
        }
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"datums"})")).array()) {
            const QJsonObject datum = value.toObject();
            const QString uid = datum.value(QStringLiteral("uid")).toString();
            const QJsonObject row = rows.value(uid);
            const QString feature = row.value(QStringLiteral("type")).toString();
            if ((!is_wire_element(feature) && feature != QLatin1String("coordinate_system")) || row.value(QStringLiteral("suppressed")).toBool(false)
                || !row.value(QStringLiteral("visible")).toBool(true)) {
                continue;   // only what the part holds and shows (not the origin planes)
            }
            const QString name = row.value(QStringLiteral("name")).toString();
            const QString kind = datum.value(QStringLiteral("type")).toString();
            double a[3], b[3], c[3];
            if (feature == QLatin1String("coordinate_system")) {
                if (three(datum.value(QStringLiteral("origin")), a) && three(datum.value(QStringLiteral("x_axis")), b) && three(datum.value(QStringLiteral("y_axis")), c)) {
                    const double z[3] = {b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]};
                    const double *axes[3] = {b, c, z};
                    const char *suffix[3] = {" X", " Y", " Z"};
                    for (int k = 0; k < 3; ++k) {
                        const double end[3] = {a[0] + axes[k][0] * 20, a[1] + axes[k][1] * 20, a[2] + axes[k][2] * 20};
                        items.append(QJsonObject{{QStringLiteral("kind"), QStringLiteral("line")}, {QStringLiteral("name"), name + QLatin1String(suffix[k])},
                                                 {QStringLiteral("a"), vec(a)}, {QStringLiteral("b"), vec(end)}});
                    }
                }
            } else if (kind == QLatin1String("point")) {
                if (three(datum.value(QStringLiteral("point")), a)) {
                    items.append(QJsonObject{{QStringLiteral("kind"), QStringLiteral("point")}, {QStringLiteral("name"), name}, {QStringLiteral("a"), vec(a)}});
                }
            } else if (kind == QLatin1String("axis")) {
                if (const auto segment = line_segment(doc, uid)) {
                    items.append(QJsonObject{{QStringLiteral("kind"), QStringLiteral("line")}, {QStringLiteral("name"), name}, {QStringLiteral("a"), vec(segment->first.data())},
                                             {QStringLiteral("b"), vec(segment->second.data())}});
                }
            } else if (kind == QLatin1String("plane")) {
                const QJsonObject rect = datum.value(QStringLiteral("drawn")).toObject().value(QStringLiteral("rect")).toObject();
                double x[3], y[3];
                if (three(rect.value(QStringLiteral("center")), a) && three(rect.value(QStringLiteral("x_axis")), x) && three(rect.value(QStringLiteral("y_axis")), y)) {
                    items.append(QJsonObject{{QStringLiteral("kind"), QStringLiteral("plane")}, {QStringLiteral("name"), name}, {QStringLiteral("a"), vec(a)}, {QStringLiteral("b"), vec(x)},
                                             {QStringLiteral("c"), vec(y)},
                                             {QStringLiteral("size"), QJsonArray{rect.value(QStringLiteral("width")).toDouble(100.0), rect.value(QStringLiteral("height")).toDouble(100.0)}}});
                } else if (three(datum.value(QStringLiteral("origin")), a) && three(datum.value(QStringLiteral("x_axis")), x) && three(datum.value(QStringLiteral("y_axis")), y)) {
                    items.append(QJsonObject{{QStringLiteral("kind"), QStringLiteral("plane")}, {QStringLiteral("name"), name}, {QStringLiteral("a"), vec(a)}, {QStringLiteral("b"), vec(x)},
                                             {QStringLiteral("c"), vec(y)}, {QStringLiteral("size"), QJsonArray{100.0, 100.0}}});
                }
            }
        }
        // The splines are no datums: each goes out as the curve the kernel holds.
        for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
            if (is_feature_curve(it->value(QStringLiteral("type")).toString()) && !it->value(QStringLiteral("suppressed")).toBool(false)
                && it->value(QStringLiteral("visible")).toBool(true)) {
                items.append(QJsonObject{{QStringLiteral("kind"), QStringLiteral("curve")}, {QStringLiteral("name"), it->value(QStringLiteral("name")).toString()},
                                         {QStringLiteral("feature"), it.key()}});
            }
        }
    } catch (const KernelError &) {
    }
    return items;
}

QString NgShell::export_file(Doc &doc, const QString &path, const QString &format, const QString &schema, const QString &unit, bool wireframe) {
    try {
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("export")}, {QStringLiteral("path"), path}, {QStringLiteral("format"), format},
                            {QStringLiteral("schema"), schema}, {QStringLiteral("unit"), unit},
                            // a part is one part of the file (its bodies and surfaces inside); an assembly keeps its structure
                            {QStringLiteral("single_part"), !doc.document->is_product()}};
        if (wireframe) {
            const QJsonArray items = wireframe_items(doc);
            if (!items.isEmpty()) {
                command.insert(QStringLiteral("wireframe"), items);
            }
        }
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
        return answer.value(QStringLiteral("error")).toString();
    } catch (const KernelError &error) {
        return QString::fromStdString(error.what());
    }
}

void NgShell::export_step() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QSettings settings;
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("export_dialog"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Export"));
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    auto *format = new QComboBox(dialog);
    format->addItem(QCoreApplication::translate("cadcat", "STEP (*.stp)"), QStringLiteral("step"));
    format->addItem(QCoreApplication::translate("cadcat", "IGES (*.igs)"), QStringLiteral("iges"));
    format->setCurrentIndex(settings.value(QStringLiteral("export/format"), QStringLiteral("step")).toString() == QLatin1String("iges") ? 1 : 0);
    form->addRow(QCoreApplication::translate("cadcat", "Format:"), format);

    auto *version = new QComboBox(dialog);
    version->addItem(QCoreApplication::translate("cadcat", "AP214 (ISO 10303-214, the default)"), QStringLiteral("ap214"));
    version->addItem(QCoreApplication::translate("cadcat", "AP242 (ISO 10303-242, with product manufacturing information)"), QStringLiteral("ap242"));
    version->addItem(QCoreApplication::translate("cadcat", "AP203 (ISO 10303-203, configuration controlled design)"), QStringLiteral("ap203"));
    version->addItem(QCoreApplication::translate("cadcat", "AP214 CD (committee draft)"), QStringLiteral("ap214cd"));
    version->addItem(QCoreApplication::translate("cadcat", "AP214 DIS (draft international standard)"), QStringLiteral("ap214dis"));
    if (auto *model = qobject_cast<QStandardItemModel *>(version->model())) {
        for (int i = 2; i < version->count(); ++i) {
            model->item(i)->setEnabled(false);   // the kernel's writer takes AP214 and AP242 only for now
            model->item(i)->setToolTip(QCoreApplication::translate("cadcat", "Comes later: the kernel writes AP214 and AP242"));
        }
    }
    const int saved = version->findData(settings.value(QStringLiteral("export/stepSchema"), QStringLiteral("ap214")).toString());
    version->setCurrentIndex(saved >= 0 && saved < 2 ? saved : 0);
    auto *version_label = new QLabel(QCoreApplication::translate("cadcat", "STEP version:"), dialog);
    form->addRow(version_label, version);

    auto *unit = new QComboBox(dialog);
    for (const char *name : {"mm", "cm", "m", "in", "ft"}) {
        unit->addItem(QString::fromLatin1(name), QString::fromLatin1(name));
    }
    unit->setCurrentIndex(std::max(0, unit->findData(settings.value(QStringLiteral("export/stepUnit"), QStringLiteral("mm")).toString())));
    form->addRow(QCoreApplication::translate("cadcat", "Length unit:"), unit);

    const QString base = QFileInfo(QString::fromStdString(doc->document->path())).completeBaseName();
    const QString folder = QFileInfo(QString::fromStdString(doc->document->path())).absolutePath();
    const QString stem = folder + QLatin1Char('/') + (base.isEmpty() ? QStringLiteral("export") : base);
    auto *path = new QLineEdit(stem + (format->currentData().toString() == QLatin1String("iges") ? QStringLiteral(".igs") : QStringLiteral(".stp")), dialog);
    // The format changes the file's extension and hides the STEP versions (IGES has none).
    const auto follow_format = [format, path, version, version_label] {
        const bool iges = format->currentData().toString() == QLatin1String("iges");
        version->setVisible(!iges);
        version_label->setVisible(!iges);
        const QString current = path->text();
        const int dot = current.lastIndexOf(QLatin1Char('.'));
        const QString extension = current.mid(dot + 1).toLower();
        if (dot > 0 && (extension == QLatin1String("stp") || extension == QLatin1String("step") || extension == QLatin1String("igs") || extension == QLatin1String("iges"))) {
            path->setText(current.left(dot) + (iges ? QStringLiteral(".igs") : QStringLiteral(".stp")));
        }
    };
    connect(format, &QComboBox::currentIndexChanged, dialog, follow_format);
    auto *browse = new QPushButton(QCoreApplication::translate("cadcat", "Browse..."), dialog);
    auto *wireframe = new QCheckBox(QCoreApplication::translate("cadcat", "Include points, lines, planes and axis systems"), dialog);
    wireframe->setChecked(settings.value(QStringLiteral("export/wireframe"), true).toBool());
    wireframe->setToolTip(QCoreApplication::translate("cadcat", "The wireframe of the part as it is drawn, written beside the bodies (lines as long as they are drawn, planes as the squares drawn)"));
    layout->addWidget(wireframe);
    auto *path_row = new QHBoxLayout;
    path_row->addWidget(path, 1);
    path_row->addWidget(browse);
    form->addRow(QCoreApplication::translate("cadcat", "File:"), path_row);
    connect(browse, &QPushButton::clicked, dialog, [dialog, path, format] {
        const bool iges = format->currentData().toString() == QLatin1String("iges");
        const QString chosen = QFileDialog::getSaveFileName(dialog, QCoreApplication::translate("cadcat", "Export"), path->text(), iges ? QCoreApplication::translate("cadcat", "IGES (*.igs *.iges)") : QCoreApplication::translate("cadcat", "STEP (*.stp *.step)"));
        if (!chosen.isEmpty()) {
            path->setText(chosen);
        }
    });

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    follow_format();
    connect(buttons, &QDialogButtonBox::accepted, dialog, [this, dialog, doc, format, version, unit, path, status, wireframe] {
        if (path->text().trimmed().isEmpty()) {
            status->setText(QCoreApplication::translate("cadcat", "Choose the file to write"));
            return;
        }
        const QString error = export_file(*doc, path->text().trimmed(), format->currentData().toString(), version->currentData().toString(), unit->currentData().toString(), wireframe->isChecked());
        if (!error.isEmpty()) {
            status->setStyleSheet(QStringLiteral("color: #b00020;"));
            status->setText(error);
            return;
        }
        QSettings settings;
        settings.setValue(QStringLiteral("export/wireframe"), wireframe->isChecked());
        settings.setValue(QStringLiteral("export/format"), format->currentData().toString());
        settings.setValue(QStringLiteral("export/stepSchema"), version->currentData().toString());
        settings.setValue(QStringLiteral("export/stepUnit"), unit->currentData().toString());
        hint_->setText(QCoreApplication::translate("cadcat", "File written: %1").arg(path->text().trimmed()));
        dialog->accept();
    });
    dialog->show();
}

} // namespace cadcat
