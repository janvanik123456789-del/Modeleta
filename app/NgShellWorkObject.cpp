// SPDX-License-Identifier: MIT
//
// Define In Work Object and the menu of a feature row (the classic right-click in the specification tree). The kernel's marker is the classic current
// object: the features after it are rolled back, a new one goes in below it and becomes the current one.
//
// Diagnostics (CADCAT_DEBUG_WORKOBJ=<log>): a box, a fillet on one edge and a fillet on another, then the work object put after the box and
// a command inserted there, to see what the kernel does with the features below (the classic "update" of the following features).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgPad.hpp"
#include "NgSketcher.hpp"
#include "NgTreeModel.hpp"
#include "NgTreeOverlay.hpp"

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVector>
#include <memory>

namespace cadcat {

void NgShell::debug_workobj() {
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_WORKOBJ"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    std::unique_ptr<NgDocument> document = NgDocument::new_part();
    const auto command = [&](const QJsonObject &what) {
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        } catch (const KernelError &error) {
            return QJsonObject{{QStringLiteral("thrown"), QString::fromStdString(error.what())}};
        }
    };
    const auto ask = [&](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(json.toStdString())));
    };
    const auto timeline = [&] {
        QStringList rows;
        const QJsonObject answer = ask(QStringLiteral(R"({"query":"timeline"})")).object();
        for (const QJsonValue &value : answer.value(QStringLiteral("features")).toArray()) {
            const QJsonObject f = value.toObject();
            rows << QStringLiteral("%1 %2 %3%4").arg(f.value(QStringLiteral("uid")).toString(), f.value(QStringLiteral("type")).toString(), f.value(QStringLiteral("status")).toString(),
                                                    f.value(QStringLiteral("error")).isString() ? QStringLiteral(" (") + f.value(QStringLiteral("error")).toString().left(120) + QLatin1Char(')') : QString());
        }
        return QStringLiteral("marker %1: %2").arg(answer.value(QStringLiteral("marker")).toInt()).arg(rows.join(QStringLiteral(" ; ")));
    };
    const auto volume = [&] {
        QStringList parts;
        for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"bodies","properties":true})")).array()) {
            parts << QStringLiteral("%1 v=%2 faces=%3").arg(body.toObject().value(QStringLiteral("uid")).toString()).arg(body.toObject().value(QStringLiteral("volume")).toDouble(), 0, 'f', 1)
                         .arg(body.toObject().value(QStringLiteral("faces")).toInt());
        }
        return parts.join(QStringLiteral(" ; "));
    };
    say(QStringLiteral("box -> %1").arg(QString::fromUtf8(QJsonDocument(command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
        {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("box")}, {QStringLiteral("plane"), QStringLiteral("xy")}, {QStringLiteral("corner"), QJsonArray{0, 0}}, {QStringLiteral("length"), 60}, {QStringLiteral("width"), 40}, {QStringLiteral("height"), 20},
                                            {QStringLiteral("operation"), QStringLiteral("new_body")}}}})).toJson(QJsonDocument::Compact)).left(200)));
    const QJsonArray edges = ask(QStringLiteral(R"({"query":"edges","body":"F1.b0","geometry":true,"curve":"line","min_length":50})")).array();
    QStringList names;
    for (const QJsonValue &edge : edges.isEmpty() ? ask(QStringLiteral(R"({"query":"edges","body":"F1.b0"})")).array() : edges) {
        names << edge.toObject().value(QStringLiteral("name")).toString();
    }
    say(QStringLiteral("edges: %1 found; first %2 | %3").arg(names.size()).arg(names.value(0), names.value(1)));
    const auto fillet = [&](const QString &edge, double radius) {
        return command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                        {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fillet")}, {QStringLiteral("body"), QStringLiteral("F1.b0")},
                                                            {QStringLiteral("edges"), QJsonArray{edge}}, {QStringLiteral("radius"), radius}}}});
    };
    say(QStringLiteral("fillet 1 -> %1").arg(QString::fromUtf8(QJsonDocument(fillet(names.value(0), 3)).toJson(QJsonDocument::Compact)).left(160)));
    say(QStringLiteral("fillet 2 -> %1").arg(QString::fromUtf8(QJsonDocument(fillet(names.value(1), 2)).toJson(QJsonDocument::Compact)).left(160)));
    say(QStringLiteral("before: %1").arg(timeline()));
    say(QStringLiteral("bodies: %1").arg(volume()));
    // The work object after the box; a chamfer of the first fillet's edge goes in below it.
    command({{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), 1}});
    say(QStringLiteral("work object after the box: %1").arg(timeline()));
    say(QStringLiteral("bodies: %1").arg(volume()));
    const QJsonObject chamfer = command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                                         {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("chamfer")}, {QStringLiteral("body"), QStringLiteral("F1.b0")},
                                                                             {QStringLiteral("edges"), QJsonArray{names.value(0)}}, {QStringLiteral("size"), QJsonObject{{QStringLiteral("type"), QStringLiteral("equal_distance")}, {QStringLiteral("distance"), 4}}}}}});
    say(QStringLiteral("chamfer inserted -> %1").arg(QString::fromUtf8(QJsonDocument(chamfer).toJson(QJsonDocument::Compact)).left(220)));
    say(QStringLiteral("after the insert: %1").arg(timeline()));
    say(QStringLiteral("bodies: %1").arg(volume()));
    // Back to the end: what the features below made of it.
    const int count = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().size();
    command({{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), count}});
    say(QStringLiteral("marker back to the end: %1").arg(timeline()));
    say(QStringLiteral("bodies: %1").arg(volume()));
    // Reorder: a fillet before the box it is made on is refused; a fillet moved above the chamfer is allowed.
    say(QStringLiteral("can_reorder F2 to 0: %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"can_reorder","uid":"F2","index":0})")).object()).toJson(QJsonDocument::Compact)).left(200)));
    say(QStringLiteral("can_reorder F3 to 1: %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"can_reorder","uid":"F3","index":1})")).object()).toJson(QJsonDocument::Compact)).left(200)));
    say(QStringLiteral("reorder F3 to 1 -> %1").arg(QString::fromUtf8(QJsonDocument(command({{QStringLiteral("cmd"), QStringLiteral("reorder_feature")}, {QStringLiteral("uid"), QStringLiteral("F3")}, {QStringLiteral("index"), 1}})).toJson(QJsonDocument::Compact)).left(200)));
    say(QStringLiteral("after the reorder: %1").arg(timeline()));
    say(QStringLiteral("bodies: %1").arg(volume()));
    // Deleting the work object: where the marker goes.
    command({{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), 2}});
    say(QStringLiteral("marker on the second: %1").arg(timeline()));
    const QString second = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().at(1).toObject().value(QStringLiteral("uid")).toString();
    say(QStringLiteral("delete the work object (%1) -> %2").arg(second, QString::fromUtf8(QJsonDocument(command({{QStringLiteral("cmd"), QStringLiteral("delete_feature")}, {QStringLiteral("uid"), second}})).toJson(QJsonDocument::Compact)).left(160)));
    say(QStringLiteral("after the delete: %1").arg(timeline()));
    // The sketch's linked projection of an edge, then a chamfer put before the sketch: does the sketch keep the edge?
    {
        std::unique_ptr<NgDocument> part = NgDocument::new_part();
        document.swap(part);
        const auto say_json = [&](const QString &what, const QJsonObject &object, int width = 600) {
            say(QStringLiteral("%1: %2").arg(what, QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)).left(width)));
        };
        command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
                 {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("box")}, {QStringLiteral("plane"), QStringLiteral("xy")}, {QStringLiteral("corner"), QJsonArray{0, 0}},
                                                     {QStringLiteral("length"), 60}, {QStringLiteral("width"), 40}, {QStringLiteral("height"), 20}, {QStringLiteral("operation"), QStringLiteral("new_body")}}}});
        QString top_edge;
        for (const QJsonValue &edge : ask(QStringLiteral(R"({"query":"edges","body":"F1.b0"})")).array()) {
            const QString name = edge.toObject().value(QStringLiteral("name")).toString();
            if (name.contains(QLatin1String("F1:top")) && name.contains(QLatin1String("F1:side0")) && top_edge.isEmpty()) {
                top_edge = name;
            }
        }
        say(QStringLiteral("sketch test: edge %1").arg(top_edge));
        const QJsonObject created = command({{QStringLiteral("cmd"), QStringLiteral("sketch.create")},
                                             {QStringLiteral("plane"), QJsonObject{{QStringLiteral("face"), QStringLiteral("F1:top")}, {QStringLiteral("body"), QStringLiteral("F1.b0")}}}});
        const QString sketch = created.value(QStringLiteral("uid")).toString();
        say_json(QStringLiteral("sketch.create"), created, 200);
        say_json(QStringLiteral("sketch.project"), command({{QStringLiteral("cmd"), QStringLiteral("sketch.project")}, {QStringLiteral("sketch"), sketch}, {QStringLiteral("source"), top_edge},
                                                           {QStringLiteral("body"), QStringLiteral("F1.b0")}, {QStringLiteral("linked"), true}}), 300);
        const QJsonObject circle = command({{QStringLiteral("cmd"), QStringLiteral("sketch.circle")}, {QStringLiteral("sketch"), sketch}, {QStringLiteral("mode"), QStringLiteral("center")},
                                            {QStringLiteral("center"), QJsonArray{10, 10}}, {QStringLiteral("radius"), 3}});
        say_json(QStringLiteral("circle"), circle, 300);
        const auto sketch_state = [&](const QString &when) {
            const QJsonObject answer = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch)).object();
            say_json(when + QStringLiteral(" projections"), QJsonObject{{QStringLiteral("projections"), answer.value(QStringLiteral("projections"))}}, 900);
            say(QStringLiteral("%1: dof %2 error %3").arg(when).arg(answer.value(QStringLiteral("dof")).toInt()).arg(answer.value(QStringLiteral("error")).toString().left(200)));
        };
        const QJsonObject created2 = command({{QStringLiteral("cmd"), QStringLiteral("sketch.create")},
                                              {QStringLiteral("plane"), QJsonObject{{QStringLiteral("face"), QStringLiteral("F1:top")}, {QStringLiteral("body"), QStringLiteral("F1.b0")}}}});
        const QString sketch2 = created2.value(QStringLiteral("uid")).toString();
        say_json(QStringLiteral("sketch 2 project the wall face"), command({{QStringLiteral("cmd"), QStringLiteral("sketch.project")}, {QStringLiteral("sketch"), sketch2}, {QStringLiteral("source"), QStringLiteral("F1:side0")},
                                                                             {QStringLiteral("body"), QStringLiteral("F1.b0")}, {QStringLiteral("linked"), true}}), 260);
        const auto state2 = [&](const QString &when) {
            const QJsonObject answer = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch2)).object();
            say_json(when + QStringLiteral(" sketch 2 projections"), QJsonObject{{QStringLiteral("projections"), answer.value(QStringLiteral("projections"))}}, 700);
        };
        sketch_state(QStringLiteral("before"));
        state2(QStringLiteral("before"));
        command({{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), 1}});
        say_json(QStringLiteral("chamfer before the sketch"), command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
            {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("chamfer")}, {QStringLiteral("body"), QStringLiteral("F1.b0")}, {QStringLiteral("edges"), QJsonArray{top_edge}},
                                                {QStringLiteral("size"), QJsonObject{{QStringLiteral("type"), QStringLiteral("equal_distance")}, {QStringLiteral("distance"), 4}}}}}}), 200);
        const int total = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().size();
        command({{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), total}});
        say(QStringLiteral("after the chamfer: %1").arg(timeline()));
        sketch_state(QStringLiteral("after"));
        state2(QStringLiteral("after"));
        // Project Again with an edge of the chamfer as the successor of the lost projection (the edges that run along the old one).
        say(QStringLiteral("edges now: %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"edges","body":"F1.b0"})")).array()).toJson(QJsonDocument::Compact)).left(1500)));
        for (const QJsonValue &edge : ask(QStringLiteral(R"({"query":"edges","body":"F1.b0"})")).array()) {
            const QString name = edge.toObject().value(QStringLiteral("name")).toString();
            if (name.contains(QLatin1String("F1:side0")) && (name.contains(QLatin1String("chamfer")) || name.contains(QLatin1String("F4:")))) {
                say_json(QStringLiteral("project_again with %1").arg(name), command({{QStringLiteral("cmd"), QStringLiteral("sketch.project_again")}, {QStringLiteral("sketch"), sketch},
                                                                                     {QStringLiteral("projection"), 0}, {QStringLiteral("successor"), name}}), 500);
            }
        }
        sketch_state(QStringLiteral("again"));
        say(QStringLiteral("timeline: %1").arg(timeline()));
        document.swap(part);
    }
    log.close();
    QCoreApplication::exit(0);
}

// The classic Reorder: the feature moves to another place of the timeline, after a feature picked (the default) or before it. The places the
// kernel refuses (a feature would come before something it refers to) are the yellow nodes of the classic tree: they are greyed here, with the
// reason in the tooltip. What lies below the new place is updated by the kernel: a feature that no longer finds its edge says so.
void NgShell::reorder_dialog(Doc &doc_ref, const QString &uid) {
    Doc *doc = &doc_ref;
    struct Place {
        QString uid, label;
    };
    QVector<Place> others;   // the timeline without the moving feature, in order
    QString moving;
    try {
        for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})")))
                                           .object().value(QStringLiteral("features")).toArray()) {
            const QJsonObject feature = value.toObject();
            const QString name = feature.value(QStringLiteral("name")).toString();
            if (feature.value(QStringLiteral("uid")).toString() == uid) {
                moving = name;
            } else {
                others.append({feature.value(QStringLiteral("uid")).toString(), name});
            }
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Feature Reorder"));
    dialog->setMinimumWidth(260);
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Move %1 to a new place:").arg(moving), dialog));
    auto *positions = new QHBoxLayout;
    auto *after = new QRadioButton(QCoreApplication::translate("cadcat", "After"), dialog);
    auto *before = new QRadioButton(QCoreApplication::translate("cadcat", "Before"), dialog);
    after->setChecked(true);
    positions->addWidget(after);
    positions->addWidget(before);
    positions->addStretch();
    layout->addLayout(positions);
    auto *list = new QListWidget(dialog);
    list->setMinimumHeight(180);
    layout->addWidget(list);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setDefault(true);
    ok->setEnabled(false);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    // The new timeline index for the place `row` of the list under the option chosen.
    const auto index_for = [after](int row) { return after->isChecked() ? row + 1 : row; };
    const auto fill = [doc, uid, others, list, after, index_for, ok, status] {
        const int keep = list->currentRow();
        list->clear();
        for (int row = 0; row < others.size(); ++row) {
            auto *entry = new QListWidgetItem(others.at(row).label, list);
            try {
                const QJsonObject asked{{QStringLiteral("query"), QStringLiteral("can_reorder")}, {QStringLiteral("uid"), uid}, {QStringLiteral("index"), index_for(row)}};
                const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QJsonDocument(asked).toJson(QJsonDocument::Compact).toStdString()))).object();
                if (!answer.value(QStringLiteral("ok")).toBool(true)) {
                    entry->setFlags(entry->flags() & ~Qt::ItemIsSelectable & ~Qt::ItemIsEnabled);   // the classic yellow node
                    entry->setBackground(QColor(255, 235, 130));
                    entry->setToolTip(answer.value(QStringLiteral("error")).toString());
                }
            } catch (const KernelError &) {
            }
        }
        if (keep >= 0 && keep < list->count() && (list->item(keep)->flags() & Qt::ItemIsSelectable)) {
            list->setCurrentRow(keep);
        }
        ok->setEnabled(list->currentRow() >= 0);
        status->setText(after->isChecked() ? QCoreApplication::translate("cadcat", "The feature goes just below the one picked.") : QCoreApplication::translate("cadcat", "The feature goes just above the one picked."));
    };
    fill();
    connect(after, &QRadioButton::toggled, dialog, [fill] { fill(); });
    connect(list, &QListWidget::currentRowChanged, dialog, [ok, list] { ok->setEnabled(list->currentRow() >= 0 && (list->currentItem()->flags() & Qt::ItemIsSelectable)); });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, uid, list, index_for, status] {
        const int row = list->currentRow();
        if (row < 0) {
            return;
        }
        try {
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
                QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("reorder_feature")}, {QStringLiteral("uid"), uid},
                                          {QStringLiteral("index"), index_for(row)}}).toJson(QJsonDocument::Compact).toStdString()))).object();
            refresh_document(*doc, false);
            activate_workbench(doc);
            // The move is made; a feature below that can no longer find what it refers to is red in the tree and the kernel says which.
            const QString error = result.value(QStringLiteral("error")).toString();
            hint_->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Feature moved") : QCoreApplication::translate("cadcat", "Feature moved, but: %1").arg(error.left(220)));
            dialog->accept();
        } catch (const KernelError &error) {
            status->setStyleSheet(QStringLiteral("color: #b00020;"));
            status->setText(QString::fromStdString(error.what()));
        }
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    dialog->show();
}

// Diagnostics (CADCAT_DEBUG_WALL=<log>): a box, a sketch on its top face in the open window, the top edge projected through the sketcher: it must
// come as the wall F1:side0, and survive a chamfer put before the sketch.
void NgShell::debug_wall() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product()) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_WALL"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto command = [&](const QJsonObject &what) {
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        } catch (const KernelError &error) {
            return QJsonObject{{QStringLiteral("thrown"), QString::fromStdString(error.what())}};
        }
    };
    const auto ask = [&](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const QJsonArray before = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray();
    say(QStringLiteral("features at the start: %1").arg(before.size()));
    say(QStringLiteral("parameters at the start: %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"parameters"})")).array()).toJson(QJsonDocument::Compact)).left(2500)));
    for (const QJsonValue &row : before) {
        if (row.toObject().value(QStringLiteral("type")).toString() != QLatin1String("sketch")) {
            continue;
        }
        const QString uid = row.toObject().value(QStringLiteral("uid")).toString();
        QStringList items;
        try {
        for (const QJsonValue &entity : ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid)).object().value(QStringLiteral("entities")).toArray()) {
            const QJsonObject e = entity.toObject();
            items << QStringLiteral("%1:%2%3%4").arg(e.value(QStringLiteral("id")).toString(), e.value(QStringLiteral("type")).toString(),
                                                    (e.value(QStringLiteral("construction")).toBool(false) ? QStringLiteral("(C)") : QString()) + (e.value(QStringLiteral("fixed")).toBool(false) ? QStringLiteral("(F)") : QString()),
                                                    e.contains(QStringLiteral("projected")) || e.contains(QStringLiteral("source")) ? QStringLiteral("(P)") : QString());
        }
        } catch (const KernelError &error) {
            items << QString::fromUtf8(error.what());
        }
        say(QStringLiteral("sketch %1 entities: %2").arg(uid, items.join(QLatin1Char(' '))));
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_FEATURES")) {
        for (const QString &uid : qEnvironmentVariable("CADCAT_DEBUG_FEATURES").split(QLatin1Char(','))) {
            try {
                say(QStringLiteral("feature %1: %2").arg(uid, QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object()).toJson(QJsonDocument::Compact)).left(2500)));
                const QJsonObject sk = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid)).object();
                say(QStringLiteral("regions of %1: %2").arg(uid, QString::fromUtf8(QJsonDocument(sk.value(QStringLiteral("regions")).toArray()).toJson(QJsonDocument::Compact)).left(1500)));
            } catch (const KernelError &) {
            }
        }
    }
    say(QStringLiteral("timeline at the start: %1").arg(QString::fromUtf8(QJsonDocument(before).toJson(QJsonDocument::Compact)).left(3000)));
    {
        const QJsonDocument listed = ask(QStringLiteral(R"({"query":"bodies"})"));
        const QJsonArray all = listed.isArray() ? listed.array() : listed.object().value(QStringLiteral("bodies")).toArray();
        for (const QJsonValue &one : all) {
            for (const QJsonValue &edge : ask(QStringLiteral(R"({"query":"edges","body":"%1","geometry":true})").arg(one.toObject().value(QStringLiteral("uid")).toString())).array()) {
                if (edge.toObject().value(QStringLiteral("curve")).toString() != QLatin1String("line")) {
                    say(QStringLiteral("round edge: %1").arg(QString::fromUtf8(QJsonDocument(edge.toObject()).toJson(QJsonDocument::Compact)).left(500)));
                    break;
                }
            }
        }
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_HOLE")) {
        // Round edges of the opened part projected into a sketch on its face F1:import(6).
        // A wireframe point and plane (before the sketch), projected visibly below.
        const QJsonObject point_made = command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
            {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_point")},
                {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("point"), QJsonArray{10, 20, -30}}}}}}});
        const QJsonObject plane_made = command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
            {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_plane")},
                {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("origin"), QJsonArray{30, 0, 0}},
                    {QStringLiteral("x_axis"), QJsonArray{0, 1, 0}}, {QStringLiteral("y_axis"), QJsonArray{0, 0, 1}}}}}}});
        say(QStringLiteral("datum features: %1 / %2").arg(QString::fromUtf8(QJsonDocument(point_made).toJson(QJsonDocument::Compact)), QString::fromUtf8(QJsonDocument(plane_made).toJson(QJsonDocument::Compact))));
        start_sketch(*doc, QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("body"), QStringLiteral("F1.b0")}, {QStringLiteral("face"), QStringLiteral("F1:import(6)")}}).toJson(QJsonDocument::Compact)));
        QCoreApplication::processEvents();
        if (doc->sketcher != nullptr && doc->sketcher->active()) {
            for (const QJsonValue &edge : ask(QStringLiteral(R"({"query":"edges","body":"F1.b0","geometry":true})")).array()) {
                if (edge.toObject().value(QStringLiteral("curve")).toString() == QLatin1String("circle")) {
                    const QString name = edge.toObject().value(QStringLiteral("name")).toString();
                    say(QStringLiteral("hole edge %1 projected: %2").arg(name).arg(doc->sketcher->project_3d({{QStringLiteral("F1.b0"), name}}, false, true)));
                }
            }
            say(QStringLiteral("point projected: %1").arg(doc->sketcher->project_wire(point_made.value(QStringLiteral("uid")).toString(), QStringLiteral("point"), false)));
            say(QStringLiteral("plane projected: %1").arg(doc->sketcher->project_wire(plane_made.value(QStringLiteral("uid")).toString(), QStringLiteral("plane"), false)));
            say(QStringLiteral("plane section: %1").arg(doc->sketcher->project_wire(plane_made.value(QStringLiteral("uid")).toString(), QStringLiteral("plane"), true)));
            say(QStringLiteral("base plane line projected: %1").arg(doc->sketcher->project_base_plane(QStringLiteral("base:yz"), -1e5, 0.0, 1e5, 0.0)));
            say(QStringLiteral("corner projected: %1").arg(doc->sketcher->project_3d({{QStringLiteral("F1.b0"), QStringLiteral("V{F1:import(1)|F1:import(2)|F1:import(6)}")}}, false, true)));
            say(QStringLiteral("sketch: %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(doc->sketcher->sketch_uid())).object()).toJson(QJsonDocument::Compact)).left(1500)));
            doc->sketcher->end();
        }
    }
    const QJsonObject box = command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
        {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("box")}, {QStringLiteral("plane"), QStringLiteral("xy")}, {QStringLiteral("corner"), QJsonArray{0, 0}},
                                            {QStringLiteral("length"), 60}, {QStringLiteral("width"), 40}, {QStringLiteral("height"), 20}, {QStringLiteral("operation"), QStringLiteral("new_body")}}}});
    const QString box_uid = box.value(QStringLiteral("uid")).toString();
    const QString body = box_uid + QStringLiteral(".b0");
    QString top_edge, vertical_edge;
    for (const QJsonValue &edge : ask(QStringLiteral(R"({"query":"edges","body":"%1"})").arg(body)).array()) {
        const QString name = edge.toObject().value(QStringLiteral("name")).toString();
        if (top_edge.isEmpty() && name.contains(box_uid + QStringLiteral(":top")) && name.contains(box_uid + QStringLiteral(":side0"))) {
            top_edge = name;
        }
        if (vertical_edge.isEmpty() && name.contains(box_uid + QStringLiteral(":side0")) && name.contains(box_uid + QStringLiteral(":side3"))) {
            vertical_edge = name;
        }
    }
    say(QStringLiteral("top edge %1, vertical edge %2").arg(top_edge, vertical_edge));
    start_sketch(*doc, QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("body"), body}, {QStringLiteral("face"), box_uid + QStringLiteral(":top")}}).toJson(QJsonDocument::Compact)));
    QCoreApplication::processEvents();
    if (doc->sketcher == nullptr || !doc->sketcher->active()) {
        say(QStringLiteral("the sketch did not start"));
    } else {
        const QString sketch = doc->sketcher->sketch_uid();
        say(QStringLiteral("projected the top edge: %1").arg(doc->sketcher->project_3d({{body, top_edge}}, false)));
        say(QStringLiteral("projected the vertical edge: %1").arg(doc->sketcher->project_3d({{body, vertical_edge}}, false)));
        const QJsonObject answer = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch)).object();
        say(QStringLiteral("projections: %1").arg(QString::fromUtf8(QJsonDocument(answer.value(QStringLiteral("projections")).toArray()).toJson(QJsonDocument::Compact)).left(900)));
        doc->sketcher->end();
        // A chamfer before the sketch (the work object after the box).
        command({{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), before.size() + 1}});
        const QJsonObject chamfer = command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
            {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("chamfer")}, {QStringLiteral("body"), body}, {QStringLiteral("edges"), QJsonArray{top_edge}},
                                                {QStringLiteral("size"), QJsonObject{{QStringLiteral("type"), QStringLiteral("equal_distance")}, {QStringLiteral("distance"), 4}}}}}});
        say(QStringLiteral("chamfer before the sketch: %1").arg(chamfer.value(QStringLiteral("error")).toString()));
        const int total = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().size();
        command({{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), total}});
        QStringList rows;
        for (const QJsonValue &value : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
            rows << value.toObject().value(QStringLiteral("uid")).toString() + QLatin1Char(' ') + value.toObject().value(QStringLiteral("type")).toString() + QLatin1Char(' ') + value.toObject().value(QStringLiteral("status")).toString();
        }
        say(QStringLiteral("timeline: %1").arg(rows.join(QStringLiteral(" ; "))));
        const QJsonObject after = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch)).object();
        say(QStringLiteral("projections after: %1").arg(QString::fromUtf8(QJsonDocument(after.value(QStringLiteral("projections")).toArray()).toJson(QJsonDocument::Compact)).left(900)));
    }
    if (doc->sketcher != nullptr && doc->sketcher->active()) {
        doc->sketcher->end();
    }
    {
        // A wall slanted to the sketch plane (a draft): the edge top|side0 projects as the wall's section by the plane.
        const QJsonObject box2 = command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
            {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("box")}, {QStringLiteral("plane"), QStringLiteral("xy")}, {QStringLiteral("corner"), QJsonArray{200, 0}},
                                                {QStringLiteral("length"), 60}, {QStringLiteral("width"), 40}, {QStringLiteral("height"), 20}, {QStringLiteral("operation"), QStringLiteral("new_body")}}}});
        const QString uid2 = box2.value(QStringLiteral("uid")).toString();
        const QString body2 = uid2 + QStringLiteral(".b0");
        const QJsonObject draft = command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
            {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("draft")}, {QStringLiteral("body"), body2}, {QStringLiteral("faces"), QJsonArray{uid2 + QStringLiteral(":side0")}},
                                                {QStringLiteral("plane"), QStringLiteral("xy")}, {QStringLiteral("angle"), 0.1}}}});
        say(QStringLiteral("draft: %1").arg(draft.value(QStringLiteral("error")).toString()));
        QString edge2;
        for (const QJsonValue &edge : ask(QStringLiteral(R"({"query":"edges","body":"%1"})").arg(body2)).array()) {
            const QString name = edge.toObject().value(QStringLiteral("name")).toString();
            if (edge2.isEmpty() && name.contains(uid2 + QStringLiteral(":top")) && name.contains(uid2 + QStringLiteral(":side0"))) {
                edge2 = name;
            }
        }
        say(QStringLiteral("slanted top edge %1").arg(edge2));
        start_sketch(*doc, QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("body"), body2}, {QStringLiteral("face"), uid2 + QStringLiteral(":top")}}).toJson(QJsonDocument::Compact)));
        QCoreApplication::processEvents();
        if (doc->sketcher != nullptr && doc->sketcher->active()) {
            const QString sketch2 = doc->sketcher->sketch_uid();
            say(QStringLiteral("projected the slanted edge: %1").arg(doc->sketcher->project_3d({{body2, edge2}}, false, true)));
            say(QStringLiteral("helpers: %1").arg(NgSketcher::helpers_of(*doc->document, sketch2).values().join(QLatin1Char(','))));
            const QJsonObject answer2 = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch2)).object();
            say(QStringLiteral("slanted projections: %1").arg(QString::fromUtf8(QJsonDocument(answer2.value(QStringLiteral("projections")).toArray()).toJson(QJsonDocument::Compact)).left(900)));
            doc->sketcher->end();
        }
    }
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_HOLE_PLACE")) {
        // A hole placed as classic CAD does: two edges of the top face of a clean box, a click on the face (docs/DIRY.md).
        const QJsonObject clean = command({{QStringLiteral("cmd"), QStringLiteral("add_feature")},
            {QStringLiteral("def"), QJsonObject{{QStringLiteral("type"), QStringLiteral("box")}, {QStringLiteral("plane"), QStringLiteral("xy")}, {QStringLiteral("corner"), QJsonArray{200, 0}},
                                                {QStringLiteral("length"), 60}, {QStringLiteral("width"), 40}, {QStringLiteral("height"), 20}, {QStringLiteral("operation"), QStringLiteral("new_body")}}}});
        const QString box_uid = clean.value(QStringLiteral("uid")).toString();
        const QString body = box_uid + QStringLiteral(".b0");
        std::vector<std::pair<QString, QString>> picked;
        for (const QString &side : {QStringLiteral(":side0"), QStringLiteral(":side1")}) {
            for (const QJsonValue &edge : ask(QStringLiteral(R"({"query":"edges","body":"%1"})").arg(body)).array()) {
                const QString name = edge.toObject().value(QStringLiteral("name")).toString();
                if (name.contains(box_uid + QStringLiteral(":top")) && name.contains(box_uid + side)) {
                    picked.push_back({body, name});
                    break;
                }
            }
        }
        say(QStringLiteral("hole edges: %1").arg(static_cast<int>(picked.size())));
        const double before = [&] {
            for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"properties"})")).object().value(QStringLiteral("bodies")).toArray()) {
                if (row.toObject().value(QStringLiteral("uid")).toString() == body) {
                    return row.toObject().value(QStringLiteral("volume")).toDouble();
                }
            }
            return 0.0;
        }();
        const bool made = make_hole(*doc, body, box_uid + QStringLiteral(":top"), {230.0, 15.0, 20.0}, picked);
        say(QStringLiteral("hole made: %1, volume before %2").arg(made).arg(before));
        const bool second = make_hole(*doc, body, box_uid + QStringLiteral(":bottom"), {240.0, 25.0, 0.0}, {});
        say(QStringLiteral("second hole (bottom face, no edges): %1").arg(second));
        const bool third = make_hole(*doc, body, box_uid + QStringLiteral(":side0"), {240.0, 0.0, 10.0}, {});
        say(QStringLiteral("third hole (side face, no edges): %1").arg(third));
        {
            // Del on a selected row of the tree deletes the feature (as the context menu's Delete does).
            const auto holes = [&] {
                int count = 0;
                for (const QJsonValue &feature : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
                    count += feature.toObject().value(QStringLiteral("type")).toString() == QLatin1String("hole") ? 1 : 0;
                }
                return count;
            };
            QString last;
            for (const QJsonValue &feature : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
                if (feature.toObject().value(QStringLiteral("type")).toString() == QLatin1String("hole")) {
                    last = feature.toObject().value(QStringLiteral("uid")).toString();
                }
            }
            rebuild_tree(*doc);
            doc->tree->expand_all();
            doc->tree->select_many_by_data(Qt::UserRole + 1, QStringList{last});
            const int before_delete = holes();
            QTimer::singleShot(400, [] {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    box->button(QMessageBox::Yes)->click();
                }
            });
            delete_pressed();
            say(QStringLiteral("Del on the last hole: %1 holes before, %2 after").arg(before_delete).arg(holes()));
        }
        {
            // The Hole Definition's shapes of the def, as the dialog writes them: every one must be accepted by the kernel.
            QString hole_uid;
            for (const QJsonValue &feature : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
                if (feature.toObject().value(QStringLiteral("type")).toString() == QLatin1String("hole")) {
                    hole_uid = feature.toObject().value(QStringLiteral("uid")).toString();
                }
            }
            const QJsonObject base = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(hole_uid).toUtf8()).object().value(QStringLiteral("def")).toObject();
            struct Variant { const char *name; QJsonObject changes; QStringList removes; };
            const QJsonObject through{{QStringLiteral("type"), QStringLiteral("through_all")}};
            const std::vector<Variant> variants{
                {"counterbore", {{QStringLiteral("kind"), QJsonObject{{QStringLiteral("type"), QStringLiteral("counterbore")}, {QStringLiteral("diameter"), 18.0}, {QStringLiteral("depth"), 4.0}}}}, {}},
                {"countersink", {{QStringLiteral("kind"), QJsonObject{{QStringLiteral("type"), QStringLiteral("countersink")}, {QStringLiteral("diameter"), 16.0}, {QStringLiteral("angle"), 1.5707963}}}}, {}},
                {"counterdrill", {{QStringLiteral("kind"), QJsonObject{{QStringLiteral("type"), QStringLiteral("counterdrill")}, {QStringLiteral("diameter"), 16.0}, {QStringLiteral("depth"), 3.0}, {QStringLiteral("angle"), 1.5707963}}}}, {}},
                {"tapered", {{QStringLiteral("taper"), 0.0872665}}, {QStringLiteral("kind")}},
                {"through all flat", {{QStringLiteral("extent"), through}, {QStringLiteral("flat"), true}}, {QStringLiteral("kind"), QStringLiteral("taper")}},
                {"modeled M6 thread", {{QStringLiteral("thread"), QJsonObject{{QStringLiteral("standard"), QStringLiteral("custom")}, {QStringLiteral("custom"), QJsonObject{{QStringLiteral("major"), 6.0}, {QStringLiteral("pitch"), 1.0}}}, {QStringLiteral("right_handed"), true}, {QStringLiteral("modeled"), true}}}}, {QStringLiteral("kind"), QStringLiteral("taper")}},
                {"v-bottom 90", {{QStringLiteral("tip_angle"), 1.5707963}}, {QStringLiteral("kind"), QStringLiteral("taper"), QStringLiteral("flat")}},
            };
            for (const Variant &variant : variants) {
                QJsonObject def = base;
                for (auto it = variant.changes.begin(); it != variant.changes.end(); ++it) {
                    def.insert(it.key(), it.value());
                }
                for (const QString &key : variant.removes) {
                    def.remove(key);
                }
                const QJsonObject result = command({{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), hole_uid}, {QStringLiteral("def"), def}});
                say(QStringLiteral("hole variant %1: %2").arg(QString::fromLatin1(variant.name), result.value(QStringLiteral("error")).toString().isEmpty() ? QStringLiteral("ok") : result.value(QStringLiteral("error")).toString()));
            }
        }
        say(QStringLiteral("timeline: %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()).toJson(QJsonDocument::Compact)).right(900)));
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"properties"})")).object().value(QStringLiteral("bodies")).toArray()) {
            say(QStringLiteral("body %1 volume %2").arg(row.toObject().value(QStringLiteral("uid")).toString()).arg(row.toObject().value(QStringLiteral("volume")).toDouble()));
        }
        for (const QJsonValue &feature : ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
            if (feature.toObject().value(QStringLiteral("type")).toString() == QLatin1String("sketch")) {
                say(QStringLiteral("sketch %1").arg(QString::fromUtf8(QJsonDocument(ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(feature.toObject().value(QStringLiteral("uid")).toString())).object()).toJson(QJsonDocument::Compact)).left(1200)));
            }
        }
    }
    log.close();
    QCoreApplication::exit(0);
}

// Diagnostics (CADCAT_DEBUG_REGIONS=<log>): the regions of the sketch the Pocket uses, and the ones the Pad window would select by default.
void NgShell::debug_regions() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_REGIONS"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const QString sketch = qEnvironmentVariable("CADCAT_DEBUG_REGIONS_SKETCH", QStringLiteral("F3"));
    if (qEnvironmentVariableIsSet("CADCAT_DEBUG_REGIONS_RESUME")) {
        start_sketch(*doc, QString(), sketch);   // an older file's helpers become construction on entering
        QCoreApplication::processEvents();
        if (doc->sketcher != nullptr && doc->sketcher->active()) {
            doc->sketcher->end();
        }
    }
    const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toStdString()))).object();
    const QJsonArray regions = answer.value(QStringLiteral("regions")).toArray();
    for (const QJsonValue &region : regions) {
        say(QStringLiteral("region %1").arg(QString::fromUtf8(QJsonDocument(region.toObject()).toJson(QJsonDocument::Compact)).left(900)));
    }
    say(QStringLiteral("default keys: %1").arg(pad_region_keys(regions, answer.value(QStringLiteral("entities")).toArray()).join(QStringLiteral(" || ")).left(900)));
    // The pocket as the file has it, then with only the regions the window selects by default.
    const auto volumes = [&] {
        QStringList parts;
        for (const QJsonValue &body : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"bodies","properties":true})"))).array()) {
            parts << QStringLiteral("%1 volume %2").arg(body.toObject().value(QStringLiteral("uid")).toString()).arg(body.toObject().value(QStringLiteral("volume")).toDouble(), 0, 'f', 1);
        }
        return parts.join(QStringLiteral("; "));
    };
    say(QStringLiteral("as the file has it: %1").arg(volumes()));
    QJsonObject def = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"feature","uid":"F4"})"))).object().value(QStringLiteral("def")).toObject();
    QJsonArray profiles;
    for (const QString &key : pad_region_keys(regions, answer.value(QStringLiteral("entities")).toArray())) {
        profiles.append(QJsonObject{{QStringLiteral("sketch"), sketch}, {QStringLiteral("region"), key}});
    }
    def.insert(QStringLiteral("profiles"), profiles);
    try {
        doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), QStringLiteral("F4")}, {QStringLiteral("def"), def}}).toJson(QJsonDocument::Compact).toStdString());
        say(QStringLiteral("with the default regions only: %1").arg(volumes()));
    } catch (const KernelError &error) {
        say(QStringLiteral("edit failed: %1").arg(QString::fromStdString(error.what()).left(300)));
    }
    // A radius dimension taken off and put on as a diameter (what the right-click switch does), and back.
    const auto kernel = [&](const QJsonObject &what) {
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        } catch (const KernelError &error) {
            return QJsonObject{{QStringLiteral("thrown"), QString::fromStdString(error.what()).left(300)}};
        }
    };
    const auto dof = [&] {
        const QJsonObject now = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toStdString()))).object();
        QStringList dims;
        for (const QJsonValue &d : now.value(QStringLiteral("dimensions")).toArray()) {
            dims << QStringLiteral("%1 %2 %3 = %4").arg(d.toObject().value(QStringLiteral("id")).toString(), d.toObject().value(QStringLiteral("type")).toString(),
                                                      d.toObject().value(QStringLiteral("curve")).toString()).arg(d.toObject().value(QStringLiteral("value")).toString());
        }
        return QStringLiteral("dof %1; %2").arg(now.value(QStringLiteral("dof")).toInt()).arg(dims.join(QStringLiteral(" ; ")));
    };
    say(QStringLiteral("dimensions now: %1").arg(dof()));
    for (const char *type : {"diameter", "radius"}) {
        const QJsonObject removed = kernel({{QStringLiteral("cmd"), QStringLiteral("sketch.remove")}, {QStringLiteral("sketch"), sketch}, {QStringLiteral("items"), QJsonArray{QStringLiteral("k4")}}});
        const QJsonObject added = kernel({{QStringLiteral("cmd"), QStringLiteral("sketch.add_dimension")}, {QStringLiteral("sketch"), sketch},
                                          {QStringLiteral("dimension"), QJsonObject{{QStringLiteral("type"), QString::fromLatin1(type)}, {QStringLiteral("curve"), QStringLiteral("c4")}}},
                                          {QStringLiteral("value"), QLatin1String(type) == QLatin1String("diameter") ? 1200.0 : 600.0}});
        say(QStringLiteral("as %1: removed %2 | added %3 | %4").arg(QString::fromLatin1(type), removed.value(QStringLiteral("thrown")).toString(QStringLiteral("ok")),
                                                              added.value(QStringLiteral("thrown")).toString(QStringLiteral("ok")), dof()));
        break;
    }
    // Saving: is the design still "modified" after the part's state and the file are written, as the window's Save does it?
    say(QStringLiteral("modified before saving: %1").arg(doc->document->modified()));
    save_part_state(*doc);
    say(QStringLiteral("modified after save_part_state: %1").arg(doc->document->modified()));
    doc->document->save_as(qEnvironmentVariable("CADCAT_DEBUG_REGIONS_SAVE").toStdString());
    say(QStringLiteral("modified right after the file is written: %1").arg(doc->document->modified()));
    update_titles();
    show_document_name();
    refresh_document(*doc, false);
    say(QStringLiteral("modified after the window refreshed: %1").arg(doc->document->modified()));
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
