// SPDX-License-Identifier: MIT
//
// The classic Plane Definition (Wireframe), the plane types laid out as classic CAD has them. Offset from plane, Parallel through point,
// Angle/Normal to plane, Through planar curve and Normal to curve work; Through three points, Through two lines, Through point
// and line and Tangent to surface stand grey for later. The elements are picked in the view or the tree while the dialog stays
// open; a click in a field makes it the active one. Each field keeps the kernel's own reference to its element, so the plane
// follows the part and the dialog opens on it again.
//   Offset from plane:       `offset`
//   Parallel through point:  `offset_through_point`
//   Angle/Normal to plane:   `angle` (the rotation axis is a straight edge, a line, an axis or a sketch line)
//   Through planar curve:    `through_curve`
//   Normal to curve:         `normal_at_point`; with no point `along_path` at the middle of the curve

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgNames.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace cadcat {

namespace {

constexpr double kDegree = 3.14159265358979323846 / 180.0;

// A click in a field makes it the active one (the click itself still reaches the field).
class PlaneClickFilter : public QObject {
public:
    PlaneClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

// The plane types in the classic order.
enum PlaneType { Offset, Parallel, Angle, ThreePoints, TwoLines, PointAndLine, PlanarCurve, NormalToCurve, Tangent, TypeCount };

bool plane_type_works(int type) {
    return type == Offset || type == Parallel || type == Angle || type == PlanarCurve || type == NormalToCurve || type == ThreePoints;
}

// A picked element as the kernel can take it: `reference` where a plane, line or point is wanted, `path` where a curve is
// measured along, `support` for the plane a curve lies in (a sketch of several curves differs there).
struct Element {
    QJsonValue reference;
    QJsonValue path;
    QJsonValue support;
    QString label;
    bool point = false;
    bool plane = false;
    bool line = false;
    bool curve = false;
    int end = -1;           // an end of the Normal to curve's curve: 0 its start, 1 its end (no reference: `along_path`)
    bool empty() const { return label.isEmpty(); }
};

enum Field { OffsetPlane, ParallelPlane, ParallelPoint, AngleAxis, AnglePlane, SupportCurve, NormalCurve, NormalPoint, Point1, Point2, Point3, FieldCount };
enum Takes { TakesPlane, TakesPoint, TakesLine, TakesCurve };

struct FieldInfo {
    Takes takes;
    int type;
};
constexpr std::array<FieldInfo, FieldCount> kFields{{{TakesPlane, Offset},
                                                     {TakesPlane, Parallel},
                                                     {TakesPoint, Parallel},
                                                     {TakesLine, Angle},
                                                     {TakesPlane, Angle},
                                                     {TakesCurve, PlanarCurve},
                                                     {TakesCurve, NormalToCurve},
                                                     {TakesPoint, NormalToCurve},
                                                     {TakesPoint, ThreePoints},
                                                     {TakesPoint, ThreePoints},
                                                     {TakesPoint, ThreePoints}}};

bool field_takes(int field, const Element &element) {
    switch (kFields[field].takes) {
    case TakesPlane:
        return element.plane;
    case TakesPoint:
        return element.point;
    case TakesLine:
        return element.line;
    case TakesCurve:
        return element.curve;
    }
    return false;
}

} // namespace

void NgShell::plane_dialog(const QString &edit_uid, int initial_type) {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->document->is_product()) {
        return;
    }
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    close_extrude();
    close_form();
    if (edit_uid.isEmpty()) {
        ensure_geo_set(*doc);
    }
    NgViewer *viewer = doc->viewer;

    struct State {
        std::array<Element, FieldCount> field;
        int active = OffsetPlane;
        QSet<QString> seen;
        QJsonObject kept;        // the edited plane's definition: values left as they were stay the parameters they are
        QJsonObject kept_def;    // and what else its feature holds (flip, links)
        double shown_offset = 0;
        double shown_angle = 0;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto feature_of = [query](const QString &uid) {
        return query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object();
    };

    // ---- Elements
    const auto datum_element = [query, feature_of](const QString &uid) -> Element {
        Element element;
        const QString id = uid == QLatin1String("zx") ? QStringLiteral("xz") : uid;
        try {
            if (id.startsWith(QLatin1Char('F')) && !id.contains(QLatin1Char(':'))) {
                const QJsonObject feature = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(id)).object();
                if (is_feature_curve(feature.value(QStringLiteral("type")).toString())) {
                    // A curve and no datum.
                    element.label = feature.value(QStringLiteral("name")).toString(id);
                    element.curve = true;
                    element.path = element.support = QJsonObject{{QStringLiteral("feature"), id}};
                    return element;
                }
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(id)).object();
            const QString kind = datum.value(QStringLiteral("type")).toString();
            element.reference = id;
            element.plane = kind == QLatin1String("plane");
            element.point = kind == QLatin1String("point");
            element.line = kind == QLatin1String("axis");
            if (id == QLatin1String("xy") || id == QLatin1String("yz") || id == QLatin1String("xz")) {
                element.label = QCoreApplication::translate("cadcat", "%1 plane").arg(id == QLatin1String("xz") ? QStringLiteral("zx") : id);
                return element;
            }
            element.label = datum.value(QStringLiteral("name")).toString(id);
            if (id.contains(QLatin1Char(':'))) {
                return element;   // an end of a line
            }
            const QJsonObject feature = feature_of(id);
            if (feature.value(QStringLiteral("type")).toString() == QLatin1String("line")) {
                element.curve = true;
                element.path = element.support = QJsonObject{{QStringLiteral("feature"), id}};
            }
        } catch (const KernelError &) {
            return Element();
        }
        return element;
    };
    // A sketch as a curve: its drawn curves (not its points, texts and construction curves).
    const auto sketch_element = [query, feature_of](const QString &uid) -> Element {
        Element element;
        try {
            QStringList curves;
            QString curved, only_type;
            const QJsonObject sketch = query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid)).object();
            for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
                const QJsonObject entity = value.toObject();
                const QString type = entity.value(QStringLiteral("type")).toString();
                if (type == QLatin1String("point") || type == QLatin1String("text") || entity.value(QStringLiteral("construction")).toBool(false)) {
                    continue;
                }
                curves << entity.value(QStringLiteral("id")).toString();
                only_type = type;
                if (type != QLatin1String("line") && curved.isEmpty()) {
                    curved = curves.last();
                }
            }
            if (curves.isEmpty()) {
                return element;
            }
            element.label = feature_of(uid).value(QStringLiteral("name")).toString(uid);
            element.curve = true;
            const auto one = [&uid](const QString &curve) { return QJsonObject{{QStringLiteral("sketch"), uid}, {QStringLiteral("curve"), curve}}; };
            if (curves.size() == 1) {
                element.path = element.support = one(curves.first());
                if (only_type == QLatin1String("line")) {
                    element.line = true;
                    element.reference = one(curves.first());
                }
            } else {
                element.path = QJsonObject{{QStringLiteral("sketch"), uid}, {QStringLiteral("curves"), QJsonArray::fromStringList(curves)}};
                element.support = curved.isEmpty() ? element.path : QJsonValue(one(curved));   // a curved one gives the sketch's plane
            }
        } catch (const KernelError &) {
            return Element();
        }
        return element;
    };
    const auto body_element = [](const QString &kind, const QString &body, const QString &name, bool planar, const QStringList &ends = QStringList()) -> Element {
        Element element;
        element.reference = QJsonObject{{QStringLiteral("body"), body}, {kind, name}};
        if (kind == QLatin1String("vertex")) {
            element.point = true;
            element.label = QCoreApplication::translate("cadcat", "Vertex %1").arg(short_name(name));
        } else if (kind == QLatin1String("edge")) {
            element.line = element.curve = true;   // whether it is straight (or has a plane) the kernel says
            element.path = element.support = QJsonObject{{QStringLiteral("body"), body}, {QStringLiteral("edges"), QJsonArray{name}}};
            if (ends.size() == 2) {
                // A straight edge keeps its two end points (each as the faces that meet there): the plane or point on it
                // outlives the edge when a feature before it takes the edge away.
                QJsonObject with = element.path.toObject();
                with.insert(QStringLiteral("ends"), QJsonArray::fromStringList(ends));
                element.path = element.support = with;
            }
            element.label = QCoreApplication::translate("cadcat", "Edge %1").arg(short_name(name));
        } else if (kind == QLatin1String("face")) {
            element.plane = planar;
            element.label = QCoreApplication::translate("cadcat", "Face %1").arg(name);
        }
        return element;
    };
    // A reference or a path a plane holds, back as an element.
    const auto element_of = [datum_element, sketch_element, body_element, feature_of](const QJsonValue &value) -> Element {
        if (value.isString()) {
            return datum_element(value.toString());
        }
        const QJsonObject object = value.toObject();
        const QString body = object.value(QStringLiteral("body")).toString();
        for (const char *kind : {"face", "edge", "vertex"}) {
            if (object.contains(QLatin1String(kind))) {
                Element element = body_element(QLatin1String(kind), body, object.value(QLatin1String(kind)).toString(), true);
                element.reference = value;   // as stored: an edge's end vertices and round hint stay
                return element;
            }
        }
        if (object.contains(QStringLiteral("edges"))) {
            Element element = body_element(QStringLiteral("edge"), body, object.value(QStringLiteral("edges")).toArray().at(0).toString(), false);
            element.path = element.support = value;
            return element;
        }
        if (object.contains(QStringLiteral("feature"))) {
            return datum_element(object.value(QStringLiteral("feature")).toString());
        }
        Element element;
        if (object.contains(QStringLiteral("sketch")) && !object.contains(QStringLiteral("point"))) {
            element = sketch_element(object.value(QStringLiteral("sketch")).toString());
            element.line = true;
            element.curve = true;
        } else {
            // A sketch point, a fixed point ... : kept as it is.
            element.point = element.line = element.plane = element.curve = true;
            element.label = QCoreApplication::translate("cadcat", "(as defined)");
        }
        element.reference = element.path = element.support = value;
        return element;
    };

    // ---- The dialog
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Plane Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setMinimumWidth(300);
    auto *layout = new QVBoxLayout(dialog);
    auto *top = new QFormLayout;
    auto *type = new QComboBox(dialog);
    type->addItems({QCoreApplication::translate("cadcat", "Offset from plane"), QCoreApplication::translate("cadcat", "Parallel through point"), QCoreApplication::translate("cadcat", "Angle/Normal to plane"),
                    QCoreApplication::translate("cadcat", "Through three points"), QCoreApplication::translate("cadcat", "Through two lines"), QCoreApplication::translate("cadcat", "Through point and line"),
                    QCoreApplication::translate("cadcat", "Through planar curve"), QCoreApplication::translate("cadcat", "Normal to curve"), QCoreApplication::translate("cadcat", "Tangent to surface")});
    top->addRow(QCoreApplication::translate("cadcat", "Plane type:"), type);
    // What is not made yet is not offered.
    if (auto *list = qobject_cast<QListView *>(type->view())) {
        for (const int row : {TwoLines, PointAndLine, Tangent}) {
            list->setRowHidden(row, true);
        }
    }
    layout->addLayout(top);
    auto *pages = new QStackedWidget(dialog);
    layout->addWidget(pages);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);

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
        return edit;
    };
    const auto grey_check = [dialog, later](const QString &text) {
        auto *box = new QCheckBox(text, dialog);
        box->setEnabled(false);
        box->setToolTip(later);
        box->hide();
        return box;
    };
    const auto changed = [state] { state->dirty = true; };
    const QString none = QCoreApplication::translate("cadcat", "No selection");

    std::array<QFormLayout *, TypeCount> forms{};
    for (int i = 0; i < TypeCount; ++i) {
        auto *page = new QWidget(dialog);
        forms[i] = new QFormLayout(page);
        forms[i]->setContentsMargins(0, 0, 0, 0);
        pages->addWidget(page);
    }

    // Offset from plane
    forms[Offset]->addRow(QCoreApplication::translate("cadcat", "Reference:"), make_field(OffsetPlane, none));
    auto *offset = new QDoubleSpinBox(dialog);
    offset->setRange(-1.0e7, 1.0e7);
    offset->setDecimals(3);
    offset->setSuffix(QStringLiteral(" mm"));
    offset->setValue(20.0);
    forms[Offset]->addRow(QCoreApplication::translate("cadcat", "Offset:"), offset);
    auto *reverse = new QPushButton(QCoreApplication::translate("cadcat", "Reverse Direction"), dialog);
    reverse->setAutoDefault(false);
    forms[Offset]->addRow(reverse);
    forms[Offset]->addRow(grey_check(QCoreApplication::translate("cadcat", "Repeat object after OK")));
    connect(offset, &QDoubleSpinBox::valueChanged, dialog, changed);
    connect(reverse, &QPushButton::clicked, dialog, [offset] { offset->setValue(-offset->value()); });

    // Through three points: a body's vertex is kept as the three faces that meet there, so the plane outlives the corner
    forms[ThreePoints]->addRow(QCoreApplication::translate("cadcat", "Point 1:"), make_field(Point1, none));
    forms[ThreePoints]->addRow(QCoreApplication::translate("cadcat", "Point 2:"), make_field(Point2, none));
    forms[ThreePoints]->addRow(QCoreApplication::translate("cadcat", "Point 3:"), make_field(Point3, none));

    // Parallel through point
    forms[Parallel]->addRow(QCoreApplication::translate("cadcat", "Reference:"), make_field(ParallelPlane, none));
    forms[Parallel]->addRow(QCoreApplication::translate("cadcat", "Point:"), make_field(ParallelPoint, none));

    // Angle/Normal to plane
    forms[Angle]->addRow(QCoreApplication::translate("cadcat", "Rotation axis:"), make_field(AngleAxis, none));
    forms[Angle]->addRow(QCoreApplication::translate("cadcat", "Reference:"), make_field(AnglePlane, none));
    auto *angle = new QDoubleSpinBox(dialog);
    angle->setRange(-360.0, 360.0);
    angle->setDecimals(3);
    angle->setSuffix(QStringLiteral(" deg"));
    forms[Angle]->addRow(QCoreApplication::translate("cadcat", "Angle:"), angle);
    auto *normal = new QPushButton(QCoreApplication::translate("cadcat", "Normal to plane"), dialog);
    normal->setAutoDefault(false);
    forms[Angle]->addRow(normal);
    forms[Angle]->addRow(grey_check(QCoreApplication::translate("cadcat", "Project rotation axis on reference plane")));
    forms[Angle]->addRow(grey_check(QCoreApplication::translate("cadcat", "Repeat object after OK")));
    connect(angle, &QDoubleSpinBox::valueChanged, dialog, changed);
    connect(normal, &QPushButton::clicked, dialog, [angle] { angle->setValue(90.0); });

    // The types that come later, laid out as they will be
    forms[TwoLines]->addRow(QCoreApplication::translate("cadcat", "Line 1:"), grey_field(none));
    forms[TwoLines]->addRow(QCoreApplication::translate("cadcat", "Line 2:"), grey_field(none));
    forms[TwoLines]->addRow(grey_check(QCoreApplication::translate("cadcat", "Forbid non coplanar lines")));
    forms[PointAndLine]->addRow(QCoreApplication::translate("cadcat", "Point:"), grey_field(none));
    forms[PointAndLine]->addRow(QCoreApplication::translate("cadcat", "Line:"), grey_field(none));
    forms[Tangent]->addRow(QCoreApplication::translate("cadcat", "Surface:"), grey_field(none));
    forms[Tangent]->addRow(QCoreApplication::translate("cadcat", "Point:"), grey_field(none));

    // Through planar curve
    forms[PlanarCurve]->addRow(QCoreApplication::translate("cadcat", "Curve:"), make_field(SupportCurve, none));

    // Normal to curve
    forms[NormalToCurve]->addRow(QCoreApplication::translate("cadcat", "Curve:"), make_field(NormalCurve, none));
    auto *point_row = new QHBoxLayout;
    point_row->addWidget(make_field(NormalPoint, QCoreApplication::translate("cadcat", "Default (Middle)")));
    auto *middle = new QToolButton(dialog);
    middle->setText(QStringLiteral("×"));
    middle->setToolTip(QCoreApplication::translate("cadcat", "Back to the middle of the curve"));
    point_row->addWidget(middle);
    forms[NormalToCurve]->addRow(QCoreApplication::translate("cadcat", "Point:"), point_row);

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

    // ---- Fields
    const auto show = [state, edits] {
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setText(state->field[i].label);
        }
    };
    const auto set_active = [state, edits](int which) {
        state->active = which;
        for (int i = 0; i < FieldCount; ++i) {
            edits[i]->setProperty("active", i == which);
            edits[i]->style()->unpolish(edits[i]);
            edits[i]->style()->polish(edits[i]);
        }
    };
    for (int i = 0; i < FieldCount; ++i) {
        edits[i]->installEventFilter(new PlaneClickFilter(dialog, [set_active, i] { set_active(i); }));
    }
    const auto first_of = [](int plane_type) {
        for (int i = 0; i < FieldCount; ++i) {
            if (kFields[i].type == plane_type) {
                return i;
            }
        }
        return -1;
    };
    // The stack is as high as the shown page.
    const auto adapt = [state, pages, dialog, set_active, first_of, ok, preview, status](int index) {
        for (int i = 0; i < pages->count(); ++i) {
            pages->widget(i)->setSizePolicy(QSizePolicy::Preferred, i == index ? QSizePolicy::Preferred : QSizePolicy::Ignored);
        }
        pages->setCurrentIndex(index);
        pages->updateGeometry();
        QTimer::singleShot(0, dialog, [dialog] { dialog->adjustSize(); });
        ok->setEnabled(plane_type_works(index));
        preview->setEnabled(plane_type_works(index));
        status->setStyleSheet(QString());
        status->setText(plane_type_works(index) ? QString() : QCoreApplication::translate("cadcat", "This plane type comes later"));
        set_active(first_of(index));
        state->dirty = true;
    };
    connect(type, &QComboBox::currentIndexChanged, dialog, adapt);
    connect(middle, &QToolButton::clicked, dialog, [state, show] {
        state->field[NormalPoint] = Element();
        if (state->kept.value(QStringLiteral("type")).toString() == QLatin1String("along_path")) {
            state->kept = QJsonObject();
        }
        state->dirty = true;
        show();
    });

    // Normal to curve: the two ends of the curve as dots to click (a line's end is no element of its own).
    const auto curve_ends = [query, state]() -> std::vector<std::array<double, 3>> {
        const QJsonObject path = state->field[NormalCurve].path.toObject();
        std::vector<std::array<double, 3>> ends;
        try {
            // (a line of the wireframe has its ends in the view already)
            if (path.contains(QStringLiteral("sketch")) && path.contains(QStringLiteral("curve"))) {
                const QJsonObject sketch = query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(path.value(QStringLiteral("sketch")).toString())).object();
                const QJsonObject frame = sketch.value(QStringLiteral("frame")).toObject();
                const QJsonArray o = frame.value(QStringLiteral("origin")).toArray(), x = frame.value(QStringLiteral("x_axis")).toArray(),
                                 y = frame.value(QStringLiteral("y_axis")).toArray();
                const auto in_space = [&](double u, double v) {
                    std::array<double, 3> at{};
                    for (int k = 0; k < 3; ++k) {
                        at[k] = o.at(k).toDouble() + u * x.at(k).toDouble() + v * y.at(k).toDouble();
                    }
                    return at;
                };
                for (const QJsonValue &value : sketch.value(QStringLiteral("entities")).toArray()) {
                    const QJsonObject entity = value.toObject();
                    if (entity.value(QStringLiteral("id")) != path.value(QStringLiteral("curve"))) {
                        continue;
                    }
                    const QString type = entity.value(QStringLiteral("type")).toString();
                    const QJsonObject geometry = entity.value(QStringLiteral("geometry")).toObject();
                    if (type == QLatin1String("line") || type == QLatin1String("arc")) {
                        for (const char *key : {"start", "end"}) {
                            const QJsonArray at = geometry.value(QLatin1String(key)).toArray();
                            if (at.size() == 2) {
                                ends.push_back(in_space(at.at(0).toDouble(), at.at(1).toDouble()));
                            }
                        }
                    }
                }
            }
        } catch (const KernelError &) {
        }
        return ends.size() == 2 ? ends : std::vector<std::array<double, 3>>();   // (an edge's ends are its vertices, picked as such)
    };
    const auto mark_ends = [viewer, type, state, curve_ends] {
        viewer->set_end_marks(type->currentIndex() == NormalToCurve && !state->field[NormalCurve].empty() ? curve_ends()
                                                                                                          : std::vector<std::array<double, 3>>());
    };
    connect(type, &QComboBox::currentIndexChanged, dialog, mark_ends);   // the dots belong to Normal to curve only
    const auto end_element = [state](int end) {
        Element element;
        element.point = true;
        element.end = end;
        element.label = QCoreApplication::translate("cadcat", "%1 of %2").arg(end == 0 ? QCoreApplication::translate("cadcat", "Start") : QCoreApplication::translate("cadcat", "End"), state->field[NormalCurve].label);
        return element;
    };
    connect(viewer, &NgViewer::end_mark_picked, dialog, [state, show, end_element](int end) {
        if (state->field[NormalCurve].empty()) {
            return;
        }
        state->field[NormalPoint] = end_element(end);
        state->dirty = true;
        show();
    });

    // Where an element goes: the active field when it takes it, else the first empty one of the type that does, else the last.
    const auto place = [state, type, status, show, set_active, mark_ends](const Element &element) {
        if (element.empty()) {
            return;
        }
        const int page = type->currentIndex();
        std::vector<int> candidates;
        for (int i = 0; i < FieldCount; ++i) {
            if (kFields[i].type != page || !field_takes(i, element)) {
                continue;
            }
            if (state->field[i].label == element.label) {
                return;   // held already (a click told twice)
            }
            candidates.push_back(i);
        }
        if (candidates.empty()) {
            status->setStyleSheet(QString());
            status->setText(plane_type_works(page) ? QCoreApplication::translate("cadcat", "That element does not fit this plane type")
                                                   : QCoreApplication::translate("cadcat", "This plane type comes later"));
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
        if (target == NormalCurve && state->field[NormalPoint].end >= 0) {
            state->field[NormalPoint] = Element();   // an end of the curve that was there before
        }
        state->field[target] = element;
        state->dirty = true;
        status->clear();
        mark_ends();
        for (int i = 0; i < FieldCount; ++i) {
            if (kFields[i].type == page && i != NormalPoint && state->field[i].empty()) {
                set_active(i);
                break;
            }
        }
        if (target == NormalCurve) {
            set_active(NormalPoint);
        }
        show();
    };
    const auto take_datum = [datum_element, place](const QString &uid) { place(datum_element(uid)); };
    const auto take_picks = [viewer, doc, body_element, place](bool all) {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        for (size_t n = 0; n < names.size(); ++n) {
            if (all || n + 1 == names.size()) {
                Element element = body_element(names[n].kind, names[n].body, names[n].name, names[n].planar, names[n].ends);
                if (names[n].kind == QLatin1String("edge")) {
                    // A round edge keeps where it started and how far it ran: the path survives the edge.
                    const QJsonObject hint = doc->document->round_hint(names[n].body, names[n].name);
                    if (!hint.isEmpty()) {
                        QJsonObject with = element.path.toObject();
                        with.insert(QStringLiteral("round"), hint);
                        element.path = element.support = with;
                    }
                    // The edge as a line or an axis (Angle, Parallel ...) keeps the same, for when it is gone.
                    QJsonObject reference = element.reference.toObject();
                    if (names[n].ends.size() == 2) {
                        reference.insert(QStringLiteral("ends"), QJsonArray::fromStringList(names[n].ends));
                    }
                    if (!hint.isEmpty()) {
                        reference.insert(QStringLiteral("round"), hint);
                    }
                    element.reference = reference;
                }
                place(element);
            }
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(false); });
    doc->plane_listener = take_datum;
    doc->construction_listener = take_datum;
    doc->sketch_listener = [sketch_element, place](const QString &uid) { place(sketch_element(uid)); };

    // ---- The plane as the dialog stands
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
        refresh_document(*doc, false);
    };
    // "" when it worked, else what to say.
    const auto apply = [this, doc, state, type, offset, angle, alive, take_back, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        const auto &field = state->field;
        const QJsonObject &kept = state->kept;
        // A value left as it was stays the parameter it is.
        const auto value = [&kept](const char *key, double now, double shown, double unit) -> QJsonValue {
            const QJsonValue old = kept.value(QLatin1String(key));
            if (!old.isUndefined() && std::abs(now - shown) < 1e-9) {
                return old;
            }
            return now * unit;
        };
        QJsonObject definition;
        switch (type->currentIndex()) {
        case Offset:
            if (field[OffsetPlane].empty()) {
                return QCoreApplication::translate("cadcat", "Pick the reference: a plane or a flat face");
            }
            if (std::abs(offset->value()) < 1e-9) {
                return QCoreApplication::translate("cadcat", "The offset is zero");
            }
            definition = {{QStringLiteral("type"), QStringLiteral("offset")}, {QStringLiteral("plane"), field[OffsetPlane].reference},
                          {QStringLiteral("distance"), value("distance", offset->value(), state->shown_offset, 1.0)}};
            break;
        case Parallel:
            if (field[ParallelPlane].empty() || field[ParallelPoint].empty()) {
                return QCoreApplication::translate("cadcat", "Pick the reference (a plane or a flat face) and the point");
            }
            definition = {{QStringLiteral("type"), QStringLiteral("offset_through_point")}, {QStringLiteral("plane"), field[ParallelPlane].reference},
                          {QStringLiteral("point"), field[ParallelPoint].reference}};
            break;
        case Angle:
            if (field[AngleAxis].empty() || field[AnglePlane].empty()) {
                return QCoreApplication::translate("cadcat", "Pick the rotation axis (a straight edge, a line or an axis) and the reference plane");
            }
            definition = {{QStringLiteral("type"), QStringLiteral("angle")}, {QStringLiteral("line"), field[AngleAxis].reference},
                          {QStringLiteral("plane"), field[AnglePlane].reference},
                          {QStringLiteral("angle"), value("angle", angle->value(), state->shown_angle, kDegree)}};
            break;
        case PlanarCurve:
            if (field[SupportCurve].empty()) {
                return QCoreApplication::translate("cadcat", "Pick the curve: an edge in the view, or a sketch or a line in the tree");
            }
            definition = {{QStringLiteral("type"), QStringLiteral("through_curve")}, {QStringLiteral("path"), field[SupportCurve].support}};
            break;
        case NormalToCurve:
            if (field[NormalCurve].empty()) {
                return QCoreApplication::translate("cadcat", "Pick the curve: an edge in the view, or a sketch or a line in the tree");
            }
            if (field[NormalPoint].end >= 0) {
                definition = {{QStringLiteral("type"), QStringLiteral("along_path")}, {QStringLiteral("path"), field[NormalCurve].path},
                              {QStringLiteral("distance"), field[NormalPoint].end}};
            } else if (!field[NormalPoint].empty()) {
                definition = {{QStringLiteral("type"), QStringLiteral("normal_at_point")}, {QStringLiteral("path"), field[NormalCurve].path},
                              {QStringLiteral("point"), field[NormalPoint].reference}};
            } else if (kept.value(QStringLiteral("type")).toString() == QLatin1String("along_path")) {
                definition = kept;   // its own ratio or length along the curve
                definition.insert(QStringLiteral("path"), field[NormalCurve].path);
            } else {
                definition = {{QStringLiteral("type"), QStringLiteral("along_path")}, {QStringLiteral("path"), field[NormalCurve].path},
                              {QStringLiteral("distance"), 0.5}};
            }
            break;
        case ThreePoints:
            if (field[Point1].empty() || field[Point2].empty() || field[Point3].empty()) {
                return QCoreApplication::translate("cadcat", "Pick three points: vertices or points");
            }
            definition = {{QStringLiteral("type"), QStringLiteral("three_points")}, {QStringLiteral("point1"), field[Point1].reference},
                          {QStringLiteral("point2"), field[Point2].reference}, {QStringLiteral("point3"), field[Point3].reference}};
            break;
        default:
            return QCoreApplication::translate("cadcat", "This plane type comes later");
        }
        QJsonObject def = state->kept_def;
        def.insert(QStringLiteral("type"), QStringLiteral("construction_plane"));
        def.insert(QStringLiteral("definition"), definition);
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
                                           .object();
            state->preview = true;
            const QString failed = answer.value(QStringLiteral("error")).toString();
            if (!failed.isEmpty()) {
                take_back();
                return failed;
            }
            state->dirty = false;
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };
    const auto say_error = [status](const QString &error) {
        status->setStyleSheet(QStringLiteral("color: #b00020;"));
        status->setText(error);
    };
    connect(preview, &QPushButton::clicked, dialog, [apply, say_error, status] {
        const QString error = apply();
        if (!error.isEmpty()) {
            say_error(error);
            return;
        }
        status->setStyleSheet(QString());
        status->setText(QCoreApplication::translate("cadcat", "Preview: the plane as it would be"));
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, doc, state, apply, say_error, alive, edit_uid] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say_error(error);
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            if (edit_uid.isEmpty()) {
                add_to_active_set(*doc);
            }
            hoist_construction(*doc, edit_uid);
            refresh_document(*doc, false);
            update_part_bar();
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Plane added") : QCoreApplication::translate("cadcat", "Plane edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [doc, state, viewer, alive, take_back] {
        if (!alive()) {
            return;
        }
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        doc->sketch_listener = nullptr;
        viewer->drop_picks();
        viewer->set_end_marks({});
        if (!state->committed) {
            take_back();   // Cancel or the window's close: what Preview made goes
        }
    });

    // ---- What the dialog opens on
    // A window that never opens is never finished: what waits for its clicks goes with it (else a later click in the tree
    // called into the deleted window).
    const auto give_up = [doc, viewer, dialog] {
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        doc->sketch_listener = nullptr;
        viewer->set_end_marks({});
        dialog->deleteLater();
    };
    viewer->set_chain_picking(false);
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            const QJsonObject definition = def.value(QStringLiteral("definition")).toObject();
            const QString kind = definition.value(QStringLiteral("type")).toString();
            const QJsonArray parameters = query(QStringLiteral(R"({"query":"parameters"})")).array();
            const auto number = [&parameters](const QJsonValue &value) {
                if (value.isString()) {
                    for (const QJsonValue &p : parameters) {
                        if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                            return p.toObject().value(QStringLiteral("value")).toDouble();
                        }
                    }
                }
                return value.toDouble();
            };
            const auto take = [&](Field which, const char *key) { state->field[which] = element_of(definition.value(QLatin1String(key))); };
            int page = -1;
            if (kind == QLatin1String("offset")) {
                page = Offset;
                take(OffsetPlane, "plane");
                offset->setValue(number(definition.value(QStringLiteral("distance"))));
                state->shown_offset = offset->value();
            } else if (kind == QLatin1String("offset_through_point")) {
                page = Parallel;
                take(ParallelPlane, "plane");
                take(ParallelPoint, "point");
            } else if (kind == QLatin1String("angle")) {
                page = Angle;
                take(AngleAxis, "line");
                take(AnglePlane, "plane");
                angle->setValue(number(definition.value(QStringLiteral("angle"))) / kDegree);
                state->shown_angle = angle->value();
            } else if (kind == QLatin1String("three_points")) {
                page = ThreePoints;
                take(Point1, "point1");
                take(Point2, "point2");
                take(Point3, "point3");
            } else if (kind == QLatin1String("through_curve")) {
                page = PlanarCurve;
                take(SupportCurve, "path");
            } else if (kind == QLatin1String("normal_at_point") || kind == QLatin1String("along_path")) {
                page = NormalToCurve;
                take(NormalCurve, "path");
                if (kind == QLatin1String("normal_at_point")) {
                    take(NormalPoint, "point");
                } else if (!definition.value(QStringLiteral("physical")).toBool(false)) {
                    const double along = number(definition.value(QStringLiteral("distance")));
                    if (std::abs(along) < 1e-9 || std::abs(along - 1.0) < 1e-9) {
                        state->field[NormalPoint] = end_element(along > 0.5 ? 1 : 0);
                    }
                }
            }
            if (page < 0) {
                hint_->setText(QCoreApplication::translate("cadcat", "This kind of plane cannot be edited here"));
                give_up();
                return;
            }
            state->kept = definition;
            state->kept_def = def;
            type->setCurrentIndex(page);
            adapt(page);
            show();
            mark_ends();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            give_up();
            return;
        }
    } else {
        const int page = std::clamp(initial_type, 0, static_cast<int>(TypeCount) - 1);
        type->setCurrentIndex(page);
        adapt(page);
        replay_preselection(*doc, held_at_start);   // what was selected when the command started goes into the fields
    }
    dock_form(dialog);   // not modal: the elements are clicked in the view and the tree meanwhile
    hint_->setText(QCoreApplication::translate("cadcat", "Plane Definition: click the elements in the view or the tree"));
}

} // namespace cadcat
