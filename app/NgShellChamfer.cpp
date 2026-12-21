// SPDX-License-Identifier: MIT
//
// The classic Chamfer Definition: Mode (Length1/Angle or Length1/Length2), the lengths and the angle, Object(s) to chamfer (edges or faces picked in the view
// while the dialog stays open, or already picked when the command starts), Propagation (Tangency / Minimal), Reverse and Preview.
// The kernel's `chamfer` feature takes `distance_angle` (the angle in radians, measured from the first face) and `two_distances`.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

namespace cadcat {

void NgShell::insert_chamfer() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        chamfer_dialog(*doc, QString());
    }
}

void NgShell::chamfer_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    struct State {
        QStringList edges;
        QStringList faces;
        QString body;
        QJsonObject old_def;
        QJsonValue v1, v2, va;     // the lengths and the angle as the feature has them (a number, or the name of a parameter)
        double n1 = -1, n2 = -1, na = -1;   // and their values: left as they are, the parameters stay
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };

    // A value the feature keeps as a parameter's name is shown by its value.
    const auto number_of = [&query](const QJsonValue &value, double fallback) {
        if (!value.isString()) {
            return value.toDouble(fallback);
        }
        for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
            if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                return p.toObject().value(QStringLiteral("value")).toDouble(fallback);
            }
        }
        return fallback;
    };
    int mode = 0;   // 0 Length1/Angle, 1 Length1/Length2
    double length1 = 1.0, length2 = 1.0, angle = 45.0;
    bool tangency = true, reverse = false;
    if (!edit_uid.isEmpty()) {
        try {
            state->old_def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        // the general form (sets) or the short one (edges and size at the top)
        QJsonObject set = state->old_def.value(QStringLiteral("sets")).toArray().at(0).toObject();
        if (set.isEmpty()) {
            set = state->old_def;
        }
        state->body = state->old_def.value(QStringLiteral("body")).toString();
        for (const QJsonValue &edge : set.value(QStringLiteral("edges")).toArray()) {
            state->edges << edge.toString();
        }
        for (const QJsonValue &face : set.value(QStringLiteral("faces")).toArray()) {
            state->faces << face.toString();
        }
        tangency = set.value(QStringLiteral("tangent_chain")).toBool(true);
        reverse = set.value(QStringLiteral("flip")).toBool(false);
        const QJsonObject size = set.value(QStringLiteral("size")).toObject();
        const QString type = size.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("two_distances")) {
            mode = 1;
            state->v1 = size.value(QStringLiteral("distance1"));
            state->v2 = size.value(QStringLiteral("distance2"));
            length1 = state->n1 = number_of(state->v1, 1.0);
            length2 = state->n2 = number_of(state->v2, 1.0);
        } else if (type == QLatin1String("distance_angle")) {
            state->v1 = size.value(QStringLiteral("distance"));
            state->va = size.value(QStringLiteral("angle"));
            length1 = state->n1 = number_of(state->v1, 1.0);
            angle = number_of(state->va, M_PI / 4.0) * 180.0 / M_PI;
            state->na = angle;
        } else {
            length1 = length2 = number_of(size.value(QStringLiteral("distance")), 1.0);   // equal_distance
            mode = 1;
        }
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Chamfer Definition"));
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    auto *mode_box = new QComboBox(dialog);
    mode_box->addItems({QCoreApplication::translate("cadcat", "Length1/Angle"), QCoreApplication::translate("cadcat", "Length1/Length2")});
    mode_box->setCurrentIndex(mode);
    form->addRow(QCoreApplication::translate("cadcat", "Mode:"), mode_box);

    const auto make_length = [dialog](double value) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setRange(0.001, 100000.0);
        box->setDecimals(3);
        box->setSuffix(QStringLiteral(" mm"));
        box->setValue(value);
        return box;
    };
    auto *length1_box = make_length(length1);
    form->addRow(QCoreApplication::translate("cadcat", "Length 1:"), length1_box);
    auto *length2_box = make_length(length2);
    auto *length2_label = new QLabel(QCoreApplication::translate("cadcat", "Length 2:"), dialog);
    form->addRow(length2_label, length2_box);
    auto *angle_box = new QDoubleSpinBox(dialog);
    angle_box->setRange(0.1, 89.9);
    angle_box->setDecimals(2);
    angle_box->setSuffix(QStringLiteral(" deg"));
    angle_box->setValue(angle);
    auto *angle_label = new QLabel(QCoreApplication::translate("cadcat", "Angle:"), dialog);
    form->addRow(angle_label, angle_box);
    const auto show_mode = [mode_box, length2_box, length2_label, angle_box, angle_label, dialog] {
        const bool two = mode_box->currentIndex() == 1;
        length2_box->setVisible(two);
        length2_label->setVisible(two);
        angle_box->setVisible(!two);
        angle_label->setVisible(!two);
        dialog->adjustSize();
    };
    show_mode();

    auto *objects = new QLineEdit(dialog);
    objects->setReadOnly(true);
    objects->setPlaceholderText(QCoreApplication::translate("cadcat", "pick edges or faces in the view"));
    auto *clear = new QPushButton(QCoreApplication::translate("cadcat", "Clear"), dialog);
    clear->setToolTip(QCoreApplication::translate("cadcat", "Forget the picked elements"));
    auto *objects_row = new QHBoxLayout;
    objects_row->addWidget(objects, 1);
    objects_row->addWidget(clear);
    form->addRow(QCoreApplication::translate("cadcat", "Object(s) to chamfer:"), objects_row);

    auto *propagation = new QComboBox(dialog);
    propagation->addItems({QCoreApplication::translate("cadcat", "Tangency"), QCoreApplication::translate("cadcat", "Minimal")});
    propagation->setCurrentIndex(tangency ? 0 : 1);
    form->addRow(QCoreApplication::translate("cadcat", "Propagation:"), propagation);

    auto *reverse_box = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse"), dialog);
    reverse_box->setChecked(reverse);
    reverse_box->setToolTip(QCoreApplication::translate("cadcat", "Measure Length 1 on the other face of the edge"));
    layout->addWidget(reverse_box);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);

    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setDefault(true);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto show_objects = [state, objects] {
        QStringList parts;
        if (!state->edges.isEmpty()) {
            parts << QCoreApplication::translate("cadcat", "%1 edge(s)").arg(state->edges.size());
        }
        if (!state->faces.isEmpty()) {
            parts << QCoreApplication::translate("cadcat", "%1 face(s)").arg(state->faces.size());
        }
        objects->setText(parts.join(QStringLiteral(", ")));
    };
    // What is picked in the view joins the list (edges and faces of one body).
    const auto take_picks = [state, viewer, status, show_objects] {
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            const bool is_edge = name.kind == QLatin1String("edge");
            if (!is_edge && name.kind != QLatin1String("face")) {
                continue;
            }
            if (!state->body.isEmpty() && state->body != name.body) {
                status->setText(QCoreApplication::translate("cadcat", "A chamfer works on one body: that element belongs to another one"));
                continue;
            }
            state->body = name.body;
            QStringList &list = is_edge ? state->edges : state->faces;
            if (!list.contains(name.name)) {
                list << name.name;
                state->dirty = true;
            }
        }
        show_objects();
    };
    show_objects();
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    connect(clear, &QPushButton::clicked, dialog, [state, viewer, show_objects] {
        state->edges.clear();
        state->faces.clear();
        if (state->old_def.isEmpty()) {
            state->body.clear();
        }
        state->dirty = true;
        viewer->drop_picks();
        show_objects();
    });
    for (QDoubleSpinBox *box : {length1_box, length2_box, angle_box}) {
        connect(box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
    }
    connect(mode_box, &QComboBox::currentIndexChanged, dialog, [state, show_mode] { state->dirty = true; show_mode(); });
    connect(propagation, &QComboBox::currentIndexChanged, dialog, [state] { state->dirty = true; });
    connect(reverse_box, &QCheckBox::toggled, dialog, [state] { state->dirty = true; });

    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto take_back = [this, doc, state, alive] {
        if (!state->preview || !alive()) {
            return;
        }
        try {
            doc->document->command(R"({"cmd":"undo"})");
        } catch (const KernelError &) {
        }
        state->preview = false;
        state->made.clear();
        refresh_document(*doc, false);
    };
    // The chamfer as the dialog stands, made in the kernel: "" when it worked, else what the kernel said.
    const auto apply = [this, doc, state, mode_box, length1_box, length2_box, angle_box, propagation, reverse_box, edit_uid, alive, take_back, viewer]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->edges.isEmpty() && state->faces.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Pick the edges or the faces to chamfer in the view first");
        }
        if (state->body.isEmpty()) {
            return QCoreApplication::translate("cadcat", "The elements name no body");
        }
        take_back();
        // a value left as it was stays the parameter it is; a new one is a number
        const auto kept = [](const QJsonValue &original, double number, double now) {
            return original.isString() && std::abs(now - number) < 1e-9 ? original : QJsonValue(now);
        };
        QJsonObject size;
        if (mode_box->currentIndex() == 1) {
            size = QJsonObject{{QStringLiteral("type"), QStringLiteral("two_distances")},
                               {QStringLiteral("distance1"), kept(state->v1, state->n1, length1_box->value())},
                               {QStringLiteral("distance2"), kept(state->v2, state->n2, length2_box->value())}};
        } else {
            size = QJsonObject{{QStringLiteral("type"), QStringLiteral("distance_angle")},
                               {QStringLiteral("distance"), kept(state->v1, state->n1, length1_box->value())},
                               {QStringLiteral("angle"), kept(state->va, state->na, angle_box->value()) .isString() ? state->va : QJsonValue(angle_box->value() * M_PI / 180.0)}};
        }
        QJsonObject set{{QStringLiteral("size"), size},
                        {QStringLiteral("tangent_chain"), propagation->currentIndex() == 0},
                        {QStringLiteral("flip"), reverse_box->isChecked()}};
        if (!state->edges.isEmpty()) {
            set.insert(QStringLiteral("edges"), QJsonArray::fromStringList(state->edges));
        }
        if (!state->faces.isEmpty()) {
            set.insert(QStringLiteral("faces"), QJsonArray::fromStringList(state->faces));
        }
        QJsonObject def = state->old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("chamfer")}} : state->old_def;
        for (const QString &key : {QStringLiteral("edges"), QStringLiteral("size"), QStringLiteral("flip")}) {
            def.remove(key);   // the short form's own fields: the set says it all
        }
        def.insert(QStringLiteral("body"), state->body);
        def.insert(QStringLiteral("sets"), QJsonArray{set});
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        const auto features = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object()
                .value(QStringLiteral("features")).toArray().size();
        };
        try {
            const int before = features();
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed chamfer leaves nothing behind
                }
                refresh_document(*doc, false);
                const QJsonObject notice = result.value(QStringLiteral("error_notice")).toObject();
                QString words = notice.value(QStringLiteral("message")).toString();
                if (words.isEmpty()) {
                    words = error;
                }
                std::vector<NgViewer::Place> places;
                for (const QJsonValue &value : notice.value(QStringLiteral("places")).toArray()) {
                    const QJsonObject place = value.toObject();
                    places.push_back({place.value(QStringLiteral("kind")).toString(), place.value(QStringLiteral("body")).toString(),
                                      place.value(QStringLiteral("name")).toString()});
                }
                if (viewer != nullptr) {
                    viewer->set_places(places);
                }
                return words + (places.empty() ? QString() : QCoreApplication::translate("cadcat", "\n(The elements it is about are red in the view.)"))
                       + QCoreApplication::translate("cadcat", "\nTry smaller lengths, or the other Propagation (Tangency or Minimal).");
            }
            if (viewer != nullptr) {
                viewer->set_places({});
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            if (placed >= 0) {
                text = text.left(placed);
            }
            return text;
        }
        return QString();
    };

    connect(preview, &QPushButton::clicked, dialog, [apply, status] {
        const QString error = apply();
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the chamfer as it would be") : error);
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, status, state, doc, edit_uid, alive] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                status->setStyleSheet(QStringLiteral("color: #b00020;"));
                status->setText(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            if (edit_uid.isEmpty() && !state->made.isEmpty()) {
                doc->feature_body.insert(state->made, state->body);   // the body the tree files it under
            }
            refresh_document(*doc, false);
            activate_workbench(doc);
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Chamfer added") : QCoreApplication::translate("cadcat", "Chamfer edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, state, viewer, alive, take_back] {
        if (alive()) {
            viewer->set_chain_picking(false);
            viewer->drop_picks();
            viewer->set_places({});
            if (!state->committed) {
                take_back();   // Cancel or the window's close: what Preview made goes
            }
        }
    });

    if (edit_uid.isEmpty()) {
        take_picks();   // what is already picked when the command starts goes straight into the list
    }
    viewer->set_chain_picking(true);   // every click adds: no Ctrl needed for the next edge
    dialog->show();
}

} // namespace cadcat
