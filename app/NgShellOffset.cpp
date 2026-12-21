// SPDX-License-Identifier: MIT
//
// The classic Offset Surface Definition (Surface > Offset): Surface, Offset, Reverse Direction, Both sides. The kernel's feature is
// `offset_surface` (core/model/src/features/offset_surface.rs). Repeat object after OK is not made.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardItemModel>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

namespace cadcat {

void NgShell::offset_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    const QString row_at_start = doc->sel_kind == QLatin1String("feature") ? doc->sel_uid : QString();
    NgViewer *viewer = doc->viewer;
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    struct State {
        QString body;    // the surface offset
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
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Offset Surface Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QAbstractSpinBox, QCheckBox, QGroupBox, QPushButton { font-size: 8pt; }"
                                         "QLineEdit, QAbstractSpinBox { min-height: 17px; max-height: 17px; }"
                                         "QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"
                                         "QPushButton { padding: 2px 8px; min-width: 40px; }"));
    dialog->setMinimumWidth(230);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    layout->addLayout(form);
    auto *surface = new QLineEdit(dialog);
    surface->setReadOnly(true);
    surface->setProperty("active", true);
    surface->setPlaceholderText(QCoreApplication::translate("cadcat", "click a surface"));
    form->addRow(QCoreApplication::translate("cadcat", "Surface:"), surface);
    auto *distance = new QDoubleSpinBox(dialog);
    distance->setRange(-1.0e6, 1.0e6);
    distance->setDecimals(3);
    distance->setSuffix(QStringLiteral(" mm"));
    distance->setValue(5.0);
    form->addRow(QCoreApplication::translate("cadcat", "Offset:"), distance);
    auto *parameters = new QGroupBox(QCoreApplication::translate("cadcat", "Parameters"), dialog);
    auto *boxes = new QVBoxLayout(parameters);
    boxes->setContentsMargins(6, 4, 6, 4);
    boxes->setSpacing(2);
    auto *reverse = new QPushButton(QCoreApplication::translate("cadcat", "Reverse Direction"), parameters);
    reverse->setCheckable(true);
    reverse->setAutoDefault(false);
    boxes->addWidget(reverse, 0, Qt::AlignLeft);
    auto *both = new QCheckBox(QCoreApplication::translate("cadcat", "Both sides"), parameters);
    boxes->addWidget(both);
    auto *repeat = new QCheckBox(QCoreApplication::translate("cadcat", "Repeat object after OK"), parameters);
    repeat->setEnabled(false);
    boxes->addWidget(repeat);
    layout->addWidget(parameters);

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

    const auto changed = [state, status] {
        state->dirty = true;
        status->setStyleSheet(QString());
        status->clear();
    };
    connect(distance, &QDoubleSpinBox::valueChanged, dialog, [changed] { changed(); });
    connect(reverse, &QPushButton::toggled, dialog, [changed] { changed(); });
    connect(both, &QCheckBox::toggled, dialog, [changed] { changed(); });
    const auto take_body = [state, surface, changed, name_of](const QString &body) {
        if (body.isEmpty() || (!state->made.isEmpty() && body.section(QLatin1Char('.'), 0, 0) == state->made)) {
            return;   // the preview's own surface
        }
        state->body = body;
        surface->setText(name_of(body.section(QLatin1Char('.'), 0, 0)));
        changed();
    };
    // A feature picked in the tree: its surface.
    const auto take_feature = [doc, take_body](const QString &uid) {
        try {
            const QStringList bodies = uid.isEmpty() ? QStringList() : bodies_of_feature(*doc->document, uid);
            if (!bodies.isEmpty()) {
                take_body(bodies.first());
            }
        } catch (const KernelError &) {
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [viewer, take_body](const QString &, const QString &, int, const QString &) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (!names.empty() && names.back().kind == QLatin1String("face")) {
            take_body(names.back().body);
        }
    });
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, take_feature](const QModelIndex &) {
        // the window's own handler, connected before this one, has noted what the row is; after the click is over
        if (doc->sel_kind == QLatin1String("feature")) {
            QTimer::singleShot(0, dialog, [take_feature, uid = doc->sel_uid] { take_feature(uid); });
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
    const auto apply = [this, doc, state, alive, take_back, edit_uid, distance, reverse, both]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->body.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click the surface to offset");
        }
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("offset_surface")}, {QStringLiteral("body"), state->body},
                        {QStringLiteral("distance"), reverse->isChecked() ? -distance->value() : distance->value()}};
        if (both->isChecked()) {
            def.insert(QStringLiteral("both"), true);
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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Offset surface added") : QCoreApplication::translate("cadcat", "Offset surface edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, viewer, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        viewer->drop_picks();
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what Preview made goes
        }
    });
    viewer->set_chain_picking(false);

    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
            take_body(def.value(QStringLiteral("body")).toString());
            double value = def.value(QStringLiteral("distance")).toDouble();
            if (def.value(QStringLiteral("distance")).isString()) {
                for (const QJsonValue &row : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                    if (row.toObject().value(QStringLiteral("name")).toString() == def.value(QStringLiteral("distance")).toString()) {
                        value = row.toObject().value(QStringLiteral("value")).toDouble();
                    }
                }
            }
            reverse->setChecked(value < 0.0);
            distance->setValue(std::abs(value));
            both->setChecked(def.value(QStringLiteral("both")).toBool(false));
            state->made = edit_uid;
            state->dirty = true;
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
        // The surface selected before the command: a face in the view, else the row of the tree.
        for (const NgViewer::PickedName &pick : held_at_start.picks) {
            if (state->body.isEmpty() && pick.kind == QLatin1String("face")) {
                take_body(pick.body);
            }
        }
        if (state->body.isEmpty()) {
            take_feature(row_at_start);
        }
    }
    dialog->show();   // not modal: the surface is picked meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Offset: click the surface, give the distance"));
}

// Diagnostics (CADCAT_DEBUG_OFFSET=<log file>): says every surface of the opened part (a STEP file of the classic: the source and
// its offsets), offsets the first one 5 mm each way and on both sides, and drives the window with Undo.
void NgShell::debug_offset() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_OFFSET"));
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
    const auto describe = [ask](const QString &body) {
        const QJsonObject found = ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(body)).object().value(QStringLiteral("bodies")).toArray().at(0).toObject();
        const int faces = ask(QStringLiteral(R"({"query":"faces","body":"%1","limit":100000})").arg(body)).object().value(QStringLiteral("faces")).toArray().size();
        const QString box = QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("box"), found.value(QStringLiteral("bounding_box"))}}).toJson(QJsonDocument::Compact));
        return QCoreApplication::translate("cadcat", "%1: %2 faces, area %3, %4").arg(body).arg(faces).arg(found.value(QStringLiteral("area")).toDouble(), 0, 'f', 2).arg(box);
    };
    const QStringList at_start = bodies();
    for (const QString &body : at_start) {
        say(QStringLiteral("surface %1").arg(describe(body)));
    }
    if (at_start.isEmpty()) {
        say(QStringLiteral("no surface"));
        return;
    }
    const QString source = qEnvironmentVariableIsSet("CADCAT_DEBUG_OFFSET_BODY") ? qEnvironmentVariable("CADCAT_DEBUG_OFFSET_BODY") : at_start.first();
    const auto made_now = [&] {
        QStringList out;
        for (const QString &body : bodies()) {
            if (!at_start.contains(body)) {
                out << describe(body);
            }
        }
        return out.join(QStringLiteral(" ; "));
    };
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_OFFSET_LIST")) {
        // Only these distances (comma separated): faces, area, shared and free edges, time; the program ends then.
        for (const QString &text : qEnvironmentVariable("CADCAT_DEBUG_OFFSET_LIST").split(QLatin1Char(','))) {
            QElapsedTimer clock;
            clock.start();
            const QJsonObject made = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                                     {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("offset_surface")}, {QStringLiteral("body"), source},
                                                                                         {QStringLiteral("distance"), text.toDouble()}}}});
            QString what = made.value(QStringLiteral("error")).toString();
            for (const QString &body : bodies()) {
                if (at_start.contains(body)) {
                    continue;
                }
                int shared = 0, open = 0;
                for (const QJsonValue &edge : ask(QStringLiteral(R"({"query":"edges","body":"%1","limit":1000})").arg(body)).object().value(QStringLiteral("edges")).toArray()) {
                    edge.toObject().value(QStringLiteral("name")).toString().contains(QLatin1Char('|')) ? ++shared : ++open;
                }
                QStringList areas;
                for (const QJsonValue &face : ask(QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"limit":1000})").arg(body)).object().value(QStringLiteral("faces")).toArray()) {
                    areas << QString::number(face.toObject().value(QStringLiteral("area")).toDouble(), 'f', 1);
                }
                what += QStringLiteral(" %1 | shared edges %2, other %3 | %4").arg(describe(body), QString::number(shared), QString::number(open), areas.join(QLatin1Char(' ')));
            }
            say(QStringLiteral("d=%1 (%2 ms): %3").arg(text).arg(clock.elapsed()).arg(what));
            if (qEnvironmentVariableIsSet("CADCAT_DEBUG_OFFSET_SHOT")) {
                for (const QString &body : at_start) {
                    run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), body}, {QStringLiteral("visible"), false}});
                }
                refresh_document(*doc, false);
                doc->viewer->fit_all();
                QCoreApplication::processEvents();
                dump_view(qEnvironmentVariable("CADCAT_DEBUG_OFFSET_SHOT"));
                for (size_t i = 0; i < size_t(at_start.size()); ++i) {
                    run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("undo")}});
                }
            }
            if (!made.isEmpty()) {
                run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("undo")}});
            }
        }
        log.close();
        QCoreApplication::exit(0);
        return;
    }
    for (const auto &[value, both] : {std::pair{5.0, false}, std::pair{-5.0, false}, std::pair{-7.0, false}, std::pair{-4.0, false}, std::pair{7.0, false}, std::pair{-12.0, false}, std::pair{5.0, true}}) {
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("offset_surface")}, {QStringLiteral("body"), source}, {QStringLiteral("distance"), value}};
        if (both) {
            def.insert(QStringLiteral("both"), true);
        }
        const QJsonObject made = run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}});
        say(QStringLiteral("offset %1%2: %3 %4").arg(value).arg(both ? QStringLiteral(" both") : QString(), made.value(QStringLiteral("error")).toString(), made_now()));
        for (const QString &body : bodies()) {
            QStringList list;
            for (const QJsonValue &face : ask(QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"limit":100000})").arg(body)).object().value(QStringLiteral("faces")).toArray()) {
                list << QStringLiteral("%1 %2").arg(face.toObject().value(QStringLiteral("surface")).toString()).arg(face.toObject().value(QStringLiteral("area")).toDouble(), 0, 'f', 4);
            }
            say(QStringLiteral("    %1: %2").arg(body, list.join(QStringLiteral(" | "))));
        }
        if (!made.isEmpty()) {
            run(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("undo")}});
        }
    }
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Offset Surface Definition"))) {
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
        say(QStringLiteral("window: surface [%1], offset %2, press %3").arg(dialog->findChildren<QLineEdit *>().value(0)->text(),
                                                                            dialog->findChildren<QDoubleSpinBox *>().value(0)->text(), name));
        for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
            if (shown_as(button->text(), name)) {
                button->click();
            }
        }
        QCoreApplication::processEvents();
    };
    const auto state = [&](const QString &when) {
        say(QStringLiteral("%1: %2 surfaces, undo depth %3 %4").arg(when).arg(bodies().size())
                .arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt()).arg(made_now()));
    };
    const auto again = [&](const char *command) {
        run(QJsonObject{{QStringLiteral("cmd"), QLatin1String(command)}});
        refresh_document(*doc, false);
        rebuild_tree(*doc);
        state(QLatin1String(command));
    };
    NgViewer::PickedName pick;
    pick.body = source;
    pick.kind = QStringLiteral("face");
    pick.name = ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(source)).object().value(QStringLiteral("faces")).toArray().at(0).toObject()
                    .value(QStringLiteral("names")).toArray().at(0).toString();
    offset_dialog(*doc);
    QCoreApplication::processEvents();
    doc->viewer->replay(pick);
    QCoreApplication::processEvents();
    press(QStringLiteral("Preview"));
    press(QStringLiteral("OK"));
    state(QStringLiteral("made"));
    again("undo");
    again("redo");
    const QJsonArray features = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray();
    offset_dialog(*doc, features.last().toObject().value(QStringLiteral("uid")).toString());
    QCoreApplication::processEvents();
    if (QDialog *dialog = window()) {
        dialog->findChildren<QCheckBox *>().value(0)->setChecked(true);
    }
    press(QStringLiteral("OK"));
    state(QStringLiteral("edited to both sides"));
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
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_OFFSET_SHOT")) {
        doc->viewer->fit_all();
        QCoreApplication::processEvents();
        dump_view(qEnvironmentVariable("CADCAT_DEBUG_OFFSET_SHOT"));
    }
}

} // namespace cadcat
