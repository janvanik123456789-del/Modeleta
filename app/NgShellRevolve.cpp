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
#include <QDockWidget>
#include <QHBoxLayout>
#include <QPushButton>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHash>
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
            } else {
                // Walls along curves have no profiles: the sketch is the curves'.
                start_sketch_uid = old_def.value(QStringLiteral("thin")).toObject().value(QStringLiteral("curves")).toObject()
                                       .value(QStringLiteral("sketch")).toString();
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

        // The panel on the right, like Extrude's; what it shows is made and taken back again (a preview).
        hold_pictures();
        if (measure_dock_ != nullptr && measure_dock_->isVisible()) {
            close_measure();
        }
        close_appearance();
        close_insert();
        close_constraint();
        close_move();
        close_extrude();
        close_form();
        if (revolve_dock_ == nullptr) {
            revolve_dock_ = new QDockWidget(this);
            revolve_dock_->setObjectName(QStringLiteral("revolve_panel"));
            revolve_dock_->setTitleBarWidget(new QWidget(revolve_dock_));
            revolve_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
            addDockWidget(Qt::RightDockWidgetArea, revolve_dock_);
        }
        auto *panel = new QWidget(revolve_dock_);
        panel->setFixedWidth(280);
        auto *outer = new QVBoxLayout(panel);
        outer->setContentsMargins(8, 6, 8, 6);
        const QString feature_name = groove ? tr("Revolved Cut") : QCoreApplication::translate("cadcat", "Revolve", "solid");
        auto *title = new QLabel(feature_name, panel);
        QFont bold = title->font();
        bold.setBold(true);
        title->setFont(bold);
        outer->addWidget(title);
        const auto angle_box = [panel](double value, const char *object) {
            auto *box = new QDoubleSpinBox(panel);
            box->setObjectName(QString::fromLatin1(object));
            box->setRange(0.0, 360.0);
            box->setDecimals(2);
            box->setSuffix(QStringLiteral(" deg"));
            box->setValue(value);
            box->setKeyboardTracking(false);
            return box;
        };
        auto *limits = new QGroupBox(QCoreApplication::translate("cadcat", "Limits"), panel);
        auto *limits_form = new QFormLayout(limits);
        auto *first = angle_box(first_angle, "revolve_angle1");
        auto *second = angle_box(second_angle, "revolve_angle2");
        limits_form->addRow(QCoreApplication::translate("cadcat", "First angle:"), first);
        limits_form->addRow(QCoreApplication::translate("cadcat", "Second angle:"), second);
        outer->addWidget(limits);
        auto *profile_group = new QGroupBox(QCoreApplication::translate("cadcat", "Profile"), panel);
        auto *profile_form = new QFormLayout(profile_group);
        auto *profile = new QComboBox(panel);
        for (const SketchRow &row : sketches) {
            profile->addItem(row.name, row.uid);
        }
        profile->setCurrentIndex(std::max(0, profile->findData(start_sketch_uid)));
        profile_form->addRow(QCoreApplication::translate("cadcat", "Selection:"), profile);
        outer->addWidget(profile_group);
        // A sketch that holds an axis gives it, the field is not to be chosen; without one the sketch's own two axes, a
        // main axis or a straight edge clicked in the view.
        auto *axis_group = new QGroupBox(QCoreApplication::translate("cadcat", "Axis"), panel);
        auto *axis_form = new QFormLayout(axis_group);
        auto *axis = new QComboBox(panel);
        axis->setObjectName(QStringLiteral("revolve_axis"));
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
        axis_form->addRow(QCoreApplication::translate("cadcat", "Selection:"), axis);
        auto *reverse = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse Direction"), panel);
        reverse->setChecked(reversed);
        axis_form->addRow(reverse);
        outer->addWidget(axis_group);
        // Walls along the sketch's curves, as Extrude's thin ones; an open line is enough for them.
        auto *thin = new QGroupBox(QCoreApplication::translate("cadcat", "Thin Revolve"), panel);
        thin->setObjectName(QStringLiteral("revolve_thin"));
        thin->setCheckable(true);
        thin->setChecked(old_def.contains(QStringLiteral("thin")));
        auto *thin_form = new QFormLayout(thin);
        const auto length_box = [thin](double value, const char *object) {
            auto *box = new QDoubleSpinBox(thin);
            box->setObjectName(QString::fromLatin1(object));
            box->setRange(0.0, 100000.0);
            box->setDecimals(3);
            box->setSuffix(QStringLiteral(" mm"));
            box->setValue(value);
            return box;
        };
        // (An expression or a parameter is read as the number it gives.)
        QHash<QString, double> values;
        for (const QJsonValue &p : ask(R"({"query":"parameters"})").array()) {
            values.insert(p.toObject().value(QStringLiteral("name")).toString(), p.toObject().value(QStringLiteral("value")).toDouble());
        }
        const NgPadSettings walls = pad_settings_of(old_def, values);
        auto *thickness1 = length_box(walls.thick ? walls.thickness1 : 1.0, "revolve_thickness1");
        auto *thickness2 = length_box(walls.thick ? walls.thickness2 : 0.0, "revolve_thickness2");
        auto *neutral = new QCheckBox(QCoreApplication::translate("cadcat", "Neutral Fiber"), thin);
        neutral->setChecked(walls.neutral_fiber);
        auto *other_side = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse Side"), thin);
        other_side->setChecked(walls.reverse_side);
        thin_form->addRow(QCoreApplication::translate("cadcat", "Thickness1:"), thickness1);
        thin_form->addRow(QCoreApplication::translate("cadcat", "Thickness2:"), thickness2);
        thin_form->addRow(neutral);
        thin_form->addRow(other_side);
        thickness2->setEnabled(!neutral->isChecked());
        QObject::connect(neutral, &QCheckBox::toggled, panel, [thickness2](bool on) { thickness2->setEnabled(!on); });
        outer->addWidget(thin);
        auto *note = new QLabel(panel);
        note->setObjectName(QStringLiteral("revolve_note"));
        note->setWordWrap(true);
        note->hide();
        outer->addWidget(note);
        outer->addStretch(1);
        auto *buttons = new QHBoxLayout;
        auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), panel);
        ok->setObjectName(QStringLiteral("revolve_ok"));
        auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), panel);
        cancel->setObjectName(QStringLiteral("revolve_cancel"));
        buttons->addStretch(1);
        buttons->addWidget(ok);
        buttons->addWidget(cancel);
        outer->addLayout(buttons);

        NgViewer *viewer = doc.viewer;
        NgDocument *kernel_document = doc.document.get();
        // Makes the feature; with `preview` it is shown and taken back at once, the part never holds it.
        const auto run = [=, this, &doc](bool preview) {
            const auto say = [note](const QString &what) {
                note->setText(what);
                note->setVisible(!what.isEmpty());
            };
            say(QString());
            const int at = profile->currentIndex();
            QString problem;
            QJsonArray profiles;
            if (at >= 0) {
                for (const QString &key : pad_region_keys(sketches.at(at).answer.value(QStringLiteral("regions")).toArray(),
                                                          sketches.at(at).answer.value(QStringLiteral("entities")).toArray())) {
                    profiles.append(QJsonObject{{QStringLiteral("sketch"), sketches.at(at).uid}, {QStringLiteral("region"), key}});
                }
            }
            NgPadSettings walls;
            walls.thick = thin->isChecked();
            walls.thickness1 = thickness1->value();
            walls.thickness2 = thickness2->value();
            walls.neutral_fiber = neutral->isChecked();
            walls.reverse_side = other_side->isChecked();
            // Walls run along the sketch's drawn curves, closed or not.
            QJsonArray curve_ids;
            if (walls.thick && at >= 0) {
                for (const QJsonValue &value : sketches.at(at).answer.value(QStringLiteral("entities")).toArray()) {
                    const QJsonObject entity = value.toObject();
                    const QString type = entity.value(QStringLiteral("type")).toString();
                    if (type != QLatin1String("point") && type != QLatin1String("text")
                        && !entity.value(QStringLiteral("construction")).toBool(false)) {
                        curve_ids.append(entity.value(QStringLiteral("id")).toString());
                    }
                }
            }
            if (at < 0 || axis->count() == 0) {
                problem = QCoreApplication::translate("cadcat", ": choose an axis");
            } else if (walls.thick && curve_ids.isEmpty()) {
                problem = QCoreApplication::translate("cadcat", ": the sketch holds no curve to give a wall");
            } else if (!walls.thick && profiles.isEmpty()) {
                problem = QCoreApplication::translate("cadcat", ": the sketch holds no closed profile");
            }
            if (!problem.isEmpty()) {
                say(feature_name + problem);
                doc.viewer->show_bodies(doc.document->shown_bodies(doc.swapped), false);
                return false;
            }
            const SketchRow &row = sketches.at(at);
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
            QJsonObject thin_def = pad_thin(walls);
            if (thin_def.isEmpty()) {
                def.remove(QStringLiteral("thin"));
                def.insert(QStringLiteral("profiles"), profiles);
            } else {
                thin_def.insert(QStringLiteral("curves"), QJsonObject{{QStringLiteral("sketch"), sketches.at(at).uid},
                                                                      {QStringLiteral("curves"), curve_ids},
                                                                      {QStringLiteral("chain"), true}});
                def.insert(QStringLiteral("thin"), thin_def);
                def.remove(QStringLiteral("profiles"));   // the kernel refuses profiles beside the walls' curves
            }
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
            const auto send = [&doc](const QJsonObject &json) {
                return QJsonDocument::fromJson(QByteArray::fromStdString(
                                                   doc.document->command(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString())))
                    .object();
            };
            QString token;
            try {
                if (preview) {
                    token = send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("begin_command")}}).value(QStringLiteral("token")).toString();
                }
                QJsonObject result;
                QString error;
                try {
                    result = send(command);
                    error = result.value(QStringLiteral("error")).toString();
                } catch (const KernelError &refused) {
                    error = QString::fromStdString(refused.what());
                }
                if (preview) {
                    doc.viewer->show_bodies(doc.document->shown_bodies(doc.swapped), false);
                    for (const char *name : {"restore_command", "discard_command"}) {
                        send(QJsonObject{{QStringLiteral("cmd"), QLatin1String(name)}, {QStringLiteral("token"), token}});
                    }
                }
                if (!error.isEmpty()) {
                    say(feature_name + QStringLiteral(": ") + error);
                    if (!preview && !edit_uid.isEmpty()) {
                        refresh_document(doc, false);
                    }
                    return false;
                }
                if (preview) {
                    return true;
                }
                if (edit_uid.isEmpty()) {
                    const QString made = result.value(QStringLiteral("uid")).toString();
                    // The sketch goes out of the picture, in the same Undo step as the feature.
                    into_last_step(doc, [&] {
                        send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")},
                                         {QStringLiteral("uid"), row.uid}, {QStringLiteral("visible"), false}});
                    });
                    if (born) {
                        doc.empty_bodies.removeAll(doc.work_body);
                        doc.work_body = made + QStringLiteral(".b0");
                        doc.feature_body.insert(made, doc.work_body);
                    } else {
                        doc.feature_body.insert(made, target);
                    }
                    leave_geometrical_set(doc);
                }
                into_last_step(doc, [this, &doc] { save_part_state(doc); });
                return true;
            } catch (const KernelError &error) {
                say(QString::fromStdString(error.what()));
                return false;
            }
        };
        const auto preview = [run] { run(true); };
        // A new feature starts on the first axis it can be made about (a construction line across the profile is passed over).
        const auto offer = [axis, run, edit_uid] {
            for (int i = 0; edit_uid.isEmpty() && axis->isEnabled() && i < axis->count(); ++i) {
                const QSignalBlocker block(axis);
                axis->setCurrentIndex(i);
                if (run(true)) {
                    return;
                }
            }
            if (edit_uid.isEmpty() && axis->isEnabled() && axis->count() > 0) {
                const QSignalBlocker block(axis);
                axis->setCurrentIndex(0);
            }
            run(true);
        };
        for (QDoubleSpinBox *box : {first, second}) {
            QObject::connect(box, &QDoubleSpinBox::valueChanged, panel, preview);
        }
        QObject::connect(profile, &QComboBox::currentIndexChanged, panel, [fill_axes, offer] {
            fill_axes();
            offer();
        });
        QObject::connect(axis, &QComboBox::currentIndexChanged, panel, preview);
        QObject::connect(reverse, &QCheckBox::toggled, panel, preview);
        // The axis chosen stays; only where it no longer works (walls cross it) is another one offered.
        QObject::connect(thin, &QGroupBox::toggled, panel, [run, offer] {
            if (!run(true)) {
                offer();
            }
        });
        for (QDoubleSpinBox *box : {thickness1, thickness2}) {
            QObject::connect(box, &QDoubleSpinBox::valueChanged, panel, preview);
        }
        QObject::connect(neutral, &QCheckBox::toggled, panel, preview);
        QObject::connect(other_side, &QCheckBox::toggled, panel, preview);
        // A straight edge clicked in the view becomes the axis (when the sketch has no axis of its own).
        QObject::connect(viewer, &NgViewer::element_picked, panel, [viewer, kernel_document, axis, picked_edge, fill_axes, preview](const QString &, const QString &, int, const QString &) {
            if (!axis->isEnabled()) {
                return;
            }
            for (const NgViewer::PickedName &name : viewer->picked_names()) {
                if (name.kind == QLatin1String("edge")) {
                    *picked_edge = kernel_document->edge_reference(name.body, name.name, name.ends);
                    fill_axes();
                    preview();
                }
            }
        });
        QObject::connect(cancel, &QPushButton::clicked, panel, [this] { close_revolve(); });
        QObject::connect(ok, &QPushButton::clicked, panel, [this, run, feature_name, edit_uid, &doc] {
            if (!run(true)) {
                return;   // what stands in the way is written in the panel
            }
            if (!run(false)) {
                return;
            }
            close_revolve(false);
            refresh_document(doc, edit_uid.isEmpty());
            activate_workbench(&doc);
            update_part_bar();
            hint_->setText(feature_name + (edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", " added") : QCoreApplication::translate("cadcat", " edited")));
        });
        if (QWidget *old = revolve_dock_->widget()) {
            old->hide();
            old->setParent(nullptr);   // no longer found by name while it waits to be deleted
            old->deleteLater();
        }
        revolve_dock_->setWidget(panel);
        revolve_doc_ = &doc;
        revolve_dock_->show();
        offer();
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::close_revolve(bool restore_picture) {
    close_hole();   // one panel of a feature at a time
    Doc *doc = revolve_doc_;
    revolve_doc_ = nullptr;
    if (doc == nullptr) {
        return;
    }
    if (revolve_dock_ != nullptr) {
        revolve_dock_->hide();
        if (QWidget *old = revolve_dock_->widget()) {
            old->disconnect();
            old->hide();
            old->setParent(nullptr);
            old->deleteLater();   // with it go its connections to the view
        }
    }
    if (std::find(docs_.begin(), docs_.end(), doc) != docs_.end() && doc->viewer != nullptr) {
        doc->viewer->drop_picks();
        if (restore_picture) {
            doc->viewer->show_bodies(doc->document->shown_bodies(doc->swapped), false);
        }
    }
}

} // namespace cadcat
