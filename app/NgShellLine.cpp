// SPDX-License-Identifier: MIT
//
// The classic Line Definition (Wireframe): the six line types are laid out as classic CAD has them. Point-Point, Point-Direction, Angle/Normal to curve, Normal to
// surface and Bisecting work; Tangent to curve, and what the kernel has no place for (Support, Start and End, Up-to, Length Type, Mirrored extent),
// stand grey. A line of a length is the kernel's `line` feature (Start and End are its parameters, the definitions are the ones below with the direction
// kept as a reference where there is one); an Infinite line, and a line made before there was `line`, is a `construction_axis`. The elements are picked in the view
// while the dialog stays open (a vertex or a point of the part; an edge, a flat face, an axis or a plane of the part), a click in a field makes it the
// active one.
//   Point-Point:        `construction_axis` two_points (parametric where the elements are named)
//   Point-Direction:    `normal_to_face_at_point` when the direction is a plane or a flat face, else a fixed axis through the point
//   Angle/Normal:       a fixed axis through the point: the curve's direction at it turned by the angle about the normal of its plane
//   Normal to surface:  `perpendicular_at_point` (a surface normal through the point)
//   Bisecting:          a fixed axis along the sum (or the difference, Next solution) of the two lines' directions, through their crossing

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgPanel.hpp"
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
#include <QSet>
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
#include <vector>

namespace cadcat {

namespace {

// A click in a field makes it the active one (the click itself still reaches the field).
class ClickFilter : public QObject {
public:
    ClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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
Vec operator+(const Vec &a, const Vec &b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec operator-(const Vec &a, const Vec &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec operator*(const Vec &a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double dot(const Vec &a, const Vec &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec &a, const Vec &b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double length(const Vec &a) { return std::sqrt(dot(a, a)); }
Vec unit(const Vec &a) {
    const double l = length(a);
    return l < 1e-12 ? Vec{0, 0, 0} : a * (1.0 / l);
}

} // namespace

void NgShell::insert_line() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        line_dialog(*doc);
    }
}

QString NgShell::vertex_label(Doc &doc, const QString &body, const QString &vertex) {
    const auto at = point_of_reference(*doc.document, QJsonObject{{QStringLiteral("body"), body}, {QStringLiteral("vertex"), vertex}});
    if (!at) {
        return QCoreApplication::translate("cadcat", "Vertex %1").arg(short_name(vertex));
    }
    if (const int number = doc.viewer->vertex_number(body, *at); number > 0) {
        return QCoreApplication::translate("cadcat", "Vertex %1").arg(number);
    }
    return QCoreApplication::translate("cadcat", "Vertex (%1, %2, %3)").arg((*at)[0], 0, 'f', 2).arg((*at)[1], 0, 'f', 2).arg((*at)[2], 0, 'f', 2);
}

// A point as a reference gives its place: a datum point (its uid), a vertex ({body, vertex}) or a fixed point ({point}).
std::optional<std::array<double, 3>> NgShell::point_of_reference(NgDocument &document, const QJsonValue &ref) {
    const auto read = [](const QJsonArray &a) -> std::optional<std::array<double, 3>> {
        if (a.size() != 3) {
            return std::nullopt;
        }
        return std::array<double, 3>{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()};
    };
    try {
        if (ref.isString()) {
            return read(QJsonDocument::fromJson(QByteArray::fromStdString(document.query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(ref.toString()).toUtf8().constData())))
                            .object().value(QStringLiteral("point")).toArray());
        }
        const QJsonObject object = ref.toObject();
        if (object.contains(QStringLiteral("point"))) {
            return read(object.value(QStringLiteral("point")).toArray());
        }
        if (object.contains(QStringLiteral("vertex"))) {
            const QJsonObject query{{QStringLiteral("query"), QStringLiteral("measure")},
                                    {QStringLiteral("a"), QJsonObject{{QStringLiteral("body"), object.value(QStringLiteral("body"))}, {QStringLiteral("vertex"), object.value(QStringLiteral("vertex"))}}}};
            return read(QJsonDocument::fromJson(QByteArray::fromStdString(document.query(QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString())))
                            .object().value(QStringLiteral("a")).toObject().value(QStringLiteral("point")).toArray());
        }
    } catch (const KernelError &) {
    }
    return std::nullopt;
}

std::optional<std::pair<std::array<double, 3>, std::array<double, 3>>> NgShell::line_segment(Doc &doc, const QString &uid) {
    using Vec3 = std::array<double, 3>;
    try {
        const QJsonObject datum = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid).toUtf8().constData()))).object();
        const auto read = [](const QJsonArray &a) { return Vec3{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()}; };
        const QJsonObject range = doc.line_meta.value(uid).toObject();
        if (datum.value(QStringLiteral("origin")).toArray().size() == 3 && datum.value(QStringLiteral("direction")).toArray().size() == 3
            && range.value(QStringLiteral("length")).toBool(false)) {
            const Vec3 origin = read(datum.value(QStringLiteral("origin")).toArray());
            Vec3 axis = read(datum.value(QStringLiteral("direction")).toArray());
            const double size = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
            double lo = 0, hi = 0;
            bool first = true, all = size > 1e-12;
            for (const QJsonValue &ref : range.value(QStringLiteral("points")).toArray()) {
                const auto at = all ? point_of_reference(*doc.document, ref) : std::nullopt;
                if (!at) {
                    all = false;
                    break;
                }
                const double t = (((*at)[0] - origin[0]) * axis[0] + ((*at)[1] - origin[1]) * axis[1] + ((*at)[2] - origin[2]) * axis[2]) / size;
                lo = first ? t : std::min(lo, t);
                hi = first ? t : std::max(hi, t);
                first = false;
            }
            if (all && !first) {
                lo -= range.value(QStringLiteral("start")).toDouble();
                hi += range.value(QStringLiteral("end")).toDouble();
                for (int k = 0; k < 3; ++k) {
                    axis[k] /= size;
                }
                return std::make_pair(Vec3{origin[0] + axis[0] * lo, origin[1] + axis[1] * lo, origin[2] + axis[2] * lo},
                                      Vec3{origin[0] + axis[0] * hi, origin[1] + axis[1] * hi, origin[2] + axis[2] * hi});
            }
        }
        const QJsonObject segment = datum.value(QStringLiteral("drawn")).toObject().value(QStringLiteral("segment")).toObject();
        if (segment.value(QStringLiteral("start")).toArray().size() == 3 && segment.value(QStringLiteral("end")).toArray().size() == 3) {
            return std::make_pair(read(segment.value(QStringLiteral("start")).toArray()), read(segment.value(QStringLiteral("end")).toArray()));   // an infinite line: the kernel's drawn part
        }
    } catch (const KernelError &) {
    }
    return std::nullopt;
}

void NgShell::line_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    ensure_geo_set(*doc);   // wireframe geometry lives in a Geometrical Set, not in a body

    // What a field holds: a vertex (with its place), a datum of the part (a point, an axis, a plane: the kernel's name for it), an edge or a face.
    struct Element {
        QString kind;     // "vertex", "datum", "edge", "face", "vector" (a direction of the global axes: the vector is in `at`)
        QString datum;    // for a datum: "point", "axis" or "plane"
        QString body;
        QString name;     // a vertex, edge or face name, or a datum's uid ("F5", "xy")
        QStringList ends; // of a straight edge: its start and end vertices
        Vec at{0, 0, 0};  // a vertex's or a point datum's place
        bool has_at = false;
        bool empty() const { return kind.isEmpty(); }
        bool is_point() const { return kind == QLatin1String("vertex") || (kind == QLatin1String("datum") && datum == QLatin1String("point")); }
    };
    // The fields: what each takes. A point, a direction (edge, flat face, axis or plane), a line (a straight edge or an axis), a curve (a line or a circle), a face.
    enum Field { P1, P2, PT, DIR, CURVE, APT, SURF, SPT, L1, L2, BPT, FieldCount };
    enum Takes { TakesPoint, TakesDirection, TakesLine, TakesCurve, TakesFace };
    struct FieldInfo {
        Takes takes;
        int page;
    };
    const std::array<FieldInfo, FieldCount> info{{{TakesPoint, 0}, {TakesPoint, 0}, {TakesPoint, 1}, {TakesDirection, 1}, {TakesCurve, 2}, {TakesPoint, 2},
                                                  {TakesFace, 4}, {TakesPoint, 4}, {TakesLine, 5}, {TakesLine, 5}, {TakesPoint, 5}}};
    struct State {
        std::array<Element, FieldCount> field;
        int active = 0;
        QSet<QString> seen;
        QString made;                   // the axis a preview made (or the one edited)
        QJsonObject old_meta;           // the edited line's dialog as it was, put back when the edit is taken back
        bool preview = false;
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto refresh_fields = std::make_shared<std::function<void()>>([] {});   // shows the elements in the fields (set below)

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("line_panel"));
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Line Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setMinimumWidth(380);
    auto *layout = new QVBoxLayout(dialog);
    auto *top = new QFormLayout;
    auto *type = new QComboBox(dialog);
    type->addItems({QCoreApplication::translate("cadcat", "Point-Point"), QCoreApplication::translate("cadcat", "Point-Direction"), QCoreApplication::translate("cadcat", "Angle/Normal to curve"),
                    QCoreApplication::translate("cadcat", "Tangent to curve"), QCoreApplication::translate("cadcat", "Normal to surface"), QCoreApplication::translate("cadcat", "Bisecting")});
    top->addRow(QCoreApplication::translate("cadcat", "Line type:"), type);
    layout->addLayout(top);
    auto *pages = new QStackedWidget(dialog);
    layout->addWidget(pages);

    const QString later = QCoreApplication::translate("cadcat", "Comes later");
    const QString infinite_only = QCoreApplication::translate("cadcat", "Comes later: the kernel's line is infinite, with no start, end or length");
    std::array<QLineEdit *, FieldCount> edits{};
    // A field to pick into: read-only, shows its element.
    const auto make_field = [dialog, &edits](Field which, const QString &placeholder) {
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(placeholder);
        edit->setProperty("active", false);
        edits[which] = edit;
        return edit;
    };
    // A field that has no function yet.
    const auto grey_field = [dialog, later](const QString &text) {
        auto *edit = new QLineEdit(text, dialog);
        edit->setReadOnly(true);
        edit->setEnabled(false);
        edit->setToolTip(later);
        edit->setProperty(kUnmadeProperty, true);
        return edit;
    };
    const auto grey_length = [dialog, infinite_only](double value) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setRange(0.0, 1.0e7);
        box->setDecimals(3);
        box->setSuffix(QStringLiteral(" mm"));
        box->setValue(value);
        box->setEnabled(false);
        box->setToolTip(infinite_only);
        box->setProperty(kUnmadeProperty, true);
        return box;
    };
    // The part of the form every type has: Start and End (how far the line runs beyond its points: 0 by default), Up-to 1 and 2, Length Type and
    // Mirrored extent. The kernel's line is infinite: the finite one is the app's, drawn between the ends (Length), Infinite as the kernel has it.
    // Up-to, the two half-infinite types and Mirrored extent come later.
    std::array<QDoubleSpinBox *, 6> start_box{}, end_box{};
    std::array<QRadioButton *, 6> length_radio{}, infinite_radio{};
    const auto extent_rows = [&](QFormLayout *form, QWidget *page, int index, bool functional) {
        const auto make_length = [&](double value) {
            auto *box = new QDoubleSpinBox(dialog);
            box->setRange(-1.0e7, 1.0e7);
            box->setDecimals(3);
            box->setSuffix(QStringLiteral(" mm"));
            box->setValue(value);
            box->setEnabled(functional);
            if (functional) {
                connect(box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
            } else {
                box->setToolTip(infinite_only);
                box->setProperty(kUnmadeProperty, true);
            }
            return box;
        };
        // a line between two points runs from one to the other (nothing beyond them by default); the others have a length of 20 mm, as the classic one
        const bool segment = index == 0;
        auto *start = make_length(0.0);
        auto *end = make_length(segment ? 0.0 : 20.0);
        if (functional) {
            start_box[index] = start;
            end_box[index] = end;
        }
        form->addRow(QCoreApplication::translate("cadcat", "Start:"), start);
        form->addRow(QCoreApplication::translate("cadcat", "Up-to 1:"), grey_field(QCoreApplication::translate("cadcat", "No selection")));
        form->addRow(QCoreApplication::translate("cadcat", "End:"), end);
        form->addRow(QCoreApplication::translate("cadcat", "Up-to 2:"), grey_field(QCoreApplication::translate("cadcat", "No selection")));
        auto *length_type = new QGroupBox(QCoreApplication::translate("cadcat", "Length Type"), page);
        auto *grid = new QFormLayout(length_type);
        auto *row1 = new QHBoxLayout;
        auto *row2 = new QHBoxLayout;
        const auto radio = [&](const QString &text, bool checked, bool works) {
            auto *button = new QRadioButton(text, length_type);
            button->setChecked(checked);
            button->setEnabled(functional && works);
            if (!(functional && works)) {
                button->setToolTip(infinite_only);
                button->setProperty(kUnmadeProperty, true);
            } else {
                connect(button, &QRadioButton::toggled, dialog, [state] { state->dirty = true; });
            }
            return button;
        };
        auto *length_button = radio(QCoreApplication::translate("cadcat", "Length"), true, true);
        auto *infinite_button = radio(QCoreApplication::translate("cadcat", "Infinite"), false, true);
        if (functional) {
            length_radio[index] = length_button;
            infinite_radio[index] = infinite_button;
        }
        row1->addWidget(length_button);
        row1->addWidget(radio(QCoreApplication::translate("cadcat", "Infinite Start Point"), false, false));
        row2->addWidget(infinite_button);
        row2->addWidget(radio(QCoreApplication::translate("cadcat", "Infinite End Point"), false, false));
        grid->addRow(row1);
        grid->addRow(row2);
        form->addRow(length_type);
        auto *mirrored = new QCheckBox(QCoreApplication::translate("cadcat", "Mirrored extent"), page);
        mirrored->setEnabled(false);
        mirrored->setToolTip(infinite_only);
        mirrored->setProperty(kUnmadeProperty, true);
        form->addRow(mirrored);
    };
    const auto grey_button = [dialog, later](const QString &text) {
        auto *button = new QPushButton(text, dialog);
        button->setEnabled(false);
        button->setToolTip(later);
        button->setProperty(kUnmadeProperty, true);
        return button;
    };
    // The buttons of a page that turn the line: Reverse Direction (stays pressed) and Next solution (the other of the two lines there are).
    std::array<QPushButton *, 6> reverse{}, next{};
    const auto turn_button = [dialog, state](const QString &text, const QString &tip) {
        auto *button = new QPushButton(text, dialog);
        button->setCheckable(true);
        button->setToolTip(tip);
        connect(button, &QPushButton::toggled, dialog, [state] { state->dirty = true; });
        return button;
    };

    // ---- Point-Point
    auto *page_pp = new QWidget(dialog);
    auto *form_pp = new QFormLayout(page_pp);
    form_pp->addRow(QCoreApplication::translate("cadcat", "Point 1:"), make_field(P1, QCoreApplication::translate("cadcat", "click here, then a point")));
    form_pp->addRow(QCoreApplication::translate("cadcat", "Point 2:"), make_field(P2, QCoreApplication::translate("cadcat", "click here, then a point")));
    form_pp->addRow(QCoreApplication::translate("cadcat", "Support:"), grey_field(QCoreApplication::translate("cadcat", "Default (None)")));
    extent_rows(form_pp, page_pp, 0, true);
    pages->addWidget(page_pp);

    // ---- Point-Direction
    auto *page_pd = new QWidget(dialog);
    auto *form_pd = new QFormLayout(page_pd);
    form_pd->addRow(QCoreApplication::translate("cadcat", "Point:"), make_field(PT, QCoreApplication::translate("cadcat", "click here, then a point")));
    form_pd->addRow(QCoreApplication::translate("cadcat", "Direction:"), make_field(DIR, QCoreApplication::translate("cadcat", "click here, then an edge, a face, an axis or a plane")));
    auto *axes_row = new QHBoxLayout;
    axes_row->addStretch();
    axes_row->addWidget(new QLabel(QCoreApplication::translate("cadcat", "or a global axis:"), page_pd));
    for (int k = 0; k < 3; ++k) {
        auto *axis_button = new QPushButton(QString(QLatin1Char("XYZ"[k])), page_pd);
        axis_button->setFixedWidth(34);
        axis_button->setToolTip(QCoreApplication::translate("cadcat", "The direction is the %1 axis of the part").arg(QLatin1Char("XYZ"[k])));
        connect(axis_button, &QPushButton::clicked, dialog, [state, k, refresh_fields] {
            Element axis;
            axis.kind = QStringLiteral("vector");
            axis.name = QCoreApplication::translate("cadcat", "%1 axis").arg(QLatin1Char("XYZ"[k]));
            axis.at = Vec{k == 0 ? 1.0 : 0.0, k == 1 ? 1.0 : 0.0, k == 2 ? 1.0 : 0.0};
            state->field[DIR] = axis;
            state->dirty = true;
            (*refresh_fields)();
        });
        axes_row->addWidget(axis_button);
    }
    form_pd->addRow(axes_row);
    form_pd->addRow(QCoreApplication::translate("cadcat", "Support:"), grey_field(QCoreApplication::translate("cadcat", "Default (None)")));
    extent_rows(form_pd, page_pd, 1, true);
    reverse[1] = turn_button(QCoreApplication::translate("cadcat", "Reverse Direction"), QCoreApplication::translate("cadcat", "Turns the line the other way"));
    form_pd->addRow(reverse[1]);
    pages->addWidget(page_pd);

    // ---- Angle/Normal to curve
    auto *page_an = new QWidget(dialog);
    auto *form_an = new QFormLayout(page_an);
    form_an->addRow(QCoreApplication::translate("cadcat", "Curve:"), make_field(CURVE, QCoreApplication::translate("cadcat", "click here, then a straight edge, an axis or a circle")));
    form_an->addRow(QCoreApplication::translate("cadcat", "Support:"), grey_field(QCoreApplication::translate("cadcat", "Default (Plane)")));
    form_an->addRow(QCoreApplication::translate("cadcat", "Point:"), make_field(APT, QCoreApplication::translate("cadcat", "click here, then a point")));
    auto *angle_box = new QDoubleSpinBox(page_an);
    angle_box->setRange(-360.0, 360.0);
    angle_box->setDecimals(3);
    angle_box->setSuffix(QStringLiteral(" deg"));
    angle_box->setValue(45.0);
    connect(angle_box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
    form_an->addRow(QCoreApplication::translate("cadcat", "Angle:"), angle_box);
    extent_rows(form_an, page_an, 2, true);
    form_an->addRow(new QCheckBox(QCoreApplication::translate("cadcat", "Geometry on support"), page_an));
    page_an->findChildren<QCheckBox *>().last()->setEnabled(false);
    page_an->findChildren<QCheckBox *>().last()->setProperty(kUnmadeProperty, true);
    auto *normal_button = new QPushButton(QCoreApplication::translate("cadcat", "Normal to Curve"), page_an);
    normal_button->setToolTip(QCoreApplication::translate("cadcat", "The angle becomes 90 degrees"));
    connect(normal_button, &QPushButton::clicked, dialog, [angle_box] { angle_box->setValue(90.0); });
    form_an->addRow(normal_button);
    reverse[2] = turn_button(QCoreApplication::translate("cadcat", "Reverse Direction"), QCoreApplication::translate("cadcat", "Turns the line the other way"));
    form_an->addRow(reverse[2]);
    next[2] = turn_button(QCoreApplication::translate("cadcat", "Next solution"), QCoreApplication::translate("cadcat", "The line turned by the angle the other way round the curve"));
    form_an->addRow(next[2]);
    form_an->addRow(new QCheckBox(QCoreApplication::translate("cadcat", "Repeat object after OK"), page_an));
    page_an->findChildren<QCheckBox *>().last()->setEnabled(false);
    page_an->findChildren<QCheckBox *>().last()->setProperty(kUnmadeProperty, true);
    pages->addWidget(page_an);

    // ---- Tangent to curve (comes later: the form as classic CAD has it, grey)
    auto *page_tc = new QWidget(dialog);
    auto *form_tc = new QFormLayout(page_tc);
    form_tc->addRow(QCoreApplication::translate("cadcat", "Curve:"), grey_field(QCoreApplication::translate("cadcat", "No selection")));
    form_tc->addRow(QCoreApplication::translate("cadcat", "Element 2:"), grey_field(QCoreApplication::translate("cadcat", "No selection")));
    form_tc->addRow(QCoreApplication::translate("cadcat", "Support:"), grey_field(QCoreApplication::translate("cadcat", "Default (None)")));
    auto *options = new QGroupBox(QCoreApplication::translate("cadcat", "Tangency options"), page_tc);
    auto *options_form = new QFormLayout(options);
    auto *tangent_kind = new QComboBox(options);
    tangent_kind->addItem(QCoreApplication::translate("cadcat", "Mono-Tangent"));
    options_form->addRow(QCoreApplication::translate("cadcat", "Type:"), tangent_kind);
    form_tc->addRow(options);
    extent_rows(form_tc, page_tc, 3, false);
    form_tc->addRow(grey_button(QCoreApplication::translate("cadcat", "Reverse Direction")));
    form_tc->addRow(grey_button(QCoreApplication::translate("cadcat", "Next solution")));
    page_tc->setEnabled(false);
    pages->addWidget(page_tc);

    // ---- Normal to surface
    auto *page_ns = new QWidget(dialog);
    auto *form_ns = new QFormLayout(page_ns);
    form_ns->addRow(QCoreApplication::translate("cadcat", "Surface:"), make_field(SURF, QCoreApplication::translate("cadcat", "click here, then a face")));
    form_ns->addRow(QCoreApplication::translate("cadcat", "Point:"), make_field(SPT, QCoreApplication::translate("cadcat", "click here, then a point")));
    extent_rows(form_ns, page_ns, 4, true);
    reverse[4] = turn_button(QCoreApplication::translate("cadcat", "Reverse Direction"), QCoreApplication::translate("cadcat", "Turns the line the other way"));
    form_ns->addRow(reverse[4]);
    form_ns->addRow(grey_button(QCoreApplication::translate("cadcat", "Next solution")));
    pages->addWidget(page_ns);

    // ---- Bisecting
    auto *page_bi = new QWidget(dialog);
    auto *form_bi = new QFormLayout(page_bi);
    form_bi->addRow(QCoreApplication::translate("cadcat", "Line 1:"), make_field(L1, QCoreApplication::translate("cadcat", "click here, then a straight edge or an axis")));
    form_bi->addRow(QCoreApplication::translate("cadcat", "Line 2:"), make_field(L2, QCoreApplication::translate("cadcat", "click here, then a straight edge or an axis")));
    form_bi->addRow(QCoreApplication::translate("cadcat", "Point:"), make_field(BPT, QCoreApplication::translate("cadcat", "Default (Intersection)")));
    form_bi->addRow(QCoreApplication::translate("cadcat", "Support:"), grey_field(QCoreApplication::translate("cadcat", "Default (None)")));
    extent_rows(form_bi, page_bi, 5, true);
    reverse[5] = turn_button(QCoreApplication::translate("cadcat", "Reverse Direction"), QCoreApplication::translate("cadcat", "Turns the line the other way"));
    form_bi->addRow(reverse[5]);
    next[5] = turn_button(QCoreApplication::translate("cadcat", "Next solution"), QCoreApplication::translate("cadcat", "The other bisector of the two lines"));
    form_bi->addRow(next[5]);
    pages->addWidget(page_bi);
    if (auto *list = qobject_cast<QListView *>(type->view())) {
        list->setRowHidden(3, true);   // Tangent to curve is not made yet; the rows stay: a line's page is its row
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
        if (element.kind == QLatin1String("vector")) {
            return element.name;
        }
        if (element.kind == QLatin1String("vertex")) {
            if (!element.name.isEmpty()) {
                return vertex_label(*doc, element.body, element.name);
            }
            return QCoreApplication::translate("cadcat", "Vertex (%1, %2, %3)").arg(element.at[0], 0, 'f', 2).arg(element.at[1], 0, 'f', 2).arg(element.at[2], 0, 'f', 2);
        }
        if (element.kind == QLatin1String("datum")) {
            if (element.name == QLatin1String("xy") || element.name == QLatin1String("yz") || element.name == QLatin1String("zx")) {
                return QCoreApplication::translate("cadcat", "%1 plane").arg(element.name);
            }
            try {
                const QString name = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(element.name)).object().value(QStringLiteral("name")).toString();
                return name.isEmpty() ? element.name : name;
            } catch (const KernelError &) {
                return element.name;
            }
        }
        return QStringLiteral("%1 %2").arg(element.kind == QLatin1String("edge") ? QCoreApplication::translate("cadcat", "Edge") : QCoreApplication::translate("cadcat", "Face"), element.name);
    };
    const auto show = [state, edits, describe] {
        for (int i = 0; i < FieldCount; ++i) {
            if (edits[i] != nullptr) {
                edits[i]->setText(describe(state->field[i]));
            }
        }
    };
    // The active field is drawn lit.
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
        edits[i]->installEventFilter(new ClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    const auto first_of_page = [info](int page) {
        for (int i = 0; i < FieldCount; ++i) {
            if (info[i].page == page) {
                return i;
            }
        }
        return 0;
    };
    set_active(0);
    connect(type, &QComboBox::currentIndexChanged, dialog, [state, set_active, first_of_page, ok, preview](int index) {
        const bool works = index != 3;
        ok->setEnabled(works);
        preview->setEnabled(works);
        if (works) {
            set_active(first_of_page(index));
        }
        state->dirty = true;
    });

    // Whether a field takes an element.
    const auto accepts = [info](int field, const Element &element) {
        switch (info[field].takes) {
        case TakesPoint:
            return element.is_point();
        case TakesDirection:
            return element.kind == QLatin1String("edge") || element.kind == QLatin1String("face") || element.kind == QLatin1String("vector")
                   || (element.kind == QLatin1String("datum") && element.datum != QLatin1String("point"));
        case TakesLine:
            return element.kind == QLatin1String("edge") || (element.kind == QLatin1String("datum") && element.datum == QLatin1String("axis"));
        case TakesCurve:
            return element.kind == QLatin1String("edge") || (element.kind == QLatin1String("datum") && element.datum == QLatin1String("axis"));
        case TakesFace:
            return element.kind == QLatin1String("face");
        }
        return false;
    };
    // Where an element goes: the active field of the page when it takes it, else the first empty one that does, else the last one that does.
    const auto place = [state, type, status, show, set_active, accepts, info](const Element &element) {
        const int page = type->currentIndex();
        if (page == 3) {
            return;
        }
        std::vector<int> candidates;
        for (int i = 0; i < FieldCount; ++i) {
            if (info[i].page == page && accepts(i, element)) {
                candidates.push_back(i);
            }
        }
        if (candidates.empty()) {
            status->setText(QCoreApplication::translate("cadcat", "That element does not fit this line type"));
            return;
        }
        int target = -1;
        if (std::find(candidates.begin(), candidates.end(), state->active) != candidates.end()) {
            target = state->active;
        }
        for (size_t i = 0; i < candidates.size() && target < 0; ++i) {
            if (state->field[candidates[i]].empty()) {
                target = candidates[i];
            }
        }
        if (target < 0) {
            target = candidates.back();
        }
        state->field[target] = element;
        state->dirty = true;
        status->clear();
        // the next field of the page that is still empty is next
        for (int i = 0; i < FieldCount; ++i) {
            if (info[i].page == page && i != BPT && state->field[i].empty()) {
                set_active(i);
                break;
            }
        }
        show();
    };
    // A datum of the part (a point, an axis, a plane) by its kernel name: clicked in the view or the tree.
    const auto take_datum = [query, place, status](const QString &uid) {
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
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
            return;
        }
        place(element);
    };

    // The faces, edges and vertices picked in the view: a click picks one element (no chain: a chain keeps to the kind of its first element, and the
    // fields take different kinds), which goes into the active field. Picks made before the command started are all taken.
    const auto take_picks = [viewer, place](bool all) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        const std::vector<std::array<double, 3>> places = viewer->picked_vertices();
        int named_vertices = 0;
        for (const NgViewer::PickedName &name : names) {
            named_vertices += name.kind == QLatin1String("vertex") ? 1 : 0;
        }
        int next_vertex = 0;
        for (size_t n = 0; n < names.size(); ++n) {
            const NgViewer::PickedName &name = names[n];
            const bool is_vertex = name.kind == QLatin1String("vertex");
            const int index = is_vertex ? next_vertex++ : -1;
            if (!all && n + 1 < names.size()) {
                continue;   // an older pick: taken when it was made
            }
            Element element;
            element.kind = name.kind;
            element.body = name.body;
            element.name = name.name;
            element.ends = name.ends;
            if (is_vertex) {
                if (named_vertices != static_cast<int>(places.size())) {
                    continue;   // a vertex without a name among them: the places cannot be matched to the names
                }
                element.at = places[index];
                element.has_at = true;
            }
            place(element);
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(false); });
    doc->plane_listener = [take_datum](const QString &plane) { take_datum(plane); };
    doc->construction_listener = [take_datum](const QString &uid) { take_datum(uid); };

    // A straight line of an element: a point on it and its direction (a straight edge, an axis); a circle: its centre and normal.
    struct Curve {
        Vec origin{0, 0, 0};
        Vec direction{0, 0, 0};   // a line's direction, a circle's normal
        bool circle = false;
    };
    const auto curve_of = [query](const Element &element) -> std::optional<Curve> {
        Curve result;
        if (element.kind == QLatin1String("datum")) {
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(element.name)).object();
            const QJsonArray o = datum.value(QStringLiteral("origin")).toArray(), d = datum.value(QStringLiteral("direction")).toArray();
            if (o.size() != 3 || d.size() != 3) {
                return std::nullopt;
            }
            result.origin = Vec{o.at(0).toDouble(), o.at(1).toDouble(), o.at(2).toDouble()};
            result.direction = unit(Vec{d.at(0).toDouble(), d.at(1).toDouble(), d.at(2).toDouble()});
            return result;
        }
        if (element.kind != QLatin1String("edge")) {
            return std::nullopt;
        }
        const QJsonValue answer = query(QStringLiteral(R"({"query":"edges","body":"%1","geometry":true,"limit":100000})").arg(element.body)).object().value(QStringLiteral("edges"));
        const QJsonArray edges = answer.isArray() ? answer.toArray() : query(QStringLiteral(R"({"query":"edges","body":"%1","geometry":true})").arg(element.body)).array();
        for (const QJsonValue &value : edges) {
            const QJsonObject edge = value.toObject();
            if (edge.value(QStringLiteral("name")).toString() != element.name) {
                continue;
            }
            const QString curve = edge.value(QStringLiteral("curve")).toString();
            const auto vec = [&edge](const char *key) {
                const QJsonArray a = edge.value(QLatin1String(key)).toArray();
                return Vec{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()};
            };
            if (curve == QLatin1String("line")) {
                result.origin = vec("start");
                result.direction = unit(vec("end") - vec("start"));
                return result;
            }
            if (curve == QLatin1String("circle")) {
                result.origin = vec("center");
                result.direction = unit(vec("normal"));
                result.circle = true;
                return result;
            }
        }
        return std::nullopt;
    };
    // What a direction element gives: the vector, and (a plane or a flat face) the reference that takes it as a normal.
    struct Direction {
        Vec vector{0, 0, 0};
        QJsonValue reference;   // a plane or a flat face: the kernel can take its normal; else null
    };
    const auto direction_of = [query, curve_of](const Element &element) -> std::optional<Direction> {
        Direction result;
        if (element.kind == QLatin1String("vector")) {
            result.vector = element.at;
            return result;
        }
        if (element.kind == QLatin1String("edge")) {
            const std::optional<Curve> line = curve_of(element);
            if (!line || line->circle) {
                return std::nullopt;
            }
            result.vector = line->direction;
            return result;
        }
        if (element.kind == QLatin1String("face")) {
            const QJsonArray faces = query(QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"limit":100000})").arg(element.body)).object()
                                         .value(QStringLiteral("faces")).toArray();
            for (const QJsonValue &value : faces) {
                const QJsonObject face = value.toObject();
                bool mine = false;
                for (const QJsonValue &name : face.value(QStringLiteral("names")).toArray()) {
                    mine = mine || name.toString() == element.name;
                }
                const QJsonArray normal = face.value(QStringLiteral("normal")).toArray();
                if (mine && face.value(QStringLiteral("surface")).toString() == QLatin1String("plane") && normal.size() == 3) {
                    result.vector = Vec{normal.at(0).toDouble(), normal.at(1).toDouble(), normal.at(2).toDouble()};
                    result.reference = QJsonObject{{QStringLiteral("body"), element.body}, {QStringLiteral("face"), element.name}};
                    return result;
                }
            }
            return std::nullopt;
        }
        if (element.kind == QLatin1String("datum")) {
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(element.name)).object();
            const QString kind = datum.value(QStringLiteral("type")).toString();
            const QJsonArray v = datum.value(kind == QLatin1String("plane") ? QStringLiteral("normal") : QStringLiteral("direction")).toArray();
            if (kind == QLatin1String("point") || v.size() != 3) {
                return std::nullopt;
            }
            result.vector = Vec{v.at(0).toDouble(), v.at(1).toDouble(), v.at(2).toDouble()};
            if (kind == QLatin1String("plane")) {
                result.reference = element.name;
            }
            return result;
        }
        return std::nullopt;
    };
    // A point as the kernel's reference: a named vertex or a datum, else a fixed point.
    const auto point_ref = [](const Element &element) -> QJsonValue {
        if (element.kind == QLatin1String("datum")) {
            return element.name;
        }
        if (!element.name.isEmpty()) {
            return QJsonObject{{QStringLiteral("body"), element.body}, {QStringLiteral("vertex"), element.name}};
        }
        return QJsonObject{{QStringLiteral("point"), QJsonArray{element.at[0], element.at[1], element.at[2]}}};
    };
    const auto fixed_axis = [](const Vec &origin, const Vec &direction) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("fixed")}, {QStringLiteral("origin"), QJsonArray{origin[0], origin[1], origin[2]}},
                           {QStringLiteral("direction"), QJsonArray{direction[0], direction[1], direction[2]}}};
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
        if (!edit_uid.isEmpty()) {
            if (state->old_meta.isEmpty()) {
                doc->line_meta.remove(edit_uid);
            } else {
                doc->line_meta.insert(edit_uid, state->old_meta);   // an edit taken back: the line as it was
            }
        } else {
            doc->line_meta.remove(state->made);
        }
        state->preview = false;
        if (edit_uid.isEmpty()) {
            state->made.clear();
        }
        refresh_document(*doc, false);
    };
    // What the edited feature is: it stays that (the kernel cannot turn one type into another).
    QString edited_type;
    if (!edit_uid.isEmpty()) {
        try {
            edited_type = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("type")).toString();
        } catch (const KernelError &) {
        }
    }
    const auto add_feature = [doc, edit_uid](const QJsonObject &def) -> QJsonObject {
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
    };
    const auto add_axis = [add_feature](const QJsonObject &definition) -> QJsonObject {
        return add_feature(QJsonObject{{QStringLiteral("type"), QStringLiteral("construction_axis")}, {QStringLiteral("definition"), definition}});
    };
    // An element as the line's design keeps it (so that the dialog opens again on it), and back.
    const auto element_json = [](const Element &e) {
        return QJsonObject{{QStringLiteral("kind"), e.kind}, {QStringLiteral("datum"), e.datum}, {QStringLiteral("body"), e.body}, {QStringLiteral("name"), e.name},
                           {QStringLiteral("ends"), QJsonArray::fromStringList(e.ends)}, {QStringLiteral("at"), QJsonArray{e.at[0], e.at[1], e.at[2]}}, {QStringLiteral("has_at"), e.has_at}};
    };
    const auto element_of = [](const QJsonObject &o) {
        Element e;
        e.kind = o.value(QStringLiteral("kind")).toString();
        e.datum = o.value(QStringLiteral("datum")).toString();
        e.body = o.value(QStringLiteral("body")).toString();
        e.name = o.value(QStringLiteral("name")).toString();
        for (const QJsonValue &end : o.value(QStringLiteral("ends")).toArray()) {
            e.ends << end.toString();
        }
        const QJsonArray a = o.value(QStringLiteral("at")).toArray();
        if (a.size() == 3) {
            e.at = Vec{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()};
        }
        e.has_at = o.value(QStringLiteral("has_at")).toBool(false);
        return e;
    };
    // The line as the dialog stands, made in the kernel: "" when it worked, else what to say.
    const auto apply = [this, doc, state, type, reverse, next, angle_box, point_ref, direction_of, curve_of, fixed_axis, add_axis, element_json, query, alive, take_back, start_box, end_box, length_radio, edit_uid, edited_type, add_feature]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        const int page = type->currentIndex();
        const bool turned = reverse[page] != nullptr && reverse[page]->isChecked();
        const bool other = next[page] != nullptr && next[page]->isChecked();
        const auto empty = [state](std::initializer_list<int> fields) {
            for (int f : fields) {
                if (state->field[f].empty()) {
                    return true;
                }
            }
            return false;
        };
        const auto place_of = [](const Element &element) -> std::optional<Vec> {
            if (element.is_point() && element.has_at) {
                return element.at;
            }
            return std::nullopt;
        };
        QJsonObject definition;
        Vec base1{0, 0, 0}, base2{0, 0, 0};   // the points the line runs between (a single point: both)
        QJsonArray range_refs;                // and the references that give them again whenever the part changes
        bool reverse_after = false;   // a definition the kernel has no turned form of: made, then made again turned
        QJsonObject of_line;          // the definition of a `line` (a line of a length), and whether it is flipped
        bool flip = false;
        switch (page) {
        case 0:
            if (empty({P1, P2})) {
                return QCoreApplication::translate("cadcat", "Pick the two points: click a field, then a vertex or a point of the part");
            }
            if (!state->field[P1].has_at || !state->field[P2].has_at) {
                return QCoreApplication::translate("cadcat", "The points must be vertices or points of the part");
            }
            base1 = state->field[P1].at;
            base2 = state->field[P2].at;
            range_refs = QJsonArray{point_ref(state->field[P1]), point_ref(state->field[P2])};
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("two_points")},
                                     {QStringLiteral("point1"), point_ref(state->field[turned ? P2 : P1])}, {QStringLiteral("point2"), point_ref(state->field[turned ? P1 : P2])}};
            of_line = definition;
            break;
        case 1: {
            if (empty({PT, DIR})) {
                return QCoreApplication::translate("cadcat", "Pick the point and the direction: click a field, then the element in the view");
            }
            const std::optional<Vec> at = place_of(state->field[PT]);
            const std::optional<Direction> wanted = direction_of(state->field[DIR]);
            if (!at) {
                return QCoreApplication::translate("cadcat", "The point must be a vertex or a point of the part");
            }
            if (!wanted) {
                return QCoreApplication::translate("cadcat", "The direction must be a straight edge, a flat face, an axis or a plane");
            }
            base1 = base2 = *at;
            range_refs = QJsonArray{point_ref(state->field[PT])};
            if (wanted->reference.isNull() || turned) {
                const Vec d = unit(wanted->vector) * (turned ? -1.0 : 1.0);
                if (length(d) < 0.5) {
                    return QCoreApplication::translate("cadcat", "The direction has no length");
                }
                definition = fixed_axis(*at, d);
            } else {
                definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("normal_to_face_at_point")}, {QStringLiteral("face"), wanted->reference},
                                         {QStringLiteral("point"), point_ref(state->field[PT])}};
            }
            // The `line` keeps the direction as it was picked and turns itself round.
            flip = turned;
            if (!wanted->reference.isNull()) {
                of_line = QJsonObject{{QStringLiteral("type"), QStringLiteral("normal_to_face_at_point")}, {QStringLiteral("face"), wanted->reference},
                                      {QStringLiteral("point"), point_ref(state->field[PT])}};
            } else {
                const Element &picked = state->field[DIR];
                QJsonValue direction;
                if (picked.kind == QLatin1String("edge")) {
                    direction = doc->document->edge_reference(picked.body, picked.name, picked.ends);
                } else if (picked.kind == QLatin1String("datum")) {
                    direction = picked.name;
                } else {
                    const Vec d = unit(wanted->vector);
                    direction = fixed_axis(Vec{0, 0, 0}, d);
                }
                QJsonObject reference = direction.toObject();
                reference.remove(QStringLiteral("type"));   // a fixed axis as a reference is only its origin and direction
                of_line = QJsonObject{{QStringLiteral("type"), QStringLiteral("point_direction")}, {QStringLiteral("point"), point_ref(state->field[PT])},
                                      {QStringLiteral("direction"), direction.isString() ? direction : QJsonValue(reference)}};
            }
            break;
        }
        case 2: {
            if (empty({CURVE, APT})) {
                return QCoreApplication::translate("cadcat", "Pick the curve and the point: click a field, then the element in the view");
            }
            const std::optional<Curve> curve = curve_of(state->field[CURVE]);
            const std::optional<Vec> at = place_of(state->field[APT]);
            if (!curve) {
                return QCoreApplication::translate("cadcat", "The curve must be a straight edge, an axis or a circle");
            }
            if (!at) {
                return QCoreApplication::translate("cadcat", "The point must be a vertex or a point of the part");
            }
            Vec tangent, normal;
            if (curve->circle) {
                normal = curve->direction;
                tangent = unit(cross(normal, *at - curve->origin));   // the circle's direction where the point lies on it
            } else {
                tangent = curve->direction;
                // the plane of the curve and the point; a point on the curve gives no plane: the one that holds the curve and the global Z (or X)
                normal = unit(cross(tangent, *at - curve->origin));
                if (length(normal) < 0.5) {
                    normal = unit(cross(tangent, std::abs(tangent[2]) < 0.9 ? Vec{0, 0, 1} : Vec{1, 0, 0}));
                }
            }
            if (length(tangent) < 0.5 || length(normal) < 0.5) {
                return QCoreApplication::translate("cadcat", "The point is on the axis of the circle: there is no direction of the curve there");
            }
            const double a = angle_box->value() * M_PI / 180.0 * (other ? -1.0 : 1.0);
            // the curve's direction turned by the angle about the normal of its plane (right-handed)
            Vec v = tangent * std::cos(a) + cross(normal, tangent) * std::sin(a) + normal * (dot(normal, tangent) * (1.0 - std::cos(a)));
            if (turned) {
                v = v * -1.0;
            }
            definition = fixed_axis(*at, unit(v));
            of_line = QJsonObject{{QStringLiteral("type"), QStringLiteral("point_direction")}, {QStringLiteral("point"), point_ref(state->field[APT])},
                                  {QStringLiteral("direction"), QJsonObject{{QStringLiteral("origin"), definition.value(QStringLiteral("origin"))},
                                                                            {QStringLiteral("direction"), definition.value(QStringLiteral("direction"))}}}};
            base1 = base2 = *at;
            range_refs = QJsonArray{point_ref(state->field[APT])};
            break;
        }
        case 4: {
            if (empty({SURF, SPT})) {
                return QCoreApplication::translate("cadcat", "Pick the surface and the point: click a field, then a face and a vertex");
            }
            const Element &face = state->field[SURF];
            definition = QJsonObject{{QStringLiteral("type"), QStringLiteral("perpendicular_at_point")},
                                     {QStringLiteral("face"), QJsonObject{{QStringLiteral("body"), face.body}, {QStringLiteral("face"), face.name}}},
                                     {QStringLiteral("point"), point_ref(state->field[SPT])}};
            reverse_after = turned;
            of_line = definition;
            flip = turned;
            if (!state->field[SPT].has_at) {
                return QCoreApplication::translate("cadcat", "The point must be a vertex or a point of the part");
            }
            base1 = base2 = state->field[SPT].at;
            range_refs = QJsonArray{point_ref(state->field[SPT])};
            break;
        }
        case 5: {
            if (empty({L1, L2})) {
                return QCoreApplication::translate("cadcat", "Pick the two lines: click a field, then a straight edge or an axis");
            }
            const std::optional<Curve> first = curve_of(state->field[L1]), second = curve_of(state->field[L2]);
            if (!first || !second || first->circle || second->circle) {
                return QCoreApplication::translate("cadcat", "The lines must be straight edges or axes");
            }
            const Vec u1 = first->direction, u2 = second->direction;
            // where the lines cross (the middle of their nearest approach when they are skew)
            const Vec w = first->origin - second->origin;
            const double b = dot(u1, u2), d = dot(u1, w), e = dot(u2, w);
            const double denominator = 1.0 - b * b;
            Vec at;
            if (denominator < 1e-12) {
                at = (first->origin + second->origin) * 0.5;   // parallel lines: the bisector runs between them
            } else {
                const double s = (b * e - d) / denominator, t = (e - b * d) / denominator;
                at = ((first->origin + u1 * s) + (second->origin + u2 * t)) * 0.5;
            }
            if (!state->field[BPT].empty()) {
                const std::optional<Vec> chosen = place_of(state->field[BPT]);
                if (!chosen) {
                    return QCoreApplication::translate("cadcat", "The point must be a vertex or a point of the part");
                }
                at = *chosen;
            }
            Vec v = other ? (u1 - u2) : (u1 + u2);
            if (length(v) < 1e-9) {
                v = other ? u1 : unit(cross(u1, std::abs(u1[2]) < 0.9 ? Vec{0, 0, 1} : Vec{1, 0, 0}));   // (anti)parallel lines
            }
            definition = fixed_axis(at, unit(v) * (turned ? -1.0 : 1.0));
            base1 = base2 = at;
            range_refs = QJsonArray{state->field[BPT].empty() ? QJsonValue(QJsonObject{{QStringLiteral("point"), QJsonArray{at[0], at[1], at[2]}}}) : point_ref(state->field[BPT])};
            of_line = QJsonObject{{QStringLiteral("type"), QStringLiteral("point_direction")}, {QStringLiteral("point"), range_refs.at(0)},
                                  {QStringLiteral("direction"), QJsonObject{{QStringLiteral("origin"), definition.value(QStringLiteral("origin"))},
                                                                            {QStringLiteral("direction"), definition.value(QStringLiteral("direction"))}}}};
            break;
        }
        default:
            return QCoreApplication::translate("cadcat", "This line type comes later");
        }
        const bool is_length = length_radio[page] != nullptr && length_radio[page]->isChecked();
        const bool as_line = is_length && (edit_uid.isEmpty() || edited_type == QLatin1String("line"));
        if (edited_type == QLatin1String("line") && !is_length) {
            return QCoreApplication::translate("cadcat", "A line of a length cannot be turned into an infinite one: make a new line");
        }
        if (as_line && length(base2 - base1) + start_box[page]->value() + end_box[page]->value() < 1e-6) {
            return QCoreApplication::translate("cadcat", "The line has no length: give Start or End a length, or choose Infinite");
        }
        take_back();
        try {
            const auto features = [doc] {
                return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object()
                    .value(QStringLiteral("features")).toArray().size();
            };
            const int before = features();
            QJsonObject result;
            if (as_line) {
                QJsonObject def{{QStringLiteral("type"), QStringLiteral("line")}, {QStringLiteral("definition"), of_line}};
                if (start_box[page]->value() != 0.0) {
                    def.insert(QStringLiteral("start"), start_box[page]->value());
                }
                if (end_box[page]->value() != 0.0) {
                    def.insert(QStringLiteral("end"), end_box[page]->value());
                }
                if (flip) {
                    def.insert(QStringLiteral("flip"), true);
                }
                result = add_feature(def);
            } else {
                result = add_axis(definition);
            }
            if (!as_line && result.value(QStringLiteral("error")).toString().isEmpty() && reverse_after) {
                // the surface's normal turned: made, read, made again as a fixed axis the other way
                const QString uid = result.value(QStringLiteral("uid")).toString();
                const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
                const QJsonArray o = datum.value(QStringLiteral("origin")).toArray(), d = datum.value(QStringLiteral("direction")).toArray();
                doc->document->command(R"({"cmd":"undo"})");
                result = add_axis(fixed_axis(Vec{o.at(0).toDouble(), o.at(1).toDouble(), o.at(2).toDouble()},
                                             Vec{-d.at(0).toDouble(), -d.at(1).toDouble(), -d.at(2).toDouble()}));
            }
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed line leaves nothing behind
                }
                refresh_document(*doc, false);
                return error;
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            // The line's design (so that a double click opens the dialog on it again), and, for a line of a length, the references its ends follow:
            // the range is worked out again at every refresh from where the points lie then.
            QJsonArray fields_json;
            for (int i = 0; i < FieldCount; ++i) {
                fields_json.append(element_json(state->field[i]));
            }
            QJsonObject meta{{QStringLiteral("page"), page}, {QStringLiteral("fields"), fields_json}, {QStringLiteral("angle"), angle_box->value()},
                             {QStringLiteral("turned"), turned}, {QStringLiteral("other"), other}, {QStringLiteral("start"), start_box[page]->value()},
                             {QStringLiteral("end"), end_box[page]->value()}, {QStringLiteral("length"), is_length}};
            if (is_length && !as_line) {
                const double span = length(base2 - base1) + start_box[page]->value() + end_box[page]->value();
                if (span < 1e-6) {
                    take_back();
                    return QCoreApplication::translate("cadcat", "The line has no length: give Start or End a length, or choose Infinite");
                }
                meta.insert(QStringLiteral("points"), range_refs);
            }
            doc->line_meta.insert(state->made, meta);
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
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the line as it would be") : error);
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, status, state, doc, alive, edit_uid] {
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
            if (edit_uid.isEmpty()) {
                add_to_active_set(*doc);
                hoist_construction(*doc, QString());
            }
            refresh_document(*doc, false);
            update_part_bar();
            into_last_step(*doc, [this, doc] { save_part_state(*doc); });   // the line's design is the app's: into the part's state, in the same step
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Line added") : QCoreApplication::translate("cadcat", "Line edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, doc, state, viewer, dialog, alive, take_back] {
        if (alive()) {
            doc->plane_listener = nullptr;
            doc->construction_listener = nullptr;
            viewer->set_chain_picking(false);
            QObject::disconnect(viewer, nullptr, dialog, nullptr);
            viewer->drop_picks();
            if (!state->committed) {
                take_back();   // Cancel or the window's close: what Preview made goes
            }
        }
    });

    if (!edit_uid.isEmpty()) {
        // An existing line: the dialog opens on its design (the elements are asked where they lie now).
        const QJsonObject meta = doc->line_meta.value(edit_uid).toObject();
        if (!meta.contains(QStringLiteral("page"))) {
            hint_->setText(QCoreApplication::translate("cadcat", "This line was not made with the Line command: it cannot be edited here"));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
        state->old_meta = meta;
        state->made = edit_uid;
        const int page = meta.value(QStringLiteral("page")).toInt();
        type->setCurrentIndex(page);
        const QJsonArray fields_json = meta.value(QStringLiteral("fields")).toArray();
        for (int i = 0; i < FieldCount && i < fields_json.size(); ++i) {
            Element e = element_of(fields_json.at(i).toObject());
            if (e.kind == QLatin1String("vertex") && !e.name.isEmpty()) {
                if (const auto at = point_of_reference(*doc->document, QJsonObject{{QStringLiteral("body"), e.body}, {QStringLiteral("vertex"), e.name}})) {
                    e.at = *at;
                }
            } else if (e.kind == QLatin1String("datum") && e.datum == QLatin1String("point")) {
                if (const auto at = point_of_reference(*doc->document, e.name)) {
                    e.at = *at;
                }
            }
            state->field[i] = e;
        }
        angle_box->setValue(meta.value(QStringLiteral("angle")).toDouble(45.0));
        if (reverse[page] != nullptr) {
            reverse[page]->setChecked(meta.value(QStringLiteral("turned")).toBool());
        }
        if (next[page] != nullptr) {
            next[page]->setChecked(meta.value(QStringLiteral("other")).toBool());
        }
        if (start_box[page] != nullptr) {
            start_box[page]->setValue(meta.value(QStringLiteral("start")).toDouble());
            end_box[page]->setValue(meta.value(QStringLiteral("end")).toDouble());
            (meta.value(QStringLiteral("length")).toBool() ? length_radio[page] : infinite_radio[page])->setChecked(true);
        }
        if (edited_type == QLatin1String("line") && start_box[page] != nullptr) {
            // The lengths as the feature has them now (its parameters may have been changed since).
            try {
                const QJsonObject def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
                const QJsonArray parameters = query(QStringLiteral(R"({"query":"parameters"})")).array();
                const auto value_of = [&](const char *key) {
                    const QString name = def.value(QLatin1String(key)).toString();
                    for (const QJsonValue &p : parameters) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == name) {
                            return p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                    return 0.0;
                };
                start_box[page]->setValue(value_of("start"));
                end_box[page]->setValue(value_of("end"));
            } catch (const KernelError &) {
            }
        }
        show();
        set_active(first_of_page(page));
        state->dirty = true;
    }
    viewer->set_chain_picking(false);
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
    }
    fit_panel(dialog);
    dock_form(dialog);
}

} // namespace cadcat
