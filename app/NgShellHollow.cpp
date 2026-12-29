// SPDX-License-Identifier: MIT
//
// The classic Shell Definition: Default inside thickness, Default outside thickness, Faces to remove (faces picked in the view while the dialog stays open,
// or already picked when the command starts) and Propagate faces to remove. The kernel's `shell` takes `inside` and `outside` (one of them above zero),
// the faces to remove (none: a closed void) and `tangent_chain`. Other thickness faces and the deviation parameters are left out (the kernel
// has one wall thickness for the whole shell).

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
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

void NgShell::insert_shell() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        shell_dialog(*doc, QString());
    }
}

void NgShell::shell_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    close_form();   // a form before this one takes its preview back first
    struct State {
        QStringList faces;           // the faces to remove
        QString body;
        QJsonObject old_def;
        QJsonValue inside_value, outside_value;   // the thicknesses as the feature has them (a number, or the name of a parameter)
        double inside_number = -1, outside_number = -1;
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

    double inside = 3.0, outside = 0.0;
    bool propagate = true;
    if (!edit_uid.isEmpty()) {
        try {
            state->old_def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        const QJsonObject &def = state->old_def;
        state->body = def.value(QStringLiteral("body")).toString();
        for (const QJsonValue &face : def.value(QStringLiteral("faces")).toArray()) {
            state->faces << face.toString();
        }
        propagate = def.value(QStringLiteral("tangent_chain")).toBool(true);
        state->inside_value = def.value(QStringLiteral("inside"));
        state->outside_value = def.value(QStringLiteral("outside"));
        inside = state->inside_number = number_of(state->inside_value, 0.0);
        outside = state->outside_number = number_of(state->outside_value, 0.0);
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Shell Definition"));
    auto *layout = new QVBoxLayout(dialog);
    dialog->setProperty("previews_in_document", true);
    auto *heading = new QLabel(dialog->windowTitle(), dialog);
    heading->setStyleSheet(QStringLiteral("font-weight: 600;"));
    layout->addWidget(heading);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    const auto make_length = [dialog](double value) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setRange(0.0, 100000.0);
        box->setDecimals(3);
        box->setSuffix(QStringLiteral(" mm"));
        box->setValue(value);
        return box;
    };
    auto *inside_box = make_length(inside);
    form->addRow(QCoreApplication::translate("cadcat", "Default inside thickness:"), inside_box);
    auto *outside_box = make_length(outside);
    form->addRow(QCoreApplication::translate("cadcat", "Default outside thickness:"), outside_box);

    auto *faces_edit = new QLineEdit(dialog);
    faces_edit->setReadOnly(true);
    faces_edit->setPlaceholderText(QCoreApplication::translate("cadcat", "pick the faces to remove in the view"));
    auto *clear = new QPushButton(QCoreApplication::translate("cadcat", "Clear"), dialog);
    clear->setToolTip(QCoreApplication::translate("cadcat", "Forget the picked faces (a shell without any is a closed void)"));
    auto *faces_row = new QHBoxLayout;
    faces_row->addWidget(faces_edit, 1);
    faces_row->addWidget(clear);
    form->addRow(QCoreApplication::translate("cadcat", "Faces to remove:"), faces_row);

    auto *propagate_box = new QCheckBox(QCoreApplication::translate("cadcat", "Propagate faces to remove"), dialog);
    propagate_box->setChecked(propagate);
    propagate_box->setToolTip(QCoreApplication::translate("cadcat", "Faces that continue a removed face smoothly are removed with it"));
    layout->addWidget(propagate_box);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);

    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setDefault(true);
    ok->setObjectName(QStringLiteral("form_ok"));
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);
    layout->addStretch();   // in the panel on the right the form stays at the top

    const auto show_faces = [state, faces_edit] {
        faces_edit->setText(state->faces.isEmpty() ? QString() : QCoreApplication::translate("cadcat", "%1 face(s)").arg(state->faces.size()));
    };
    const auto take_picks = [state, viewer, status, show_faces] {
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            if (name.kind != QLatin1String("face")) {
                continue;
            }
            if (!state->body.isEmpty() && state->body != name.body) {
                status->setText(QCoreApplication::translate("cadcat", "A shell works on one body: that face belongs to another one"));
                continue;
            }
            state->body = name.body;
            if (!state->faces.contains(name.name)) {
                state->faces << name.name;
                state->dirty = true;
            }
        }
        show_faces();
    };
    show_faces();
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    connect(clear, &QPushButton::clicked, dialog, [state, viewer, show_faces] {
        state->faces.clear();
        if (state->old_def.isEmpty()) {
            state->body.clear();
        }
        state->dirty = true;
        viewer->drop_picks();
        show_faces();
    });
    for (QDoubleSpinBox *box : {inside_box, outside_box}) {
        connect(box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
    }
    connect(propagate_box, &QCheckBox::toggled, dialog, [state] { state->dirty = true; });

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
    // The shell as the dialog stands, made in the kernel: "" when it worked, else what the kernel said.
    const auto apply = [this, doc, state, inside_box, outside_box, propagate_box, edit_uid, alive, take_back, viewer]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->body.isEmpty()) {
            // a shell without faces to remove is a closed void, but it still needs its body: the one the tree has as the work object
            const QStringList bodies = body_uids_in(*doc->document);
            if (bodies.size() != 1) {
                return QCoreApplication::translate("cadcat", "Pick the faces to remove in the view first");
            }
            state->body = bodies.first();
        }
        if (inside_box->value() <= 0.0 && outside_box->value() <= 0.0) {
            return QCoreApplication::translate("cadcat", "One of the thicknesses must be more than zero");
        }
        take_back();
        const auto kept = [](const QJsonValue &original, double number, double now) {
            return original.isString() && std::abs(now - number) < 1e-9 ? original : QJsonValue(now);
        };
        QJsonObject def = state->old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("shell")}} : state->old_def;
        def.insert(QStringLiteral("body"), state->body);
        def.insert(QStringLiteral("faces"), QJsonArray::fromStringList(state->faces));
        def.insert(QStringLiteral("inside"), kept(state->inside_value, state->inside_number, inside_box->value()));
        def.insert(QStringLiteral("outside"), kept(state->outside_value, state->outside_number, outside_box->value()));
        def.insert(QStringLiteral("tangent_chain"), propagate_box->isChecked());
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
                    doc->document->command(R"({"cmd":"undo"})");   // a failed shell leaves nothing behind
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
                       + QCoreApplication::translate("cadcat", "\nTry a thinner wall, or other faces to remove.");
            }
            if (viewer != nullptr) {
                viewer->set_places({});
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            refresh_document(*doc, false);
            // the kernel's warnings (a wall thinner than asked, a place left solid) are said, though the shell stands
            const QJsonArray warnings = result.value(QStringLiteral("warnings")).toArray();
            if (!warnings.isEmpty()) {
                QStringList words;
                for (const QJsonValue &warning : warnings) {
                    words << (warning.isString() ? warning.toString() : warning.toObject().value(QStringLiteral("message")).toString());
                }
                return QCoreApplication::translate("cadcat", "Warning: ") + words.join(QStringLiteral(" "));
            }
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
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the shell as it would be") : error);
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, status, state, doc, edit_uid, alive] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty() && !error.startsWith(QCoreApplication::translate("cadcat", "Warning: "))) {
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
            // what the program writes beside the design belongs to the command's Undo step
            into_last_step(*doc, [this, doc] { save_part_state(*doc); });
            refresh_document(*doc, false);
            activate_workbench(doc);
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Shell added") : QCoreApplication::translate("cadcat", "Shell edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, dialog, state, viewer, alive, take_back] {
        if (alive()) {
            QObject::disconnect(viewer, nullptr, dialog, nullptr);   // a closed form hears no more clicks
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
    viewer->set_chain_picking(true);   // every click adds: no Ctrl needed for the next face
    dock_form(dialog);   // not modal: the faces are picked meanwhile
}

} // namespace cadcat
