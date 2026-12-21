// SPDX-License-Identifier: MIT

#include "NgMeasure.hpp"

#include "NgDocument.hpp"
#include "NgIcons.hpp"
#include "NgUnitsSettings.hpp"

#include <QCoreApplication>
#include <QButtonGroup>
#include <QDoubleSpinBox>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace cadcat {

QJsonObject NgMeasureItem::to_json() const {
    QJsonObject out{{QStringLiteral("kind"), kind}, {QStringLiteral("body"), body}, {QStringLiteral("name"), name},
                    {QStringLiteral("occurrence"), occurrence}, {QStringLiteral("label"), label}};
    // A body, face, edge, vertex or datum of the design itself can be asked of the kernel again (an update); the rest is as it was measured.
    out.insert(QStringLiteral("assoc"), !infinite && !component && !outside_kernel && kind != QLatin1String("point") && kind != QLatin1String("axis"));
    if (!geometry.type.isEmpty()) {
        out.insert(QStringLiteral("geometry"), QJsonObject{{QStringLiteral("type"), geometry.type},
                                                           {QStringLiteral("o"), QJsonArray{geometry.o[0], geometry.o[1], geometry.o[2]}},
                                                           {QStringLiteral("d"), QJsonArray{geometry.d[0], geometry.d[1], geometry.d[2]}}});
    }
    return out;
}

void NgMeasureDialog::keep(const QString &type, const QJsonObject &a, const QJsonObject &b, const QStringList &lines, const QJsonArray &marks,
                           const QJsonObject &result) {
    if (keep_ == nullptr || !keep_->isChecked() || !keep_record) {
        return;
    }
    QJsonObject record{{QStringLiteral("type"), type}, {QStringLiteral("a"), a}, {QStringLiteral("lines"), QJsonArray::fromStringList(lines)},
                       {QStringLiteral("marks"), marks}, {QStringLiteral("result"), result}, {QStringLiteral("visible"), true}};
    if (!b.isEmpty()) {
        record.insert(QStringLiteral("b"), b);
    }
    keep_record(record);
}

QJsonObject NgMeasureItem::selection() const {
    QJsonObject out;
    if (kind == QLatin1String("datum")) {
        out.insert(QStringLiteral("datum"), body);
        return out;
    }
    out.insert(QStringLiteral("body"), body);
    if (kind == QLatin1String("face") || kind == QLatin1String("edge") || kind == QLatin1String("vertex")) {
        out.insert(kind, name);
    }
    if (!occurrence.isEmpty()) {
        out.insert(QStringLiteral("occurrence"), occurrence);
    }
    return out;
}

namespace {

// Decimal places of the measured values (Tools > Options > Units).
int places() {
    return NgUnitsSettings::load().decimals;
}

QString mm(double value) {
    return NgUnitsSettings::load().length_text(value);
}

QString coordinates(const QJsonArray &p) {
    const NgUnitsSettings units = NgUnitsSettings::load();
    return QStringLiteral("(%1 ; %2 ; %3)").arg(units.number(units.length_value(p.at(0).toDouble())), units.number(units.length_value(p.at(1).toDouble())),
                                                units.number(units.length_value(p.at(2).toDouble())));
}

struct Vec {
    double x = 0, y = 0, z = 0;
};
Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(Vec a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double length(Vec a) { return std::sqrt(dot(a, a)); }
Vec unit(Vec a) { const double l = length(a); return l > 0 ? a * (1.0 / l) : a; }
Vec origin_of(const NgViewer::Geometry &g) { return {g.o[0], g.o[1], g.o[2]}; }
Vec direction_of(const NgViewer::Geometry &g) { return unit({g.d[0], g.d[1], g.d[2]}); }
QJsonArray array_of(Vec v) { return QJsonArray{v.x, v.y, v.z}; }
int rank_of(const NgViewer::Geometry &g) { return g.type == QLatin1String("point") ? 0 : g.type == QLatin1String("line") ? 1 : 2; }

// The distance and angle between two infinite things (a point, a line, a plane), as the kernel's `between` tells them.
QJsonObject infinite_between(NgViewer::Geometry a, NgViewer::Geometry b) {
    const bool swapped = rank_of(a) > rank_of(b);
    if (swapped) {
        std::swap(a, b);
    }
    const Vec oa = origin_of(a), ob = origin_of(b);
    const Vec da = direction_of(a), db = direction_of(b);
    Vec on_a = oa, on_b = ob;
    double distance = 0;
    double angle = -1;   // none
    constexpr double kParallel = 1e-9;
    if (a.type == QLatin1String("point") && b.type == QLatin1String("point")) {
        distance = length(ob - oa);
    } else if (a.type == QLatin1String("point") && b.type == QLatin1String("line")) {
        on_b = ob + db * dot(oa - ob, db);
        distance = length(oa - on_b);
    } else if (a.type == QLatin1String("point")) {   // a point and a plane
        const double h = dot(oa - ob, db);
        on_b = oa - db * h;
        distance = std::abs(h);
    } else if (a.type == QLatin1String("line") && b.type == QLatin1String("line")) {
        const Vec c = cross(da, db);
        angle = std::acos(std::min(1.0, std::abs(dot(da, db))));
        if (length(c) < kParallel) {
            on_a = oa + da * dot(ob - oa, da);
            distance = length(ob - on_a);
        } else {
            const double c2 = dot(c, c);
            const double t1 = dot(cross(ob - oa, db), c) / c2;
            const double t2 = dot(cross(ob - oa, da), c) / c2;
            on_a = oa + da * t1;
            on_b = ob + db * t2;
            distance = length(on_b - on_a);
        }
    } else if (a.type == QLatin1String("line")) {   // a line and a plane
        const double dn = dot(da, db);
        angle = std::asin(std::min(1.0, std::abs(dn)));
        if (std::abs(dn) < kParallel) {
            const double h = dot(oa - ob, db);
            on_b = oa - db * h;
            distance = std::abs(h);
        } else {
            const double t = dot(ob - oa, db) / dn;
            on_a = on_b = oa + da * t;
        }
    } else {   // two planes
        const double nn = dot(da, db);
        angle = std::acos(std::max(-1.0, std::min(1.0, nn)));
        const Vec c = cross(da, db);
        if (length(c) < kParallel) {
            const double h = dot(ob - oa, da);
            on_a = ob - da * h;
            distance = std::abs(h);
        } else {
            const double d1 = dot(da, oa), d2 = dot(db, ob);
            on_a = on_b = (cross(db, c) * d1 + cross(c, da) * d2) * (1.0 / dot(c, c));
        }
    }
    if (swapped) {
        std::swap(on_a, on_b);
    }
    QJsonObject out{{QStringLiteral("distance"), distance}, {QStringLiteral("main"), QStringLiteral("distance")},
                    {QStringLiteral("on_a"), array_of(on_a)}, {QStringLiteral("on_b"), array_of(on_b)}};
    out.insert(QStringLiteral("angle"), angle < 0 ? QJsonValue() : QJsonValue(angle));
    return out;
}

} // namespace

NgMeasureDialog::NgMeasureDialog(QWidget *parent) : QDialog(parent, Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint) {
    setWindowTitle(QCoreApplication::translate("cadcat", "Measure Between"));
    setModal(false);
    auto *layout = new QVBoxLayout(this);

    auto *definition = new QGroupBox(QCoreApplication::translate("cadcat", "Definition"));
    auto *definition_layout = new QVBoxLayout(definition);
    auto *types = new QHBoxLayout;
    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    const struct { const char *icon; const char *tip; Type type; } buttons[] = {
        {"measure_between", "Between: the distance between two elements", Type::Between},
        {"measure_chain", "Chain: the last element picked starts the next measure", Type::Chain},
        {"measure_fan", "Fan: the first element stays, every other is measured from it", Type::Fan}};
    for (const auto &entry : buttons) {
        auto *button = new QToolButton;
        button->setCheckable(true);
        button->setIcon(toolbar_icon(QString::fromLatin1(entry.icon)));
        button->setIconSize(QSize(24, 24));
        button->setToolTip(QString::fromLatin1(entry.tip));
        button->setChecked(entry.type == Type::Between);
        group->addButton(button);
        types->addWidget(button);
        const Type type = entry.type;
        connect(button, &QToolButton::clicked, this, [this, type] {
            type_ = type;
            set_item_mode(false);
        });
    }
    {
        // the caliper: Measure Item, in the same window
        auto *button = new QToolButton;
        button->setCheckable(true);
        button->setIcon(toolbar_icon(QStringLiteral("measure_item")));
        button->setIconSize(QSize(24, 24));
        button->setToolTip(QCoreApplication::translate("cadcat", "Measure Item: the properties of one element (length, radius, area, volume...)"));
        group->addButton(button);
        types->addWidget(button);
        item_button_ = button;
        connect(button, &QToolButton::clicked, this, [this] { set_item_mode(true); });
    }
    types->addStretch();
    definition_layout->addLayout(types);
    const QStringList modes = {QCoreApplication::translate("cadcat", "Any geometry"), QCoreApplication::translate("cadcat", "Any geometry, infinite"), QCoreApplication::translate("cadcat", "Picking point"),
                               QCoreApplication::translate("cadcat", "Point only"), QCoreApplication::translate("cadcat", "Edge only"), QCoreApplication::translate("cadcat", "Surface only"),
                               QCoreApplication::translate("cadcat", "Product only"), QCoreApplication::translate("cadcat", "Part only"), QCoreApplication::translate("cadcat", "Picking axis"),
                               QCoreApplication::translate("cadcat", "Intersection"), QCoreApplication::translate("cadcat", "Edge limits"), QCoreApplication::translate("cadcat", "Arc center"),
                               QCoreApplication::translate("cadcat", "Coordinate"), QCoreApplication::translate("cadcat", "Center of 3 points arc")};
    auto *grid = new QGridLayout;
    grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Selection 1 mode:")), 0, 0);
    mode_first_ = new QComboBox;
    mode_first_->addItems(modes);
    grid->addWidget(mode_first_, 0, 1);
    second_mode_label_ = new QLabel(QCoreApplication::translate("cadcat", "Selection 2 mode:"));
    grid->addWidget(second_mode_label_, 1, 0);
    mode_second_ = new QComboBox;
    mode_second_->addItems(modes);
    grid->addWidget(mode_second_, 1, 1);
    grid->setColumnStretch(1, 1);
    for (QComboBox *combo : {mode_first_, mode_second_}) {
        combo->setMaxVisibleItems(16);
        connect(combo, &QComboBox::currentIndexChanged, this, [this] { partial_.clear(); });   // what was half collected is dropped
        // Coordinate asks for the numbers at once: there is nothing to pick.
        connect(combo, &QComboBox::activated, this, [this, combo](int index) {
            if (!item_mode_ && index == Coordinate) {
                ask_coordinates(combo == mode_second_);
            }
        });
    }
    definition_layout->addLayout(grid);
    layout->addWidget(definition);

    auto *axis = new QHBoxLayout;
    auto *other = new QCheckBox(QCoreApplication::translate("cadcat", "Other axis:"));
    other->setEnabled(false);
    other->setToolTip(QCoreApplication::translate("cadcat", "Measuring in another axis system comes in a later step"));
    auto *axis_name = new QLineEdit(QCoreApplication::translate("cadcat", "No selection"));
    axis_name->setEnabled(false);
    axis->addWidget(other);
    axis->addWidget(axis_name, 1);
    layout->addLayout(axis);
    auto *calculation_row = new QHBoxLayout;
    calculation_row->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Calculation mode:")));
    auto *calculation_mode = new QComboBox;
    calculation_mode->addItem(QCoreApplication::translate("cadcat", "Exact else approximate"));
    calculation_row->addWidget(calculation_mode, 1);
    layout->addLayout(calculation_row);

    auto *results = new QGroupBox(QCoreApplication::translate("cadcat", "Results"));
    auto *results_layout = new QGridLayout(results);
    calculation_ = new QLabel(QCoreApplication::translate("cadcat", "Calculation mode:"));
    name_first_ = new QLabel(QCoreApplication::translate("cadcat", "Selection 1:"));
    name_second_ = new QLabel(QCoreApplication::translate("cadcat", "Selection 2:"));
    results_layout->addWidget(calculation_, 0, 0, 1, 2);
    results_layout->addWidget(name_first_, 1, 0, 1, 2);
    results_layout->addWidget(name_second_, 2, 0, 1, 2);
    distance_label_ = new QLabel(QCoreApplication::translate("cadcat", "Minimum distance:"));
    results_layout->addWidget(distance_label_, 3, 0);
    distance_ = new QLineEdit;
    distance_->setReadOnly(true);
    results_layout->addWidget(distance_, 3, 1);
    angle_label_ = new QLabel(QCoreApplication::translate("cadcat", "Angle:"));
    results_layout->addWidget(angle_label_, 4, 0);
    angle_ = new QLineEdit;
    angle_->setReadOnly(true);
    results_layout->addWidget(angle_, 4, 1);
    components_ = new QLabel;
    points_ = new QLabel;
    results_layout->addWidget(components_, 5, 0, 1, 2);
    results_layout->addWidget(points_, 6, 0, 1, 2);
    item_results_ = new QLabel;
    item_results_->setTextFormat(Qt::RichText);
    item_results_->setWordWrap(true);
    item_results_->setMinimumHeight(60);
    item_results_->hide();
    results_layout->addWidget(item_results_, 7, 0, 1, 2);
    results_layout->setColumnStretch(1, 1);
    layout->addWidget(results);

    auto *actions = new QHBoxLayout;
    auto *keep = new QCheckBox(QCoreApplication::translate("cadcat", "Keep measure"));
    keep->setToolTip(QCoreApplication::translate("cadcat", "Every measure made while this is on is kept in the tree under Measures"));
    keep_ = keep;
    auto *create = new QPushButton(QCoreApplication::translate("cadcat", "Create geometry"));
    create->setEnabled(false);
    create->setToolTip(QCoreApplication::translate("cadcat", "Points at the two ends of the measure (Measure Between) or at the point of the element (Measure Item)"));
    create_ = create;
    connect(create, &QPushButton::clicked, this, [this] {
        if (create_points && !created_points_.empty()) {
            create_points(created_points_);
        }
    });
    auto *customize_button = new QPushButton(QCoreApplication::translate("cadcat", "Customize..."));
    connect(customize_button, &QPushButton::clicked, this, [this] {
        if (item_mode_) {
            customize_item();
        } else {
            customize();
        }
    });
    actions->addWidget(keep);
    actions->addWidget(create);
    actions->addStretch();
    actions->addWidget(customize_button);
    layout->addLayout(actions);

    status_ = new QLabel;
    status_->setWordWrap(true);
    status_->setStyleSheet(QStringLiteral("color: #555;"));
    layout->addWidget(status_);

    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::close);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::close);
    layout->addWidget(box);
    reset_results();
}

void NgMeasureDialog::bind(NgDocument *document, NgViewer *viewer) {
    if (viewer_ != nullptr && viewer_ != viewer) {
        viewer_->set_measure_picking(false);
        viewer_->set_measure_marks({});
    }
    document_ = document;
    viewer_ = viewer;
    if (viewer_ != nullptr) {
        viewer_->set_measure_picking(true);
    }
    forget();
}

void NgMeasureDialog::forget() {
    created_points_.clear();
    if (create_ != nullptr) {
        create_->setEnabled(false);
    }
    has_first_ = has_second_ = false;
    last_key_.clear();
    reset_results();
    if (viewer_ != nullptr) {
        viewer_->set_measure_marks({});
    }
}

void NgMeasureDialog::reset_results() {
    calculation_->setText(QCoreApplication::translate("cadcat", "Calculation mode:"));
    name_first_->setText(QCoreApplication::translate("cadcat", "Selection 1:"));
    name_second_->setText(QCoreApplication::translate("cadcat", "Selection 2:"));
    distance_->clear();
    angle_->clear();
    components_->clear();
    points_->clear();
    status_->setText(has_first_ ? QCoreApplication::translate("cadcat", "Pick the second element") : QCoreApplication::translate("cadcat", "Pick the first element in the view or in the tree"));
}

void NgMeasureDialog::closeEvent(QCloseEvent *event) {
    if (viewer_ != nullptr) {
        viewer_->set_measure_picking(false);
        viewer_->set_measure_marks({});
    }
    QDialog::closeEvent(event);
    emit closed();
}

void NgMeasureDialog::hideEvent(QHideEvent *event) {
    if (viewer_ != nullptr && !isVisible()) {
        viewer_->set_measure_picking(false);
        viewer_->set_measure_marks({});
    }
    QDialog::hideEvent(event);
}

bool NgMeasureDialog::accepts(const NgMeasureItem &item, int mode) const {
    const bool datum = item.kind == QLatin1String("datum");
    switch (mode) {
    case PointOnly: return item.kind == QLatin1String("vertex") || (datum && item.name == QLatin1String("point"));
    case EdgeOnly: return item.kind == QLatin1String("edge") || (datum && item.name == QLatin1String("axis"));
    case SurfaceOnly: return item.kind == QLatin1String("face") || (datum && item.name == QLatin1String("plane"));
    default: return true;
    }
}

namespace {

NgMeasureItem point_item(const double at[3], const QString &label) {
    NgMeasureItem item;
    item.kind = QStringLiteral("point");
    item.body = QStringLiteral("%1;%2;%3").arg(at[0], 0, 'f', 4).arg(at[1], 0, 'f', 4).arg(at[2], 0, 'f', 4);
    item.label = label;
    item.geometry.type = QStringLiteral("point");
    for (int i = 0; i < 3; ++i) {
        item.geometry.o[i] = at[i];
    }
    item.infinite = true;
    return item;
}

QString spot(const double at[3]) {
    return QStringLiteral("(%1 ; %2 ; %3)").arg(at[0], 0, 'f', 2).arg(at[1], 0, 'f', 2).arg(at[2], 0, 'f', 2);
}

} // namespace

bool NgMeasureDialog::convert(const NgMeasureItem &picked, int mode, bool second_slot, NgMeasureItem &out) {
    const QString slot = QCoreApplication::translate("cadcat", "Selection %1").arg(second_slot ? 2 : 1);
    const auto refuse = [&](const QString &why) {
        status_->setText(why);
        return false;
    };
    const bool is_datum = picked.kind == QLatin1String("datum");
    switch (mode) {
    case AnyGeometry:
    case AnyInfinite:
    case PointOnly:
    case EdgeOnly:
    case SurfaceOnly: {
        if (!accepts(picked, mode)) {
            return refuse(QCoreApplication::translate("cadcat", "%1 is not what %2 mode takes").arg(picked.label, slot));
        }
        out = picked;
        // A datum is a whole plane, line or point (as in classic CAD); the others only when the mode says so.
        out.infinite = picked.outside_kernel || (is_datum && !picked.geometry.type.isEmpty())
                       || (mode == AnyInfinite && !picked.geometry.type.isEmpty());
        return true;
    }
    case ProductOnly:
    case PartOnly: {
        const int handle = mode == ProductOnly ? picked.product_handle : picked.part_handle;
        if (is_datum || handle == 0) {
            return refuse(QCoreApplication::translate("cadcat", "%1: pick a body, a face, an edge or a vertex of the %2").arg(slot, mode == ProductOnly ? QStringLiteral("product") : QStringLiteral("part")));
        }
        out = NgMeasureItem();
        out.kind = QStringLiteral("component");
        out.body = (mode == ProductOnly ? picked.product_label : picked.part_label) + QLatin1Char('|') + QString::number(handle);
        out.label = mode == ProductOnly ? picked.product_label : picked.part_label;
        out.handle = handle;
        out.component = true;
        return true;
    }
    case PickingPoint: {
        if (!picked.extras.has_click) {
            return refuse(QCoreApplication::translate("cadcat", "Picking point: click on the geometry in the view"));
        }
        out = point_item(picked.extras.click, QCoreApplication::translate("cadcat", "Point %1").arg(spot(picked.extras.click)));
        return true;
    }
    case PickingAxis: {
        if (!picked.extras.has_ray) {
            return refuse(QCoreApplication::translate("cadcat", "Picking axis: click in the view"));
        }
        out = NgMeasureItem();
        out.kind = QStringLiteral("axis");
        out.body = QStringLiteral("%1;%2;%3").arg(picked.extras.ray_o[0], 0, 'f', 4).arg(picked.extras.ray_o[1], 0, 'f', 4).arg(picked.extras.ray_o[2], 0, 'f', 4);
        out.label = QCoreApplication::translate("cadcat", "Picking axis");
        out.geometry.type = QStringLiteral("line");
        for (int i = 0; i < 3; ++i) {
            out.geometry.o[i] = picked.extras.ray_o[i];
            out.geometry.d[i] = picked.extras.ray_d[i];
        }
        out.infinite = true;
        return true;
    }
    case EdgeLimits: {
        if (picked.kind != QLatin1String("edge") || !picked.extras.has_ends || !picked.extras.has_click) {
            return refuse(QCoreApplication::translate("cadcat", "Edge limits: click near an end of an edge"));
        }
        const auto distance = [&](const double *end) {
            return std::hypot(end[0] - picked.extras.click[0], std::hypot(end[1] - picked.extras.click[1], end[2] - picked.extras.click[2]));
        };
        const double *end = distance(picked.extras.ends[0]) <= distance(picked.extras.ends[1]) ? picked.extras.ends[0] : picked.extras.ends[1];
        out = point_item(end, QCoreApplication::translate("cadcat", "End %1 of %2").arg(spot(end), picked.label));
        return true;
    }
    case ArcCenter: {
        if (!picked.extras.has_center) {
            return refuse(QCoreApplication::translate("cadcat", "Arc center: pick the edge of a circle or an arc, or a sphere"));
        }
        out = point_item(picked.extras.center, QCoreApplication::translate("cadcat", "Center %1 of %2").arg(spot(picked.extras.center), picked.label));
        return true;
    }
    case Coordinate:
        return refuse(QCoreApplication::translate("cadcat", "Coordinate: choose it in the list again to enter the numbers"));
    case Intersection: {
        if (picked.geometry.type != QLatin1String("line") && picked.geometry.type != QLatin1String("plane")) {
            return refuse(QCoreApplication::translate("cadcat", "Intersection takes straight edges, axes, planar faces and planes"));
        }
        partial_.append(picked);
        if (partial_.size() < 2) {
            status_->setText(QCoreApplication::translate("cadcat", "Intersection: pick the element that crosses %1").arg(picked.label));
            return false;
        }
        const NgMeasureItem one = partial_.at(0), two = partial_.at(1);
        partial_.clear();
        const NgViewer::Geometry &g = one.geometry, &h = two.geometry;
        const Vec og = origin_of(g), oh = origin_of(h), dg = direction_of(g), dh = direction_of(h);
        double at[3];
        bool found = false;
        const auto store = [&](Vec p) {
            at[0] = p.x;
            at[1] = p.y;
            at[2] = p.z;
            found = true;
        };
        if (g.type == QLatin1String("line") && h.type == QLatin1String("line")) {
            const QJsonObject between = infinite_between(g, h);
            if (between.value(QStringLiteral("distance")).toDouble() < 1e-6 && length(cross(dg, dh)) > 1e-9) {
                const QJsonArray p = between.value(QStringLiteral("on_a")).toArray();
                store({p.at(0).toDouble(), p.at(1).toDouble(), p.at(2).toDouble()});
            }
        } else if (g.type != h.type) {
            const NgViewer::Geometry &line = g.type == QLatin1String("line") ? g : h;
            const NgViewer::Geometry &plane = g.type == QLatin1String("line") ? h : g;
            const double dn = dot(direction_of(line), direction_of(plane));
            if (std::abs(dn) > 1e-9) {
                store(origin_of(line) + direction_of(line) * (dot(origin_of(plane) - origin_of(line), direction_of(plane)) / dn));
            }
        }
        Q_UNUSED(og);
        Q_UNUSED(oh);
        if (!found) {
            return refuse(QCoreApplication::translate("cadcat", "%1 and %2 do not meet in a point").arg(one.label, two.label));
        }
        out = point_item(at, QCoreApplication::translate("cadcat", "Intersection %1").arg(spot(at)));
        return true;
    }
    case Center3: {
        const double *p = nullptr;
        if (picked.geometry.type == QLatin1String("point")) {
            p = picked.geometry.o;
        } else if (picked.extras.has_click) {
            p = picked.extras.click;
        }
        if (p == nullptr) {
            return refuse(QCoreApplication::translate("cadcat", "Center of 3 points arc: pick vertices or click on the arc"));
        }
        NgMeasureItem point = point_item(p, QCoreApplication::translate("cadcat", "Point"));
        partial_.append(point);
        if (partial_.size() < 3) {
            status_->setText(QCoreApplication::translate("cadcat", "Center of 3 points arc: point %1 of 3 taken").arg(partial_.size()));
            return false;
        }
        const Vec a = origin_of(partial_.at(0).geometry), b = origin_of(partial_.at(1).geometry), c = origin_of(partial_.at(2).geometry);
        partial_.clear();
        const Vec ab = b - a, ac = c - a;
        const Vec n = cross(ab, ac);
        const double n2 = dot(n, n);
        if (n2 < 1e-12) {
            return refuse(QCoreApplication::translate("cadcat", "The three points lie on one line: no circle"));
        }
        const Vec centre = a + (cross(n, ab) * dot(ac, ac) + cross(ac, n) * dot(ab, ab)) * (1.0 / (2.0 * n2));
        const double at[3] = {centre.x, centre.y, centre.z};
        out = point_item(at, QCoreApplication::translate("cadcat", "Arc center %1").arg(spot(at)));
        return true;
    }
    default:
        return false;
    }
}

void NgMeasureDialog::place(const NgMeasureItem &item, bool second_slot) {
    if (!second_slot) {
        first_ = item;   // a new pair begins
        has_first_ = true;
        has_second_ = false;
        if (viewer_ != nullptr) {
            viewer_->set_measure_marks({});
        }
        reset_results();
        name_first_->setText(QCoreApplication::translate("cadcat", "Selection 1: %1").arg(item.label));
        return;
    }
    if (!has_first_) {
        status_->setText(QCoreApplication::translate("cadcat", "Pick or enter Selection 1 first"));
        return;
    }
    if (!has_second_ || type_ == Type::Fan) {
        second_ = item;   // (Fan: the first stays)
        has_second_ = true;
    } else {
        first_ = second_;   // Chain: the last element starts the next measure
        second_ = item;
    }
    compute();
}

void NgMeasureDialog::ask_coordinates(bool second_slot) {
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Coordinate"));
    auto *layout = new QGridLayout(&dialog);
    QDoubleSpinBox *fields[3];
    const char *names[] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; ++i) {
        layout->addWidget(new QLabel(QString::fromLatin1(names[i])), i, 0);
        fields[i] = new QDoubleSpinBox;
        fields[i]->setRange(-1e7, 1e7);
        fields[i]->setDecimals(3);
        fields[i]->setSuffix(QStringLiteral(" mm"));
        layout->addWidget(fields[i], i, 1);
    }
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(box, 3, 0, 1, 2);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const double at[3] = {fields[0]->value(), fields[1]->value(), fields[2]->value()};
    place(point_item(at, QCoreApplication::translate("cadcat", "Coordinate %1").arg(spot(at))), second_slot);
}

void NgMeasureDialog::feed(const NgMeasureItem &picked, NgDocument *document) {
    document_ = document;   // (a part swapped into the window since is a new document)
    if (!isVisible() || document_ == nullptr) {
        return;
    }
    if (item_mode_) {
        feed_item(picked);
        return;
    }
    // Which slot the pick would take decides which mode judges it.
    const bool second_slot = has_first_ && (!has_second_ || type_ != Type::Between);
    const int mode = (second_slot ? mode_second_ : mode_first_)->currentIndex();
    QString key = picked.key();
    if (mode == PickingPoint || mode == PickingAxis || mode == EdgeLimits || mode == Center3) {
        key += QStringLiteral("|%1;%2;%3").arg(picked.extras.click[0], 0, 'f', 3).arg(picked.extras.click[1], 0, 'f', 3).arg(picked.extras.click[2], 0, 'f', 3);
    }
    if (key == last_key_) {
        return;
    }
    NgMeasureItem item;
    if (!convert(picked, mode, second_slot, item)) {
        last_key_ = key;   // (the same element again is not tried again)
        return;
    }
    last_key_ = key;
    place(item, second_slot);
}

int NgMeasureDialog::mapped_mode(int index) const {
    // Measure Item's list: Any geometry, Picking point, Point only, Edge only, Surface only, Product only, Part only, Angle by 3 points.
    static const int map[] = {AnyGeometry, PickingPoint, PointOnly, EdgeOnly, SurfaceOnly, ProductOnly, PartOnly, -1};
    return item_mode_ ? (index >= 0 && index < 8 ? map[index] : AnyGeometry) : index;
}

void NgMeasureDialog::set_item_mode(bool on) {
    item_mode_ = on;
    setWindowTitle(on ? QCoreApplication::translate("cadcat", "Measure Item") : QCoreApplication::translate("cadcat", "Measure Between"));
    {
        const QSignalBlocker block(mode_first_);
        mode_first_->clear();
        mode_first_->addItems(on ? QStringList{QCoreApplication::translate("cadcat", "Any geometry"), QCoreApplication::translate("cadcat", "Picking point"), QCoreApplication::translate("cadcat", "Point only"),
                                               QCoreApplication::translate("cadcat", "Edge only"), QCoreApplication::translate("cadcat", "Surface only"), QCoreApplication::translate("cadcat", "Product only"),
                                               QCoreApplication::translate("cadcat", "Part only"), QCoreApplication::translate("cadcat", "Angle by 3 points")}
                                 : QStringList{QCoreApplication::translate("cadcat", "Any geometry"), QCoreApplication::translate("cadcat", "Any geometry, infinite"), QCoreApplication::translate("cadcat", "Picking point"),
                                               QCoreApplication::translate("cadcat", "Point only"), QCoreApplication::translate("cadcat", "Edge only"), QCoreApplication::translate("cadcat", "Surface only"),
                                               QCoreApplication::translate("cadcat", "Product only"), QCoreApplication::translate("cadcat", "Part only"), QCoreApplication::translate("cadcat", "Picking axis"),
                                               QCoreApplication::translate("cadcat", "Intersection"), QCoreApplication::translate("cadcat", "Edge limits"), QCoreApplication::translate("cadcat", "Arc center"),
                                               QCoreApplication::translate("cadcat", "Coordinate"), QCoreApplication::translate("cadcat", "Center of 3 points arc")});
    }
    mode_second_->setEnabled(!on);
    second_mode_label_->setEnabled(!on);
    for (QWidget *widget : std::initializer_list<QWidget *>{name_second_, distance_, angle_, distance_label_, angle_label_, components_, points_}) {
        widget->setVisible(!on);
    }
    item_results_->setVisible(on);
    if (item_button_ != nullptr) {
        item_button_->setChecked(on);
    }
    partial_.clear();
    forget();
}

void NgMeasureDialog::feed_item(const NgMeasureItem &picked) {
    const int mode = mapped_mode(mode_first_->currentIndex());
    if (mode < 0) {
        // Angle by 3 points: three existing points (vertices or datum points), the angle at the second.
        if (picked.geometry.type != QLatin1String("point") || (picked.kind != QLatin1String("vertex") && picked.kind != QLatin1String("datum"))) {
            status_->setText(QCoreApplication::translate("cadcat", "Angle by 3 points: pick three existing points"));
            return;
        }
        if (picked.key() == last_key_) {
            return;
        }
        last_key_ = picked.key();
        partial_.append(picked);
        if (partial_.size() < 3) {
            status_->setText(QCoreApplication::translate("cadcat", "Angle by 3 points: point %1 of 3 taken").arg(partial_.size()));
            return;
        }
        const Vec p1 = origin_of(partial_.at(0).geometry), p2 = origin_of(partial_.at(1).geometry), p3 = origin_of(partial_.at(2).geometry);
        partial_.clear();
        const Vec u = p1 - p2, v = p3 - p2;
        const double lu = length(u), lv = length(v);
        if (lu < 1e-12 || lv < 1e-12) {
            status_->setText(QCoreApplication::translate("cadcat", "Two of the points are the same"));
            return;
        }
        const double degrees = std::acos(std::max(-1.0, std::min(1.0, dot(u, v) / (lu * lv)))) * 180.0 / M_PI;
        QStringList lines;
        if (item_options_.angle3[0]) lines << QCoreApplication::translate("cadcat", "Angle by 3 points");
        if (item_options_.angle3[1]) lines << QCoreApplication::translate("cadcat", "Angle: %1").arg(NgUnitsSettings::load().angle_text(degrees));
        if (item_options_.angle3[3]) lines << QCoreApplication::translate("cadcat", "Point 1: %1").arg(coordinates(array_of(p1)));
        if (item_options_.angle3[4]) lines << QCoreApplication::translate("cadcat", "Point 2: %1").arg(coordinates(array_of(p2)));
        if (item_options_.angle3[5]) lines << QCoreApplication::translate("cadcat", "Point 3: %1").arg(coordinates(array_of(p3)));
        item_results_->setText(lines.join(QStringLiteral("<br>")));
        status_->setText(item_options_.angle3[2] ? QCoreApplication::translate("cadcat", "Projected angle comes later") : QString());
        if (viewer_ != nullptr) {
            NgViewer::MeasureMark one, two;
            for (int i = 0; i < 3; ++i) {
                one.a[i] = p2.x * (i == 0) + p2.y * (i == 1) + p2.z * (i == 2);
            }
            const double a2[3] = {p2.x, p2.y, p2.z}, a1[3] = {p1.x, p1.y, p1.z}, a3[3] = {p3.x, p3.y, p3.z};
            for (int i = 0; i < 3; ++i) {
                one.a[i] = a2[i];
                one.b[i] = a1[i];
                two.a[i] = a2[i];
                two.b[i] = a3[i];
            }
            one.text = NgUnitsSettings::load().angle_text(degrees);
            viewer_->set_measure_marks({one, two});
            keep(QStringLiteral("item"), QJsonObject{{QStringLiteral("label"), QCoreApplication::translate("cadcat", "Angle by 3 points")}}, QJsonObject(), lines,
                 QJsonArray{QJsonObject{{QStringLiteral("a"), QJsonArray{a2[0], a2[1], a2[2]}}, {QStringLiteral("b"), QJsonArray{a1[0], a1[1], a1[2]}},
                                        {QStringLiteral("text"), one.text}},
                            QJsonObject{{QStringLiteral("a"), QJsonArray{a2[0], a2[1], a2[2]}}, {QStringLiteral("b"), QJsonArray{a3[0], a3[1], a3[2]}}}},
                 QJsonObject());
        }
        return;
    }
    NgMeasureItem item;
    const QString key = picked.key() + (mode == PickingPoint ? QStringLiteral("|%1;%2;%3").arg(picked.extras.click[0], 0, 'f', 3).arg(picked.extras.click[1], 0, 'f', 3).arg(picked.extras.click[2], 0, 'f', 3) : QString());
    if (key == last_key_) {
        return;
    }
    if (!convert(picked, mode, false, item)) {
        last_key_ = key;
        return;
    }
    last_key_ = key;
    show_item(item);
}

void NgMeasureDialog::show_item(const NgMeasureItem &item) {
    NgViewer::ShapeProps p;
    bool known = false;
    if (item.handle != 0 && viewer_ != nullptr) {
        known = viewer_->shape_properties(item.handle, p);
    }
    if (!known && !item.geometry.type.isEmpty()) {
        // a datum or a point made by a mode: only what it is as geometry
        known = true;
        const NgViewer::Geometry &g = item.geometry;
        for (int i = 0; i < 3; ++i) {
            p.anchor[i] = g.o[i];
        }
        if (g.type == QLatin1String("point")) {
            p.category = QStringLiteral("point");
            p.description = QCoreApplication::translate("cadcat", "Point");
            for (int i = 0; i < 3; ++i) {
                p.point[i] = g.o[i];
            }
        } else if (g.type == QLatin1String("line")) {
            p.category = QStringLiteral("edge");
            p.description = QCoreApplication::translate("cadcat", "Axis");
            p.has_direction = true;
            for (int i = 0; i < 3; ++i) {
                p.direction[i] = direction_of(g).x * (i == 0) + direction_of(g).y * (i == 1) + direction_of(g).z * (i == 2);
            }
            p.has_ends = false;
        } else {
            p.category = QStringLiteral("surface");
            p.description = QCoreApplication::translate("cadcat", "Plane");
            const Vec n = direction_of(g);
            p.has_plane = true;
            p.plane[0] = n.x;
            p.plane[1] = n.y;
            p.plane[2] = n.z;
            p.plane[3] = dot(n, origin_of(g));
        }
    }
    if (!known) {
        item_results_->setText(QString());
        status_->setText(QCoreApplication::translate("cadcat", "Nothing to measure there"));
        return;
    }
    const auto at = [](const double *v) {
        const NgUnitsSettings units = NgUnitsSettings::load();
        return QStringLiteral("(%1 ; %2 ; %3)").arg(units.number(units.length_value(v[0])), units.number(units.length_value(v[1])), units.number(units.length_value(v[2])));
    };
    QStringList lines;
    QString main;
    const NgMeasureItemOptions &o = item_options_;
    const QString description = QStringLiteral("%1: %2").arg(p.description, item.label);
    if (p.category == QLatin1String("point")) {
        if (o.point[0]) lines << description;
        if (o.point[1]) lines << QCoreApplication::translate("cadcat", "Point: %1").arg(at(p.point));
        main = at(p.point);
    } else if (p.category == QLatin1String("edge")) {
        if (o.edge[0]) lines << description;
        if (o.edge[1] && p.has_length) { lines << QCoreApplication::translate("cadcat", "Length: %1").arg(mm(p.length)); main = mm(p.length); }
        if (o.edge[2] && p.has_ends) lines << QCoreApplication::translate("cadcat", "Point 1: %1").arg(at(p.ends[0]));
        if (o.edge[3] && p.has_ends) lines << QCoreApplication::translate("cadcat", "Point 2: %1").arg(at(p.ends[1]));
        if (o.edge[4] && p.has_direction) lines << QCoreApplication::translate("cadcat", "Direction vector: %1").arg(at(p.direction));
        if (main.isEmpty() && p.has_direction) main = at(p.direction);
    } else if (p.category == QLatin1String("arc")) {
        if (o.arc[0]) lines << description;
        if (o.arc[1]) { lines << QCoreApplication::translate("cadcat", "Length: %1").arg(mm(p.length)); }
        if (o.arc[2]) lines << QCoreApplication::translate("cadcat", "Angle: %1").arg(NgUnitsSettings::load().angle_text(p.sweep * 180.0 / M_PI));
        if (o.arc[3]) lines << QCoreApplication::translate("cadcat", "Radius: %1").arg(mm(p.radius));
        if (o.arc[4]) lines << QCoreApplication::translate("cadcat", "Diameter: %1").arg(mm(2 * p.radius));
        if (o.arc[5]) lines << QCoreApplication::translate("cadcat", "Point 1: %1").arg(at(p.ends[0]));
        if (o.arc[6]) lines << QCoreApplication::translate("cadcat", "Point 2: %1").arg(at(p.ends[1]));
        if (o.arc[7]) lines << QCoreApplication::translate("cadcat", "Center point: %1").arg(at(p.center));
        main = QStringLiteral("R %1").arg(mm(p.radius));
    } else if (p.category == QLatin1String("surface")) {
        if (o.surface[0]) lines << description;
        if (o.surface[1] && p.has_area) { lines << QCoreApplication::translate("cadcat", "Area: %1").arg(NgUnitsSettings::load().area_text(p.area)); main = NgUnitsSettings::load().area_text(p.area); }
        if (o.surface[2] && p.has_cog) lines << QCoreApplication::translate("cadcat", "Center of gravity: %1").arg(at(p.cog));
        if (o.surface[3] && p.has_plane) {
            lines << QCoreApplication::translate("cadcat", "Plane: %1 x + %2 y + %3 z - %4 = 0").arg(p.plane[0], 0, 'f', places()).arg(p.plane[1], 0, 'f', places()).arg(p.plane[2], 0, 'f', places()).arg(p.plane[3], 0, 'f', places());
        }
        if (o.surface[4] && p.has_perimeter) lines << QCoreApplication::translate("cadcat", "Perimeter: %1").arg(mm(p.perimeter));
    } else {
        if (o.volume[0]) lines << description;
        if (o.volume[1]) { lines << QCoreApplication::translate("cadcat", "Volume: %1").arg(NgUnitsSettings::load().volume_text(p.volume)); main = NgUnitsSettings::load().volume_text(p.volume); }
        if (o.volume[2]) lines << QCoreApplication::translate("cadcat", "Area: %1").arg(NgUnitsSettings::load().area_text(p.area));
        if (o.volume[3]) lines << QCoreApplication::translate("cadcat", "Center of gravity: %1").arg(at(p.cog));
    }
    created_points_.clear();
    {
        // the element's own point: a vertex, the center of an arc or a sphere, the center of gravity of a face or a body
        const double *at = p.category == QLatin1String("point") ? p.point : p.category == QLatin1String("arc") ? p.center
                         : p.has_cog ? p.cog : nullptr;
        if (at != nullptr) {
            created_points_.push_back({at[0], at[1], at[2]});
        }
    }
    create_->setEnabled(!created_points_.empty());
    keep(QStringLiteral("item"), item.to_json(), QJsonObject(), lines,
         QJsonArray{QJsonObject{{QStringLiteral("a"), QJsonArray{p.anchor[0], p.anchor[1], p.anchor[2]}},
                                {QStringLiteral("b"), QJsonArray{p.anchor[0], p.anchor[1], p.anchor[2]}}, {QStringLiteral("text"), main}}},
         QJsonObject());
    name_first_->setText(QCoreApplication::translate("cadcat", "Selection 1: %1").arg(item.label));
    calculation_->setText(QCoreApplication::translate("cadcat", "Calculation mode: Exact"));
    item_results_->setText(lines.join(QStringLiteral("<br>")));
    status_->setText(QString());
    if (viewer_ != nullptr) {
        NgViewer::MeasureMark mark;
        for (int i = 0; i < 3; ++i) {
            mark.a[i] = mark.b[i] = p.anchor[i];
        }
        mark.text = main;
        viewer_->set_measure_marks({mark});
    }
}

void NgMeasureDialog::customize_item() {
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Measure Item Customization"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *columns = new QHBoxLayout;
    struct Column { const char *title; QStringList rows; bool *values; };
    NgMeasureItemOptions &o = item_options_;
    const Column table[] = {
        {QT_TRANSLATE_NOOP("cadcat", "Angle By 3 Points"), {QCoreApplication::translate("cadcat", "Description"), QCoreApplication::translate("cadcat", "Angle"), QCoreApplication::translate("cadcat", "Projected Angle"), QCoreApplication::translate("cadcat", "Point 1"), QCoreApplication::translate("cadcat", "Point 2"), QCoreApplication::translate("cadcat", "Point 3")}, o.angle3},
        {QT_TRANSLATE_NOOP("cadcat", "Point"), {QCoreApplication::translate("cadcat", "Description"), QCoreApplication::translate("cadcat", "Point")}, o.point},
        {QT_TRANSLATE_NOOP("cadcat", "Edge"), {QCoreApplication::translate("cadcat", "Description"), QCoreApplication::translate("cadcat", "Length"), QCoreApplication::translate("cadcat", "Point 1"), QCoreApplication::translate("cadcat", "Point 2"), QCoreApplication::translate("cadcat", "Direction Vector")}, o.edge},
        {QT_TRANSLATE_NOOP("cadcat", "Arc"), {QCoreApplication::translate("cadcat", "Description"), QCoreApplication::translate("cadcat", "Length"), QCoreApplication::translate("cadcat", "Angle"), QCoreApplication::translate("cadcat", "Radius"), QCoreApplication::translate("cadcat", "Diameter"), QCoreApplication::translate("cadcat", "Point 1"), QCoreApplication::translate("cadcat", "Point 2"), QCoreApplication::translate("cadcat", "Center point")}, o.arc},
        {QT_TRANSLATE_NOOP("cadcat", "Surface"), {QCoreApplication::translate("cadcat", "Description"), QCoreApplication::translate("cadcat", "Area"), QCoreApplication::translate("cadcat", "Center of gravity"), QCoreApplication::translate("cadcat", "Plane"), QCoreApplication::translate("cadcat", "Perimeter")}, o.surface},
        {QT_TRANSLATE_NOOP("cadcat", "Volume"), {QCoreApplication::translate("cadcat", "Description"), QCoreApplication::translate("cadcat", "Volume"), QCoreApplication::translate("cadcat", "Area"), QCoreApplication::translate("cadcat", "Center of gravity")}, o.volume}};
    QVector<QPair<bool *, QCheckBox *>> boxes;
    for (const Column &column : table) {
        auto *group = new QGroupBox(QCoreApplication::translate("cadcat", column.title));
        auto *group_layout = new QVBoxLayout(group);
        for (int row = 0; row < column.rows.size(); ++row) {
            auto *box = new QCheckBox(column.rows.at(row));
            box->setChecked(column.values[row]);
            if (column.values == o.angle3 && row == 2) {
                box->setEnabled(false);   // the projected angle comes later
                box->setToolTip(QCoreApplication::translate("cadcat", "Comes in a later step"));
            }
            group_layout->addWidget(box);
            boxes.append({&column.values[row], box});
        }
        group_layout->addStretch();
        columns->addWidget(group);
    }
    layout->addLayout(columns);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Apply | QDialogButtonBox::Close);
    layout->addWidget(buttons);
    const auto take = [&] {
        for (const auto &entry : boxes) {
            *entry.first = entry.second->isChecked();
        }
    };
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, take);
    connect(buttons->button(QDialogButtonBox::Ok), &QPushButton::clicked, &dialog, [&] {
        take();
        dialog.accept();
    });
    connect(buttons->button(QDialogButtonBox::Close), &QPushButton::clicked, &dialog, &QDialog::reject);
    dialog.exec();
}

void NgMeasureDialog::compute_general() {
    // Whole lines and planes (and points) are numbers; a body, a face or an edge is a shape the view kept: the nearest points of the two.
    const bool a_whole = first_.infinite && !first_.geometry.type.isEmpty();
    const bool b_whole = second_.infinite && !second_.geometry.type.isEmpty();
    QJsonObject between;
    if (a_whole && b_whole) {
        between = infinite_between(first_.geometry, second_.geometry);
    } else {
        double distance = 0, on_first[3] = {0, 0, 0}, on_second[3] = {0, 0, 0};
        bool done = false;
        if (viewer_ != nullptr) {
            if (a_whole && second_.handle != 0) {
                done = viewer_->distance_to_infinite(second_.handle, first_.geometry, distance, on_second, on_first);
            } else if (b_whole && first_.handle != 0) {
                done = viewer_->distance_to_infinite(first_.handle, second_.geometry, distance, on_first, on_second);
            } else if (first_.handle != 0 && second_.handle != 0) {
                done = viewer_->distance_between(first_.handle, second_.handle, distance, on_first, on_second);
            }
        }
        if (!done) {
            reset_results();
            status_->setText(QCoreApplication::translate("cadcat", "These two cannot be measured"));
            return;
        }
        between = QJsonObject{{QStringLiteral("distance"), distance}, {QStringLiteral("main"), QStringLiteral("distance")},
                              {QStringLiteral("on_a"), QJsonArray{on_first[0], on_first[1], on_first[2]}},
                              {QStringLiteral("on_b"), QJsonArray{on_second[0], on_second[1], on_second[2]}}};
        const bool both_have_geometry = !first_.geometry.type.isEmpty() && !second_.geometry.type.isEmpty() && !first_.component && !second_.component;
        between.insert(QStringLiteral("angle"), both_have_geometry ? infinite_between(first_.geometry, second_.geometry).value(QStringLiteral("angle")) : QJsonValue());
    }
    show_result(QJsonObject{{QStringLiteral("between"), between}});
}

void NgMeasureDialog::compute() {
    const auto kernel_item = [](const NgMeasureItem &item) { return !item.infinite && !item.component && !item.outside_kernel; };
    if (!kernel_item(first_) || !kernel_item(second_)) {
        compute_general();
        return;
    }
    QJsonObject query{{QStringLiteral("query"), QStringLiteral("measure")}, {QStringLiteral("a"), first_.selection()},
                      {QStringLiteral("b"), second_.selection()}};
    try {
        const std::string text = document_->query(QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString());
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
        if (!answer.contains(QStringLiteral("between"))) {
            reset_results();
            status_->setText(QCoreApplication::translate("cadcat", "These two cannot be measured"));
            return;
        }
        show_result(answer);
    } catch (const std::exception &error) {
        reset_results();
        status_->setText(QString::fromUtf8(error.what()));
    }
}

void NgMeasureDialog::show_result(const QJsonObject &answer) {
    const QJsonObject between = answer.value(QStringLiteral("between")).toObject();
    const double distance = between.value(QStringLiteral("distance")).toDouble();
    const QJsonValue angle_value = between.value(QStringLiteral("angle"));
    const QJsonArray on_a = between.value(QStringLiteral("on_a")).toArray();
    const QJsonArray on_b = between.value(QStringLiteral("on_b")).toArray();

    calculation_->setText(QCoreApplication::translate("cadcat", "Calculation mode: Exact"));
    name_first_->setText(QCoreApplication::translate("cadcat", "Selection 1: %1").arg(first_.label));
    name_second_->setText(QCoreApplication::translate("cadcat", "Selection 2: %1").arg(second_.label));
    distance_->setText(mm(distance));
    QString angle_text;
    if (!angle_value.isNull() && !angle_value.isUndefined()) {
        double degrees = angle_value.toDouble() * 180.0 / M_PI;
        if (options_.smallest_angle) {
            degrees = std::min(degrees, 180.0 - degrees);
        }
        angle_text = NgUnitsSettings::load().angle_text(degrees);
    }
    angle_->setText(angle_text);
    QString panel_components;
    QString panel_points;
    double dx = 0, dy = 0, dz = 0;
    if (on_a.size() == 3 && on_b.size() == 3) {
        dx = on_b.at(0).toDouble() - on_a.at(0).toDouble();
        dy = on_b.at(1).toDouble() - on_a.at(1).toDouble();
        dz = on_b.at(2).toDouble() - on_a.at(2).toDouble();
        panel_components = QCoreApplication::translate("cadcat", "dX %1   dY %2   dZ %3").arg(mm(dx), mm(dy), mm(dz));
        panel_points = QCoreApplication::translate("cadcat", "Point 1 %1\nPoint 2 %2").arg(coordinates(on_a), coordinates(on_b));
    }
    components_->setText(options_.panel[NgMeasureOptions::Components] ? panel_components : QString());
    points_->setText((options_.panel[NgMeasureOptions::Point1] || options_.panel[NgMeasureOptions::Point2]) ? panel_points : QString());
    name_first_->setVisible(options_.panel[NgMeasureOptions::SelectionName]);
    name_second_->setVisible(options_.panel[NgMeasureOptions::SelectionName]);
    distance_->setEnabled(options_.panel[NgMeasureOptions::Distance]);
    angle_->setEnabled(options_.panel[NgMeasureOptions::Angle]);
    QString status;
    if (between.value(QStringLiteral("main")).toString() == QLatin1String("offset") && between.contains(QStringLiteral("offset"))) {
        status = QCoreApplication::translate("cadcat", "Parallel planes: the gap between the planes is %1").arg(mm(between.value(QStringLiteral("offset")).toDouble()));
    } else if (distance < 1e-9) {
        status = QCoreApplication::translate("cadcat", "The two touch or cross");
    }
    status_->setText(status);

    {
        QStringList lines{QCoreApplication::translate("cadcat", "Selection 1: %1").arg(first_.label), QCoreApplication::translate("cadcat", "Selection 2: %1").arg(second_.label),
                          QCoreApplication::translate("cadcat", "Minimum distance: %1").arg(mm(distance))};
        if (!angle_text.isEmpty()) {
            lines << QCoreApplication::translate("cadcat", "Angle: %1").arg(angle_text);
        }
        QJsonArray marks;
        if (on_a.size() == 3 && on_b.size() == 3) {
            marks.append(QJsonObject{{QStringLiteral("a"), on_a}, {QStringLiteral("b"), on_b}, {QStringLiteral("text"), mm(distance)}});
        }
        keep(QStringLiteral("between"), first_.to_json(), second_.to_json(), lines, marks,
             QJsonObject{{QStringLiteral("distance"), distance}, {QStringLiteral("angle"), angle_value}, {QStringLiteral("on_a"), on_a}, {QStringLiteral("on_b"), on_b}});
    }
    created_points_.clear();
    if (on_a.size() == 3 && on_b.size() == 3) {
        created_points_.push_back({on_a.at(0).toDouble(), on_a.at(1).toDouble(), on_a.at(2).toDouble()});
        if (distance > 1e-9) {
            created_points_.push_back({on_b.at(0).toDouble(), on_b.at(1).toDouble(), on_b.at(2).toDouble()});
        }
    }
    create_->setEnabled(!created_points_.empty());
    if (viewer_ != nullptr && on_a.size() == 3 && on_b.size() == 3) {
        NgViewer::MeasureMark mark;
        for (int i = 0; i < 3; ++i) {
            mark.a[i] = on_a.at(i).toDouble();
            mark.b[i] = on_b.at(i).toDouble();
        }
        QStringList words;
        if (options_.show3d[NgMeasureOptions::SelectionName]) {
            words << QStringLiteral("%1 - %2").arg(first_.label, second_.label);
        }
        if (options_.show3d[NgMeasureOptions::Distance]) {
            words << mm(distance);
        }
        if (options_.show3d[NgMeasureOptions::Angle] && !angle_text.isEmpty()) {
            words << angle_text;
        }
        if (options_.show3d[NgMeasureOptions::Components]) {
            words << panel_components;
        }
        mark.text = words.join(QStringLiteral("  "));
        viewer_->set_measure_marks({mark});
    }
}

void NgMeasureDialog::customize() {
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Measure Between Customization"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *specifications = new QGroupBox(QCoreApplication::translate("cadcat", "Specifications"));
    auto *specification_layout = new QVBoxLayout(specifications);
    auto *minimum = new QCheckBox(QCoreApplication::translate("cadcat", "Minimum Distance / Curve Length / Angle"));
    minimum->setChecked(true);
    minimum->setEnabled(false);
    auto *smallest = new QCheckBox(QCoreApplication::translate("cadcat", "Smallest Angle"));
    smallest->setChecked(options_.smallest_angle);
    auto *maximum = new QCheckBox(QCoreApplication::translate("cadcat", "Maximum Distance"));
    maximum->setEnabled(false);
    maximum->setToolTip(QCoreApplication::translate("cadcat", "Comes in a later step"));
    auto *maximum_one = new QCheckBox(QCoreApplication::translate("cadcat", "Maximum Distance from 1 to 2"));
    maximum_one->setEnabled(false);
    maximum_one->setToolTip(QCoreApplication::translate("cadcat", "Comes in a later step"));
    for (QCheckBox *box : {minimum, smallest, maximum, maximum_one}) {
        specification_layout->addWidget(box);
    }
    layout->addWidget(specifications);

    auto *display = new QGroupBox(QCoreApplication::translate("cadcat", "Display Options"));
    auto *grid = new QGridLayout(display);
    grid->addWidget(new QLabel(QStringLiteral("3D")), 0, 1, Qt::AlignHCenter);
    grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Panel")), 0, 2, Qt::AlignHCenter);
    const char *rows[] = {"Selection Name", "Distance", "Angle", "Components", "Point1", "Point2"};
    QCheckBox *three_d[NgMeasureOptions::RowCount] = {};
    QCheckBox *panel[NgMeasureOptions::RowCount] = {};
    for (int row = 0; row < NgMeasureOptions::RowCount; ++row) {
        grid->addWidget(new QLabel(QString::fromLatin1(rows[row])), row + 1, 0);
        if (row < NgMeasureOptions::Point1) {   // a point's coordinates are told in the panel only
            three_d[row] = new QCheckBox;
            three_d[row]->setChecked(options_.show3d[row]);
            grid->addWidget(three_d[row], row + 1, 1, Qt::AlignHCenter);
        }
        panel[row] = new QCheckBox;
        panel[row]->setChecked(options_.panel[row]);
        grid->addWidget(panel[row], row + 1, 2, Qt::AlignHCenter);
    }
    grid->setColumnStretch(0, 1);
    layout->addWidget(display);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Apply | QDialogButtonBox::Close);
    layout->addWidget(box);
    const auto take = [&] {
        options_.smallest_angle = smallest->isChecked();
        for (int row = 0; row < NgMeasureOptions::RowCount; ++row) {
            options_.show3d[row] = three_d[row] != nullptr && three_d[row]->isChecked();
            options_.panel[row] = panel[row]->isChecked();
        }
        if (has_first_ && has_second_) {
            compute();   // what is shown now follows the new options
        }
    };
    connect(box->button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, take);
    connect(box->button(QDialogButtonBox::Ok), &QPushButton::clicked, &dialog, [&] {
        take();
        dialog.accept();
    });
    connect(box->button(QDialogButtonBox::Close), &QPushButton::clicked, &dialog, &QDialog::reject);
    dialog.exec();
}

} // namespace cadcat
