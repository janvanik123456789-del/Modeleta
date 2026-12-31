// SPDX-License-Identifier: MIT
//
// The classic Point Definition (Wireframe): the seven point types laid out as classic CAD has them. Coordinates (with a Reference Point and an Axis System),
// On curve (an edge or a line of the part: a distance or a ratio along it), Circle / Sphere / Ellipse center (a circular edge) and Between work;
// On plane, On surface and Tangent on curve stand grey, and so do the parts of the forms the kernel has no place for. The elements are picked in the
// view while the dialog stays open (a click picks one element and it goes into the active field; a click in a field makes it the active one).
//   Coordinates:   a fixed point (the reference point and the axis system turned into the absolute place)
//   On curve:      `along_path` on the edge, or on the line of the part as it lies now (a fixed line)
//   Center:        `center` of a circular edge
//   Between:       `along_path` on the line between two points (fixed)

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgPanel.hpp"
#include "NgSketcher.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>

namespace cadcat {

namespace {

// A click in a field makes it the active one (the click itself still reaches the field).
class FieldClickFilter : public QObject {
public:
    FieldClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

protected:
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::MouseButtonPress) {
            action_();
        }
        return false;
    }

private:
    std::function<void()> action_;
};

using Vec = std::array<double, 3>;

// The length of an edge as it was when the point `point_uid` was made: a feature made after the point (a chamfer at the
// edge's end) shortens the edge now, but the point is measured on the edge it had then. A new point (empty uid) is made
// at the marker, so the edge as it is now is the right one. -1 when the edge is not found.
double edge_length_for_point(NgDocument &document, const QString &body, const QString &edge, const QString &point_uid) {
    const auto length_now = [&]() -> double {
        for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(document.query(
                                           QStringLiteral(R"({"query":"edges","body":"%1"})").arg(body).toUtf8().constData()))).array()) {
            if (value.toObject().value(QStringLiteral("name")).toString() == edge) {
                return value.toObject().value(QStringLiteral("length")).toDouble(-1.0);
            }
        }
        return -1.0;
    };
    if (point_uid.isEmpty()) {
        return length_now();
    }
    const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"timeline"})"))).object();
    const int marker = timeline.value(QStringLiteral("marker")).toInt(-1);
    const QJsonArray features = timeline.value(QStringLiteral("features")).toArray();
    int at = -1;
    for (int i = 0; i < features.size(); ++i) {
        if (features.at(i).toObject().value(QStringLiteral("uid")).toString() == point_uid) {
            at = i;
        }
    }
    const auto set_marker = [&document](int position) {
        document.command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_marker")}, {QStringLiteral("position"), position}})
                             .toJson(QJsonDocument::Compact).toStdString());
    };
    if (at < 0 || marker < 0 || at >= marker) {
        return length_now();   // nothing was made after the point
    }
    double length = -1.0;
    try {
        set_marker(at);   // the features before the point only
        length = length_now();
    } catch (const KernelError &) {
    }
    try {
        set_marker(marker);
    } catch (const KernelError &) {
    }
    return length > 0.0 ? length : length_now();
}

} // namespace

// A point made by coordinates in an axis system, or from a reference point, keeps those coordinates: when the system or the reference moves, the point is
// put at the place the coordinates now give. The kernel's point is a fixed place, so the point is edited to the new place - in the undo step of the
// action that moved the system (merged into it), so that one undo takes both back. Not while a sketch is open (its work steps would take the merge).
void NgShell::follow_point_frames(Doc &doc) {
    if (replaying_ || doc.point_meta.isEmpty() || doc.document->is_product() || (doc.sketcher != nullptr && doc.sketcher->active())) {
        return;
    }
    using Vec = std::array<double, 3>;
    try {
        const auto ask = [&doc](const QString &json) { return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(json.toStdString()))).object(); };
        const auto read = [](const QJsonValue &value, Vec &out) {
            const QJsonArray a = value.toArray();
            if (a.size() != 3) {
                return false;
            }
            out = Vec{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()};
            return true;
        };
        std::vector<std::pair<QString, Vec>> moves;
        for (auto it = doc.point_meta.constBegin(); it != doc.point_meta.constEnd(); ++it) {
            const QJsonObject meta = it.value().toObject();
            if (meta.value(QStringLiteral("page")).toInt(-1) != 0) {
                continue;   // Coordinates
            }
            const QString system = meta.value(QStringLiteral("system")).toString();
            const QJsonObject reference = meta.value(QStringLiteral("reference")).toObject();
            Vec base{0, 0, 0}, ex{1, 0, 0}, ey{0, 1, 0}, ez{0, 0, 1};
            if (!system.isEmpty()) {
                const QJsonObject frame = ask(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(system));
                if (!read(frame.value(QStringLiteral("origin")), base) || !read(frame.value(QStringLiteral("x_axis")), ex) || !read(frame.value(QStringLiteral("y_axis")), ey)
                    || !read(frame.value(QStringLiteral("normal")), ez)) {
                    continue;   // the axis system is gone: the point stays where it is
                }
            }
            const QString kind = reference.value(QStringLiteral("kind")).toString();
            if (!kind.isEmpty()) {
                QJsonValue ref;
                if (kind == QLatin1String("datum")) {
                    ref = reference.value(QStringLiteral("name")).toString();
                } else if (!reference.value(QStringLiteral("name")).toString().isEmpty()) {
                    ref = QJsonObject{{QStringLiteral("body"), reference.value(QStringLiteral("body")).toString()}, {QStringLiteral("vertex"), reference.value(QStringLiteral("name")).toString()}};
                } else {
                    ref = QJsonObject{{QStringLiteral("point"), reference.value(QStringLiteral("at")).toArray()}};
                }
                const auto at = point_of_reference(*doc.document, ref);
                if (!at) {
                    continue;   // the reference point is not there now: the point stays
                }
                base = *at;   // a reference point stands in for the origin of the system
            }
            const double x = meta.value(QStringLiteral("x")).toDouble(), y = meta.value(QStringLiteral("y")).toDouble(), z = meta.value(QStringLiteral("z")).toDouble();
            const Vec wanted{base[0] + x * ex[0] + y * ey[0] + z * ez[0], base[1] + x * ex[1] + y * ey[1] + z * ez[1], base[2] + x * ex[2] + y * ey[2] + z * ez[2]};
            Vec now;
            if (!read(ask(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(it.key())).value(QStringLiteral("point")), now)) {
                continue;
            }
            if (std::abs(now[0] - wanted[0]) + std::abs(now[1] - wanted[1]) + std::abs(now[2] - wanted[2]) > 1e-7) {
                moves.push_back({it.key(), wanted});
            }
        }
        if (moves.empty()) {
            return;
        }
        const QJsonObject before = ask(QStringLiteral(R"({"query":"document"})"));
        const int depth = before.value(QStringLiteral("undo_depth")).toInt(0);
        const QString label = before.value(QStringLiteral("undo")).toString();
        for (const auto &move : moves) {
            const QJsonObject def{{QStringLiteral("type"), QStringLiteral("construction_point")},
                                  {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")},
                                                                              {QStringLiteral("point"), QJsonArray{move.second[0], move.second[1], move.second[2]}}}}};
            doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), move.first}, {QStringLiteral("def"), def}})
                                      .toJson(QJsonDocument::Compact).toStdString());
        }
        if (depth >= 1) {
            // the points' move is one step with what moved them: one undo takes both back
            doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth - 1},
                                                            {QStringLiteral("label"), label.isEmpty() ? QCoreApplication::translate("cadcat", "Update points") : label}})
                                      .toJson(QJsonDocument::Compact).toStdString());
        }
    } catch (const KernelError &) {
        // a point that cannot be moved stays where it is
    }
}

void NgShell::point_dialog(const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product()) {
        return;
    }
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);   // wireframe geometry lives in a Geometrical Set, not in a body
    }
    NgViewer *viewer = doc->viewer;

    // What a field holds: a vertex (with its place), a point of the part (a datum), an edge or a line of the part (a datum axis).
    struct Element {
        QString kind;     // "vertex", "datum" (a point or an axis), "edge"
        QString datum;    // "point" or "axis" for a datum
        QString body;
        QString name;     // a vertex or edge name, or a datum's uid
        QStringList ends; // of a straight edge: its start and end vertices
        QJsonObject round; // of a round edge: where it started and how far it ran
        Vec at{0, 0, 0};
        bool has_at = false;
        bool empty() const { return kind.isEmpty(); }
        bool is_point() const { return has_at && (kind == QLatin1String("vertex") || (kind == QLatin1String("datum") && datum == QLatin1String("point"))); }
        bool is_curve() const { return kind == QLatin1String("edge") || (kind == QLatin1String("datum") && datum == QLatin1String("axis")); }
    };
    enum Field { REF, CURVE, CENTER, B1, B2, FieldCount };
    enum Page { Coordinates, OnCurve, OnPlane, OnSurface, Center, Tangent, Between };
    struct State {
        std::array<Element, FieldCount> field;
        int active = 0;   // REF
        QString made;
        QJsonObject old_meta;   // the edited point's dialog as it was
        bool preview = false;
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto refresh_fields = std::make_shared<std::function<void()>>([] {});

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("point_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Point Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setMinimumWidth(360);
    auto *layout = new QVBoxLayout(dialog);
    auto *type = new QComboBox(dialog);
    type->addItems({QCoreApplication::translate("cadcat", "Coordinates"), QCoreApplication::translate("cadcat", "On curve"), QCoreApplication::translate("cadcat", "On plane"), QCoreApplication::translate("cadcat", "On surface"),
                    QCoreApplication::translate("cadcat", "Circle / Sphere / Ellipse center"), QCoreApplication::translate("cadcat", "Tangent on curve"), QCoreApplication::translate("cadcat", "Between")});
    auto *top = new QFormLayout();
    top->addRow(QCoreApplication::translate("cadcat", "Point type:"), type);
    layout->addLayout(top);
    auto *pages = new QStackedWidget(dialog);
    layout->addWidget(pages);

    const QString later = QCoreApplication::translate("cadcat", "Comes later");
    std::array<QLineEdit *, FieldCount> edits{};
    const auto make_field = [dialog, &edits](Field which, const QString &placeholder) {
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(placeholder);
        edit->setProperty("active", false);
        edits[which] = edit;
        return edit;
    };
    const auto grey_field = [dialog, later](const QString &text) {
        auto *edit = new QLineEdit(text, dialog);
        edit->setReadOnly(true);
        edit->setEnabled(false);
        edit->setToolTip(later);
        edit->setProperty(kUnmadeProperty, true);
        return edit;
    };
    const auto grey_spin = [dialog, later](double value, const QString &suffix) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setRange(-1.0e7, 1.0e7);
        box->setDecimals(3);
        box->setSuffix(suffix);
        box->setValue(value);
        box->setEnabled(false);
        box->setToolTip(later);
        box->setProperty(kUnmadeProperty, true);
        return box;
    };
    const auto grey_button = [dialog, later](const QString &text) {
        auto *button = new QPushButton(text, dialog);
        button->setEnabled(false);
        button->setToolTip(later);
        button->setProperty(kUnmadeProperty, true);
        return button;
    };
    const auto grey_radio = [dialog, later](const QString &text, bool checked) {
        auto *radio = new QRadioButton(text, dialog);
        radio->setChecked(checked);
        radio->setEnabled(false);
        radio->setToolTip(later);
        radio->setProperty(kUnmadeProperty, true);
        return radio;
    };
    const auto make_length = [dialog, state](double value, const QString &suffix, double low, double high, int decimals) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setRange(low, high);
        box->setDecimals(decimals);
        box->setSuffix(suffix);
        box->setValue(value);
        QObject::connect(box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
        return box;
    };

    // ---- Coordinates
    auto *page_coordinates = new QWidget(dialog);
    auto *coordinates_form = new QFormLayout(page_coordinates);
    QDoubleSpinBox *axes[3];
    const char *names[3] = {"X =", "Y =", "Z ="};
    for (int i = 0; i < 3; ++i) {
        axes[i] = make_length(0.0, QStringLiteral(" mm"), -1.0e7, 1.0e7, 3);
        coordinates_form->addRow(QString::fromLatin1(names[i]), axes[i]);
    }
    coordinates_form->addRow(QCoreApplication::translate("cadcat", "Reference Point:"), make_field(REF, QCoreApplication::translate("cadcat", "Default (Origin)")));
    auto *axis_system = new QComboBox(page_coordinates);
    axis_system->addItem(QCoreApplication::translate("cadcat", "Default (Absolute)"), QString());
    try {
        for (const QJsonValue &value : query(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray()) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("type")).toString() == QLatin1String("coordinate_system")) {
                axis_system->addItem(row.value(QStringLiteral("name")).toString(), row.value(QStringLiteral("uid")).toString());
            }
        }
    } catch (const KernelError &) {
    }
    connect(axis_system, &QComboBox::currentIndexChanged, dialog, [state] { state->dirty = true; });
    coordinates_form->addRow(QCoreApplication::translate("cadcat", "Axis System:"), axis_system);
    coordinates_form->addRow(grey_button(QCoreApplication::translate("cadcat", "Compass Location")));
    pages->addWidget(page_coordinates);

    // ---- On curve
    auto *page_curve = new QWidget(dialog);
    auto *curve_form = new QFormLayout(page_curve);
    curve_form->addRow(QCoreApplication::translate("cadcat", "Curve:"), make_field(CURVE, QCoreApplication::translate("cadcat", "click here, then an edge or a line")));
    auto *distance_group = new QGroupBox(QCoreApplication::translate("cadcat", "Distance to reference"), page_curve);
    auto *distance_form = new QVBoxLayout(distance_group);
    auto *by_length = new QRadioButton(QCoreApplication::translate("cadcat", "Distance on curve"), distance_group);
    by_length->setChecked(true);
    distance_form->addWidget(by_length);
    distance_form->addWidget(grey_radio(QCoreApplication::translate("cadcat", "Distance along direction"), false));
    auto *by_ratio = new QRadioButton(QCoreApplication::translate("cadcat", "Ratio of curve length"), distance_group);
    distance_form->addWidget(by_ratio);
    connect(by_ratio, &QRadioButton::toggled, dialog, [state] { state->dirty = true; });
    curve_form->addRow(distance_group);
    auto *curve_length = make_length(0.0, QStringLiteral(" mm"), 0.0, 1.0e7, 3);
    curve_form->addRow(QCoreApplication::translate("cadcat", "Length:"), curve_length);
    auto *curve_ratio = make_length(0.5, QString(), 0.0, 1.0, 4);
    curve_ratio->setSingleStep(0.05);
    curve_form->addRow(QCoreApplication::translate("cadcat", "Ratio:"), curve_ratio);
    auto *geodesic_row = new QHBoxLayout;
    auto *geodesic = grey_radio(QCoreApplication::translate("cadcat", "Geodesic"), true);
    geodesic_row->addWidget(geodesic);
    geodesic_row->addWidget(grey_radio(QCoreApplication::translate("cadcat", "Euclidean"), false));
    curve_form->addRow(geodesic_row);
    auto *curve_buttons = new QHBoxLayout;
    curve_buttons->addWidget(grey_button(QCoreApplication::translate("cadcat", "Nearest extremity")));
    auto *curve_middle = new QPushButton(QCoreApplication::translate("cadcat", "Middle point"), page_curve);
    curve_buttons->addWidget(curve_middle);
    curve_form->addRow(curve_buttons);
    connect(curve_middle, &QPushButton::clicked, dialog, [by_ratio, curve_ratio] {
        by_ratio->setChecked(true);
        curve_ratio->setValue(0.5);
    });
    curve_form->addRow(QCoreApplication::translate("cadcat", "Reference Point:"), grey_field(QCoreApplication::translate("cadcat", "Default (Extremity)")));
    auto *curve_reverse = new QPushButton(QCoreApplication::translate("cadcat", "Reverse Direction"), page_curve);
    curve_reverse->setCheckable(true);
    curve_reverse->setToolTip(QCoreApplication::translate("cadcat", "Measured from the other end of the curve"));
    connect(curve_reverse, &QPushButton::toggled, dialog, [state] { state->dirty = true; });
    curve_form->addRow(curve_reverse);
    auto *repeat = new QCheckBox(QCoreApplication::translate("cadcat", "Repeat object after OK"), page_curve);
    curve_form->addRow(repeat);
    pages->addWidget(page_curve);

    // ---- On plane (comes later)
    auto *page_plane = new QWidget(dialog);
    auto *plane_form = new QFormLayout(page_plane);
    plane_form->addRow(QCoreApplication::translate("cadcat", "Plane:"), grey_field(QCoreApplication::translate("cadcat", "No selection")));
    plane_form->addRow(QCoreApplication::translate("cadcat", "H:"), grey_spin(0.0, QCoreApplication::translate("cadcat", " mm")));
    plane_form->addRow(QCoreApplication::translate("cadcat", "V:"), grey_spin(0.0, QCoreApplication::translate("cadcat", " mm")));
    plane_form->addRow(QCoreApplication::translate("cadcat", "Reference Point:"), grey_field(QCoreApplication::translate("cadcat", "Default (Origin)")));
    plane_form->addRow(QCoreApplication::translate("cadcat", "Projection Surface:"), grey_field(QCoreApplication::translate("cadcat", "Default (None)")));
    page_plane->setEnabled(false);
    pages->addWidget(page_plane);

    // ---- On surface (comes later)
    auto *page_surface = new QWidget(dialog);
    auto *surface_form = new QFormLayout(page_surface);
    surface_form->addRow(QCoreApplication::translate("cadcat", "Surface:"), grey_field(QCoreApplication::translate("cadcat", "No selection")));
    surface_form->addRow(QCoreApplication::translate("cadcat", "Direction:"), grey_field(QCoreApplication::translate("cadcat", "No selection")));
    surface_form->addRow(QCoreApplication::translate("cadcat", "Distance:"), grey_spin(0.0, QCoreApplication::translate("cadcat", " mm")));
    surface_form->addRow(QCoreApplication::translate("cadcat", "Reference Point:"), grey_field(QCoreApplication::translate("cadcat", "Default (Middle)")));
    auto *dynamic_group = new QGroupBox(QCoreApplication::translate("cadcat", "Dynamic positioning"), page_surface);
    auto *dynamic_row = new QHBoxLayout(dynamic_group);
    dynamic_row->addWidget(grey_radio(QCoreApplication::translate("cadcat", "Coarse"), true));
    dynamic_row->addWidget(grey_radio(QCoreApplication::translate("cadcat", "Fine"), false));
    surface_form->addRow(dynamic_group);
    page_surface->setEnabled(false);
    pages->addWidget(page_surface);

    // ---- Circle / Sphere / Ellipse center
    auto *page_center = new QWidget(dialog);
    auto *center_form = new QFormLayout(page_center);
    auto *center_edit = make_field(CENTER, QCoreApplication::translate("cadcat", "click here, then a circular edge"));
    center_edit->setToolTip(QCoreApplication::translate("cadcat", "A circle's centre (a circular edge); spheres and ellipses come later"));
    center_form->addRow(QCoreApplication::translate("cadcat", "Circle / Sphere / Ellipse:"), center_edit);
    pages->addWidget(page_center);

    // ---- Tangent on curve (comes later)
    auto *page_tangent = new QWidget(dialog);
    auto *tangent_form = new QFormLayout(page_tangent);
    tangent_form->addRow(QCoreApplication::translate("cadcat", "Curve:"), grey_field(QCoreApplication::translate("cadcat", "No selection")));
    tangent_form->addRow(QCoreApplication::translate("cadcat", "Direction:"), grey_field(QCoreApplication::translate("cadcat", "No selection")));
    page_tangent->setEnabled(false);
    pages->addWidget(page_tangent);

    // ---- Between
    auto *page_between = new QWidget(dialog);
    auto *between_form = new QFormLayout(page_between);
    between_form->addRow(QCoreApplication::translate("cadcat", "Point 1:"), make_field(B1, QCoreApplication::translate("cadcat", "click here, then a point")));
    between_form->addRow(QCoreApplication::translate("cadcat", "Point 2:"), make_field(B2, QCoreApplication::translate("cadcat", "click here, then a point")));
    auto *between_ratio = make_length(0.5, QString(), -100.0, 100.0, 4);
    between_ratio->setSingleStep(0.05);
    between_form->addRow(QCoreApplication::translate("cadcat", "Ratio:"), between_ratio);
    between_form->addRow(QCoreApplication::translate("cadcat", "Support:"), grey_field(QCoreApplication::translate("cadcat", "Default (None)")));
    auto *between_buttons = new QHBoxLayout;
    auto *between_reverse = new QPushButton(QCoreApplication::translate("cadcat", "Reverse Direction"), page_between);
    between_reverse->setCheckable(true);
    between_reverse->setToolTip(QCoreApplication::translate("cadcat", "The ratio is measured from the second point"));
    connect(between_reverse, &QPushButton::toggled, dialog, [state] { state->dirty = true; });
    auto *between_middle = new QPushButton(QCoreApplication::translate("cadcat", "Middle Point"), page_between);
    between_buttons->addWidget(between_reverse);
    between_buttons->addWidget(between_middle);
    between_form->addRow(between_buttons);
    connect(between_middle, &QPushButton::clicked, dialog, [between_ratio] { between_ratio->setValue(0.5); });
    pages->addWidget(page_between);

    if (auto *list = qobject_cast<QListView *>(type->view())) {
        for (const int unmade : {static_cast<int>(OnPlane), static_cast<int>(OnSurface), static_cast<int>(Tangent)}) {
            list->setRowHidden(unmade, true);   // the rows stay: a point's page is its row
        }
    }
    connect(type, &QComboBox::currentIndexChanged, pages, &QStackedWidget::setCurrentIndex);
    // The form is as large as the page it shows: the pages that are not shown do not count in its size.
    const auto fit_to_page = [pages, dialog](int index) {
        for (int i = 0; i < pages->count(); ++i) {
            pages->widget(i)->setSizePolicy(i == index ? QSizePolicy::Preferred : QSizePolicy::Ignored, i == index ? QSizePolicy::Preferred : QSizePolicy::Ignored);
        }
        pages->updateGeometry();
        QTimer::singleShot(0, dialog, [dialog] { dialog->adjustSize(); });
    };
    connect(type, &QComboBox::currentIndexChanged, dialog, fit_to_page);
    fit_to_page(0);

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

    // What a field shows for an element.
    const auto describe = [doc, query](const Element &element) -> QString {
        if (element.empty()) {
            return QString();
        }
        if (element.kind == QLatin1String("vertex")) {
            if (!element.name.isEmpty()) {
                return vertex_label(*doc, element.body, element.name);
            }
            return QCoreApplication::translate("cadcat", "Vertex (%1, %2, %3)").arg(element.at[0], 0, 'f', 2).arg(element.at[1], 0, 'f', 2).arg(element.at[2], 0, 'f', 2);
        }
        if (element.kind == QLatin1String("datum")) {
            try {
                const QString name = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(element.name)).object().value(QStringLiteral("name")).toString();
                return name.isEmpty() ? element.name : name;
            } catch (const KernelError &) {
                return element.name;
            }
        }
        return QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(element.name));
    };
    const auto show = [state, edits, describe] {
        for (int i = 0; i < FieldCount; ++i) {
            if (edits[i] != nullptr) {
                edits[i]->setText(describe(state->field[i]));
            }
        }
    };
    const auto set_active = [state, edits](int which) {
        state->active = which;
        for (int i = 0; i < FieldCount; ++i) {
            if (edits[i] != nullptr) {
                edits[i]->setProperty("active", i == which);
                edits[i]->style()->unpolish(edits[i]);
                edits[i]->style()->polish(edits[i]);
            }
        }
    };
    show();
    *refresh_fields = show;
    for (int i = 0; i < FieldCount; ++i) {
        edits[i]->installEventFilter(new FieldClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    // The fields of a page: the ones a click can go into.
    const auto page_fields = [](int page) -> std::vector<int> {
        switch (page) {
        case Coordinates: return {REF};
        case OnCurve: return {CURVE};
        case Center: return {CENTER};
        case Between: return {B1, B2};
        default: return {};
        }
    };
    set_active(REF);
    connect(type, &QComboBox::currentIndexChanged, dialog, [state, set_active, page_fields, ok, preview](int index) {
        const bool works = index == Coordinates || index == OnCurve || index == Center || index == Between;
        ok->setEnabled(works);
        preview->setEnabled(works);
        const std::vector<int> fields = page_fields(index);
        if (!fields.empty()) {
            set_active(fields.front());
        }
        state->dirty = true;
    });

    // On curve: the length and the ratio are one value said two ways. The one that is asked for is edited, the other is worked out from the curve's length.
    const auto curve_total = [doc, state, edit_uid]() -> double {
        const Element &curve = state->field[CURVE];
        if (curve.empty()) {
            return -1.0;
        }
        if (curve.kind == QLatin1String("datum")) {
            const auto segment = line_segment(*doc, curve.name);
            if (!segment) {
                return -1.0;
            }
            const Vec d{segment->second[0] - segment->first[0], segment->second[1] - segment->first[1], segment->second[2] - segment->first[2]};
            return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
        return edge_length_for_point(*doc->document, curve.body, curve.name, edit_uid);
    };
    const auto sync_curve = [curve_total, by_length, curve_length, curve_ratio] {
        const double total = curve_total();
        if (total <= 1e-9) {
            return;
        }
        if (by_length->isChecked()) {
            const QSignalBlocker block(curve_ratio);
            curve_ratio->setValue(curve_length->value() / total);
        } else {
            const QSignalBlocker block(curve_length);
            curve_length->setValue(curve_ratio->value() * total);
        }
    };
    const auto enable_curve_fields = [by_length, curve_length, curve_ratio] {
        curve_length->setEnabled(by_length->isChecked());
        curve_ratio->setEnabled(!by_length->isChecked());
    };
    enable_curve_fields();
    connect(by_length, &QRadioButton::toggled, dialog, [enable_curve_fields, sync_curve] {
        enable_curve_fields();
        sync_curve();
    });
    connect(curve_length, &QDoubleSpinBox::valueChanged, dialog, [by_length, sync_curve] {
        if (by_length->isChecked()) {
            sync_curve();
        }
    });
    connect(curve_ratio, &QDoubleSpinBox::valueChanged, dialog, [by_length, sync_curve] {
        if (!by_length->isChecked()) {
            sync_curve();
        }
    });

    // Where an element goes: the active field of the page when it takes it, else the first empty one that does.
    const auto place = [state, type, status, show, set_active, page_fields, sync_curve](const Element &element) {
        const int page = type->currentIndex();
        const std::vector<int> fields = page_fields(page);
        const auto takes = [&](int field) {
            if (field == REF || field == B1 || field == B2) {
                return element.is_point();
            }
            if (field == CURVE) {
                return element.is_curve();
            }
            return element.kind == QLatin1String("edge");   // CENTER
        };
        int target = -1;
        if (std::find(fields.begin(), fields.end(), state->active) != fields.end() && takes(state->active)) {
            target = state->active;
        }
        for (size_t i = 0; i < fields.size() && target < 0; ++i) {
            if (takes(fields[i]) && state->field[fields[i]].empty()) {
                target = fields[i];
            }
        }
        for (size_t i = 0; i < fields.size() && target < 0; ++i) {
            if (takes(fields[i])) {
                target = fields[i];   // all full: the last that takes it is replaced
            }
        }
        if (target < 0) {
            status->setText(QCoreApplication::translate("cadcat", "That element does not fit this point type"));
            return;
        }
        state->field[target] = element;
        state->dirty = true;
        status->clear();
        if (page == Between && target == B1 && state->field[B2].empty()) {
            set_active(B2);
        }
        if (target == CURVE) {
            sync_curve();   // the curve has a length: the value that is not asked for is worked out
        }
        show();
    };
    const auto take_datum = [query, place, status, type](const QString &uid) {
        Element element;
        element.kind = QStringLiteral("datum");
        element.name = uid;
        try {
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            element.datum = datum.value(QStringLiteral("type")).toString();
            if (element.datum == QLatin1String("point")) {
                const QJsonArray p = datum.value(QStringLiteral("point")).toArray();
                element.at = Vec{p.at(0).toDouble(), p.at(1).toDouble(), p.at(2).toDouble()};
                element.has_at = true;
            } else if (element.datum == QLatin1String("axis") && type->currentIndex() != OnCurve) {
                type->setCurrentIndex(OnCurve);   // a line is a curve: the On curve page
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
            return;
        }
        place(element);
    };
    // A click picks one element (no chain: a chain keeps to the kind of its first element, and a point or a line of the part is clicked as well).
    const auto take_picks = [viewer, place, doc] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        Element element;
        element.kind = last.kind;
        element.body = last.body;
        element.name = last.name;
        element.ends = last.ends;
        if (last.kind == QLatin1String("edge")) {
            element.round = doc->document->round_hint(last.body, last.name);
        }
        if (last.kind == QLatin1String("vertex")) {
            const auto places = viewer->picked_vertices();
            if (places.empty()) {
                return;
            }
            element.at = places.back();
            element.has_at = true;
        }
        place(element);
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->construction_listener = [take_datum](const QString &uid) { take_datum(uid); };

    // The coordinates the Coordinates page gives: the reference point (or the axis system's origin) and the axis system's frame turn them into the absolute place.
    const auto coordinates_place = [doc, state, axes, axis_system, query]() -> Vec {
        Vec base{0, 0, 0}, ex{1, 0, 0}, ey{0, 1, 0}, ez{0, 0, 1};
        const QString system = axis_system->currentData().toString();
        if (!system.isEmpty()) {
            const QJsonObject frame = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(system)).object();
            const auto vec = [&frame](const char *key) {
                const QJsonArray a = frame.value(QLatin1String(key)).toArray();
                return Vec{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()};
            };
            base = vec("origin");
            ex = vec("x_axis");
            ey = vec("y_axis");
            ez = vec("normal");
        }
        if (state->field[REF].has_at) {
            base = state->field[REF].at;   // a reference point stands in for the origin of the system
        }
        const double x = axes[0]->value(), y = axes[1]->value(), z = axes[2]->value();
        (void)doc;
        return Vec{base[0] + x * ex[0] + y * ey[0] + z * ez[0], base[1] + x * ex[1] + y * ey[1] + z * ez[1], base[2] + x * ex[2] + y * ey[2] + z * ez[2]};
    };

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
            doc->point_meta.remove(state->made);
            state->made.clear();
        } else if (state->old_meta.isEmpty()) {
            doc->point_meta.remove(edit_uid);
        } else {
            doc->point_meta.insert(edit_uid, state->old_meta);
        }
        refresh_document(*doc, false);
    };
    // The point as the dialog stands, made in the kernel: "" when it worked, else what to say.
    const auto apply = [this, doc, state, type, by_length, curve_length, curve_ratio, curve_reverse, between_ratio, between_reverse, coordinates_place, edit_uid, alive, take_back, axes, axis_system]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        QJsonObject definition;
        switch (type->currentIndex()) {
        case Coordinates: {
            const Vec at = coordinates_place();
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("point"), QJsonArray{at[0], at[1], at[2]}}};
            break;
        }
        case OnCurve: {
            const Element &curve = state->field[CURVE];
            if (curve.empty()) {
                return QCoreApplication::translate("cadcat", "Pick the curve: click the Curve field, then an edge or a line");
            }
            const bool physical = by_length->isChecked();
            const bool reversed = curve_reverse->isChecked();
            QJsonObject path;
            if (curve.kind == QLatin1String("datum")) {
                // A line of the part: the point runs along its length (a fixed line: the line as it lies now)
                const auto segment = line_segment(*doc, curve.name);
                if (!segment) {
                    return QCoreApplication::translate("cadcat", "That line has no length to run along");
                }
                const Vec &a = reversed ? segment->second : segment->first, &b = reversed ? segment->first : segment->second;
                path = QJsonObject{{QStringLiteral("start"), QJsonArray{a[0], a[1], a[2]}}, {QStringLiteral("end"), QJsonArray{b[0], b[1], b[2]}}};
            } else {
                path = QJsonObject{{QStringLiteral("body"), curve.body}, {QStringLiteral("edges"), QJsonArray{curve.name}}};
                if (curve.ends.size() == 2) {
                    path.insert(QStringLiteral("ends"), QJsonArray::fromStringList(curve.ends));   // a straight edge: its end points, for when it is gone
                }
                if (!curve.round.isEmpty()) {
                    path.insert(QStringLiteral("round"), curve.round);   // a round edge: where it started and how far it ran
                }
            }
            double distance = physical ? curve_length->value() : curve_ratio->value();
            if (reversed && curve.kind != QLatin1String("datum")) {
                // The kernel measures along an edge from its own start: from the other end it is the rest of the edge's length (or of the ratio).
                if (physical) {
                    const double edge_length = edge_length_for_point(*doc->document, curve.body, curve.name, edit_uid);
                    if (edge_length < 0.0) {
                        return QCoreApplication::translate("cadcat", "The length of that edge is not known: Reverse Direction cannot be applied");
                    }
                    distance = std::max(0.0, edge_length - distance);
                } else {
                    distance = 1.0 - distance;
                }
            }
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("along_path")}, {QStringLiteral("path"), path}, {QStringLiteral("distance"), distance}};
            if (physical) {
                definition.insert(QStringLiteral("physical"), true);
            }
            break;
        }
        case Center: {
            const Element &circle = state->field[CENTER];
            if (circle.empty()) {
                return QCoreApplication::translate("cadcat", "Pick a circular edge: click the field, then the edge");
            }
            QJsonObject entity{{QStringLiteral("body"), circle.body}, {QStringLiteral("edge"), circle.name}};
            if (!circle.round.isEmpty()) {
                entity.insert(QStringLiteral("round"), circle.round);   // the circle outlives its edge
            }
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("center")}, {QStringLiteral("entity"), entity}};
            break;
        }
        case Between: {
            if (state->field[B1].empty() || state->field[B2].empty()) {
                return QCoreApplication::translate("cadcat", "Pick the two points: click a field, then a vertex or a point of the part");
            }
            const Vec &a = between_reverse->isChecked() ? state->field[B2].at : state->field[B1].at;
            const Vec &b = between_reverse->isChecked() ? state->field[B1].at : state->field[B2].at;
            // A point along the path from the first point to the second, by the ratio: the edit finds its form again.
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("along_path")},
                                     {QStringLiteral("path"), QJsonObject{{QStringLiteral("start"), QJsonArray{a[0], a[1], a[2]}}, {QStringLiteral("end"), QJsonArray{b[0], b[1], b[2]}}}},
                                     {QStringLiteral("distance"), between_ratio->value()}};
            break;
        }
        default:
            return QCoreApplication::translate("cadcat", "This point type comes later");
        }
        take_back();
        const QJsonObject def{{QStringLiteral("type"), QStringLiteral("construction_point")}, {QStringLiteral("definition"), definition}};
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        const auto features = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object()
                .value(QStringLiteral("features")).toArray().size();
        };
        try {
            const int before = features();
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed point leaves nothing behind
                }
                refresh_document(*doc, false);
                return error;
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            if (type->currentIndex() == OnCurve) {
                // The curve the point stands on and how (the definition is a distance along a fixed line or an edge: this is what the dialog opens on again)
                const Element &curve = state->field[CURVE];
                doc->point_meta.insert(state->made, QJsonObject{{QStringLiteral("page"), static_cast<int>(OnCurve)},
                                                                {QStringLiteral("curve"), QJsonObject{{QStringLiteral("kind"), curve.kind}, {QStringLiteral("datum"), curve.datum},
                                                                                                    {QStringLiteral("body"), curve.body}, {QStringLiteral("name"), curve.name}}},
                                                                {QStringLiteral("physical"), by_length->isChecked()}, {QStringLiteral("length"), curve_length->value()},
                                                                {QStringLiteral("ratio"), curve_ratio->value()}, {QStringLiteral("reverse"), curve_reverse->isChecked()}});
            } else if (type->currentIndex() == Coordinates) {
                // The definition holds the absolute place; the dialog opens on what was typed, in the system it was typed in.
                const Element &ref = state->field[REF];
                doc->point_meta.insert(state->made, QJsonObject{{QStringLiteral("page"), static_cast<int>(Coordinates)},
                                                                {QStringLiteral("x"), axes[0]->value()}, {QStringLiteral("y"), axes[1]->value()}, {QStringLiteral("z"), axes[2]->value()},
                                                                {QStringLiteral("system"), axis_system->currentData().toString()},
                                                                {QStringLiteral("reference"), QJsonObject{{QStringLiteral("kind"), ref.kind}, {QStringLiteral("datum"), ref.datum}, {QStringLiteral("body"), ref.body},
                                                                                                         {QStringLiteral("name"), ref.name},
                                                                                                         {QStringLiteral("at"), QJsonArray{ref.at[0], ref.at[1], ref.at[2]}}, {QStringLiteral("has_at"), ref.has_at}}}});
            } else {
                doc->point_meta.remove(state->made);
            }
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };
    connect(preview, &QPushButton::clicked, dialog, [apply, status] {
        const QString error = apply();
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the point as it would be") : error);
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, status, state, doc, alive, edit_uid, repeat] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                status->setStyleSheet(QStringLiteral("color: #b00020;"));
                status->setText(error);
                return;
            }
        }
        state->committed = true;
        const bool again = repeat->isChecked() && edit_uid.isEmpty();
        if (alive()) {
            if (edit_uid.isEmpty()) {
                add_to_active_set(*doc);
                hoist_construction(*doc, QString());
            }
            refresh_document(*doc, false);
            update_part_bar();
            into_last_step(*doc, [this, doc] { save_part_state(*doc); });   // a point on a curve keeps the curve it was made on, in the same step
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Point added") : QCoreApplication::translate("cadcat", "Point edited"));
        }
        dialog->accept();
        if (again) {
            QTimer::singleShot(0, this, [this] { point_dialog(); });   // Repeat object after OK: the next point
        }
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, doc, state, viewer, dialog, alive, take_back] {
        if (alive()) {
            doc->construction_listener = nullptr;
            viewer->set_chain_picking(false);
            QObject::disconnect(viewer, nullptr, dialog, nullptr);
            viewer->drop_picks();
            if (!state->committed) {
                take_back();   // Cancel or the window's close: what Preview made goes
            }
        }
    });
    viewer->set_chain_picking(false);

    // An existing point is edited: its definition fills the page.
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject feature = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object();
            const QJsonObject definition = feature.value(QStringLiteral("def")).toObject().value(QStringLiteral("definition")).toObject();
            const QString kind = definition.value(QStringLiteral("type")).toString();
            // A distance or a ratio is a parameter once the point is made: its value is read from the parameters.
            const auto number_of = [&query](const QJsonValue &value) {
                if (!value.isString()) {
                    return value.toDouble();
                }
                for (const QJsonValue &row : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                    if (row.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                        return row.toObject().value(QStringLiteral("value")).toDouble();
                    }
                }
                return 0.0;
            };
            state->made = edit_uid;
            const QJsonObject meta = doc->point_meta.value(edit_uid).toObject();
            state->old_meta = meta;
            if (meta.value(QStringLiteral("page")).toInt(-1) == OnCurve) {
                // made on a curve (an edge or a line of the part): the dialog opens on that curve, not on the fixed line the definition holds
                type->setCurrentIndex(OnCurve);
                const QJsonObject curve = meta.value(QStringLiteral("curve")).toObject();
                Element e;
                e.kind = curve.value(QStringLiteral("kind")).toString();
                e.datum = curve.value(QStringLiteral("datum")).toString();
                e.body = curve.value(QStringLiteral("body")).toString();
                e.name = curve.value(QStringLiteral("name")).toString();
                state->field[CURVE] = e;
                curve_reverse->setChecked(meta.value(QStringLiteral("reverse")).toBool());
                const bool physical = meta.value(QStringLiteral("physical")).toBool(true);
                (physical ? by_length : by_ratio)->setChecked(true);
                curve_length->setValue(meta.value(QStringLiteral("length")).toDouble());
                curve_ratio->setValue(meta.value(QStringLiteral("ratio")).toDouble(0.5));
                sync_curve();
            } else if (meta.value(QStringLiteral("page")).toInt(-1) == Coordinates && axis_system->findData(meta.value(QStringLiteral("system")).toString()) >= 0) {
                // made by coordinates in an axis system and from a reference point: they come back as they were typed, not as the absolute place
                type->setCurrentIndex(Coordinates);
                axis_system->setCurrentIndex(axis_system->findData(meta.value(QStringLiteral("system")).toString()));
                axes[0]->setValue(meta.value(QStringLiteral("x")).toDouble());
                axes[1]->setValue(meta.value(QStringLiteral("y")).toDouble());
                axes[2]->setValue(meta.value(QStringLiteral("z")).toDouble());
                const QJsonObject reference = meta.value(QStringLiteral("reference")).toObject();
                if (!reference.value(QStringLiteral("kind")).toString().isEmpty()) {
                    Element e;
                    e.kind = reference.value(QStringLiteral("kind")).toString();
                    e.datum = reference.value(QStringLiteral("datum")).toString();
                    e.body = reference.value(QStringLiteral("body")).toString();
                    e.name = reference.value(QStringLiteral("name")).toString();
                    const QJsonArray at = reference.value(QStringLiteral("at")).toArray();
                    e.at = Vec{at.at(0).toDouble(), at.at(1).toDouble(), at.at(2).toDouble()};
                    e.has_at = reference.value(QStringLiteral("has_at")).toBool(false);
                    state->field[REF] = e;
                }
            } else if (kind == QLatin1String("fixed")) {
                type->setCurrentIndex(Coordinates);
                const QJsonArray at = definition.value(QStringLiteral("point")).toArray();
                for (int i = 0; i < 3 && i < at.size(); ++i) {
                    axes[i]->setValue(at.at(i).toDouble());
                }
            } else if (kind == QLatin1String("along_path") && definition.value(QStringLiteral("path")).toObject().contains(QStringLiteral("start"))) {
                type->setCurrentIndex(Between);   // the two points and the ratio
                const QJsonObject path = definition.value(QStringLiteral("path")).toObject();
                for (int v = 0; v < 2; ++v) {
                    const QJsonArray at = path.value(v == 0 ? QStringLiteral("start") : QStringLiteral("end")).toArray();
                    Element e;
                    e.kind = QStringLiteral("vertex");
                    e.at = Vec{at.at(0).toDouble(), at.at(1).toDouble(), at.at(2).toDouble()};
                    e.has_at = true;
                    state->field[v == 0 ? B1 : B2] = e;
                }
                between_ratio->setValue(number_of(definition.value(QStringLiteral("distance"))));
            } else if (kind == QLatin1String("along_path")) {
                type->setCurrentIndex(OnCurve);
                const QJsonObject path = definition.value(QStringLiteral("path")).toObject();
                Element e;
                e.kind = QStringLiteral("edge");
                e.body = path.value(QStringLiteral("body")).toString();
                e.name = path.value(QStringLiteral("edges")).toArray().at(0).toString();
                e.ends = QStringList();
                for (const QJsonValue &end : path.value(QStringLiteral("ends")).toArray()) {
                    e.ends << end.toString();
                }
                e.round = path.value(QStringLiteral("round")).toObject();
                state->field[CURVE] = e;
                curve_reverse->setChecked(path.value(QStringLiteral("reversed")).toBool(false));
                const bool physical = definition.value(QStringLiteral("physical")).toBool(false);
                (physical ? by_length : by_ratio)->setChecked(true);
                (physical ? curve_length : curve_ratio)->setValue(number_of(definition.value(QStringLiteral("distance"))));
            } else if (kind == QLatin1String("center")) {
                type->setCurrentIndex(Center);
                const QJsonObject entity = definition.value(QStringLiteral("entity")).toObject();
                Element e;
                e.kind = QStringLiteral("edge");
                e.body = entity.value(QStringLiteral("body")).toString();
                e.name = entity.value(QStringLiteral("edge")).toString();
                state->field[CENTER] = e;
            } else {
                hint_->setText(QCoreApplication::translate("cadcat", "This kind of point cannot be edited here"));
                dialog->deleteLater();
                doc->construction_listener = nullptr;
                return;
            }
            show();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->deleteLater();
            doc->construction_listener = nullptr;
            return;
        }
    }
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);   // not modal: the elements are picked in the view meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Point Definition: click a field, then an element in the view"));
}

} // namespace cadcat
