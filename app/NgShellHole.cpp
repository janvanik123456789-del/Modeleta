// SPDX-License-Identifier: MIT
// Hole (docs/DIRY.md): the classic way of placing it. Pick up to two edges, click a planar face: a sketch with a point appears at the
// click, already held by its distances from the edges, and a simple hole stands there; the values are edited afterwards.
#include "NgShell.hpp"
#include "NgDocument.hpp"
#include "NgLog.hpp"
#include "NgSketcher.hpp"
#include "NgThreadDatabase.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QLabel>
#include <QJsonDocument>
#include <QJsonObject>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QFormLayout>
#include <QPushButton>
#include <QShortcut>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

namespace cadcat {

namespace {

QString command_json(const QJsonObject &command) {
    return QString::fromUtf8(QJsonDocument(command).toJson(QJsonDocument::Compact));
}

} // namespace

// Esc while the command waits: the picks go and the command is over.
void NgShell::cancel_hole() {
    disconnect(hole_pick_);
    if (hole_escape_ != nullptr) {
        hole_escape_->setEnabled(false);
    }
    if (Doc *doc = active_doc(); doc != nullptr && doc->viewer != nullptr) {
        doc->viewer->set_chain_picking(false);
        doc->viewer->drop_picks();
    }
    hint_->setText(QCoreApplication::translate("cadcat", "Hole cancelled"));
}

void NgShell::insert_hole() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product() || doc->sketcher == nullptr || doc->sketcher->active()) {
        return;
    }
    NgViewer *viewer = doc->viewer;
    disconnect(hole_pick_);
    // The classic way: the edges and the face picked first, then the command. The face's click is the place when it was the last pick.
    {
        const NgViewer::PickInfo info = viewer->last_pick();
        QString face_body, face_name;
        std::vector<std::pair<QString, QString>> edges;
        const std::vector<NgViewer::PickedName> picked = viewer->picked_names();
        for (const NgViewer::PickedName &name : picked) {
            if (name.kind == QLatin1String("face") && name.planar) {
                face_body = name.body;
                face_name = name.name;
            }
        }
        if (!face_name.isEmpty() && info.has_click && info.geometry.type == QLatin1String("plane")) {
            for (const NgViewer::PickedName &name : picked) {
                if (name.kind == QLatin1String("edge") && name.body == face_body && edges.size() < 2) {
                    edges.push_back({name.body, name.name});
                }
            }
            viewer->drop_picks();
            make_hole(*doc, face_body, face_name, {info.click[0], info.click[1], info.click[2]}, edges, true);
            return;
        }
    }
    viewer->set_chain_picking(true);   // the edges stay picked while the face is clicked
    viewer->set_mixed_picking(true);   // and a face may follow them in the same chain
    if (hole_escape_ == nullptr) {
        hole_escape_ = new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] { cancel_hole(); });
    }
    hole_escape_->setEnabled(true);
    hint_->setText(QCoreApplication::translate("cadcat", "Hole: pick up to two edges (Ctrl adds), then click a planar face"));
    hole_pick_ = connect(viewer, &NgViewer::element_picked, this, [this, doc, viewer](const QString &, const QString &kind, int, const QString &) {
        if (kind != QLatin1String("face")) {
            return;
        }
        const NgViewer::PickInfo info = viewer->last_pick();
        QString face_body, face_name;
        std::vector<std::pair<QString, QString>> edges;
        const std::vector<NgViewer::PickedName> picked = viewer->picked_names();
        for (const NgViewer::PickedName &name : picked) {
            if (name.kind == QLatin1String("face") && name.planar) {
                face_body = name.body;   // the last planar face picked is the one clicked
                face_name = name.name;
            }
        }
        if (face_name.isEmpty() || !info.has_click) {
            report_error(QCoreApplication::translate("cadcat", "Hole: click a planar face (face %1, click %2, picks %3)").arg(face_name, info.has_click ? QStringLiteral("yes") : QStringLiteral("no")).arg(static_cast<int>(picked.size())));
            return;
        }
        for (const NgViewer::PickedName &name : picked) {
            if (name.kind == QLatin1String("edge") && name.body == face_body && edges.size() < 2) {
                edges.push_back({name.body, name.name});
            }
        }
        disconnect(hole_pick_);
        hole_escape_->setEnabled(false);
        viewer->set_chain_picking(false);
        viewer->drop_picks();
        make_hole(*doc, face_body, face_name, {info.click[0], info.click[1], info.click[2]}, edges, true);
    });
}

// The positioning sketch with its point held by the edges' distances, then a simple hole on the point (Ø10, 10 deep, the side that cuts).
bool NgShell::make_hole(Doc &doc, const QString &face_body, const QString &face_name, const std::array<double, 3> &click,
                        const std::vector<std::pair<QString, QString>> &edges, bool with_dialog) {
    const QString face = QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("body"), face_body}, {QStringLiteral("face"), face_name}})
                                               .toJson(QJsonDocument::Compact));
    const auto feature_count = [&doc] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray().size();
    };
    const int start_count = feature_count();
    // What was made for a hole that failed goes back (the sketch, its point and dimensions, a feature that stands with an error).
    const auto rollback = [&doc, &feature_count, start_count] {
        try {
            for (int guard = 0; guard < 64 && feature_count() > start_count; ++guard) {
                doc.document->command(R"({"cmd":"undo"})");
            }
        } catch (const KernelError &) {
        }
    };
    // The positioning sketch, then the hole that stands on its point.
    start_sketch(doc, face);
    if (!doc.sketcher->active()) {
        return false;
    }
    const QString point = doc.sketcher->place_point(click, edges);
    const QString sketch_uid = doc.sketcher->sketch_uid();
    doc.sketcher->end();   // the positioning sketch is not opened for the user (classic CAD keeps it behind the hole)
    if (point.isEmpty()) {
        rollback();
        refresh_document(doc, false);
        report_error(QCoreApplication::translate("cadcat", "Hole: the position could not be made"));
        return false;
    }
    const auto body_volume = [&doc, &face_body] {
        const QJsonDocument answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"properties"})")));
        const QJsonArray rows = answer.object().value(QStringLiteral("bodies")).toArray();
        for (const QJsonValue &row : rows) {
            if (row.toObject().value(QStringLiteral("uid")).toString() == face_body) {
                return row.toObject().value(QStringLiteral("volume")).toDouble();
            }
        }
        return 0.0;
    };
    try {
        const double before = body_volume();
        QString made;
        QString failure;
        for (const bool flip : {false, true}) {
            const QJsonObject def{{QStringLiteral("type"), QStringLiteral("hole")},
                                  {QStringLiteral("placement"), QJsonObject{{QStringLiteral("type"), QStringLiteral("sketch_points")},
                                                                           {QStringLiteral("sketch"), sketch_uid},
                                                                           {QStringLiteral("points"), QJsonArray{point}}}},
                                  {QStringLiteral("diameter"), 10.0},
                                  {QStringLiteral("extent"), QJsonObject{{QStringLiteral("type"), QStringLiteral("distance")}, {QStringLiteral("depth"), 10.0}}},
                                  {QStringLiteral("flip"), flip},
                                  {QStringLiteral("participants"), QJsonArray{face_body}}};
            const int count_before = feature_count();
            QJsonObject result;
            try {
                result = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(
                             command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}).toStdString()))).object();
            } catch (const KernelError &error) {
                result.insert(QStringLiteral("error"), QString::fromStdString(error.what()));
            }
            const QString error = result.value(QStringLiteral("error")).toString();
            if (error.isEmpty() && before - body_volume() > 1e-6) {
                made = result.value(QStringLiteral("uid")).toString();
                break;   // material came out: the side is right
            }
            failure = error;
            if (feature_count() > count_before) {
                doc.document->command(R"({"cmd":"undo"})");   // it stands with an error or cut nothing: the other way round
            }
        }
        if (made.isEmpty()) {
            rollback();
            refresh_document(doc, false);
            report_error(failure.isEmpty() ? QCoreApplication::translate("cadcat", "Hole: the hole does not reach the material") : QCoreApplication::translate("cadcat", "Hole: ") + failure);
            return false;
        }
        try {
            doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")},
                                                            {QStringLiteral("uid"), sketch_uid}, {QStringLiteral("visible"), false}}).toStdString());
        } catch (const KernelError &) {
        }
        doc.feature_body.insert(made, face_body);
        leave_geometrical_set(doc);
        refresh_document(doc, true);
        activate_workbench(&doc);
        hint_->setText(QCoreApplication::translate("cadcat", "Hole added"));
        if (with_dialog) {
            hole_dialog(doc, made, start_count);   // the values are edited in the classic Hole Definition; Cancel takes the whole hole back
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    return true;
}

namespace {

constexpr const char *kThreadMetaName = "cadcat_hole_threads";

// The threads the holes were given from the database: {hole uid: {type, designation}} (a parameter's comment, as the sketch helpers are kept).
QJsonObject read_thread_meta(NgDocument &document, bool *known = nullptr) {
    QJsonObject whole;
    bool found = false;
    try {
        for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"parameters"})"))).array()) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString() == QLatin1String(kThreadMetaName)) {
                found = true;
                whole = QJsonDocument::fromJson(row.value(QStringLiteral("comment")).toString().toUtf8()).object();
            }
        }
    } catch (const KernelError &) {
    }
    if (known != nullptr) {
        *known = found;
    }
    return whole;
}

// Writes one hole's thread (an empty object takes it away). Returns the number of document commands it took.
int write_thread_meta(NgDocument &document, const QString &uid, const QJsonObject &meta) {
    bool known = false;
    QJsonObject whole = read_thread_meta(document, &known);
    if (whole.value(uid).toObject() == meta) {
        return 0;
    }
    if (meta.isEmpty()) {
        whole.remove(uid);
    } else {
        whole.insert(uid, meta);
    }
    try {
        document.command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), known ? QStringLiteral("set_parameter") : QStringLiteral("add_parameter")},
                                                   {QStringLiteral("name"), QString::fromLatin1(kThreadMetaName)},
                                                   {QStringLiteral("value"), 0},
                                                   {QStringLiteral("comment"), QString::fromUtf8(QJsonDocument(whole).toJson(QJsonDocument::Compact))}})
                             .toJson(QJsonDocument::Compact).toStdString());
        return 1;
    } catch (const KernelError &) {
        return 0;
    }
}

} // namespace

// The faces a feature made (their names are F<uid>:...) are lit on the part, as its row of the tree is picked.
void NgShell::light_feature_faces(Doc &doc, const QString &uid) {
    if (doc.viewer == nullptr || uid.isEmpty()) {
        return;
    }
    doc.viewer->drop_picks();
    doc.viewer->select_body(QString());   // not the whole body: only the feature's own faces are lit
    if (!doc.viewer->hold_feature_faces(uid)) {
        const QString body = doc.feature_body.value(uid);   // a feature with no faces of its own (a sketch ...): the body, as before
        doc.viewer->select_body(body.isEmpty() ? uid + QStringLiteral(".b0") : body);
        return;
    }
    doc.constraint_lit = true;   // the next row picked lets the lit faces go
}

// The classic Hole Definition: the Extension and Type tabs of a hole that stands already (its values are changed with Preview and OK).
void NgShell::hole_dialog(Doc &doc, const QString &uid, int rollback_to) {
    const auto ask = [&doc](const QByteArray &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json.toStdString())));
    };
    QJsonObject old_def;
    QJsonObject parameters;   // name -> value
    try {
        old_def = ask(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8()).object().value(QStringLiteral("def")).toObject();
        for (const QJsonValue &p : ask(R"({"query":"parameters"})").array()) {
            parameters.insert(p.toObject().value(QStringLiteral("name")).toString(), p.toObject().value(QStringLiteral("value")));
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    if (old_def.value(QStringLiteral("type")).toString() != QLatin1String("hole")) {
        return;
    }
    constexpr double kPi = 3.14159265358979323846;
    const auto number = [&parameters](const QJsonValue &value, double fallback) {
        if (value.isString()) {
            return parameters.value(value.toString()).toDouble(fallback);
        }
        return value.isDouble() ? value.toDouble() : fallback;
    };
    const QJsonObject old_kind = old_def.value(QStringLiteral("kind")).toObject();
    const QString kind_type = old_kind.isEmpty() ? QStringLiteral("simple") : old_kind.value(QStringLiteral("type")).toString();
    const QJsonObject old_extent = old_def.value(QStringLiteral("extent")).toObject();
    const bool through = old_extent.value(QStringLiteral("type")).toString() == QLatin1String("through_all");
    const double diameter0 = number(old_def.value(QStringLiteral("diameter")), 10.0);
    const double depth0 = number(old_extent.value(QStringLiteral("depth")), 10.0);
    const bool flat0 = old_def.value(QStringLiteral("flat")).toBool(false);
    const double tip0 = number(old_def.value(QStringLiteral("tip_angle")), 118.0 * kPi / 180.0) * 180.0 / kPi;

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Hole Definition"));
    auto *outer = new QVBoxLayout(dialog);
    auto *tabs = new QTabWidget(dialog);
    outer->addWidget(tabs);
    const auto length_spin = [dialog](double value) {
        auto *spin = new QDoubleSpinBox(dialog);
        spin->setDecimals(4);
        spin->setRange(0.0001, 100000.0);
        spin->setSuffix(QStringLiteral(" mm"));
        spin->setValue(value);
        return spin;
    };
    const auto angle_spin = [dialog](double value, double low, double high) {
        auto *spin = new QDoubleSpinBox(dialog);
        spin->setDecimals(3);
        spin->setRange(low, high);
        spin->setSuffix(QStringLiteral(" deg"));
        spin->setValue(value);
        return spin;
    };

    // Extension
    auto *extension = new QWidget(dialog);
    auto *ext_form = new QFormLayout(extension);
    auto *extent_box = new QComboBox(extension);
    extent_box->addItem(QCoreApplication::translate("cadcat", "Blind"));
    extent_box->addItem(QCoreApplication::translate("cadcat", "Up To Last"));
    extent_box->setCurrentIndex(through ? 1 : 0);
    ext_form->addRow(QCoreApplication::translate("cadcat", "Extension:"), extent_box);
    auto *diameter = length_spin(diameter0);
    ext_form->addRow(QCoreApplication::translate("cadcat", "Diameter:"), diameter);
    auto *depth = length_spin(depth0);
    ext_form->addRow(QCoreApplication::translate("cadcat", "Depth:"), depth);
    auto *bottom = new QComboBox(extension);
    bottom->addItem(QCoreApplication::translate("cadcat", "Flat"));
    bottom->addItem(QCoreApplication::translate("cadcat", "V-Bottom"));
    bottom->setCurrentIndex(flat0 ? 0 : 1);
    ext_form->addRow(QCoreApplication::translate("cadcat", "Bottom:"), bottom);
    auto *tip = angle_spin(tip0, 1.0, 179.0);
    ext_form->addRow(QCoreApplication::translate("cadcat", "Angle:"), tip);
    auto *reverse = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse Direction"), extension);
    reverse->setChecked(old_def.value(QStringLiteral("flip")).toBool(false));
    ext_form->addRow(reverse);
    // The dimensions that place the hole (distances from the edges), edited here without opening the sketch.
    struct PlaceDim {
        QString id;
        QDoubleSpinBox *box;
        double original;
    };
    auto place_dims = std::make_shared<std::vector<PlaceDim>>();
    const QString place_sketch = old_def.value(QStringLiteral("placement")).toObject().value(QStringLiteral("sketch")).toString();
    if (!place_sketch.isEmpty()) {
        try {
            const QJsonObject sketch_rows = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(place_sketch).toUtf8()).object();
            int n = 0;
            for (const QJsonValue &value : sketch_rows.value(QStringLiteral("dimensions")).toArray()) {
                const QJsonObject row = value.toObject();
                if (row.value(QStringLiteral("driven")).toBool(false) || !row.value(QStringLiteral("measured")).isDouble()) {
                    continue;
                }
                auto *box = new QDoubleSpinBox(extension);
                box->setRange(0.0, 100000.0);
                box->setDecimals(3);
                box->setSuffix(QStringLiteral(" mm"));
                const double measured = std::abs(row.value(QStringLiteral("measured")).toDouble());
                box->setValue(measured);
                ext_form->addRow(QCoreApplication::translate("cadcat", "Position %1:").arg(++n), box);
                place_dims->push_back({row.value(QStringLiteral("id")).toString(), box, measured});
            }
        } catch (const KernelError &) {
        }
    }
    auto *position = new QPushButton(QCoreApplication::translate("cadcat", "Positioning Sketch..."), extension);
    ext_form->addRow(position);
    tabs->addTab(extension, QCoreApplication::translate("cadcat", "Extension"));
    const auto refresh_extension = [=] {
        depth->setEnabled(extent_box->currentIndex() == 0);
        const bool blind = extent_box->currentIndex() == 0;
        bottom->setEnabled(blind);
        tip->setEnabled(blind && bottom->currentIndex() == 1);
    };
    QObject::connect(extent_box, &QComboBox::currentIndexChanged, dialog, refresh_extension);
    QObject::connect(bottom, &QComboBox::currentIndexChanged, dialog, refresh_extension);
    refresh_extension();

    // Type
    auto *type_page = new QWidget(dialog);
    auto *type_form = new QFormLayout(type_page);
    auto *type_box = new QComboBox(type_page);
    const QStringList type_names{QCoreApplication::translate("cadcat", "Simple"), QCoreApplication::translate("cadcat", "Tapered"), QCoreApplication::translate("cadcat", "Counterbored"), QCoreApplication::translate("cadcat", "Countersunk"), QCoreApplication::translate("cadcat", "Counterdrilled")};
    const QStringList type_keys{QStringLiteral("simple"), QStringLiteral("tapered"), QStringLiteral("counterbore"), QStringLiteral("countersink"), QStringLiteral("counterdrill")};
    for (const QString &name : type_names) {
        type_box->addItem(name);
    }
    const bool tapered0 = old_def.contains(QStringLiteral("taper"));
    type_box->setCurrentIndex(std::max<qsizetype>(0, type_keys.indexOf(tapered0 && kind_type == QLatin1String("simple") ? QStringLiteral("tapered") : kind_type)));
    type_form->addRow(QCoreApplication::translate("cadcat", "Type:"), type_box);
    auto *taper = angle_spin(number(old_def.value(QStringLiteral("taper")), 5.0 * kPi / 180.0) * 180.0 / kPi, 0.001, 89.0);
    const int taper_row = type_form->rowCount();
    type_form->addRow(QCoreApplication::translate("cadcat", "Taper angle:"), taper);
    auto *c_diameter = length_spin(number(old_kind.value(QStringLiteral("diameter")), diameter0 * 2.0));
    const int c_diameter_row = type_form->rowCount();
    type_form->addRow(QCoreApplication::translate("cadcat", "Diameter:"), c_diameter);
    auto *c_depth = length_spin(number(old_kind.value(QStringLiteral("depth")), depth0 / 2.0));
    const int c_depth_row = type_form->rowCount();
    type_form->addRow(QCoreApplication::translate("cadcat", "Depth:"), c_depth);
    auto *c_angle = angle_spin(number(old_kind.value(QStringLiteral("angle")), kPi / 2.0) * 180.0 / kPi, 1.0, 179.0);
    const int c_angle_row = type_form->rowCount();
    type_form->addRow(QCoreApplication::translate("cadcat", "Angle:"), c_angle);
    tabs->addTab(type_page, QCoreApplication::translate("cadcat", "Type"));
    const auto refresh_type = [=] {
        const QString key = type_keys.at(type_box->currentIndex());
        type_form->setRowVisible(taper_row, key == QLatin1String("tapered"));
        type_form->setRowVisible(c_diameter_row, key != QLatin1String("simple") && key != QLatin1String("tapered"));
        type_form->setRowVisible(c_depth_row, key == QLatin1String("counterbore") || key == QLatin1String("counterdrill"));
        type_form->setRowVisible(c_angle_row, key == QLatin1String("countersink") || key == QLatin1String("counterdrill"));
    };
    QObject::connect(type_box, &QComboBox::currentIndexChanged, dialog, refresh_type);
    refresh_type();

    const auto same = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    // Thread Definition: the types are the CSV files of the thread directory, the sizes their rows (docs/DIRY.md)
    const QVector<NgThreadType> types = load_thread_types();
    const QJsonObject old_thread = old_def.value(QStringLiteral("thread")).toObject();
    const bool foreign_thread = !old_thread.isEmpty() && old_thread.value(QStringLiteral("standard")).toString() != QLatin1String("custom");
    const QJsonObject old_meta = read_thread_meta(*doc.document).value(uid).toObject();
    int start_type = -1, start_size = -1;
    {
        const QJsonObject custom = old_thread.value(QStringLiteral("custom")).toObject();
        for (int t = 0; t < types.size() && start_type < 0; ++t) {
            for (int r = 0; r < types.at(t).rows.size(); ++r) {
                const NgThreadRow &row = types.at(t).rows.at(r);
                const bool by_meta = !old_meta.isEmpty() && types.at(t).name == old_meta.value(QStringLiteral("type")).toString()
                                     && row.designation == old_meta.value(QStringLiteral("designation")).toString();
                const bool by_size = !custom.isEmpty() && same(row.major, number(custom.value(QStringLiteral("major")), 0.0))
                                     && same(row.pitch, number(custom.value(QStringLiteral("pitch")), 0.0));
                if (by_meta || by_size) {
                    start_type = t;
                    start_size = r;
                    break;
                }
            }
        }
    }
    auto *thread_page = new QWidget(dialog);
    auto *thread_form = new QFormLayout(thread_page);
    auto *threaded = new QCheckBox(QCoreApplication::translate("cadcat", "Threaded"), thread_page);
    threaded->setChecked(start_type >= 0 || foreign_thread);
    thread_form->addRow(threaded);
    auto *thread_type = new QComboBox(thread_page);
    for (const NgThreadType &type : types) {
        thread_type->addItem(type.name);
    }
    auto *thread_size = new QComboBox(thread_page);
    thread_form->addRow(QCoreApplication::translate("cadcat", "Thread type:"), thread_type);
    thread_form->addRow(QCoreApplication::translate("cadcat", "Thread size:"), thread_size);
    auto *right = new QCheckBox(QCoreApplication::translate("cadcat", "Right-Threaded"), thread_page);
    right->setChecked(old_thread.value(QStringLiteral("right_handed")).toBool(true));
    thread_form->addRow(right);
    auto *modeled = new QCheckBox(QCoreApplication::translate("cadcat", "Model the thread (cut into the wall; the bore is then the thread's minor diameter)"), thread_page);
    modeled->setChecked(old_thread.value(QStringLiteral("modeled")).toBool(false));
    thread_form->addRow(modeled);
    auto *thread_info = new QLabel(thread_page);
    thread_info->setWordWrap(true);
    thread_form->addRow(thread_info);
    tabs->addTab(thread_page, QCoreApplication::translate("cadcat", "Thread Definition"));
    const auto fill_sizes = [=] {
        thread_size->blockSignals(true);
        thread_size->clear();
        if (thread_type->currentIndex() >= 0) {
            for (const NgThreadRow &row : types.at(thread_type->currentIndex()).rows) {
                thread_size->addItem(row.designation);
            }
        }
        thread_size->blockSignals(false);
    };
    const auto current_row = [=]() -> const NgThreadRow * {
        if (thread_type->currentIndex() < 0 || thread_size->currentIndex() < 0) {
            return nullptr;
        }
        return &types.at(thread_type->currentIndex()).rows.at(thread_size->currentIndex());
    };
    const auto refresh_thread = [=] {
        const bool on = threaded->isChecked() && !foreign_thread;
        thread_type->setEnabled(on);
        thread_size->setEnabled(on);
        right->setEnabled(on);
        modeled->setEnabled(on);
        threaded->setEnabled(!foreign_thread);
        const NgThreadRow *row = current_row();
        if (foreign_thread) {
            thread_info->setText(QCoreApplication::translate("cadcat", "The thread of this hole (%1) comes from a file and is kept as it is.").arg(old_thread.value(QStringLiteral("designation")).toString()));
        } else if (on && row != nullptr) {
            thread_info->setText(QCoreApplication::translate("cadcat", "%1: major %2 mm, pitch %3 mm, inner diameter %4 mm (tap drill %5 mm)")
                                     .arg(row->designation).arg(row->major).arg(row->pitch).arg(row->minor).arg(row->tap_drill));
        } else {
            thread_info->setText(types.isEmpty() ? QCoreApplication::translate("cadcat", "No thread table: put .csv files into %1").arg(thread_directory()) : QString());
        }
    };
    const auto take_bore = [=] {
        // A thread from the database sets the hole's inner diameter.
        if (const NgThreadRow *row = current_row(); row != nullptr && threaded->isChecked() && !foreign_thread) {
            diameter->setValue(row->tap_drill);
        }
    };
    if (start_type >= 0) {
        thread_type->setCurrentIndex(start_type);
    }
    fill_sizes();
    if (start_size >= 0) {
        thread_size->setCurrentIndex(start_size);
    }
    QObject::connect(thread_type, &QComboBox::currentIndexChanged, dialog, [=] { fill_sizes(); take_bore(); refresh_thread(); });
    QObject::connect(thread_size, &QComboBox::currentIndexChanged, dialog, [=] { take_bore(); refresh_thread(); });
    QObject::connect(threaded, &QCheckBox::toggled, dialog, [=] { take_bore(); refresh_thread(); });
    refresh_thread();

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    auto *preview = buttons->addButton(QCoreApplication::translate("cadcat", "Preview"), QDialogButtonBox::ActionRole);
    outer->addWidget(buttons);

    auto applied = std::make_shared<int>(0);   // the changes Preview made: Cancel takes them back
    // The def the fields describe; a value that was not touched keeps what it was (a parameter's name stays).
    const auto build = [=, &number]() {
        QJsonObject def = old_def;
        def.insert(QStringLiteral("diameter"), same(diameter->value(), diameter0) ? old_def.value(QStringLiteral("diameter")) : QJsonValue(diameter->value()));
        if (extent_box->currentIndex() == 1) {
            def.insert(QStringLiteral("extent"), QJsonObject{{QStringLiteral("type"), QStringLiteral("through_all")}});
        } else {
            def.insert(QStringLiteral("extent"), QJsonObject{{QStringLiteral("type"), QStringLiteral("distance")},
                                                              {QStringLiteral("depth"), same(depth->value(), depth0) && !through ? old_extent.value(QStringLiteral("depth")) : QJsonValue(depth->value())}});
        }
        if (bottom->currentIndex() == 0 || extent_box->currentIndex() == 1) {
            def.insert(QStringLiteral("flat"), true);
            def.remove(QStringLiteral("tip_angle"));
        } else {
            def.remove(QStringLiteral("flat"));
            def.insert(QStringLiteral("tip_angle"), same(tip->value(), tip0) && old_def.contains(QStringLiteral("tip_angle")) ? old_def.value(QStringLiteral("tip_angle")) : QJsonValue(tip->value() * kPi / 180.0));
        }
        const QString key = type_keys.at(type_box->currentIndex());
        def.remove(QStringLiteral("kind"));
        def.remove(QStringLiteral("taper"));
        if (key == QLatin1String("tapered")) {
            def.insert(QStringLiteral("taper"), taper->value() * kPi / 180.0);
        } else if (key == QLatin1String("counterbore")) {
            def.insert(QStringLiteral("kind"), QJsonObject{{QStringLiteral("type"), key}, {QStringLiteral("diameter"), c_diameter->value()}, {QStringLiteral("depth"), c_depth->value()}});
        } else if (key == QLatin1String("countersink")) {
            def.insert(QStringLiteral("kind"), QJsonObject{{QStringLiteral("type"), key}, {QStringLiteral("diameter"), c_diameter->value()}, {QStringLiteral("angle"), c_angle->value() * kPi / 180.0}});
        } else if (key == QLatin1String("counterdrill")) {
            def.insert(QStringLiteral("kind"), QJsonObject{{QStringLiteral("type"), key}, {QStringLiteral("diameter"), c_diameter->value()},
                                                          {QStringLiteral("depth"), c_depth->value()}, {QStringLiteral("angle"), c_angle->value() * kPi / 180.0}});
        }
        if (!foreign_thread) {
            def.remove(QStringLiteral("thread"));
            const NgThreadRow *row = current_row();
            if (threaded->isChecked() && modeled->isChecked() && row != nullptr) {
                def.insert(QStringLiteral("thread"), QJsonObject{{QStringLiteral("standard"), QStringLiteral("custom")},
                                                                  {QStringLiteral("custom"), QJsonObject{{QStringLiteral("major"), row->major}, {QStringLiteral("pitch"), row->pitch}}},
                                                                  {QStringLiteral("right_handed"), right->isChecked()},
                                                                  {QStringLiteral("modeled"), true}});
            }
        }
        if (reverse->isChecked()) {
            def.insert(QStringLiteral("flip"), true);
        } else {
            def.remove(QStringLiteral("flip"));
        }
        return def;
    };
    const auto apply = [=, &doc]() {
        try {
            for (PlaceDim &dim : *place_dims) {
                if (std::abs(dim.box->value() - dim.original) > 1e-9) {
                    doc.document->command(command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("sketch.set_dimension")}, {QStringLiteral("sketch"), place_sketch},
                                                                   {QStringLiteral("dimension"), dim.id}, {QStringLiteral("value"), QString::number(dim.box->value(), 'g', 12)}}).toStdString());
                    dim.original = dim.box->value();
                    ++*applied;
                }
            }
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->command(
                                           command_json(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), uid},
                                                                    {QStringLiteral("def"), build()}}).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            ++*applied;
            if (error.isEmpty() && !foreign_thread) {
                // What the database gave is kept beside the hole (the dialog finds the size again from it).
                QJsonObject meta;
                if (const NgThreadRow *row = current_row(); row != nullptr && threaded->isChecked()) {
                    meta = QJsonObject{{QStringLiteral("type"), types.at(thread_type->currentIndex()).name}, {QStringLiteral("designation"), row->designation}};
                }
                *applied += write_thread_meta(*doc.document, uid, meta);
            }
            refresh_document(doc, false);
            if (!error.isEmpty()) {
                report_error(QCoreApplication::translate("cadcat", "Hole: ") + error);
                return false;
            }
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return false;
        }
        return true;
    };
    QObject::connect(preview, &QPushButton::clicked, dialog, [apply] { apply(); });
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [this, dialog, apply, &doc] {
        if (apply()) {
            activate_workbench(&doc);
            hint_->setText(QCoreApplication::translate("cadcat", "Hole edited"));
            dialog->accept();
        }
    });
    // The dimensions are drawn in the part (a line from the hole to the edge with its value); a double click on one asks for a new value.
    auto spot_ids = std::make_shared<QStringList>();
    const auto show_marks = [place_dims, place_sketch, spot_ids, &doc] {
        std::vector<NgViewer::MeasureMark> marks;
        std::vector<std::array<double, 3>> spots;
        spot_ids->clear();
        for (const NgPlacementDimension &dim : placement_dimensions(*doc.document, place_sketch)) {
            NgViewer::MeasureMark mark;
            for (int i = 0; i < 3; ++i) {
                mark.a[i] = dim.a[i];
                mark.b[i] = dim.b[i];
            }
            mark.text = QString::number(dim.value, 'g', 6);
            marks.push_back(mark);
            spots.push_back({(dim.a[0] + dim.b[0]) / 2, (dim.a[1] + dim.b[1]) / 2, (dim.a[2] + dim.b[2]) / 2});
            spot_ids->append(dim.id);
        }
        doc.viewer->set_measure_marks(std::move(marks));
        doc.viewer->set_edit_spots(std::move(spots));
    };
    show_marks();
    QObject::connect(preview, &QPushButton::clicked, dialog, show_marks);
    QObject::connect(doc.viewer, &NgViewer::spot_double_clicked, dialog, [dialog, place_dims, spot_ids, apply, show_marks](int index) {
        if (index < 0 || index >= spot_ids->size()) {
            return;
        }
        for (PlaceDim &dim : *place_dims) {
            if (dim.id == spot_ids->at(index)) {
                bool ok = false;
                const double value = QInputDialog::getDouble(dialog, QCoreApplication::translate("cadcat", "Hole position"), QCoreApplication::translate("cadcat", "Distance (mm):"), dim.box->value(), 0.0, 100000.0, 3, &ok);
                if (ok) {
                    dim.box->setValue(value);
                    if (apply()) {
                        show_marks();
                    }
                }
                return;
            }
        }
    });
    QObject::connect(dialog, &QDialog::finished, dialog, [&doc] {
        doc.viewer->set_measure_marks({});
        doc.viewer->set_edit_spots({});
    });
    QObject::connect(position, &QPushButton::clicked, dialog, [this, dialog, apply, &doc, old_def] {
        const QString sketch = old_def.value(QStringLiteral("placement")).toObject().value(QStringLiteral("sketch")).toString();
        if (!sketch.isEmpty() && apply()) {
            dialog->accept();
            start_sketch(doc, QString(), sketch);   // the positioning sketch is taken up again; the dimensions of the point are edited there
        }
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, [this, dialog, &doc, applied, rollback_to] {
        try {
            if (rollback_to >= 0) {
                // A new hole: all of it goes (the hole, its sketch with the point and the dimensions).
                const auto count = [&doc] {
                    return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray().size();
                };
                for (int guard = 0; guard < 64 && count() > rollback_to; ++guard) {
                    doc.document->command(R"({"cmd":"undo"})");
                }
            } else {
                for (int i = 0; i < *applied; ++i) {
                    doc.document->command(R"({"cmd":"undo"})");
                }
            }
            refresh_document(doc, false);
            activate_workbench(&doc);
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
        }
        dialog->reject();
    });
    dialog->show();   // not modal: the part is looked at meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Hole Definition"));
}

} // namespace cadcat
