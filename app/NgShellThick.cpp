// SPDX-License-Identifier: MIT
//
// The classic ThickSurface Definition (Part Design, Surface-Based Features): a surface made a solid by a first offset along its normals
// and a second one against them, with Reverse Direction. The surface stays; the solid is a new body (the first one is the PartBody).
// The kernel's feature is `thicken`, with `back` for the second offset (core/model/src/features/thicken.rs). The More>> part of
// The classic window is not made.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgTreeModel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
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
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

namespace cadcat {

void NgShell::thick_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    const QString row_at_start = doc->sel_kind == QLatin1String("feature") ? doc->sel_uid : QString();
    NgViewer *viewer = doc->viewer;
    struct State {
        QString body;    // the surface thickened
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
        QJsonValue kept_first, kept_second;   // an edited feature's own numbers (parameters' names), kept while unchanged
        double shown_first = 0, shown_second = 0;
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
    const auto is_solid = [query](const QString &body) {
        for (const QJsonValue &value : query(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
            if (value.toObject().value(QStringLiteral("uid")).toString() == body) {
                return value.toObject().value(QStringLiteral("kind")).toString() == QLatin1String("solid");
            }
        }
        return false;
    };

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "ThickSurface Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QLineEdit, QAbstractSpinBox, QPushButton { font-size: 8pt; }"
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
    const auto offset_box = [dialog](double value) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setRange(-1.0e6, 1.0e6);
        box->setDecimals(3);
        box->setSuffix(QStringLiteral(" mm"));
        box->setValue(value);
        return box;
    };
    auto *first = offset_box(3.0);
    form->addRow(QCoreApplication::translate("cadcat", "First Offset:"), first);
    auto *second = offset_box(0.0);
    form->addRow(QCoreApplication::translate("cadcat", "Second Offset:"), second);
    auto *surface = new QLineEdit(dialog);
    surface->setReadOnly(true);
    surface->setProperty("active", true);
    surface->setPlaceholderText(QCoreApplication::translate("cadcat", "click a surface"));
    form->addRow(QCoreApplication::translate("cadcat", "Object to offset:"), surface);
    auto *reverse = new QPushButton(QCoreApplication::translate("cadcat", "Reverse Direction"), dialog);
    reverse->setCheckable(true);
    reverse->setAutoDefault(false);
    layout->addWidget(reverse, 0, Qt::AlignLeft);
    auto *more = new QPushButton(QCoreApplication::translate("cadcat", "More>>"), dialog);
    more->setEnabled(false);
    more->setAutoDefault(false);
    layout->addWidget(more, 0, Qt::AlignRight);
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
    connect(first, &QDoubleSpinBox::valueChanged, dialog, [changed] { changed(); });
    connect(second, &QDoubleSpinBox::valueChanged, dialog, [changed] { changed(); });
    connect(reverse, &QPushButton::toggled, dialog, [changed] { changed(); });
    const auto take_body = [state, surface, changed, name_of, is_solid, status](const QString &body) {
        if (body.isEmpty() || (!state->made.isEmpty() && body.section(QLatin1Char('.'), 0, 0) == state->made)) {
            return;   // the preview's own solid
        }
        if (is_solid(body)) {
            status->setStyleSheet(QString());
            status->setText(QCoreApplication::translate("cadcat", "%1 is a solid: click a surface").arg(name_of(body.section(QLatin1Char('.'), 0, 0))));
            return;
        }
        state->body = body;
        surface->setText(name_of(body.section(QLatin1Char('.'), 0, 0)));
        changed();
    };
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
    // The solid as the dialog stands: "" when it worked, else what to say.
    const auto apply = [this, doc, state, alive, take_back, edit_uid, first, second, reverse]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->body.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click the surface to offset");
        }
        // Reverse Direction swaps the sides: the first offset then goes against the normals.
        const auto number = [](QDoubleSpinBox *box, const QJsonValue &kept, double shown) {
            return !kept.isUndefined() && !kept.isNull() && std::abs(box->value() - shown) < 1e-9 ? kept : QJsonValue(box->value());
        };
        const QJsonValue along = number(reverse->isChecked() ? second : first, reverse->isChecked() ? state->kept_second : state->kept_first,
                                        reverse->isChecked() ? state->shown_second : state->shown_first);
        const QJsonValue against = number(reverse->isChecked() ? first : second, reverse->isChecked() ? state->kept_first : state->kept_second,
                                          reverse->isChecked() ? state->shown_first : state->shown_second);
        QJsonObject def{{QStringLiteral("type"), QStringLiteral("thicken")}, {QStringLiteral("bodies"), QJsonArray{state->body}},
                        {QStringLiteral("thickness"), along}, {QStringLiteral("operation"), QStringLiteral("new_body")}};
        if (against.isString() || std::abs(against.toDouble()) > 1e-9) {
            def.insert(QStringLiteral("back"), against);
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
                    doc->document->command(R"({"cmd":"undo"})");   // a failed solid leaves nothing behind
                }
                rebuild_tree(*doc);
                refresh_document(*doc, false);
                return error;
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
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
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the solid as it would be") : error);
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
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "ThickSurface added") : QCoreApplication::translate("cadcat", "ThickSurface edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [viewer, state, alive, take_back] {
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
            take_body(def.value(QStringLiteral("bodies")).toArray().at(0).toString());
            const auto number = [query](const QJsonValue &value) {
                if (value.isString()) {
                    for (const QJsonValue &row : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                        if (row.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                            return row.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                return value.toDouble();
            };
            state->kept_first = def.value(QStringLiteral("thickness"));
            state->kept_second = def.value(QStringLiteral("back"));
            first->setValue(number(state->kept_first));
            second->setValue(state->kept_second.isUndefined() ? 0.0 : number(state->kept_second));
            state->shown_first = first->value();
            state->shown_second = second->value();
            state->made = edit_uid;
            state->dirty = true;
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    } else {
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
    hint_->setText(QCoreApplication::translate("cadcat", "ThickSurface: click the surface, give the offsets"));
}

// Diagnostics (CADCAT_DEBUG_THICK=<log file>): CADCAT_DEBUG_THICK_SPEC {"object": name, "first": a, "second": b, "reverse": bool}
// drives the window on the opened part; CADCAT_DEBUG_THICK_STEP writes the bodies as STEP to compare with the classic solid.
void NgShell::debug_thick() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_THICK"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_THICK_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    const auto state_of = [&](const QString &when) {
        QStringList rows;
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
            const QJsonObject b = body.toObject();
            const QString uid = b.value(QStringLiteral("uid")).toString();
            const QJsonObject found = ask(QStringLiteral(R"({"query":"properties","bodies":["%1"]})").arg(uid)).object().value(QStringLiteral("bodies")).toArray().at(0).toObject();
            rows << QStringLiteral("%1 %2 area %3 volume %4").arg(uid, b.value(QStringLiteral("kind")).toString())
                        .arg(found.value(QStringLiteral("area")).toDouble(), 0, 'f', 2).arg(found.value(QStringLiteral("volume")).toDouble(), 0, 'f', 2);
        }
        say(QStringLiteral("%1: undo depth %2 | %3").arg(when).arg(ask(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt())
                .arg(rows.join(QStringLiteral(" ; "))));
    };
    state_of(QStringLiteral("start"));
    QString object_uid;
    for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
        if (value.toObject().value(QStringLiteral("name")).toString() == spec.value(QStringLiteral("object")).toString()) {
            object_uid = value.toObject().value(QStringLiteral("uid")).toString();
        }
    }
    if (object_uid.isEmpty()) {
        object_uid = spec.value(QStringLiteral("object")).toString();   // given as a uid
    }
    const auto window = [this]() -> QDialog * {
        for (QDialog *dialog : findChildren<QDialog *>()) {
            if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("ThickSurface Definition"))) {
                return dialog;
            }
        }
        return nullptr;
    };
    const auto press = [window](const QString &name) {
        if (QDialog *dialog = window()) {
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), name)) {
                    button->click();
                    break;
                }
            }
            QCoreApplication::processEvents();
        }
    };
    const auto says = [window, &say] {
        if (QDialog *dialog = window()) {
            QStringList out;
            for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
                out << edit->text();
            }
            for (QDoubleSpinBox *box : dialog->findChildren<QDoubleSpinBox *>()) {
                out << QString::number(box->value());
            }
            for (QLabel *label : dialog->findChildren<QLabel *>()) {
                if (!label->text().isEmpty()) {
                    out << label->text();
                }
            }
            say(QStringLiteral("window: %1").arg(out.join(QStringLiteral(" | "))));
        }
    };
    doc->sel_kind = QStringLiteral("feature");   // the row of the surface's feature, as a click in the tree
    doc->sel_uid = object_uid;
    thick_dialog(*doc, QString());
    QDialog *dialog = window();
    if (dialog == nullptr) {
        say(QStringLiteral("no window"));
        return;
    }
    const auto boxes = dialog->findChildren<QDoubleSpinBox *>();
    boxes.at(0)->setValue(spec.value(QStringLiteral("first")).toDouble(3));
    boxes.at(1)->setValue(spec.value(QStringLiteral("second")).toDouble(0));
    for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
        if (shown_as(button->text(), QStringLiteral("Reverse Direction"))) {
            button->setChecked(spec.value(QStringLiteral("reverse")).toBool());
        }
    }
    says();
    QElapsedTimer clock;
    clock.start();
    press(QStringLiteral("Preview"));
    say(QStringLiteral("preview took %1 ms").arg(clock.elapsed()));
    says();
    state_of(QStringLiteral("preview"));
    press(QStringLiteral("OK"));
    state_of(QStringLiteral("made"));
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_THICK_STEP")) {
        say(QStringLiteral("export: %1").arg(export_file(*doc, qEnvironmentVariable("CADCAT_DEBUG_THICK_STEP"), QStringLiteral("step"), QStringLiteral("ap214"),
                                                         QStringLiteral("mm"), false)));
    }
    doc->document->command(R"({"cmd":"undo"})");
    state_of(QStringLiteral("undone"));
    doc->document->command(R"({"cmd":"redo"})");
    refresh_document(*doc, false);
    rebuild_tree(*doc);
    const QString last = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().last().toObject().value(QStringLiteral("uid")).toString();
    say(QStringLiteral("def: %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(last)).object().value(QStringLiteral("def")).toObject()).toJson(QJsonDocument::Compact))));
    thick_dialog(*doc, last);
    says();
    press(QStringLiteral("OK"));
    state_of(QStringLiteral("edited"));
    QStringList rows;
    const std::function<void(const QModelIndex &, int)> walk = [&](const QModelIndex &parent, int level) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            rows << QString(2 * level, QLatin1Char(' ')) + index.data(Qt::DisplayRole).toString();
            walk(index, level + 1);
        }
    };
    walk(QModelIndex(), 0);
    say(QStringLiteral("tree:\n%1").arg(rows.join(QLatin1Char('\n'))));
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
