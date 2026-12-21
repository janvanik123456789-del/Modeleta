// SPDX-License-Identifier: MIT
// Shaft and Groove: the classic revolved features, one dialog for both (a Groove is a Shaft that cuts).
#include "NgShell.hpp"
#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgPad.hpp"
#include "NgSketcher.hpp"
#include "NgTreeModel.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QSignalBlocker>
#include <QVariant>
#include <QVBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QRegularExpression>
#include <QSet>

#include <cmath>
#include <memory>

namespace cadcat {

namespace {

constexpr double kPi = 3.14159265358979323846;

QString dotted_name(QString name) {
    name.replace(QRegularExpression(QStringLiteral("(\\D)(\\d+)$")), QStringLiteral("\\1.\\2"));
    return name;
}

struct AxisChoice {
    QString label;
    QJsonValue ref;   // the kernel's axis: a curve of the sketch, or an origin axis ("x", "y", "z")
    bool drawn = false;   // a construction line drawn in the sketch (its own axis), not the sketch's origin axes
};

// The lines of a sketch a revolution can turn about: the construction lines drawn in it, then the sketch's own two axes.
QVector<AxisChoice> axes_of(const QJsonObject &sketch, const QString &sketch_uid, const QString &own_id) {
    QVector<AxisChoice> mine;
    QVector<AxisChoice> drawn;
    QVector<AxisChoice> own;
    int number = 0;
    for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
        const QJsonObject entity = value.toObject();
        if (entity.value(QStringLiteral("type")).toString() != QLatin1String("line")
            || !entity.value(QStringLiteral("construction")).toBool(false)) {
            continue;
        }
        const QString id = entity.value(QStringLiteral("id")).toString();
        const QJsonValue ref = QJsonObject{{QStringLiteral("sketch"), sketch_uid}, {QStringLiteral("curve"), id}};
        const QString axis = entity.value(QStringLiteral("axis")).toString();
        if (axis == QLatin1String("y")) {
            own.prepend({QCoreApplication::translate("cadcat", "Sketch axis V"), ref});
        } else if (axis == QLatin1String("x")) {
            own.append({QCoreApplication::translate("cadcat", "Sketch axis H"), ref});
        } else if (id == own_id) {
            mine.append({QCoreApplication::translate("cadcat", "Sketch axis"), ref, true});   // the Axis element of the sketch
        } else {
            drawn.append({QCoreApplication::translate("cadcat", "Construction line %1").arg(++number), ref, false});
        }
    }
    return mine + drawn + own;
}

} // namespace

void NgShell::insert_shaft() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        revolve_dialog(*doc, QString(), false);
    }
}

void NgShell::insert_groove() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        revolve_dialog(*doc, QString(), true);
    }
}

// Insert > Shaft / Groove (edit_uid empty) and a double-click on one in the tree: the classic Shaft / Groove Definition.
void NgShell::revolve_dialog(Doc &doc, const QString &edit_uid, bool groove) {
    const auto ask = [&doc](const QByteArray &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json.toStdString())));
    };
    try {
        const QJsonObject timeline = ask(R"({"query":"timeline"})").object();
        NgDocument *doc_ptr = doc.document.get();
        QSet<QString> used;
        for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
            for (const QJsonValue &s : value.toObject().value(QStringLiteral("sketches")).toArray()) {
                used.insert(s.toString());
            }
        }
        QJsonObject old_def;
        if (!edit_uid.isEmpty()) {
            old_def = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid).toUtf8()).object()
                          .value(QStringLiteral("def")).toObject();
            groove = old_def.value(QStringLiteral("operation")).toString() == QLatin1String("cut");
        }

        // The sketches and, for each, its axis lines.
        struct SketchRow {
            QString uid, name;
            QJsonObject answer;
            QVector<AxisChoice> axes;
        };
        QVector<SketchRow> sketches;
        QString unused_sketch;
        for (const QJsonValue &value : timeline.value(QStringLiteral("features")).toArray()) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("type")).toString() != QLatin1String("sketch")) {
                continue;
            }
            SketchRow made;
            made.uid = row.value(QStringLiteral("uid")).toString();
            made.name = dotted_name(row.value(QStringLiteral("name")).toString());
            made.answer = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(made.uid).toUtf8()).object();
            made.axes = axes_of(made.answer, made.uid, NgSketcher::sketch_axis(*doc_ptr, made.uid));
            sketches.append(made);
            if (!used.contains(made.uid)) {
                unused_sketch = made.uid;
            }
        }
        if (sketches.isEmpty()) {
            report_error(QCoreApplication::translate("cadcat", "Shaft: draw a sketch with a profile first"));
            return;
        }
        if (edit_uid.isEmpty() && unused_sketch.isEmpty()) {
            report_error(QCoreApplication::translate("cadcat", "Shaft: every sketch is used; draw a new one (Insert > Sketcher > Sketch)"));
            return;
        }

        // The body a new Shaft joins or a Groove cuts (as the Pad's).
        const QJsonArray bodies = bodies_of(ask(R"({"query":"bodies"})"));
        QString target = doc.work_body;
        const bool into_empty = doc.empty_bodies.contains(target);
        bool known = into_empty;
        for (const QJsonValue &body : bodies) {
            known = known || body.toObject().value(QStringLiteral("uid")).toString() == target;
        }
        if (!known) {
            target = bodies.isEmpty() ? QString() : bodies.last().toObject().value(QStringLiteral("uid")).toString();
        }
        const bool born = bodies.isEmpty() || into_empty;
        if (groove && edit_uid.isEmpty() && born) {
            report_error(QCoreApplication::translate("cadcat", "Groove: there is no body to cut yet (make a Pad or a Shaft first)"));
            return;
        }

        // What an existing feature holds.
        QString start_sketch_uid = edit_uid.isEmpty() ? unused_sketch : QString();
        QJsonValue start_axis;
        double first_angle = 360.0;
        double second_angle = 0.0;
        bool reversed = false;
        if (!edit_uid.isEmpty()) {
            const QJsonArray profiles = old_def.value(QStringLiteral("profiles")).toArray();
            if (!profiles.isEmpty()) {
                start_sketch_uid = profiles.first().toObject().value(QStringLiteral("sketch")).toString();
            }
            start_axis = old_def.value(QStringLiteral("axis"));
            const QJsonObject extent = old_def.value(QStringLiteral("extent")).toObject();
            const auto degrees = [&](const QJsonValue &value) {
                double radians = value.toDouble();
                if (value.isString()) {
                    for (const QJsonValue &p : ask(R"({"query":"parameters"})").array()) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                            radians = p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                return radians * 180.0 / kPi;
            };
            const QString type = extent.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("angle")) {
                first_angle = degrees(extent.value(QStringLiteral("angle")));
                second_angle = 0.0;
                if (first_angle < 0) {
                    first_angle = -first_angle;
                    reversed = true;
                }
            } else if (type == QLatin1String("two_sides")) {
                first_angle = degrees(extent.value(QStringLiteral("angle1")));
                second_angle = degrees(extent.value(QStringLiteral("angle2")));
            } else if (type == QLatin1String("symmetric")) {
                first_angle = second_angle = degrees(extent.value(QStringLiteral("angle")));
            }
        }

        auto *dialog = new QDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(groove ? QCoreApplication::translate("cadcat", "Groove Definition") : QCoreApplication::translate("cadcat", "Shaft Definition"));
        auto *outer = new QVBoxLayout(dialog);
        const auto angle_box = [dialog](double value) {
            auto *box = new QDoubleSpinBox(dialog);
            box->setRange(0.0, 360.0);
            box->setDecimals(2);
            box->setSuffix(QStringLiteral(" deg"));
            box->setValue(value);
            return box;
        };
        auto *limits = new QGroupBox(QCoreApplication::translate("cadcat", "Limits"), dialog);
        auto *limits_form = new QFormLayout(limits);
        auto *first = angle_box(first_angle);
        auto *second = angle_box(second_angle);
        limits_form->addRow(QCoreApplication::translate("cadcat", "First angle:"), first);
        limits_form->addRow(QCoreApplication::translate("cadcat", "Second angle:"), second);
        outer->addWidget(limits);
        auto *profile_group = new QGroupBox(QCoreApplication::translate("cadcat", "Profile"), dialog);
        auto *profile_form = new QFormLayout(profile_group);
        auto *profile = new QComboBox(dialog);
        for (const SketchRow &row : sketches) {
            profile->addItem(row.name, row.uid);
        }
        profile->setCurrentIndex(std::max(0, profile->findData(start_sketch_uid)));
        profile_form->addRow(QCoreApplication::translate("cadcat", "Selection:"), profile);
        outer->addWidget(profile_group);
        // Classic CAD: a sketch that holds an axis gives it, the field is not to be chosen; without one any suitable element
        // in the plane of the sketch is picked (here the sketch's own two axes, or a straight edge clicked in the view).
        auto *axis_group = new QGroupBox(QCoreApplication::translate("cadcat", "Axis"), dialog);
        auto *axis_form = new QFormLayout(axis_group);
        auto *axis = new QComboBox(dialog);
        auto picked_edge = std::make_shared<QJsonObject>(start_axis.isObject() && start_axis.toObject().contains(QStringLiteral("edge")) ? start_axis.toObject() : QJsonObject());
        const auto fill_axes = [axis, profile, sketches, start_axis, picked_edge] {
            const QSignalBlocker block(axis);
            axis->clear();
            const int at = profile->currentIndex();
            if (at < 0) {
                return;
            }
            const QVector<AxisChoice> &list = sketches.at(at).axes;
            const bool own = !list.isEmpty() && list.first().drawn;
            if (own) {
                axis->addItem(list.first().label, QVariant::fromValue(list.first().ref));   // the sketch's own axis: not a choice
                axis->setEnabled(false);
                return;
            }
            axis->setEnabled(true);
            QVector<AxisChoice> offered = list;
            for (const char *name : {"x", "y", "z"}) {
                offered.append({QCoreApplication::translate("cadcat", "%1 axis").arg(QString::fromLatin1(name).toUpper()), QString::fromLatin1(name), false});
            }
            for (const AxisChoice &choice : offered) {
                axis->addItem(choice.label, QVariant::fromValue(choice.ref));
                if (choice.ref == start_axis) {
                    axis->setCurrentIndex(axis->count() - 1);
                }
            }
            if (!picked_edge->isEmpty()) {
                axis->addItem(QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(picked_edge->value(QStringLiteral("edge")).toString())),
                              QVariant::fromValue(QJsonValue(*picked_edge)));
                axis->setCurrentIndex(axis->count() - 1);
            }
        };
        fill_axes();
        QObject::connect(profile, &QComboBox::currentIndexChanged, dialog, fill_axes);
        axis_form->addRow(QCoreApplication::translate("cadcat", "Selection:"), axis);
        auto *reverse = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse Direction"), dialog);
        reverse->setChecked(reversed);
        axis_form->addRow(reverse);
        outer->addWidget(axis_group);
        // A straight edge clicked in the view becomes the axis (when the sketch has no axis of its own).
        NgViewer *viewer = doc.viewer;
        NgDocument *kernel_document = doc.document.get();
        QObject::connect(viewer, &NgViewer::element_picked, dialog, [viewer, kernel_document, axis, picked_edge, fill_axes](const QString &, const QString &, int, const QString &) {
            if (!axis->isEnabled()) {
                return;
            }
            for (const NgViewer::PickedName &name : viewer->picked_names()) {
                if (name.kind == QLatin1String("edge")) {
                    *picked_edge = kernel_document->edge_reference(name.body, name.name, name.ends);
                    fill_axes();
                }
            }
        });
        QObject::connect(dialog, &QDialog::finished, dialog, [viewer] { viewer->drop_picks(); });
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
        outer->addWidget(buttons);
        QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);

        const QString feature_name = groove ? QCoreApplication::translate("cadcat", "Groove") : QCoreApplication::translate("cadcat", "Shaft");
        QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=, &doc]() mutable {
            const int at = profile->currentIndex();
            if (at < 0 || axis->count() == 0) {
                report_error(feature_name + QCoreApplication::translate("cadcat", ": choose an axis"));
                return;
            }
            const SketchRow &row = sketches.at(at);
            QJsonArray profiles;
            for (const QString &key : pad_region_keys(row.answer.value(QStringLiteral("regions")).toArray())) {
                profiles.append(QJsonObject{{QStringLiteral("sketch"), row.uid}, {QStringLiteral("region"), key}});
            }
            if (profiles.isEmpty()) {
                report_error(feature_name + QCoreApplication::translate("cadcat", ": the sketch holds no closed profile"));
                return;
            }
            // The angles are turned into the kernel's radians; the first goes the positive way unless reversed.
            const double a1 = first->value() * kPi / 180.0;
            const double a2 = second->value() * kPi / 180.0;
            const double sign = reverse->isChecked() ? -1.0 : 1.0;
            QJsonObject extent;
            if (first->value() >= 359.999 && second->value() < 1e-9) {
                extent = QJsonObject{{QStringLiteral("type"), QStringLiteral("full")}};
            } else if (second->value() < 1e-9) {
                extent = QJsonObject{{QStringLiteral("type"), QStringLiteral("angle")}, {QStringLiteral("angle"), sign * a1}};
            } else {
                extent = QJsonObject{{QStringLiteral("type"), QStringLiteral("two_sides")},
                                     {QStringLiteral("angle1"), reverse->isChecked() ? a2 : a1},
                                     {QStringLiteral("angle2"), reverse->isChecked() ? a1 : a2}};
            }
            QJsonObject def = old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("revolve")}} : old_def;
            def.insert(QStringLiteral("profiles"), profiles);
            def.insert(QStringLiteral("axis"), axis->currentData().value<QJsonValue>());
            def.insert(QStringLiteral("extent"), extent);
            if (edit_uid.isEmpty()) {
                def.insert(QStringLiteral("operation"),
                           groove ? QStringLiteral("cut") : born ? QStringLiteral("new_body") : QStringLiteral("join"));
                if (!born) {
                    def.insert(QStringLiteral("participants"), QJsonArray{target});
                }
            }
            const QJsonObject command = edit_uid.isEmpty()
                                            ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                            : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")},
                                                          {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
            try {
                const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(
                                               doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
                                               .object();
                const QString error = result.value(QStringLiteral("error")).toString();
                if (!error.isEmpty()) {
                    report_error(feature_name + QStringLiteral(": ") + error);
                    if (!edit_uid.isEmpty()) {
                        refresh_document(doc, false);
                    }
                    return;
                }
                if (edit_uid.isEmpty()) {
                    const QString made = result.value(QStringLiteral("uid")).toString();
                    try {   // the sketch goes out of the picture, as with a Pad
                        doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")},
                                                                        {QStringLiteral("uid"), row.uid},
                                                                        {QStringLiteral("visible"), false}})
                                                  .toJson(QJsonDocument::Compact).toStdString());
                    } catch (const KernelError &) {
                    }
                    if (born) {
                        doc.empty_bodies.removeAll(doc.work_body);
                        doc.work_body = made + QStringLiteral(".b0");
                        doc.feature_body.insert(made, doc.work_body);
                    } else {
                        doc.feature_body.insert(made, target);
                    }
                    leave_geometrical_set(doc);
                }
                refresh_document(doc, edit_uid.isEmpty());
                activate_workbench(&doc);
                update_part_bar();
                hint_->setText(feature_name + (edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", " added") : QCoreApplication::translate("cadcat", " edited")));
                dialog->accept();
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
            }
        });
        dialog->show();   // not modal: an edge is clicked in the view meanwhile
        hint_->setText(QCoreApplication::translate("cadcat", "%1: the profile, the angles and the axis").arg(groove ? QCoreApplication::translate("cadcat", "Groove") : QCoreApplication::translate("cadcat", "Shaft")));
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

} // namespace cadcat
