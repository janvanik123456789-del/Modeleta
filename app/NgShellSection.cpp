// Section Analysis: the model cut at a plane, with the cut faces hatched, a panel on the right and an arrow that drags the
// plane. A look only: nothing of the design changes.
#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDockWidget>
#include <QEventLoop>
#include <QFile>
#include <QMouseEvent>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QLineEdit>
#include <QInputDialog>
#include <QPushButton>
#include <QShortcut>
#include <functional>
#include <QStandardItemModel>
#include <QTimer>
#include <QVBoxLayout>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>

#include <cmath>

namespace cadcat {

namespace {

QString words(const char *text) { return QCoreApplication::translate("cadcat", text); }

}   // namespace

// The plane as it stands: the chosen one, turned about the axis and moved along its normal.
void NgShell::apply_section() {
    if (section_.viewer.isNull()) {
        return;
    }
    const gp_Dir base(section_.normal);
    const gp_Ax1 axis = section_.has_axis ? section_.axis : gp_Ax1(section_.origin, gp_Ax3(section_.origin, base).XDirection());
    const gp_Ax1 turned = gp_Ax1(section_.origin, base).Rotated(axis, section_.angle * M_PI / 180.0);
    const gp_Dir normal = turned.Direction();
    const gp_Pnt origin = turned.Location().Translated(gp_Vec(normal) * section_.offset);
    section_.viewer->set_section(origin, section_.flipped ? normal.Reversed() : normal, axis.Direction(), true);
    if (section_timer_ != nullptr) {
        section_timer_->start();   // the figures once the plane rests
    }
}

// The cross section's area and the length of its outline, from the kernel.
void NgShell::section_figures() {
    if (section_.viewer.isNull()) {
        return;
    }
    section_.viewer->hatch_section();
    if (section_result_ == nullptr) {
        return;
    }
    Doc *doc = section_doc();
    gp_Pnt origin;
    gp_Dir normal;
    if (doc == nullptr || !section_.viewer->section_plane(origin, normal)) {
        return;
    }
    const QJsonObject query{{QStringLiteral("query"), QStringLiteral("section")},
                            {QStringLiteral("world"), true},
                            {QStringLiteral("plane"), QJsonObject{{QStringLiteral("origin"), QJsonArray{origin.X(), origin.Y(), origin.Z()}},
                                                                  {QStringLiteral("normal"), QJsonArray{normal.X(), normal.Y(), normal.Z()}}}}};
    try {
        const QJsonObject found = QJsonDocument::fromJson(QByteArray::fromStdString(
            doc->document->query(QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString()))).object();
        section_result_->setText(words(QT_TRANSLATE_NOOP("cadcat", "Section area: %1 mm²\nOutline length: %2 mm"))
                                     .arg(found.value(QStringLiteral("area")).toDouble(), 0, 'f', 3)
                                     .arg(found.value(QStringLiteral("length")).toDouble(), 0, 'f', 3));
    } catch (const KernelError &error) {
        section_result_->setText(QString::fromUtf8(error.what()));
    }
}

// A flat face takes the cut; a straight edge is the axis it turns about; a round face or edge lays the plane along the
// hole's axis, to be turned about it.
void NgShell::section_pick() {
    if (section_dock_ == nullptr || section_.viewer.isNull()) {
        return;
    }
    const std::vector<TopoDS_Shape> picked = section_.viewer->picked_shapes();
    if (picked.empty() || !section_take(picked.back())) {
        return;
    }
    // the picked element is the command's now: its lighting would only stand in the way of the cut
    QTimer::singleShot(0, this, [viewer = section_.viewer] {
        if (!viewer.isNull()) {
            viewer->drop_picks();
        }
    });
    show_section_state();
    apply_section();
}

bool NgShell::section_take(const TopoDS_Shape &shape) {
    if (shape.ShapeType() == TopAbs_FACE) {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        if (surface.GetType() == GeomAbs_Cylinder) {
            section_along(surface.Cylinder().Axis());
        } else if (surface.GetType() == GeomAbs_Cone) {
            section_along(surface.Cone().Axis());
        } else if (surface.GetType() == GeomAbs_Plane) {
            GProp_GProps middle;
            BRepGProp::SurfaceProperties(shape, middle);
            gp_Dir normal = surface.Plane().Axis().Direction();
            if (!surface.Plane().Direct()) {
                normal.Reverse();
            }
            if (shape.Orientation() == TopAbs_REVERSED) {
                normal.Reverse();
            }
            section_.origin = middle.CentreOfMass();
            section_.normal = normal;
            section_.offset = 0;
            section_.angle = 0;
            section_.has_axis = false;
            section_.plane_name = words(QT_TRANSLATE_NOOP("cadcat", "Picked face"));
        } else {
            return false;
        }
    } else if (shape.ShapeType() == TopAbs_EDGE) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        if (curve.GetType() == GeomAbs_Circle) {
            section_along(curve.Circle().Axis());
        } else if (curve.GetType() == GeomAbs_Line) {
            section_.axis = curve.Line().Position();
            section_.has_axis = true;
        } else {
            return false;
        }
    } else {
        return false;
    }
    return true;
}

// The plane laid through a hole's axis, facing as near as it can the way the cut faced before.
void NgShell::section_along(const gp_Ax1 &axis) {
    const gp_Vec along(axis.Direction());
    gp_Vec normal(section_.normal);
    for (const gp_Vec &other : {gp_Vec(1, 0, 0), gp_Vec(0, 1, 0)}) {
        if ((normal - along * normal.Dot(along)).Magnitude() < 0.1) {
            normal = other;
        }
    }
    normal -= along * normal.Dot(along);
    // the point of the axis beside the model's middle
    const double reach = gp_Vec(axis.Location(), section_.middle).Dot(along);
    section_.origin = axis.Location().Translated(along * reach);
    section_.normal = gp_Dir(normal);
    section_.axis = gp_Ax1(section_.origin, axis.Direction());
    section_.has_axis = true;
    section_.offset = 0;
    section_.angle = 0;
    section_.plane_name = words(QT_TRANSLATE_NOOP("cadcat", "Through the hole's axis"));
}

void NgShell::show_section_state() {
    if (section_dock_ == nullptr) {
        return;
    }
    section_plane_label_->setText(section_.plane_name);
    section_axis_label_->setText(section_.has_axis ? words(QT_TRANSLATE_NOOP("cadcat", "Picked edge"))
                                                   : words(QT_TRANSLATE_NOOP("cadcat", "in the plane (or pick an edge)")));
    const QSignalBlocker one(section_distance_), two(section_angle_);
    section_distance_->setValue(section_.offset);
    section_angle_->setValue(section_.angle);
}

NgShell::Doc *NgShell::section_doc() const {
    for (Doc *each : docs_) {
        if (each != nullptr && !section_.viewer.isNull() && each->viewer == section_.viewer) {
            return each;
        }
    }
    return nullptr;
}

namespace {

QJsonArray analyses_of(const NgDocument &document) {
    try {
        return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"analyses"})"))).array();
    } catch (const KernelError &) {
        return {};
    }
}

QJsonObject analysis_row(const NgDocument &document, const QString &name) {
    for (const QJsonValue &value : analyses_of(document)) {
        if (value.toObject().value(QStringLiteral("name")).toString() == name) {
            return value.toObject();
        }
    }
    return {};
}

gp_XYZ xyz(const QJsonValue &value) {
    const QJsonArray a = value.toArray();
    return gp_XYZ(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
}

// What an analysis says about itself, without what the query adds: the `def` of a command.
QJsonObject definition_of(QJsonObject row) {
    for (const char *added : {"name", "visible", "section", "error"}) {
        row.remove(QLatin1String(added));
    }
    return row;
}

}   // namespace

// The panel's cut as an analysis of the document: a fixed plane (turned already), the distance from it and the side.
void NgShell::commit_section() {
    Doc *doc = section_doc();
    if (doc == nullptr) {
        return;
    }
    const gp_Dir base(section_.normal);
    const gp_Ax1 axis = section_.has_axis ? section_.axis : gp_Ax1(section_.origin, gp_Ax3(section_.origin, base).XDirection());
    const gp_Ax1 turned = gp_Ax1(section_.origin, base).Rotated(axis, section_.angle * M_PI / 180.0);
    const gp_Pnt at = turned.Location();
    const gp_Dir to = turned.Direction();
    const QJsonObject def{{QStringLiteral("type"), QStringLiteral("section")},
                          {QStringLiteral("plane"), QJsonObject{{QStringLiteral("origin"), QJsonArray{at.X(), at.Y(), at.Z()}},
                                                                {QStringLiteral("normal"), QJsonArray{to.X(), to.Y(), to.Z()}}}},
                          {QStringLiteral("offset"), section_.offset},
                          {QStringLiteral("flip"), section_.flipped}};
    QJsonObject command{{QStringLiteral("cmd"), section_.editing.isEmpty() ? QStringLiteral("add_analysis") : QStringLiteral("edit_analysis")},
                        {QStringLiteral("def"), def}};
    if (!section_.editing.isEmpty()) {
        command.insert(QStringLiteral("name"), section_.editing);
        command.insert(QStringLiteral("visible"), true);
    }
    try {
        doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

// The view shows what the document says: the shown analysis cuts, without the panel's handles.
void NgShell::sync_section(Doc &doc) {
    if (doc.viewer == nullptr || (section_.viewer == doc.viewer && (section_dock_ != nullptr || section_.loose))) {
        return;   // the view is the panel's, or holds a cut that was not saved
    }
    for (const QJsonValue &value : analyses_of(*doc.document)) {
        const QJsonObject row = value.toObject();
        const QJsonObject plane = row.value(QStringLiteral("section")).toObject();
        if (row.value(QStringLiteral("type")).toString() != QLatin1String("section") || !row.value(QStringLiteral("visible")).toBool()
            || plane.isEmpty()) {
            continue;
        }
        const gp_Pnt origin(xyz(plane.value(QStringLiteral("origin"))));
        const gp_Dir normal(xyz(plane.value(QStringLiteral("normal"))));
        doc.viewer->set_section(origin, normal, gp_Ax3(origin, normal).XDirection(), false);
        doc.viewer->hatch_section();
        return;
    }
    doc.viewer->clear_section();
}

// `keep`: the cut is kept in the document (OK, or another panel takes the right side); else it is given up.
void NgShell::close_section(bool keep) {
    disconnect(section_picked_);
    if (section_dock_ == nullptr) {
        return;
    }
    removeDockWidget(section_dock_);
    section_dock_->deleteLater();
    section_dock_ = nullptr;
    section_result_ = nullptr;
    Doc *doc = section_doc();
    section_.loose = false;
    if (keep && section_save_->isChecked()) {
        commit_section();
    } else if (keep && doc != nullptr) {   // the view keeps the cut, without the handles
        section_.loose = true;
        gp_Pnt origin;
        gp_Dir normal;
        if (section_.viewer->section_plane(origin, normal)) {
            section_.viewer->set_section(origin, normal, gp_Ax3(origin, normal).XDirection(), false);
            section_.viewer->hatch_section();
        }
    }
    section_save_ = nullptr;
    if (doc != nullptr) {
        rebuild_tree(*doc);   // the row of the analysis, and the view as the document has it
    }
}

void NgShell::analysis_menu(Doc &doc, const QString &name, const QPoint &at) {
    const QJsonObject row = analysis_row(*doc.document, name);
    if (row.isEmpty()) {
        return;
    }
    const auto run = [this, &doc](const QJsonObject &command) {
        close_section(false);
        section_.loose = false;   // the document's analyses say what the view shows again
        try {
            doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        rebuild_tree(doc);
    };
    const bool shown = row.value(QStringLiteral("visible")).toBool();
    QMenu menu(this);
    menu.addAction(words(QT_TRANSLATE_NOOP("cadcat", "Edit Section Analysis")), this, [this, name] { open_section(name); });
    menu.addAction(words(QT_TRANSLATE_NOOP("cadcat", "Flip Section Analysis")), this, [run, row, name] {
        QJsonObject def = definition_of(row);
        def.insert(QStringLiteral("flip"), !def.value(QStringLiteral("flip")).toBool());
        run({{QStringLiteral("cmd"), QStringLiteral("edit_analysis")}, {QStringLiteral("name"), name}, {QStringLiteral("def"), def}});
    });
    menu.addSeparator();
    menu.addAction(shown ? words(QT_TRANSLATE_NOOP("cadcat", "Hide")) : words(QT_TRANSLATE_NOOP("cadcat", "Show")), this, [run, name, shown] {
        run({{QStringLiteral("cmd"), QStringLiteral("set_analysis_visible")}, {QStringLiteral("name"), name}, {QStringLiteral("visible"), !shown}});
    });
    menu.addAction(words(QT_TRANSLATE_NOOP("cadcat", "Rename")), this, [this, run, name] {
        bool ok = false;
        const QString to = QInputDialog::getText(this, words(QT_TRANSLATE_NOOP("cadcat", "Rename")), words(QT_TRANSLATE_NOOP("cadcat", "Name:")),
                                                 QLineEdit::Normal, name, &ok).trimmed();
        if (ok && !to.isEmpty() && to != name) {
            run({{QStringLiteral("cmd"), QStringLiteral("rename_analysis")}, {QStringLiteral("name"), name}, {QStringLiteral("new_name"), to}});
        }
    });
    menu.addAction(words(QT_TRANSLATE_NOOP("cadcat", "Delete")), this, [run, name] {
        run({{QStringLiteral("cmd"), QStringLiteral("delete_analysis")}, {QStringLiteral("name"), name}});
    });
    menu.exec(at);
}

void NgShell::open_section(const QString &analysis) {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        hint_->setText(words(QT_TRANSLATE_NOOP("cadcat", "Section Analysis: open a part or an assembly first")));
        return;
    }
    close_section(true);
    close_constraint();   // and with it the other panels of the right side
    close_measure();
    close_appearance();
    close_move();
    close_insert();

    // a new cut goes through the middle of the model; one left in the view, or an analysis edited, stands as it was
    if (!analysis.isEmpty() || !section_.loose || section_.viewer != doc->viewer) {
        gp_Pnt low, high;
        if (!doc->viewer->model_box(low, high)) {
            hint_->setText(words(QT_TRANSLATE_NOOP("cadcat", "Section Analysis: the model has no body to cut")));
            return;
        }
        section_ = SectionState{};
        section_.viewer = doc->viewer;
        section_.middle = gp_Pnt((low.XYZ() + high.XYZ()) / 2.0);
        section_.origin = section_.middle;
        section_.normal = gp_Dir(0, 0, 1);
        section_.plane_name = QStringLiteral("XY");
        const QJsonObject kept = analysis.isEmpty() ? QJsonObject() : analysis_row(*doc->document, analysis);
        if (!kept.isEmpty()) {
            section_.editing = analysis;
            QJsonObject plane = kept.value(QStringLiteral("plane")).toObject();
            const bool fixed = plane.contains(QStringLiteral("origin"));
            if (!fixed) {
                plane = kept.value(QStringLiteral("section")).toObject();   // a plane of another kind: where it stands now
            }
            if (!plane.isEmpty()) {
                section_.origin = gp_Pnt(xyz(plane.value(QStringLiteral("origin"))));
                section_.normal = gp_Dir(xyz(plane.value(QStringLiteral("normal"))));
                section_.offset = fixed ? kept.value(QStringLiteral("offset")).toDouble() : 0.0;
                section_.flipped = fixed && kept.value(QStringLiteral("flip")).toBool();
                section_.plane_name = analysis;
            }
        }
        connect(doc->viewer, &NgViewer::section_drag_started, this, &NgShell::start_section_drag, Qt::UniqueConnection);
        connect(doc->viewer, &NgViewer::section_dragged, this, &NgShell::drag_section, Qt::UniqueConnection);
        connect(doc->viewer, &NgViewer::section_turn_started, this, &NgShell::start_section_turn, Qt::UniqueConnection);
        connect(doc->viewer, &NgViewer::section_turned, this, &NgShell::turn_section, Qt::UniqueConnection);
    }
    if (section_timer_ == nullptr) {
        section_timer_ = new QTimer(this);
        section_timer_->setSingleShot(true);
        section_timer_->setInterval(250);
        connect(section_timer_, &QTimer::timeout, this, [this] { section_figures(); });
    }

    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    auto *heading = new QLabel(words(QT_TRANSLATE_NOOP("cadcat", "Section Analysis")), panel);
    QFont bold = heading->font();
    bold.setBold(true);
    heading->setFont(bold);
    layout->addWidget(heading);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    section_plane_label_ = new QLabel(panel);
    form->addRow(words(QT_TRANSLATE_NOOP("cadcat", "Plane:")), section_plane_label_);
    auto *planes = new QHBoxLayout;
    const std::pair<const char *, gp_Dir> base_planes[] = {{"XY", gp_Dir(0, 0, 1)}, {"YZ", gp_Dir(1, 0, 0)}, {"ZX", gp_Dir(0, 1, 0)}};
    for (const auto &[name, normal] : base_planes) {
        auto *button = new QPushButton(QString::fromLatin1(name), panel);
        button->setAutoDefault(false);
        planes->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, name = QString::fromLatin1(name), normal = normal] {
            section_.origin = section_.middle;
            section_.normal = normal;
            section_.offset = 0;
            section_.angle = 0;
            section_.has_axis = false;
            section_.plane_name = name;
            show_section_state();
            apply_section();
        });
    }
    form->addRow(QString(), planes);
    section_distance_ = new QDoubleSpinBox(panel);
    section_distance_->setRange(-1e6, 1e6);
    section_distance_->setDecimals(3);
    section_distance_->setSuffix(QStringLiteral(" mm"));
    form->addRow(words(QT_TRANSLATE_NOOP("cadcat", "Distance:")), section_distance_);
    section_axis_label_ = new QLabel(panel);
    section_axis_label_->setWordWrap(true);
    form->addRow(words(QT_TRANSLATE_NOOP("cadcat", "Axis:")), section_axis_label_);
    section_angle_ = new QDoubleSpinBox(panel);
    section_angle_->setRange(-360, 360);
    section_angle_->setDecimals(2);
    section_angle_->setSuffix(QStringLiteral("°"));
    form->addRow(words(QT_TRANSLATE_NOOP("cadcat", "Angle:")), section_angle_);
    auto *flip = new QPushButton(words(QT_TRANSLATE_NOOP("cadcat", "Flip")), panel);
    flip->setAutoDefault(false);
    form->addRow(QString(), flip);
    section_result_ = new QLabel(panel);
    section_result_->setWordWrap(true);
    layout->addWidget(section_result_);
    auto *hint = new QLabel(words(QT_TRANSLATE_NOOP("cadcat", "Pick a flat face to cut along it, a hole to cut through its axis, a straight edge to turn about it, or drag the arrow (it holds at hole axes).")), panel);
    hint->setWordWrap(true);
    hint->setEnabled(false);
    layout->addWidget(hint);
    section_save_ = new QCheckBox(words(QT_TRANSLATE_NOOP("cadcat", "Keep in the tree")), panel);
    section_save_->setChecked(!section_.editing.isEmpty());
    layout->addWidget(section_save_);
    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto *ok = new QPushButton(QStringLiteral("OK"), panel);
    auto *cancel = new QPushButton(words(QT_TRANSLATE_NOOP("cadcat", "Cancel")), panel);
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);
    layout->addStretch(1);

    section_dock_ = new QDockWidget(this);
    section_dock_->setObjectName(QStringLiteral("section_panel"));
    section_dock_->setTitleBarWidget(new QWidget(section_dock_));
    section_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
    section_dock_->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, section_dock_);
    connect(section_distance_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        section_.offset = value;
        apply_section();
    });
    connect(section_angle_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        section_.angle = value;
        apply_section();
    });
    connect(flip, &QPushButton::clicked, this, [this] {
        section_.flipped = !section_.flipped;
        apply_section();
    });
    connect(ok, &QPushButton::clicked, this, [this] { close_section(true); });
    connect(cancel, &QPushButton::clicked, this, [this] { close_section(false); });
    connect(new QShortcut(QKeySequence(Qt::Key_Escape), panel), &QShortcut::activated, this, [this] { close_section(false); });
    section_picked_ = connect(doc->viewer, &NgViewer::element_picked, this, [this] { section_pick(); });
    show_section_state();
    apply_section();
    if (!doc->viewer->picked_shapes().empty()) {
        section_pick();   // chosen first, then the command
    }
}

void NgShell::start_section_drag() {
    section_.drag_from = section_.offset;
    section_.holes = section_.viewer.isNull() ? std::vector<gp_Ax1>() : section_.viewer->hole_axes();
}

// The distance that lays the plane through a hole's axis, when `offset` is within a few pixels of one; else `offset`.
double NgShell::snap_to_hole(double offset) const {
    const gp_Dir base(section_.normal);
    const gp_Ax1 axis = section_.has_axis ? section_.axis : gp_Ax1(section_.origin, gp_Ax3(section_.origin, base).XDirection());
    const gp_Ax1 turned = gp_Ax1(section_.origin, base).Rotated(axis, section_.angle * M_PI / 180.0);
    double near = section_.viewer->model_length(9), found = offset;
    for (const gp_Ax1 &hole : section_.holes) {
        if (std::abs(hole.Direction().Dot(turned.Direction())) > 0.01) {
            continue;   // the plane never holds this axis
        }
        const double at = gp_Vec(turned.Location(), hole.Location()).Dot(gp_Vec(turned.Direction()));
        if (std::abs(at - offset) < near) {
            near = std::abs(at - offset);
            found = at;
        }
    }
    return found;
}

void NgShell::start_section_turn() { section_.turn_from = section_.angle; }

void NgShell::turn_section(double degrees) {
    section_.angle = std::remainder(std::round(section_.turn_from + degrees), 360.0);
    show_section_state();
    apply_section();
}

void NgShell::drag_section(double delta) {
    if (section_.viewer.isNull()) {
        return;
    }
    section_.offset = snap_to_hole(section_.drag_from + delta);
    show_section_state();
    apply_section();
}

// A check of the cut: the file opened, the panel up, the plane moved and the arrow dragged; pictures beside the file.
void NgShell::debug_section(const QString &file) {
    const auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    if (!openPath(file)) {
        return;
    }
    wait(1500);
    open_section();
    wait(1200);
    Doc *doc = active_doc();
    if (doc == nullptr || section_dock_ == nullptr) {
        return;
    }
    grab().save(file + QStringLiteral(".window.png"));
    doc->viewer->dump_to(file + QStringLiteral(".cut.png"));
    // the arrow dragged by the mouse
    gp_Pnt low, high;
    doc->viewer->model_box(low, high);
    const QPoint from = doc->viewer->section_arrow_middle();
    const QPoint to = from + QPoint(0, 40);
    QMouseEvent press(QEvent::MouseButtonPress, from, doc->viewer->mapToGlobal(from), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(doc->viewer, &press);
    QMouseEvent move(QEvent::MouseMove, to, doc->viewer->mapToGlobal(to), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(doc->viewer, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, to, doc->viewer->mapToGlobal(to), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(doc->viewer, &release);
    wait(800);
    grab().save(file + QStringLiteral(".dragged.png"));
    doc->viewer->dump_to(file + QStringLiteral(".dragged_view.png"));
    const QPoint ring = doc->viewer->section_ring_handle();
    const QPoint turned = ring + QPoint(-50, -30);
    QMouseEvent grip(QEvent::MouseButtonPress, ring, doc->viewer->mapToGlobal(ring), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(doc->viewer, &grip);
    QMouseEvent swing(QEvent::MouseMove, turned, doc->viewer->mapToGlobal(turned), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(doc->viewer, &swing);
    QMouseEvent let(QEvent::MouseButtonRelease, turned, doc->viewer->mapToGlobal(turned), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(doc->viewer, &let);
    wait(800);
    doc->viewer->dump_to(file + QStringLiteral(".turned.png"));
    QString snapped = QStringLiteral("no hole");
    section_.holes = doc->viewer->hole_axes();
    if (!section_.holes.empty()) {
        const gp_Ax1 hole = section_.holes.front();
        section_along(hole);
        show_section_state();
        apply_section();
        wait(800);
        doc->viewer->dump_to(file + QStringLiteral(".hole.png"));
        const double near = snap_to_hole(doc->viewer->model_length(5)), far = snap_to_hole(doc->viewer->model_length(40));
        snapped = QStringLiteral("holes %1, at 5 px snaps to %2, at 40 px to %3").arg(section_.holes.size()).arg(near).arg(far);
    }
    QFile log(file + QStringLiteral(".txt"));
    if (log.open(QIODevice::WriteOnly)) {
        log.write((QStringLiteral("offset %1 angle %2\n").arg(section_.offset).arg(section_.angle) + section_result_->text() + QStringLiteral("\n") + snapped).toUtf8());
    }
    section_save_->setChecked(true);
    close_section(true);
    wait(1200);
    grab().save(file + QStringLiteral(".tree.png"));
    doc->viewer->dump_to(file + QStringLiteral(".kept.png"));
    QFile more(file + QStringLiteral(".txt"));
    if (more.open(QIODevice::Append)) {
        more.write(QByteArray("\n") + QByteArray::fromStdString(doc->document->query(R"({"query":"analyses"})")));
        const std::function<void(QStandardItem *, int)> rows = [&](QStandardItem *item, int depth) {
            more.write(("\n" + QString(depth * 2, QLatin1Char(' ')) + item->text()).toUtf8());
            for (int i = 0; i < item->rowCount(); ++i) {
                rows(item->child(i), depth + 1);
            }
        };
        rows(doc->tree_model->invisibleRootItem(), 0);
        // the eye: hidden, the model is whole again
        doc->document->command(R"({"cmd":"set_analysis_visible","name":"Section1","visible":false})");
        rebuild_tree(*doc);
        wait(600);
        doc->viewer->dump_to(file + QStringLiteral(".hidden.png"));
        gp_Pnt at;
        gp_Dir to;
        more.write(doc->viewer->section_plane(at, to) ? "\nstill cut" : "\nwhole again");
    }
}

}   // namespace cadcat
