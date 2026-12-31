// SPDX-License-Identifier: MIT
//
// The classic Extract Definition (Surface > Extract): faces of a solid or a surface made a surface of their own. Propagation type
// (point continuity, tangent continuity, none), the elements - a click on a face adds it, a click again takes it out - and
// Complementary mode, which takes all the other faces. The kernel's feature is `extract` (core/model/src/features/extract.rs).
// Extracting edges is not made (Boundary gives the free edges of a surface).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardItemModel>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace cadcat {

void NgShell::extract_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    struct Face {
        QString body;
        QString name;
    };
    struct State {
        QVector<Face> faces;
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto name_of = [query](const QString &uid) {
        try {
            return query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object().value(QStringLiteral("name")).toString(uid);
        } catch (const KernelError &) {
            return uid;
        }
    };

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("extract_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Extract Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QComboBox, QCheckBox, QPushButton { font-size: 8pt; }"
                                         "QLineEdit, QComboBox { min-height: 17px; max-height: 17px; }"
                                         "QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    layout->addLayout(form);
    auto *propagation = new QComboBox(dialog);
    propagation->addItems({QCoreApplication::translate("cadcat", "Point continuity"), QCoreApplication::translate("cadcat", "Tangent continuity"), QCoreApplication::translate("cadcat", "No propagation")});
    propagation->setCurrentIndex(1);
    form->addRow(QCoreApplication::translate("cadcat", "Propagation type:"), propagation);
    auto *elements = new QLineEdit(dialog);
    elements->setReadOnly(true);
    elements->setProperty("active", true);
    elements->setPlaceholderText(QCoreApplication::translate("cadcat", "click faces"));
    elements->setToolTip(QCoreApplication::translate("cadcat", "A click on a face adds it, a click on it again takes it out"));
    form->addRow(QCoreApplication::translate("cadcat", "Element(s) to extract:"), elements);
    auto *support = new QLineEdit(dialog);
    support->setPlaceholderText(QCoreApplication::translate("cadcat", "No selection"));
    support->setEnabled(false);
    support->setProperty(kUnmadeProperty, true);
    form->addRow(QCoreApplication::translate("cadcat", "Support:"), support);
    auto *complementary = new QCheckBox(QCoreApplication::translate("cadcat", "Complementary mode"), dialog);
    layout->addWidget(complementary);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setObjectName(QStringLiteral("form_ok"));
    ok->setDefault(true);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);

    const auto show = [state, elements, name_of] {
        if (state->faces.isEmpty()) {
            elements->clear();
        } else if (state->faces.size() == 1) {
            const Face &face = state->faces.first();
            elements->setText(QCoreApplication::translate("cadcat", "%1\\Face %2").arg(name_of(face.body.section(QLatin1Char('.'), 0, 0)), face.name.section(QLatin1Char(':'), 1)));
        } else {
            elements->setText(QCoreApplication::translate("cadcat", "%1 faces").arg(state->faces.size()));
        }
    };
    const auto changed = [state, status] {
        state->dirty = true;
        status->setStyleSheet(QString());
        status->clear();
    };
    connect(propagation, &QComboBox::currentIndexChanged, dialog, [changed] { changed(); });
    connect(complementary, &QCheckBox::toggled, dialog, [changed] { changed(); });
    // A face clicked: into the list, or out of it. Faces of one body only: one of another body starts the list afresh.
    const auto take_face = [state, show, changed](const QString &body, const QString &name) {
        if (!state->made.isEmpty() && body.section(QLatin1Char('.'), 0, 0) == state->made) {
            return;   // the preview's own surface
        }
        if (!state->faces.isEmpty() && state->faces.first().body != body) {
            state->faces.clear();
        }
        const auto found = std::find_if(state->faces.begin(), state->faces.end(), [&name](const Face &face) { return face.name == name; });
        if (found != state->faces.end()) {
            state->faces.erase(found);
        } else {
            state->faces.append(Face{body, name});
        }
        changed();
        show();
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_face](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty() && names.back().kind == QLatin1String("face")) {
            take_face(names.back().body, names.back().name);
        }
    });

    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto take_back = [this, doc, state, alive, edit_uid] {
        if (!state->preview || !alive()) {
            return;
        }
        try {
            doc->document->command(R"({"cmd":"undo"})");
        } catch (const KernelError &) {
        }
        state->preview = false;
        if (edit_uid.isEmpty()) {
            state->made.clear();
        }
        rebuild_tree(*doc);
        refresh_document(*doc, false);
    };
    // The surface as the dialog stands: "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, edit_uid, propagation, complementary]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->faces.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click the face(s) to extract");
        }
        QJsonArray list;
        for (const Face &face : state->faces) {
            list.append(QJsonObject{{QStringLiteral("body"), face.body}, {QStringLiteral("face"), face.name}});
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("extract")}, {QStringLiteral("elements"), list},
                        {QStringLiteral("propagation"), propagation->currentIndex()}};
        if (complementary->isChecked()) {
            def.insert(QStringLiteral("complementary"), true);
        }
        take_back();
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        const auto features = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object()
                .value(QStringLiteral("features")).toArray().size();
        };
        try {
            const auto before = features();
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed surface leaves nothing behind
                }
                rebuild_tree(*doc);
                refresh_document(*doc, false);
                return error;
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            if (edit_uid.isEmpty()) {
                add_to_active_set(*doc);
            }
            rebuild_tree(*doc);
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const auto placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };
    const auto say = [status](const QString &error) {
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the surface as it would be") : error);
    };
    connect(preview, &QPushButton::clicked, dialog, [apply, say] { say(apply()); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say, state, doc, alive, edit_uid] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Extract added") : QCoreApplication::translate("cadcat", "Extract edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, viewer, state, alive, take_back, dialog] {
        if (!alive()) {
            return;
        }
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what Preview made goes
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
            state->made = edit_uid;
            for (const QJsonValue &value : def.value(QStringLiteral("elements")).toArray()) {
                state->faces.append(Face{value.toObject().value(QStringLiteral("body")).toString(), value.toObject().value(QStringLiteral("face")).toString()});
            }
            propagation->setCurrentIndex(def.value(QStringLiteral("propagation")).toInt(0));
            complementary->setChecked(def.value(QStringLiteral("complementary")).toBool(false));
            state->dirty = true;
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        // Faces selected before the command.
        for (const NgViewer::PickedName &pick : held_at_start.picks) {
            if (pick.kind == QLatin1String("face")) {
                take_face(pick.body, pick.name);
            }
        }
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Extract: click the face(s) of a solid or a surface"));
}

// Diagnostics (CADCAT_DEBUG_EXTRACT=<log file>): on the first body of the opened part, each propagation from its first
// face, plain and complementary, said as faces and area; then the window: OK, Undo, Redo, edit, Preview and Cancel.
void NgShell::debug_extract() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_EXTRACT"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto run = [doc, say](const QJsonObject &command) {
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
        } catch (const KernelError &error) {
            say(QStringLiteral("kernel: %1").arg(QString::fromStdString(error.what())));
            return QJsonObject();
        }
    };
    const auto bodies = [ask] {
        QStringList uids;
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies"})")).array()) {
            uids << body.toObject().value(QStringLiteral("uid")).toString();
        }
        return uids;
    };
    const auto faces_of = [ask](const QString &body) {
        return ask(QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"limit":100000})").arg(body)).object().value(QStringLiteral("faces")).toArray();
    };
    const auto describe = [ask, faces_of](const QString &body) {
        const QJsonArray found = ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(body)).object().value(QStringLiteral("bodies")).toArray();
        return QCoreApplication::translate("cadcat", "%1 faces, area %2").arg(faces_of(body).size()).arg(found.at(0).toObject().value(QStringLiteral("area")).toDouble(), 0, 'f', 2);
    };
    const QStringList at_start = bodies();
    if (at_start.isEmpty()) {
        say(QStringLiteral("no body"));
        return;
    }
    const QString source = at_start.first();
    const QJsonArray faces = faces_of(source);
    say(QStringLiteral("source %1: %2").arg(source, describe(source)));
    QStringList names;
    for (const QJsonValue &value : faces) {
        const QJsonObject face = value.toObject();
        names << face.value(QStringLiteral("names")).toArray().first().toString();
        say(QStringLiteral("  face %1: %2, area %3, %4").arg(names.size() - 1).arg(face.value(QStringLiteral("surface")).toString())
                .arg(face.value(QStringLiteral("area")).toDouble(), 0, 'f', 2).arg(names.last()));
    }
    for (int face = 0; face < names.size(); ++face) {
        QStringList line;
        for (int way = 0; way < 3; ++way) {
            for (int rest = 0; rest < 2; ++rest) {
                const QJsonObject def{{QStringLiteral("type"), QStringLiteral("extract")},
                                      {QStringLiteral("elements"), QJsonArray{QJsonObject{{QStringLiteral("body"), source}, {QStringLiteral("face"), names.at(face)}}}},
                                      {QStringLiteral("propagation"), way}, {QStringLiteral("complementary"), rest == 1}};
                const QJsonObject made = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}});
                const QString error = made.value(QStringLiteral("error")).toString();
                QString what = error;
                for (const QString &body : bodies()) {
                    if (!at_start.contains(body)) {
                        what = describe(body);
                    }
                }
                line << QStringLiteral("%1%2: %3").arg(way).arg(rest == 1 ? QStringLiteral("c") : QString(), what);
                if (!made.isEmpty()) {
                    run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("undo")}});
                }
            }
        }
        say(QStringLiteral("from face %1 -> %2").arg(face).arg(line.join(QStringLiteral(" | "))));
    }
    const auto state = [&](const QString &when) {
        QStringList fresh;
        for (const QString &body : bodies()) {
            if (!at_start.contains(body)) {
                fresh << describe(body);
            }
        }
        say(QStringLiteral("%1: %2 bodies [%3], undo depth %4").arg(when).arg(bodies().size()).arg(fresh.join(QStringLiteral("; ")))
                .arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt()));
    };
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Extract Definition"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto press = [&](const QString &name) {
        QDialog *dialog = window();
        if (dialog == nullptr) {
            say(QStringLiteral("no window"));
            return;
        }
        say(QStringLiteral("window: element [%1], %2, press %3").arg(dialog->findChildren<QLineEdit *>().value(0)->text(),
                                                                     dialog->findChildren<QComboBox *>().value(0)->currentText(), name));
        for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
            if (shown_as(button->text(), name)) {
                button->click();
            }
        }
        QCoreApplication::processEvents();
    };
    const auto again = [&](const char *command) {
        run(QJsonObject{{QStringLiteral("cmd"), QLatin1String(command)}});
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        state(QLatin1String(command));
    };
    extract_dialog(*doc);
    QCoreApplication::processEvents();
    for (int click = 0; click < 2; ++click) {   // two faces clicked, as the view hands a click on
        NgViewer::PickedName pick;
        pick.body = source;
        pick.kind = QStringLiteral("face");
        pick.name = names.at(click);
        doc->viewer->replay(pick);
        QCoreApplication::processEvents();
    }
    press(QStringLiteral("OK"));
    if (QDialog *dialog = window()) {
        dialog->reject();
    }
    // The window opened on an extract made by command, as a double click on it in the tree opens it.
    const QString uid = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                        {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("extract")},
                                                                            {QStringLiteral("elements"), QJsonArray{QJsonObject{{QStringLiteral("body"), source}, {QStringLiteral("face"), names.first()}}}},
                                                                            {QStringLiteral("propagation"), 2}}}})
                            .value(QStringLiteral("uid")).toString();
    add_to_active_set(*doc);
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    state(QStringLiteral("made"));
    again("undo");
    again("redo");
    extract_dialog(*doc, uid);
    QCoreApplication::processEvents();
    if (QDialog *dialog = window()) {
        dialog->findChildren<QCheckBox *>().value(0)->setChecked(true);
    }
    press(QStringLiteral("Preview"));
    state(QStringLiteral("previewed complementary"));
    press(QStringLiteral("Cancel"));
    state(QStringLiteral("cancelled"));
    extract_dialog(*doc, uid);
    QCoreApplication::processEvents();
    if (QDialog *dialog = window()) {
        dialog->findChildren<QCheckBox *>().value(0)->setChecked(true);
    }
    press(QStringLiteral("OK"));
    state(QStringLiteral("edited complementary"));
    QStringList rows;
    const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            rows << index.data(Qt::DisplayRole).toString();
            walk(index);
        }
    };
    walk(QModelIndex());
    say(QStringLiteral("tree: %1").arg(rows.join(QStringLiteral(", "))));
}

} // namespace cadcat
