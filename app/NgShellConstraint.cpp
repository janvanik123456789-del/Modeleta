// SPDX-License-Identifier: MIT
//
// The classic assembly constraints (Assembly Design, Insert > Coincidence, Contact, Offset, Angle, Fix, Fix Together). One window,
// "Constraint Definition", for the four that hold two elements against each other: the elements are picked in the view (faces, edges
// or vertices of two different components), the kernel's `constraint_row` query says what they are and which constraint fits, and the
// constraint is added as a `constraint_set` of one row (core/model/src/features/constraint_set.rs); the kernel solver moves the free
// component. Fix is `ground_occurrence`, Fix Together a `rigid_group`.
//
//   Coincidence: planes coplanar (orientation same or opposite), axes (cylinders, circles) concentric, points together, circles inserted
//   Contact:     planes touching face to face, cylinders and spheres touching (tangent)
//   Offset:      planes parallel at a distance, points at a distance
//   Angle:       the angle between planes or axes
//
// Not made: Quick Constraint, Reset, the Update button (the kernel solves at once), a second element for Center, the constraint's own edit
// window on a tree row (a constraint is deleted and made again).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgIcons.hpp"
#include "NgLog.hpp"
#include "NgShellRoles.hpp"
#include "NgTreeModel.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDockWidget>
#include <QImage>
#include <QLocale>
#include <QPainter>
#include <QShortcut>
#include <gp_Vec.hxx>
#include <QEventLoop>
#include <QDoubleSpinBox>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardItemModel>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

namespace cadcat {

namespace {

// The constraint sets whose marks the user hid.
QSet<QString> hidden_constraint_sets(NgDocument &document) {
    QSet<QString> hidden;
    const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"timeline"})"))).object();
    for (const QJsonValue &row : timeline.value(QStringLiteral("features")).toArray()) {
        if (!row.toObject().value(QStringLiteral("visible")).toBool(true)) {
            hidden.insert(row.toObject().value(QStringLiteral("uid")).toString());
        }
    }
    return hidden;
}

// The roles of a tree row (TreeRole in NgShell.cpp): its kind, the kernel's uid and what the picture calls the row of a linked part.
constexpr int kKindRole = Qt::UserRole;
constexpr int kUidRole = Qt::UserRole + 1;
constexpr int kContextKeyRole = Qt::UserRole + 8;

// An element picked in the view: the occurrence it lies on and its reference in that occurrence's component.
struct Element {
    QString occurrence_path;   // names from the root ("PODSESTAVA:1/Valec:1")
    QString occurrence_name;   // the last one ("Valec:1")
    QString occurrence_uid;
    QJsonObject geometry;      // {"body": ..., "face": ...}
    QString label;
    QString light;             // an origin plane: the plane of the picture to light
    bool valid() const { return !geometry.isEmpty(); }
};

bool constraint_row_of(NgDocument &document, const QString &set_uid, int number, QJsonObject &set, QJsonObject &row);

// What the kernel calls an element or its kind, in the words of the panel.
QString word_of(const QString &kind) {
    static const char *const words[][2] = {{"face", QT_TRANSLATE_NOOP("cadcat", "face")},       {"edge", QT_TRANSLATE_NOOP("cadcat", "edge")},
                                           {"vertex", QT_TRANSLATE_NOOP("cadcat", "vertex")},   {"plane", QT_TRANSLATE_NOOP("cadcat", "plane")},
                                           {"cylinder", QT_TRANSLATE_NOOP("cadcat", "cylinder")}, {"cone", QT_TRANSLATE_NOOP("cadcat", "cone")},
                                           {"sphere", QT_TRANSLATE_NOOP("cadcat", "sphere")},   {"torus", QT_TRANSLATE_NOOP("cadcat", "torus")},
                                           {"axis", QT_TRANSLATE_NOOP("cadcat", "axis")},       {"line", QT_TRANSLATE_NOOP("cadcat", "line")},
                                           {"circle", QT_TRANSLATE_NOOP("cadcat", "circle")},   {"point", QT_TRANSLATE_NOOP("cadcat", "point")}};
    for (const auto &word : words) {
        if (kind == QLatin1String(word[0])) {
            return QCoreApplication::translate("cadcat", word[1]);
        }
    }
    return kind;
}

struct OccurrenceRow {
    QString uid, name, path, component;
    bool grounded = false;
};

void flatten(const QJsonArray &list, QVector<OccurrenceRow> &out) {
    for (const QJsonValue &value : list) {
        const QJsonObject o = value.toObject();
        out.append({o.value(QStringLiteral("uid")).toString(), o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("path")).toString(),
                    o.value(QStringLiteral("component")).toString(), o.value(QStringLiteral("grounded")).toBool()});
        flatten(o.value(QStringLiteral("children")).toArray(), out);
    }
}

// The occurrences of the product, any depth.
QVector<OccurrenceRow> occurrences_of(NgDocument &document) {
    QVector<OccurrenceRow> rows;
    const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"components"})"))).object();
    flatten(answer.value(QStringLiteral("occurrences")).toArray(), rows);
    return rows;
}

// The occurrence a body of the product belongs to: the placement clicked (`picked`, the names from the root), else its
// component's only occurrence, else the one the tree has selected.
QString occurrence_of_body(NgDocument &document, const QString &selected_kind, const QString &selected_uid, const QString &body, const QString &picked,
                           QString &why) {
    QString component;
    for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"bodies"})"))).array()) {
        if (value.toObject().value(QStringLiteral("uid")).toString() == body) {
            component = value.toObject().value(QStringLiteral("component")).toString();
        }
    }
    QVector<OccurrenceRow> of_component;
    for (const OccurrenceRow &row : occurrences_of(document)) {
        if (row.component == component) {
            of_component.append(row);
        }
    }
    if (of_component.isEmpty()) {
        why = QCoreApplication::translate("cadcat", "That body belongs to no component of the product");
        return QString();
    }
    for (const OccurrenceRow &row : of_component) {
        if (!picked.isEmpty() && row.path == picked) {
            return row.uid;
        }
    }
    if (of_component.size() == 1) {
        return of_component.first().uid;
    }
    for (const OccurrenceRow &row : of_component) {
        if (selected_kind == QLatin1String("occurrence") && selected_uid == row.uid) {
            return row.uid;
        }
    }
    why = QCoreApplication::translate("cadcat", "That component is placed more than once: select the placement in the tree first");
    return QString();
}

} // namespace

// The assembly's wireframe (the planes, axes and points of its parts) and the axes of the holes, cylinders and cones a constraint window holds.
void NgShell::show_assembly_wireframe(Doc &doc) {
    std::vector<NgViewer::ConstructionItem> items;
    // A hidden part takes its planes, axes and points with it; in the hidden space they are the ones that show.
    QSet<QString> hidden_bodies;
    const QJsonDocument listed = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"bodies"})")));
    for (const QJsonValue &row : (listed.isArray() ? listed.array() : listed.object().value(QStringLiteral("bodies")).toArray())) {
        if (!row.toObject().value(QStringLiteral("visible")).toBool(true)) {
            hidden_bodies.insert(row.toObject().value(QStringLiteral("uid")).toString());
        }
    }
    const std::function<bool(const QString &)> file_hidden = [this, &doc, &hidden_bodies](const QString &file) {
        const QStringList bodies = bodies_of_file(*doc.document, file);
        return !bodies.isEmpty() && std::all_of(bodies.cbegin(), bodies.cend(), [&hidden_bodies](const QString &body) { return hidden_bodies.contains(body); });
    };
    append_assembly_wireframe(*doc.document, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, QString(), items, 0, &file_hidden, doc.swapped);
    for (const NgViewer::ConstructionItem &axis : doc.shown_axes) {
        items.push_back(axis);
    }
    doc.viewer->set_construction(std::move(items));
    show_constraint_marks(doc);
}

void NgShell::toggle_constraints(Doc &doc, QStringList ids) {
    try {
        if (ids.isEmpty()) {
            for (const OccurrenceRow &row : occurrences_of(*doc.document)) {
                if (row.grounded) {
                    ids << QStringLiteral("ground:") + row.uid;
                }
            }
            const QJsonObject joints = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"joints"})"))).object();
            for (const QJsonValue &set : joints.value(QStringLiteral("constraints")).toArray()) {
                ids << set.toObject().value(QStringLiteral("uid")).toString() + QStringLiteral("/1");
            }
        }
        const QSet<QString> hidden = hidden_constraint_sets(*doc.document);
        // All hidden already: they come back; otherwise all of them go.
        bool show = true;
        QStringList grounds, sets;
        for (const QString &id : std::as_const(ids)) {
            if (id.startsWith(QLatin1String("ground:"))) {
                grounds << id.mid(7);
                show = show && doc.hidden_grounds.contains(id.mid(7));
            } else if (!id.startsWith(QLatin1String("rigid:"))) {
                const QString set = id.section(QLatin1Char('/'), 0, 0);
                if (!sets.contains(set)) {
                    sets << set;
                    show = show && hidden.contains(set);
                }
            }
        }
        for (const QString &ground : std::as_const(grounds)) {
            if (show) {
                doc.hidden_grounds.remove(ground);
            } else {
                doc.hidden_grounds.insert(ground);
            }
        }
        const auto depth = [&doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})"))).object().value(QStringLiteral("undo_depth")).toInt();
        };
        const int before = depth();
        for (const QString &set : std::as_const(sets)) {
            doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")}, {QStringLiteral("uid"), set},
                                                            {QStringLiteral("visible"), show}}).toJson(QJsonDocument::Compact).toStdString());
        }
        if (depth() > before + 1) {
            doc.document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before},
                                                            {QStringLiteral("label"), show ? QStringLiteral("Show") : QStringLiteral("Hide")}})
                                      .toJson(QJsonDocument::Compact).toStdString());
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    refresh_document(doc, false);
    rebuild_tree(doc);
}

// The symbols of the constraints and of the fixed components, where they hold.
void NgShell::show_constraint_marks(Doc &doc) {
    std::vector<NgViewer::ConstraintMark> marks;
    const double ratio = doc.viewer->devicePixelRatioF();
    const auto symbol = [this, ratio](const char *icon, bool broken) {
        const int side = qRound(24 * ratio);
        QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(broken ? QColor(219, 38, 38) : QColor(109, 40, 217), 1.6 * ratio));
        painter.setBrush(broken ? QColor(255, 224, 224) : QColor(Qt::white));
        painter.drawRoundedRect(QRectF(ratio, ratio, side - 2 * ratio, side - 2 * ratio), 5 * ratio, 5 * ratio);
        const int inner = qRound(18 * ratio);
        painter.drawPixmap(QRect((side - inner) / 2, (side - inner) / 2, inner, inner), toolbar_icon(QString::fromLatin1(icon)).pixmap(inner, inner));
        return image;
    };
    try {
        for (const OccurrenceRow &row : occurrences_of(*doc.document)) {
            if (row.grounded && !doc.hidden_grounds.contains(row.uid)) {
                NgViewer::ConstraintMark mark;
                mark.whole = row.uid;
                mark.symbol = symbol("asm_fix", false);
                marks.push_back(mark);
            }
        }
        const QJsonObject joints = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"joints"})"))).object();
        const QSet<QString> hidden = hidden_constraint_sets(*doc.document);
        for (const QJsonValue &set_value : joints.value(QStringLiteral("constraints")).toArray()) {
            const QJsonObject set = set_value.toObject();
            if (hidden.contains(set.value(QStringLiteral("uid")).toString())) {
                continue;
            }
            const bool failed = !set.value(QStringLiteral("error")).toString().isEmpty() || set.value(QStringLiteral("state")).toString() == QLatin1String("failed");
            for (const QJsonValue &row_value : set.value(QStringLiteral("rows")).toArray()) {
                const QJsonObject row = row_value.toObject();
                const QString type = row.value(QStringLiteral("type")).toString();
                const bool offset = row.contains(QStringLiteral("offset")) && type == QLatin1String("align");
                NgViewer::ConstraintMark mark;
                mark.broken = failed || !row.value(QStringLiteral("holds")).toBool(true);
                const char *icon = type == QLatin1String("angle") ? "asm_angle" : type == QLatin1String("tangent") ? "asm_contact" : offset ? "asm_offset" : "asm_coincidence";
                mark.symbol = symbol(icon, mark.broken);
                if (offset) {
                    mark.text = QStringLiteral("%1 mm").arg(QLocale().toString(row.value(QStringLiteral("offset")).toDouble(), 'g', 6));
                } else if (type == QLatin1String("angle")) {
                    mark.text = QStringLiteral("%1\u00B0").arg(QLocale().toString(row.value(QStringLiteral("angle")).toDouble() * 180.0 / 3.14159265358979323846, 'g', 5));
                }
                for (const char *side : {"a", "b"}) {
                    const QJsonObject element = row.value(QLatin1String(side)).toObject();
                    mark.elements.emplace_back(element.value(QStringLiteral("occurrence")).toString(), element.value(QStringLiteral("geometry")).toObject());
                }
                marks.push_back(mark);
            }
        }
    } catch (const KernelError &) {
    }
    log_line(QStringLiteral("constraint marks: %1").arg(marks.size()));
    doc.viewer->set_constraint_marks(std::move(marks));
}

void NgShell::insert_constraint(const QString &mode) {
    Doc *doc = active_doc();
    if (doc != nullptr && doc->document->is_product()) {
        constraint_dialog(*doc, mode);
    }
}

void NgShell::close_constraint() {
    close_clash();   // the panels on the right take turns; this is called wherever one has to go
    close_section(true);
    close_dof();
    if (constraint_panel_ != nullptr) {
        constraint_panel_->reject();   // what was only shown is taken back
    }
}

// The panel of the four constraints, on the right. With `edit_set` it opens on a constraint that is there: its elements, value
// and orientation; a change takes the constraint's place as one step.
void NgShell::constraint_dialog(Doc &doc_ref, const QString &mode, const QString &edit_set, int edit_row) {
    close_constraint();
    hold_pictures();
    close_measure();
    close_appearance();
    close_move();
    close_insert();
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    struct State {
        Element first, second;
        QString kind_a, kind_b, type;   // what the kernel says the elements are, and the row's type
        QString holder;                 // the component that holds both picks, and their occurrences' paths from it
        QString path_a, path_b;
        double measured_offset = 0.0, measured_angle = 0.0;
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
        int depth = 0;                  // of the undo stack with the preview on it
        QString replaced;               // the set an edit takes the place of
    };
    const auto state = std::make_shared<State>();
    const QString title = mode == QLatin1String("contact") ? QCoreApplication::translate("cadcat", "Contact") : mode == QLatin1String("offset") ? QCoreApplication::translate("cadcat", "Offset")
                          : mode == QLatin1String("angle")  ? QCoreApplication::translate("cadcat", "Angle") : QCoreApplication::translate("cadcat", "Coincidence");

    auto *dialog = new QDialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowFlags(Qt::Widget);   // it stands in the dock, not as a window of its own
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Constraint Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    dialog->setFixedWidth(230);
    auto *layout = new QVBoxLayout(dialog);
    auto *heading = new QLabel(title, dialog);
    QFont bold = heading->font();
    bold.setBold(true);
    heading->setFont(bold);
    layout->addWidget(heading);
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    form->setVerticalSpacing(3);
    layout->addLayout(form);
    auto *type_label = new QLabel(title, dialog);
    type_label->setWordWrap(true);
    form->addRow(QCoreApplication::translate("cadcat", "Constraint type:"), type_label);
    auto *first_edit = new QLineEdit(dialog);
    first_edit->setReadOnly(true);
    first_edit->setPlaceholderText(QCoreApplication::translate("cadcat", "click the first element"));
    first_edit->setProperty("active", true);
    form->addRow(QCoreApplication::translate("cadcat", "First element:"), first_edit);
    auto *second_edit = new QLineEdit(dialog);
    second_edit->setReadOnly(true);
    second_edit->setPlaceholderText(QCoreApplication::translate("cadcat", "click the second element"));
    form->addRow(QCoreApplication::translate("cadcat", "Second element:"), second_edit);
    const bool angle = mode == QLatin1String("angle");
    const bool offset = mode == QLatin1String("offset");
    auto *value_box = new QDoubleSpinBox(dialog);
    value_box->setDecimals(3);
    value_box->setRange(angle ? 0.0 : -100000.0, angle ? 180.0 : 100000.0);
    value_box->setSuffix(angle ? QStringLiteral(" deg") : QStringLiteral(" mm"));
    if (angle || offset) {
        form->addRow(angle ? QCoreApplication::translate("cadcat", "Angle:") : QCoreApplication::translate("cadcat", "Offset:"), value_box);
    } else {
        value_box->setVisible(false);   // not in the form: Coincidence and Contact hold no distance (a widget left out of the layout would sit in the corner)
    }
    auto *orientation = new QComboBox(dialog);
    orientation->addItems({QCoreApplication::translate("cadcat", "Undefined"), QCoreApplication::translate("cadcat", "Same"), QCoreApplication::translate("cadcat", "Opposite")});
    orientation->setToolTip(QCoreApplication::translate("cadcat", "Planes: the normals pointing the same way or against each other (Undefined keeps what they are now)"));
    if (mode == QLatin1String("coincidence") || offset) {
        form->addRow(QCoreApplication::translate("cadcat", "Orientation:"), orientation);
    } else {
        orientation->setVisible(false);
    }
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setDefault(true);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);
    layout->addStretch(1);

    const auto say = [status](const QString &error, const QString &fine) {
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? fine : error);
    };
    const auto query = [doc](const QJsonObject &asked) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QJsonDocument(asked).toJson(QJsonDocument::Compact).toStdString())));
    };
    const auto row_ref = [](const Element &element) {
        return QJsonObject{{QStringLiteral("occurrence"), element.occurrence_path}, {QStringLiteral("geometry"), element.geometry}};
    };

    // What the two elements are and which constraint fits, once both are picked.
    const auto analyse = [state, query, row_ref, type_label, value_box, angle, offset, mode]() -> QString {
        try {
            // The component that holds both picks (a constraint moves only the units of its own component), and the paths from it.
            const QJsonObject found = query(QJsonObject{{QStringLiteral("query"), QStringLiteral("joint_holder")},
                                                        {QStringLiteral("occurrences"), QJsonArray{state->first.occurrence_path, state->second.occurrence_path}}}).object();
            if (!found.value(QStringLiteral("error")).toString().isEmpty()) {
                return found.value(QStringLiteral("error")).toString();
            }
            state->holder = found.value(QStringLiteral("component")).toString();
            const QJsonArray picks = found.value(QStringLiteral("picks")).toArray();
            if (picks.size() < 2) {
                return QCoreApplication::translate("cadcat", "The component that holds both elements was not found");
            }
            state->path_a = picks.at(0).toObject().value(QStringLiteral("path")).toString();
            state->path_b = picks.at(1).toObject().value(QStringLiteral("path")).toString();
            QJsonObject a = row_ref(state->first), b = row_ref(state->second);
            a.insert(QStringLiteral("occurrence"), state->path_a);
            b.insert(QStringLiteral("occurrence"), state->path_b);
            const QJsonObject asked{{QStringLiteral("query"), QStringLiteral("constraint_row")}, {QStringLiteral("a"), a}, {QStringLiteral("b"), b},
                                    {QStringLiteral("component"), state->holder}};
            const QJsonObject answer = query(asked).object();
            if (answer.contains(QStringLiteral("error"))) {
                return answer.value(QStringLiteral("error")).toString();
            }
            state->kind_a = answer.value(QStringLiteral("kinds")).toObject().value(QStringLiteral("a")).toString();
            state->kind_b = answer.value(QStringLiteral("kinds")).toObject().value(QStringLiteral("b")).toString();
            QStringList types;
            for (const QJsonValue &t : answer.value(QStringLiteral("types")).toArray()) {
                types << t.toString();
            }
            const QJsonObject measures = answer.value(QStringLiteral("measures")).toObject();
            state->measured_offset = measures.value(QStringLiteral("offset")).toDouble();
            state->measured_angle = measures.value(QStringLiteral("angle")).toDouble() * 180.0 / 3.14159265358979323846;
            const bool planes = state->kind_a == QLatin1String("plane") && state->kind_b == QLatin1String("plane");
            const bool points = state->kind_a == QLatin1String("point") || state->kind_b == QLatin1String("point");
            QString words;
            if (mode == QLatin1String("contact")) {
                if (types.contains(QStringLiteral("tangent"))) {
                    state->type = QStringLiteral("tangent");
                } else if (planes) {
                    state->type = QStringLiteral("align");
                } else {
                    return QCoreApplication::translate("cadcat", "Contact is between planes, cylinders and spheres (a %1 and a %2 were picked)").arg(state->kind_a, state->kind_b);
                }
                words = QCoreApplication::translate("cadcat", "Contact");
            } else if (angle) {
                if (points || state->kind_a == QLatin1String("sphere") || state->kind_b == QLatin1String("sphere")) {
                    return QCoreApplication::translate("cadcat", "An angle is between planes or axes (a %1 and a %2 were picked)").arg(state->kind_a, state->kind_b);
                }
                state->type = QStringLiteral("angle");
                value_box->setValue(std::round(state->measured_angle * 1000.0) / 1000.0);
                words = QCoreApplication::translate("cadcat", "Angle");
            } else {
                const QString likeliest = types.value(0);
                state->type = likeliest == QLatin1String("insert") || likeliest == QLatin1String("insert_axis") ? likeliest : QStringLiteral("align");
                if (offset) {
                    value_box->setValue(std::round(state->measured_offset * 1000.0) / 1000.0);
                }
                words = offset ? QCoreApplication::translate("cadcat", "Offset") : QCoreApplication::translate("cadcat", "Coincidence");
            }
            type_label->setText(QStringLiteral("%1 (%2 - %3)").arg(words, word_of(state->kind_a), word_of(state->kind_b)));
        } catch (const KernelError &error) {
            return QString::fromStdString(error.what());
        }
        return QString();
    };

    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto take_back = [this, doc, state, alive] {
        if (!state->preview || !alive()) {
            return;
        }
        try {
            const int depth = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"document"})")))
                                  .object().value(QStringLiteral("undo_depth")).toInt();
            if (depth == state->depth) {   // nothing has been done or undone since
                doc->document->command(R"({"cmd":"undo"})");
            }
        } catch (const KernelError &) {
        }
        state->preview = false;
        state->dirty = true;
        state->made.clear();
        rebuild_tree(*doc);
        refresh_document(*doc, false);
    };
    // The constraint as the dialog stands: "" when it holds, else what to say.
    const auto apply = [this, doc, state, alive, take_back, query, row_ref, orientation, value_box, offset, mode]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (!state->first.valid() || !state->second.valid() || state->type.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Click the two elements to hold against each other");
        }
        take_back();
        QJsonObject row{{QStringLiteral("type"), state->type}};
        QJsonObject a = row_ref(state->first), b = row_ref(state->second);
        a.insert(QStringLiteral("occurrence"), state->path_a);
        b.insert(QStringLiteral("occurrence"), state->path_b);
        row.insert(QStringLiteral("a"), a);
        row.insert(QStringLiteral("b"), b);
        const bool planes = state->kind_a == QLatin1String("plane") && state->kind_b == QLatin1String("plane");
        if (state->type == QLatin1String("align")) {
            if (planes) {
                // The kernel's align faces the normals; flip makes them the same way.
                const bool same = orientation->currentIndex() == 1   // Same
                                  || (orientation->currentIndex() == 0 && state->measured_angle < 90.0);
                row.insert(QStringLiteral("flip"), mode == QLatin1String("contact") ? false : same);
            }
            if (offset) {
                row.insert(QStringLiteral("offset"), value_box->value());
            }
        } else if (state->type == QLatin1String("angle")) {
            row.insert(QStringLiteral("angle"), QStringLiteral("%1 deg").arg(value_box->value()));
        }
        const QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("add_constraint_set")}, {QStringLiteral("rows"), QJsonArray{row}},
                                  {QStringLiteral("component"), state->holder}};
        const auto depth = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"document"})")))
                .object().value(QStringLiteral("undo_depth")).toInt();
        };
        const int before = depth();
        try {
            if (!state->replaced.isEmpty()) {
                doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("delete_feature")}, {QStringLiteral("uid"), state->replaced}})
                                           .toJson(QJsonDocument::Compact).toStdString());
            }
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            // With the row made, the command's error may be another constraint's (one already broken): this one's state tells.
            if (!error.isEmpty() && result.value(QStringLiteral("uid")).toString().isEmpty()) {
                if (!state->replaced.isEmpty() && depth() > before) {
                    doc->document->command(R"({"cmd":"undo"})");
                }
                return error;
            }
            if (depth() > before + 1) {
                doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before},
                                                                 {QStringLiteral("label"), QStringLiteral("Constraint")}}).toJson(QJsonDocument::Compact).toStdString());
            }
            state->depth = depth();
            state->made = result.value(QStringLiteral("uid")).toString();
            state->preview = true;
            state->dirty = false;
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            const QJsonArray sets = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"joints"})")))
                                        .object().value(QStringLiteral("constraints")).toArray();
            for (const QJsonValue &value : sets) {
                const QJsonObject set = value.toObject();
                if (set.value(QStringLiteral("uid")).toString() == state->made && set.value(QStringLiteral("state")).toString() == QLatin1String("failed")) {
                    return QCoreApplication::translate("cadcat", "The constraint cannot hold: %1").arg(set.value(QStringLiteral("error")).toString());
                }
            }
        } catch (const KernelError &error) {
            if (!state->replaced.isEmpty() && depth() > before) {
                doc->document->command(R"({"cmd":"undo"})");   // the edited constraint comes back
            }
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return placed >= 0 ? text.left(placed) : text;
        }
        return QString();
    };

    // An element found (picked in the view or the tree): the first free field takes it (once both are set, a pick replaces the second).
    // What the panel holds stays lit; with both elements the constraint is shown as it will hold.
    const auto show = [state, viewer, apply, say] {
        if (state->first.valid() && state->second.valid() && !state->type.isEmpty()) {
            say(apply(), QCoreApplication::translate("cadcat", "OK keeps the constraint"));
        }
        QJsonArray held;
        for (const Element *element : {&state->first, &state->second}) {
            if (element->valid()) {
                held.append(element->geometry);
                if (!element->light.isEmpty()) {
                    held.append(QJsonObject{{QStringLiteral("light"), element->light}});
                }
            }
        }
        viewer->set_held(held);
    };
    const auto place = [doc, state, first_edit, second_edit, analyse, say, take_back, show](Element element) {
        const bool to_first = !state->first.valid();
        if (!to_first && state->first.occurrence_path == element.occurrence_path) {
            say(QCoreApplication::translate("cadcat", "The two elements must be on different components: that one is on %1 too").arg(element.occurrence_name), QString());
            return;
        }
        take_back();
        (to_first ? state->first : state->second) = element;
        state->dirty = true;
        first_edit->setText(state->first.label);
        second_edit->setText(state->second.label);
        first_edit->setProperty("active", !state->first.valid());
        second_edit->setProperty("active", state->first.valid() && !state->second.valid());
        for (QLineEdit *edit : {first_edit, second_edit}) {
            edit->style()->unpolish(edit);
            edit->style()->polish(edit);
        }
        state->type.clear();
        if (state->first.valid() && state->second.valid()) {
            const QString error = analyse();
            say(error, QString());
            if (!error.isEmpty()) {
                state->type.clear();
            }
        } else {
            say(QString(), QCoreApplication::translate("cadcat", "Click the second element"));
        }
        show();
    };
    // A face, edge or vertex clicked in the view.
    const auto take_picks = [self = this, doc, viewer, say, place]() {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &pick = names.back();
        if (pick.kind != QLatin1String("face") && pick.kind != QLatin1String("edge") && pick.kind != QLatin1String("vertex")) {
            return;
        }
        QString why;
        const QString uid = occurrence_of_body(*doc->document, doc->sel_kind, doc->sel_uid, pick.body, pick.occurrence, why);
        if (uid.isEmpty()) {
            say(why, QString());
            return;
        }
        Element element;
        for (const OccurrenceRow &row : occurrences_of(*doc->document)) {
            if (row.uid == uid && (element.occurrence_path.isEmpty() || row.path == pick.occurrence)) {
                element.occurrence_path = row.path;
                element.occurrence_name = row.name;
            }
        }
        element.occurrence_uid = uid;
        element.geometry = QJsonObject{{QStringLiteral("body"), pick.body}, {pick.kind, pick.name}};
        element.label = QStringLiteral("%1 %2").arg(element.occurrence_name, word_of(pick.kind));
        // A hole, a cylinder or a cone stands for its axis: the imaginary axis is drawn through it (the classic dash-dot line) and it is the axis
        // that is held against the other element (the kernel takes the round face as its axis).
        if (pick.kind == QLatin1String("face")) {
            const NgViewer::PickInfo info = viewer->axis_of_face(pick.body, pick.name, pick.occurrence);
            if (info.has_axis) {
                NgViewer::ConstructionItem axis;
                axis.uid = QStringLiteral("assembly_axis:%1").arg(element.occurrence_path);
                axis.kind = QStringLiteral("axis");
                const double length = std::sqrt(info.axis_direction[0] * info.axis_direction[0] + info.axis_direction[1] * info.axis_direction[1]
                                                + info.axis_direction[2] * info.axis_direction[2]);
                for (int k = 0; k < 3; ++k) {
                    axis.a[k] = info.axis_origin[k];
                    axis.b[k] = info.axis_direction[k] / std::max(length, 1e-12);
                }
                axis.finite = true;
                axis.t0 = info.axis_t0 - 10.0;   // a little past the ends of the face, so that it is seen where it comes out
                axis.t1 = info.axis_t1 + 10.0;
                axis.line_type = 4;              // dash-dot
                axis.colored = true;
                axis.rgb[0] = 0.15;
                axis.rgb[1] = 0.35;
                axis.rgb[2] = 0.95;
                doc->shown_axes.erase(std::remove_if(doc->shown_axes.begin(), doc->shown_axes.end(),
                                                     [&axis](const NgViewer::ConstructionItem &item) { return item.uid == axis.uid; }),
                                      doc->shown_axes.end());
                doc->shown_axes.push_back(axis);
                element.label = QCoreApplication::translate("cadcat", "%1 axis").arg(element.occurrence_name);
                self->show_assembly_wireframe(*doc);
            }
        }
        place(element);
    };
    // An axis of a part (Insert > Axis: the axis of a hole or a cylinder) picked in the tree under its placement: the axis the part's file
    // holds, put into the component's coordinates as a fixed axis (the product keeps a linked part as a solid, not its features).
    const auto take_axis = [this, doc, say, place](const QModelIndex &row) {
        if (!row.isValid() || row.data(kContextKeyRole).toString().startsWith(QLatin1String("ctx:")) == false) {
            return;
        }
        const QString key = row.data(kContextKeyRole).toString().mid(4);
        const int bar = key.lastIndexOf(QLatin1Char('|'));
        if (bar <= 0) {
            return;
        }
        const QString file = QFileInfo(key.left(bar)).absoluteFilePath();
        const QString feature = key.mid(bar + 1);
        NgDocument *part = read_part(file);
        if (part == nullptr) {
            say(QCoreApplication::translate("cadcat", "The part's file cannot be read: %1").arg(file), QString());
            return;
        }
        QJsonObject datum;
        try {
            const QJsonObject found = QJsonDocument::fromJson(QByteArray::fromStdString(part->query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(feature).toStdString()))).object();
            if (found.value(QStringLiteral("type")).toString() != QLatin1String("axis")) {
                return;   // some other row of the tree: not an axis
            }
            datum = found;
        } catch (const KernelError &) {
            return;
        }
        // The placement above the row.
        QModelIndex at = row.parent();
        while (at.isValid() && !(at.data(kKindRole).toString() == QLatin1String("occurrence") && !at.data(kUidRole).toString().isEmpty())) {
            at = at.parent();
        }
        if (!at.isValid()) {
            say(QCoreApplication::translate("cadcat", "That axis is not under a component of this product"), QString());
            return;
        }
        Element element;
        for (const OccurrenceRow &occurrence : occurrences_of(*doc->document)) {
            if (occurrence.uid == at.data(kUidRole).toString()) {
                element.occurrence_path = occurrence.path;
                element.occurrence_name = occurrence.name;
            }
        }
        element.occurrence_uid = at.data(kUidRole).toString();
        element.geometry = QJsonObject{{QStringLiteral("origin"), datum.value(QStringLiteral("origin"))}, {QStringLiteral("direction"), datum.value(QStringLiteral("direction"))}};
        element.label = QCoreApplication::translate("cadcat", "%1 axis %2").arg(element.occurrence_name, row.data(Qt::DisplayRole).toString());
        place(element);
    };
    // An origin plane ("xy", "yz", "xz") of the component at `path` ("": the assembly's own).
    const auto take_plane = [doc, viewer, say, place](QString path, const QString &plane, const QString &light, bool nested) {
        // A part inside a linked sub-assembly is no occurrence of this product (the kernel holds the sub-assembly as one):
        // its plane goes to the top component as a fixed plane, where the picture has it.
        const QString wire = light.startsWith(QLatin1String("ctx:")) ? light : QString();
        const QString below = path;
        nested = nested || path.contains(QLatin1Char('/'));
        for (const OccurrenceRow &occurrence : occurrences_of(*doc->document)) {
            if (occurrence.path == path) {
                nested = nested && !path.contains(QLatin1Char('/'));
                break;
            }
        }
        if (nested) {
            path = path.section(QLatin1Char('/'), 0, 0);
        }
        Element element;
        element.occurrence_name = QFileInfo(QString::fromStdString(doc->document->path())).completeBaseName();
        for (const OccurrenceRow &occurrence : occurrences_of(*doc->document)) {
            if (!path.isEmpty() && occurrence.path == path) {
                element.occurrence_path = occurrence.path;
                element.occurrence_name = occurrence.name;
                element.occurrence_uid = occurrence.uid;
            }
        }
        if (!path.isEmpty() && element.occurrence_path.isEmpty()) {
            say(QCoreApplication::translate("cadcat", "That plane is not under a component of this product"), QString());
            return;
        }
        element.geometry = QJsonObject{{QStringLiteral("type"), QStringLiteral("origin")}, {QStringLiteral("plane"), plane}};
        if (nested) {
            const NgViewer::ConstructionItem *found = nullptr;
            for (const NgViewer::ConstructionItem &item : viewer->construction_items()) {
                if (item.uid == wire && item.top == element.occurrence_uid && (found == nullptr || item.occurrence == below)) {
                    found = &item;
                }
            }
            QJsonArray rows;
            for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})")))
                     .object().value(QStringLiteral("occurrences")).toArray()) {
                if (value.toObject().value(QStringLiteral("uid")).toString() == element.occurrence_uid) {
                    rows = value.toObject().value(QStringLiteral("transform")).toArray();
                }
            }
            if (found == nullptr || rows.size() < 3) {
                say(QCoreApplication::translate("cadcat", "That plane is not under a component of this product"), QString());
                return;
            }
            // world to component: the placement is rigid, so back by the transposed turn
            const auto at = [&rows](int r, int k) { return rows.at(r).toArray().at(k).toDouble(); };
            const gp_Vec normal = gp_Vec(found->b[0], found->b[1], found->b[2]) ^ gp_Vec(found->c[0], found->c[1], found->c[2]);
            const double n[3] = {normal.X(), normal.Y(), normal.Z()};
            QJsonArray origin, direction;
            for (int k = 0; k < 3; ++k) {
                double o = 0, d = 0;
                for (int r = 0; r < 3; ++r) {
                    o += at(r, k) * (found->a[r] - at(r, 3));
                    d += at(r, k) * n[r];
                }
                origin.append(o);
                direction.append(d);
            }
            element.geometry = QJsonObject{{QStringLiteral("origin"), origin}, {QStringLiteral("normal"), direction}};
        }
        element.label = QStringLiteral("%1 %2 plane").arg(element.occurrence_name, plane == QLatin1String("xz") ? QStringLiteral("zx") : plane);
        element.light = light;
        place(element);
    };
    // A plane clicked in the picture: the click selects a row of the tree too, and the picture's word goes first.
    const auto from_view = std::make_shared<int>(0);
    connect(viewer, &NgViewer::body_picked, dialog, [viewer, take_plane, from_view](const QString &picked) {
        if (picked.startsWith(QLatin1String("datum:"))) {
            ++*from_view;
            take_plane(QString(), picked.mid(6), picked, false);
        } else if (picked.startsWith(QLatin1String("construct:ctx:"))) {
            const int at = int(picked.indexOf(QLatin1String("|datum:")));
            if (at >= 0) {
                ++*from_view;
                take_plane(viewer->construction_occurrence(), picked.mid(at + 7), picked.mid(10), false);
            }
        }
    });
    // A plane picked in the tree: under a component's row, or the assembly's own.
    const auto take_tree_plane = [doc, dialog, take_plane, from_view](const QModelIndex &row) {
        if (!row.isValid() || row.data(kKindRole).toString() != QLatin1String("datum")) {
            return;
        }
        const QString key = row.data(kContextKeyRole).toString();
        const int at = int(key.indexOf(QLatin1String("|datum:")));
        QString name = row.data(Qt::DisplayRole).toString().section(QLatin1Char(' '), 0, 0);
        name = name == QLatin1String("zx") ? QStringLiteral("xz") : name;
        QModelIndex above = row.parent();
        while (above.isValid() && !(above.data(kKindRole).toString() == QLatin1String("occurrence") && !above.data(kUidRole).toString().isEmpty())) {
            above = above.parent();
        }
        const QString uid = above.isValid() ? above.data(kUidRole).toString() : QString();
        int depth = 0;   // placements above the row: more than one is a part inside a sub-assembly
        for (QModelIndex up = row.parent(); up.isValid(); up = up.parent()) {
            depth += up.data(kKindRole).toString() == QLatin1String("occurrence") ? 1 : 0;
        }
        const int seen = *from_view;
        QTimer::singleShot(0, dialog, [doc, take_plane, from_view, seen, uid, name, key, at, depth] {
            if (seen != *from_view) {
                return;   // the click was in the picture
            }
            QString path = uid;   // "" : the assembly's own plane
            for (const OccurrenceRow &occurrence : occurrences_of(*doc->document)) {
                if (occurrence.uid == uid) {
                    path = occurrence.path;
                }
            }
            take_plane(path, name, at >= 0 ? key : QStringLiteral("datum:") + name, depth > 1);
        });
    };
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [take_axis, take_tree_plane](const QModelIndex &row) {
        take_axis(row);
        take_tree_plane(row);
    });
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    value_box->setKeyboardTracking(false);   // a typed number counts when it is finished
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, say, state, doc, alive, title] {
        if (state->dirty || !state->preview) {
            const QString error = apply();
            if (!error.isEmpty()) {
                say(error, QString());
                return;
            }
        }
        state->committed = true;
        if (alive()) {
            rebuild_tree(*doc);
            refresh_document(*doc, false);
            hint_->setText(title + QCoreApplication::translate("cadcat", " constraint added"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, dialog, doc, viewer, state, alive, take_back] {
        viewer->disconnect(dialog);   // a closed panel hears no more picks, though it is deleted only later
        if (alive()) {
            doc->tree->disconnect(dialog);
        }
        if (constraint_dock_ != nullptr) {
            hold_pictures();
            constraint_dock_->hide();
            constraint_dock_->deleteLater();
            constraint_dock_ = nullptr;
        }
        constraint_viewer_ = nullptr;
        if (!alive()) {
            return;
        }
        viewer->drop_picks();
        viewer->set_axis_hover(false);
        if (!state->committed) {
            take_back();
        }
        if (!doc->shown_axes.empty()) {
            doc->shown_axes.clear();
            show_assembly_wireframe(*doc);
        }
    });
    viewer->set_chain_picking(false);
    viewer->set_axis_hover(true);   // a hole, a cylinder or a cone under the cursor shows its axis
    constraint_panel_ = dialog;
    constraint_viewer_ = viewer;
    constraint_dock_ = new QDockWidget(this);
    constraint_dock_->setObjectName(QStringLiteral("constraint_panel"));
    constraint_dock_->setTitleBarWidget(new QWidget(constraint_dock_));
    constraint_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
    constraint_dock_->setWidget(dialog);
    addDockWidget(Qt::RightDockWidgetArea, constraint_dock_);
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), dialog, nullptr, nullptr, Qt::WindowShortcut);
    connect(escape, &QShortcut::activated, dialog, &QDialog::reject);
    dialog->show();
    hint_->setText(title + QCoreApplication::translate("cadcat", ": click an element of the first component, then one of the second"));

    // A constraint that is there: its two elements stand in the fields, its value in the box.
    if (!edit_set.isEmpty()) {
        QJsonObject set, row;
        try {
            if (constraint_row_of(*doc->document, edit_set, edit_row, set, row)) {
                state->replaced = edit_set;
                Element *targets[2] = {&state->first, &state->second};
                const char *sides[2] = {"a", "b"};
                for (int i = 0; i < 2; ++i) {
                    const QJsonObject side = row.value(QLatin1String(sides[i])).toObject();
                    Element element;
                    element.occurrence_path = side.value(QStringLiteral("occurrence")).toString();
                    element.occurrence_name = element.occurrence_path.section(QLatin1Char('/'), -1);
                    element.geometry = side.value(QStringLiteral("geometry")).toObject();
                    element.label = QStringLiteral("%1 %2").arg(element.occurrence_name, word_of(side.value(QStringLiteral("on")).toString()));
                    *targets[i] = element;
                }
                first_edit->setText(state->first.label);
                second_edit->setText(state->second.label);
                first_edit->setProperty("active", false);
                first_edit->style()->unpolish(first_edit);
                first_edit->style()->polish(first_edit);
                const QString error = analyse();   // fills the box with what the two measure now
                say(error, QCoreApplication::translate("cadcat", "Change the value or click another second element"));
                QJsonArray held{state->first.geometry, state->second.geometry};
                viewer->set_held(held);
            }
        } catch (const KernelError &error) {
            say(QString::fromStdString(error.what()), QString());
        }
    }
    connect(value_box, &QDoubleSpinBox::valueChanged, dialog, [state, show] {
        state->dirty = true;
        show();
    });
    connect(orientation, &QComboBox::currentIndexChanged, dialog, [state, show] {
        state->dirty = true;
        show();
    });
}

// Definition... of a row of Constraints: the panel where the product itself holds the constraint, else what it says.
void NgShell::edit_constraint(Doc &doc, const QString &set_uid, int number, const QString &label) {
    try {
        QJsonObject set, row;
        if (!constraint_row_of(*doc.document, set_uid, number, set, row)) {
            return;
        }
        const QString holder = set.value(QStringLiteral("component")).toString();
        if (holder.isEmpty() || holder == QLatin1String("C0")) {
            const QString kind = label.section(QLatin1Char('.'), 0, 0).toLower();
            constraint_dialog(doc, kind == QLatin1String("contact") || kind == QLatin1String("offset") || kind == QLatin1String("angle")
                                       ? kind : QStringLiteral("coincidence"), set_uid, number);
            return;
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    constraint_info(doc, set_uid, number, label);
}

// The components at the top that are chosen: their rows in the tree, else those the picks in the view lie on.
QStringList NgShell::chosen_components(Doc &doc) const {
    const QStringList top = doc.document->top_occurrences();
    QStringList chosen;
    if (doc.tree != nullptr) {
        for (const QModelIndex &row : doc.tree->selected_indexes()) {
            const QString uid = row.data(UidRole).toString();
            if (row.data(KindRole).toString() == QLatin1String("occurrence") && top.contains(uid) && !chosen.contains(uid)) {
                chosen << uid;
            }
        }
    }
    if (chosen.isEmpty() && doc.viewer != nullptr) {
        for (const NgViewer::PickedName &pick : doc.viewer->picked_names()) {
            const QString uid = pick.path.section(QLatin1Char('/'), 0, 0);
            if (top.contains(uid) && !chosen.contains(uid)) {
                chosen << uid;
            }
        }
    }
    return chosen;
}

QStringList NgShell::chosen_constraints(Doc &doc) const {
    QStringList ids;
    if (doc.tree != nullptr && doc.document->is_product()) {
        for (const QModelIndex &row : doc.tree->selected_indexes()) {
            const QString id = row.data(SketchItemRole).toString();
            if (row.data(KindRole).toString() == QLatin1String("constraint") && !id.isEmpty() && !ids.contains(id)) {
                ids << id;
            }
        }
    }
    return ids;
}

// Any number of rows of Constraints at once, as one step to undo: a Fix row frees its component, the others are deleted.
void NgShell::delete_constraints(Doc &doc, const QStringList &ids) {
    try {
        const auto depth = [&doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"document"})")))
                .object().value(QStringLiteral("undo_depth")).toInt();
        };
        const auto run = [&doc](const QJsonObject &command) {
            doc.document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
        };
        const int before = depth();
        QStringList features;   // a set with several rows is deleted once
        for (const QString &id : ids) {
            if (id.startsWith(QLatin1String("ground:"))) {
                run({{QStringLiteral("cmd"), QStringLiteral("ground_occurrence")}, {QStringLiteral("occurrence"), id.mid(7)}, {QStringLiteral("grounded"), false}});
                continue;
            }
            const QString uid = id.startsWith(QLatin1String("rigid:")) ? id.mid(6) : id.section(QLatin1Char('/'), 0, 0);
            if (!features.contains(uid)) {
                features << uid;
            }
        }
        for (const QString &uid : features) {
            run({{QStringLiteral("cmd"), QStringLiteral("delete_feature")}, {QStringLiteral("uid"), uid}});
        }
        if (depth() > before + 1) {
            run({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), before}, {QStringLiteral("label"), QStringLiteral("Delete")}});
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
    doc.viewer->drop_picks();
    doc.constraint_lit = false;
    refresh_document(doc, false);
    rebuild_tree(doc);
    activate_workbench(&doc);
    keep_session(doc);
    update_titles();
}

// Ground: the chosen components stay where they are; when all of them stand so already, they are freed.
void NgShell::fix_component() {
    Doc *doc = active_doc();
    if (doc == nullptr || !doc->document->is_product()) {
        return;
    }
    const QStringList chosen = chosen_components(*doc);
    if (chosen.isEmpty()) {
        hint_->setText(QCoreApplication::translate("cadcat", "Ground: click a component in the view or select it in the tree first"));
        return;
    }
    bool release = true;
    for (const OccurrenceRow &row : occurrences_of(*doc->document)) {
        release = release && (!chosen.contains(row.uid) || row.grounded);
    }
    try {
        for (const QString &uid : chosen) {
            doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("ground_occurrence")}, {QStringLiteral("occurrence"), uid},
                                                             {QStringLiteral("grounded"), !release}}).toJson(QJsonDocument::Compact).toStdString());
        }
        rebuild_tree(*doc);
        refresh_document(*doc, false);
        keep_session(*doc);
        update_titles();
        hint_->setText(release ? QCoreApplication::translate("cadcat", "The component is free again") : QCoreApplication::translate("cadcat", "The component is fixed in space"));
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

// Rigid Group: the chosen components (two or more) move as one.
void NgShell::fix_together() {
    Doc *doc = active_doc();
    if (doc == nullptr || !doc->document->is_product()) {
        return;
    }
    const QStringList uids = chosen_components(*doc);
    if (uids.size() < 2) {
        hint_->setText(QCoreApplication::translate("cadcat", "Rigid Group: select two or more components first (Ctrl adds)"));
        return;
    }
    QJsonArray paths;
    const QVector<OccurrenceRow> rows = occurrences_of(*doc->document);
    for (const QString &uid : uids) {
        for (const OccurrenceRow &row : rows) {
            if (row.uid == uid) {
                paths.append(row.path);
            }
        }
    }
    try {
        const QJsonObject holder = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                       QJsonDocument(QJsonObject{{QStringLiteral("query"), QStringLiteral("joint_holder")}, {QStringLiteral("occurrences"), paths}})
                                           .toJson(QJsonDocument::Compact).toStdString()))).object();
        QJsonArray inside;
        for (const QJsonValue &pick : holder.value(QStringLiteral("picks")).toArray()) {
            inside.append(pick.toObject().value(QStringLiteral("path")).toString());
        }
        doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_rigid_group")}, {QStringLiteral("occurrences"), inside},
                                                         {QStringLiteral("component"), holder.value(QStringLiteral("component")).toString()}})
                                   .toJson(QJsonDocument::Compact).toStdString());
        doc->viewer->drop_picks();
        rebuild_tree(*doc);
        refresh_document(*doc, false);
        keep_session(*doc);
        update_titles();
        hint_->setText(QCoreApplication::translate("cadcat", "Rigid Group: the components move as one"));
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

namespace {

// The row `number` (from 1) of the constraint set `set_uid` as the joints query gives it, and the set itself.
bool constraint_row_of(NgDocument &document, const QString &set_uid, int number, QJsonObject &set, QJsonObject &row) {
    const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"joints"})"))).object();
    for (const QJsonValue &value : answer.value(QStringLiteral("constraints")).toArray()) {
        if (value.toObject().value(QStringLiteral("uid")).toString() != set_uid) {
            continue;
        }
        set = value.toObject();
        for (const QJsonValue &entry : set.value(QStringLiteral("rows")).toArray()) {
            if (entry.toObject().value(QStringLiteral("row")).toInt(1) == number) {
                row = entry.toObject();
                return true;
            }
        }
    }
    return false;
}

} // namespace

void NgShell::light_constraint(Doc &doc, const QString &set_uid, int number) {
    if (doc.viewer == nullptr) {
        return;
    }
    QJsonObject set, row;
    try {
        if (!constraint_row_of(*doc.document, set_uid, number, set, row)) {
            return;
        }
    } catch (const KernelError &) {
        return;
    }
    QJsonArray elements;
    QStringList bodies;
    for (const char *side : {"a", "b"}) {
        const QJsonObject geometry = row.value(QLatin1String(side)).toObject().value(QStringLiteral("geometry")).toObject();
        if (!geometry.isEmpty()) {
            elements.append(geometry);
            bodies << geometry.value(QStringLiteral("body")).toString();
        }
    }
    bodies.removeAll(QString());
    doc.viewer->drop_picks();
    if (!bodies.isEmpty()) {
        doc.viewer->select_bodies(bodies);   // the two parts
    }
    doc.viewer->set_held(elements);          // and the faces, edges or points held against each other
    doc.constraint_lit = true;
}

// A Fix row of the tree: the component it holds in place is lit.
void NgShell::light_fixed(Doc &doc, const QString &occurrence_uid) {
    if (doc.viewer == nullptr) {
        return;
    }
    try {
        QString component;
        for (const OccurrenceRow &row : occurrences_of(*doc.document)) {
            if (row.uid == occurrence_uid) {
                component = row.component;
            }
        }
        QStringList bodies;
        for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"bodies"})"))).array()) {
            if (value.toObject().value(QStringLiteral("component")).toString() == component) {
                bodies << value.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        doc.viewer->drop_picks();
        if (!bodies.isEmpty()) {
            doc.viewer->select_bodies(bodies);
            doc.constraint_lit = true;
        }
    } catch (const KernelError &) {
    }
}

// The window of a constraint row: what is held against what, and whether it holds (read only, the elements stay lit while it is open).
void NgShell::constraint_info(Doc &doc_ref, const QString &set_uid, int number, const QString &label) {
    Doc *doc = &doc_ref;
    QJsonObject set, row;
    try {
        if (!constraint_row_of(*doc->document, set_uid, number, set, row)) {
            return;
        }
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return;
    }
    const auto describe = [doc](const QJsonObject &side) {
        const QJsonObject geometry = side.value(QStringLiteral("geometry")).toObject();
        QString element = side.value(QStringLiteral("on")).toString();
        const QString body = geometry.value(QStringLiteral("body")).toString();
        for (const char *key : {"face", "edge", "vertex"}) {
            const QString name = geometry.value(QLatin1String(key)).toString();
            if (name.isEmpty()) {
                continue;
            }
            element = QString::fromLatin1(key);
            if (QLatin1String(key) == QLatin1String("face")) {
                try {
                    const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                                 QStringLiteral(R"({"query":"faces","body":"%1","limit":10000})").arg(body).toStdString())))
                                                 .object().value(QStringLiteral("faces")).toArray();
                    for (const QJsonValue &face : faces) {
                        for (const QJsonValue &known : face.toObject().value(QStringLiteral("names")).toArray()) {
                            if (known.toString() == name) {
                                element = face.toObject().value(QStringLiteral("surface")).toString() + QCoreApplication::translate("cadcat", " face");
                            }
                        }
                    }
                } catch (const KernelError &) {
                }
            }
            element += QStringLiteral(" %1").arg(name);
        }
        return QStringLiteral("%1 - %2").arg(side.value(QStringLiteral("occurrence")).toString(), element);
    };
    const QString type = row.value(QStringLiteral("type")).toString();
    const QString words = type == QLatin1String("align")                                   ? QCoreApplication::translate("cadcat", "align (coincidence, contact or offset of planes, axes or points)")
                          : type == QLatin1String("insert") || type == QLatin1String("insert_axis") ? QCoreApplication::translate("cadcat", "insert (a circle into a hole)")
                                                                                                   : type;
    QString status = row.value(QStringLiteral("holds")).toBool(true) ? QStringLiteral("holds") : QCoreApplication::translate("cadcat", "does not hold");
    if (!set.value(QStringLiteral("error")).toString().isEmpty()) {
        status = set.value(QStringLiteral("error")).toString();
    }
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Constraint Definition"));
    dialog->setStyleSheet(QStringLiteral("QLabel, QPushButton { font-size: 8pt; } QPushButton { padding: 2px 8px; min-width: 40px; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(4);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    const auto line = [dialog](const QString &text) {
        auto *edit = new QLabel(text, dialog);
        edit->setTextInteractionFlags(Qt::TextSelectableByMouse);
        edit->setWordWrap(true);
        return edit;
    };
    form->addRow(QCoreApplication::translate("cadcat", "Constraint:"), line(label));
    form->addRow(QCoreApplication::translate("cadcat", "Type:"), line(words));
    form->addRow(QCoreApplication::translate("cadcat", "First element:"), line(describe(row.value(QStringLiteral("a")).toObject())));
    form->addRow(QCoreApplication::translate("cadcat", "Held against:"), line(describe(row.value(QStringLiteral("b")).toObject())));
    if (row.contains(QStringLiteral("value")) && !row.value(QStringLiteral("value")).isNull()) {
        form->addRow(QCoreApplication::translate("cadcat", "Value:"), line(QString::number(row.value(QStringLiteral("value")).toDouble(), 'g', 8)));
    }
    form->addRow(QCoreApplication::translate("cadcat", "Status:"), line(status));
    layout->addLayout(form);
    auto *buttons = new QHBoxLayout;
    auto *close = new QPushButton(QCoreApplication::translate("cadcat", "Close"), dialog);
    close->setDefault(true);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);
    connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    connect(dialog, &QDialog::finished, this, [doc, alive] {
        if (alive() && doc->constraint_lit) {
            doc->constraint_lit = false;
            doc->viewer->drop_picks();
        }
    });
    light_constraint(*doc, set_uid, number);
    dialog->show();
}

// Diagnostics (CADCAT_DEBUG_ASM=<log>, optional _SPEC {"a":ref,"b":ref,"row":{...},"component":"C0"}): what the product window knows; with a
// spec, the constraint through the kernel's own query and command.
void NgShell::debug_assembly() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return;
    }
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_ASM"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    const auto ask = [doc](const QString &json) {
        return QString::fromStdString(doc->document->query(json.toStdString()));
    };
    for (const char *query : {R"({"query":"bodies","properties":true})", R"({"query":"joints"})"}) {
        try {
            say(QStringLiteral("%1 -> %2").arg(QString::fromLatin1(query), ask(QString::fromLatin1(query))).left(1800));
        } catch (const KernelError &error) {
            say(QStringLiteral("%1 failed: %2").arg(QString::fromLatin1(query), QString::fromStdString(error.what())));
        }
    }
    for (const OccurrenceRow &row : occurrences_of(*doc->document)) {
        say(QStringLiteral("occurrence %1 %2 path %3 component %4 grounded %5").arg(row.uid, row.name, row.path, row.component).arg(row.grounded));
    }
    for (const QJsonValue &body : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"bodies"})"))).array()) {
        const QString uid = body.toObject().value(QStringLiteral("uid")).toString();
        const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"faces","body":"%1","limit":100})").arg(uid).toStdString()))).object().value(QStringLiteral("faces")).toArray();
        for (const QJsonValue &face : faces) {
            say(QStringLiteral("face %1 %2").arg(uid, QString::fromUtf8(QJsonDocument(face.toObject()).toJson(QJsonDocument::Compact))).left(260));
        }
    }
    for (const QJsonValue &body : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"bodies"})"))).array()) {
        const QString uid = body.toObject().value(QStringLiteral("uid")).toString();
        const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                     QStringLiteral(R"({"query":"faces","body":"%1","limit":100})").arg(uid).toStdString()))).object().value(QStringLiteral("faces")).toArray();
        for (const QJsonValue &face : faces) {
            say(QStringLiteral("face %1 %2").arg(uid, QString::fromUtf8(QJsonDocument(face.toObject()).toJson(QJsonDocument::Compact))).left(260));
        }
    }
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_ASM_SPEC"));
    if (spec_file.open(QIODevice::ReadOnly)) {
        const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
        if (spec.contains(QStringLiteral("planes"))) {
            // The Constraint window given two origin planes: the first component's in the tree, the second's in the picture.
            constraint_dialog(*doc, QStringLiteral("coincidence"));
            QModelIndexList rows;
            const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
                for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                    const QModelIndex child = doc->tree_model->index(r, 0, parent);
                    if (child.data(kKindRole).toString() == QLatin1String("datum")) {
                        rows << child;
                        say(QStringLiteral("datum row %1 key %2 under %3").arg(child.data(Qt::DisplayRole).toString(), child.data(kContextKeyRole).toString(),
                                                                              parent.data(Qt::DisplayRole).toString()));
                    }
                    walk(child);
                }
            };
            walk(QModelIndex());
            const auto pause = [] {
                QEventLoop loop;
                QTimer::singleShot(700, &loop, &QEventLoop::quit);
                loop.exec();
            };
            const auto told = [&] {
                if (constraint_dock_ == nullptr) {
                    return;
                }
                for (const QLineEdit *edit : constraint_dock_->findChildren<QLineEdit *>()) {
                    say(QStringLiteral("field: ") + edit->text());
                }
                for (const QLabel *label : constraint_dock_->findChildren<QLabel *>()) {
                    if (!label->text().isEmpty()) {
                        say(QStringLiteral("label: ") + label->text());
                    }
                }
            };
            const int pick = spec.value(QStringLiteral("row_a")).toInt();
            if (pick < rows.size()) {
                emit doc->tree->selection_changed(rows.at(pick));
                pause();
            }
            const QString key = spec.value(QStringLiteral("view_b")).toString();
            if (!key.isEmpty()) {
                emit doc->viewer->body_picked(key);
            } else if (const int other = spec.value(QStringLiteral("row_b")).toInt(); other < rows.size()) {
                emit doc->tree->selection_changed(rows.at(other));
            }
            pause();
            told();
            for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"joints"})")))
                     .object().value(QStringLiteral("constraints")).toArray()) {
                const QJsonObject set = value.toObject();
                say(QStringLiteral("set %1 %2 %3 %4").arg(set.value(QStringLiteral("name")).toString(), set.value(QStringLiteral("state")).toString(),
                                                          set.value(QStringLiteral("error")).toString().left(80),
                                                          QString::fromUtf8(QJsonDocument(set.value(QStringLiteral("rows")).toArray()).toJson(QJsonDocument::Compact)).left(330)));
            }
            doc->viewer->dump_to(spec.value(QStringLiteral("picture")).toString());
            return;
        }
        if (spec.contains(QStringLiteral("pick_a"))) {
            // The Constraint window driven with two replayed clicks on round faces: what it says and the axes it draws.
            constraint_dialog(*doc, QStringLiteral("coincidence"));
            for (const char *key : {"pick_a", "pick_b"}) {
                NgViewer::PickedName pick;
                pick.body = spec.value(QLatin1String(key)).toObject().value(QStringLiteral("body")).toString();
                pick.kind = QStringLiteral("face");
                pick.name = spec.value(QLatin1String(key)).toObject().value(QStringLiteral("face")).toString();
                doc->viewer->replay(pick);
                QCoreApplication::processEvents();
                say(QStringLiteral("after %1: %2 axes drawn").arg(QLatin1String(key)).arg(doc->shown_axes.size()));
                for (const NgViewer::ConstructionItem &axis : doc->shown_axes) {
                    say(QStringLiteral("  axis %1 from %2,%3,%4 along %5,%6,%7 t %8..%9").arg(axis.uid).arg(axis.a[0]).arg(axis.a[1]).arg(axis.a[2])
                            .arg(axis.b[0]).arg(axis.b[1]).arg(axis.b[2]).arg(axis.t0).arg(axis.t1));
                }
            }
            for (QDialog *dialog : findChildren<QDialog *>()) {
                if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Constraint Definition"))) {
                    for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
                        say(QStringLiteral("field: %1 visible %2").arg(edit->text()).arg(edit->isVisible()));
                    }
                    for (QDoubleSpinBox *box : dialog->findChildren<QDoubleSpinBox *>()) {
                        say(QStringLiteral("number box visible: %1").arg(box->isVisible()));
                    }
                    for (QComboBox *box : dialog->findChildren<QComboBox *>()) {
                        say(QStringLiteral("combo box visible: %1").arg(box->isVisible()));
                    }
                    for (QLabel *label : dialog->findChildren<QLabel *>()) {
                        if (!label->text().isEmpty() && !label->text().endsWith(QLatin1Char(':'))) {
                            say(QStringLiteral("label: %1").arg(label->text()));
                        }
                    }
                    dialog->close();
                }
            }
            QCoreApplication::processEvents();
            say(QStringLiteral("after closing: %1 axes drawn").arg(doc->shown_axes.size()));
            log.close();
            QCoreApplication::exit(0);
            return;
        }
        try {
            const QJsonObject asked{{QStringLiteral("query"), QStringLiteral("constraint_row")}, {QStringLiteral("a"), spec.value(QStringLiteral("a"))},
                                    {QStringLiteral("b"), spec.value(QStringLiteral("b"))},
                                    {QStringLiteral("component"), spec.value(QStringLiteral("component"))}};
            say(QStringLiteral("constraint_row -> %1").arg(ask(QString::fromUtf8(QJsonDocument(asked).toJson(QJsonDocument::Compact)))));
            const QJsonObject added{{QStringLiteral("cmd"), QStringLiteral("add_constraint_set")}, {QStringLiteral("rows"), QJsonArray{spec.value(QStringLiteral("row"))}},
                                    {QStringLiteral("component"), spec.value(QStringLiteral("component"))}};
            say(QStringLiteral("add_constraint_set -> %1").arg(QString::fromStdString(doc->document->command(QJsonDocument(added).toJson(QJsonDocument::Compact).toStdString()))));
            doc->document->command(R"({"cmd":"ground_occurrence","occurrence":"O1","grounded":true})");
            if (spec.contains(QStringLiteral("row2"))) {
                const QJsonObject second{{QStringLiteral("cmd"), QStringLiteral("add_constraint_set")}, {QStringLiteral("rows"), QJsonArray{spec.value(QStringLiteral("row2"))}},
                                         {QStringLiteral("component"), spec.value(QStringLiteral("component2"))}};
                say(QStringLiteral("add_constraint_set 2 -> %1").arg(QString::fromStdString(doc->document->command(QJsonDocument(second).toJson(QJsonDocument::Compact).toStdString()))));
            }
            if (spec.contains(QStringLiteral("marker_test"))) {
                // Define In Work Object on the first constraint: the second is rolled back, a new one goes in below the first.
                const auto timeline = [&] {
                    QStringList rows;
                    const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object();
                    for (const QJsonValue &value : answer.value(QStringLiteral("features")).toArray()) {
                        rows << value.toObject().value(QStringLiteral("uid")).toString() + QLatin1Char(':') + value.toObject().value(QStringLiteral("type")).toString() + QLatin1Char(':')
                                    + value.toObject().value(QStringLiteral("status")).toString();
                    }
                    return QStringLiteral("marker %1 | %2").arg(answer.value(QStringLiteral("marker")).toInt()).arg(rows.join(QStringLiteral(", ")));
                };
                say(QStringLiteral("timeline before: %1").arg(timeline()));
                const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray();
                int first = -1;
                for (int i = 0; i < rows.size(); ++i) {
                    if (rows.at(i).toObject().value(QStringLiteral("type")).toString() == QLatin1String("constraint_set") && first < 0) {
                        first = i;
                    }
                }
                doc->document->command(QStringLiteral(R"({"cmd":"set_marker","position":%1})").arg(first + 1).toStdString());
                say(QStringLiteral("timeline at the first: %1").arg(timeline()));
                const QJsonObject third{{QStringLiteral("cmd"), QStringLiteral("add_constraint_set")}, {QStringLiteral("rows"), QJsonArray{spec.value(QStringLiteral("row2"))}},
                                        {QStringLiteral("component"), spec.value(QStringLiteral("component2"))}};
                say(QStringLiteral("add below -> %1").arg(QString::fromStdString(doc->document->command(QJsonDocument(third).toJson(QJsonDocument::Compact).toStdString()))).left(200));
                say(QStringLiteral("timeline after add: %1").arg(timeline()));
                rebuild_tree(*doc);
                const std::function<void(const QModelIndex &, int)> show = [&](const QModelIndex &parent, int level) {
                    for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                        const QModelIndex index = doc->tree_model->index(r, 0, parent);
                        if (index.data(Qt::UserRole).toString().contains(QLatin1String("constraint"))) {
                            say(QStringLiteral("tree %1%2 [%3]").arg(QString(2 * level, QLatin1Char(' ')), index.data(Qt::DisplayRole).toString(), index.data(Qt::UserRole).toString()));
                        }
                        show(index, level + 1);
                    }
                };
                show(QModelIndex(), 0);
            }
            say(QStringLiteral("bodies after -> %1").arg(ask(QStringLiteral(R"({"query":"bodies","properties":true})"))).left(1800));
            say(QStringLiteral("joints after -> %1").arg(ask(QStringLiteral(R"({"query":"joints"})"))).left(2500));
            const QJsonArray worlds = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})"))).object().value(QStringLiteral("occurrences")).toArray();
            const std::function<void(const QJsonArray &)> show = [&](const QJsonArray &list) {
                for (const QJsonValue &value : list) {
                    const QJsonObject o = value.toObject();
                    const QJsonArray world = o.value(QStringLiteral("world")).toArray();
                    QStringList rows;
                    for (const QJsonValue &row : world) {
                        QStringList cells;
                        for (const QJsonValue &cell : row.toArray()) {
                            cells << QString::number(cell.toDouble(), 'f', 3);
                        }
                        rows << cells.join(QLatin1Char(' '));
                    }
                    say(QStringLiteral("world %1: %2").arg(o.value(QStringLiteral("name")).toString(), rows.join(QStringLiteral(" | "))));
                    show(o.value(QStringLiteral("children")).toArray());
                }
            };
            show(worlds);
            rebuild_tree(*doc);
            const QString set_uid = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"joints"})"))).object()
                                        .value(QStringLiteral("constraints")).toArray().at(0).toObject().value(QStringLiteral("uid")).toString();
            constraint_info(*doc, set_uid, 1, QCoreApplication::translate("cadcat", "Coincidence.1 (test)"));
            for (QDialog *dialog : findChildren<QDialog *>()) {
                if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Constraint Definition"))) {
                    for (QLabel *label : dialog->findChildren<QLabel *>()) {
                        say(QStringLiteral("info: %1").arg(label->text()));
                    }
                }
            }
            say(QStringLiteral("lit: %1").arg(doc->constraint_lit));
            const std::function<void(const QModelIndex &, int)> walk = [&](const QModelIndex &parent, int level) {
                for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                    const QModelIndex index = doc->tree_model->index(r, 0, parent);
                    say(QStringLiteral("tree %1%2  [%3]").arg(QString(2 * level, QLatin1Char(' ')), index.data(Qt::DisplayRole).toString(), index.data(Qt::UserRole).toString()));
                    walk(index, level + 1);
                }
            };
            walk(QModelIndex(), 0);
        } catch (const KernelError &error) {
            say(QStringLiteral("failed: %1").arg(QString::fromStdString(error.what())));
        }
    }
    log.close();
    QCoreApplication::exit(0);
}

// Diagnostics (CADCAT_DEBUG_ASMAXIS=<log>, _SPEC {"dir":"<folder>","a":"<part file>","b":"<part file>"}): two parts get an axis each (the first round face), a product links
// both, the Constraint window takes the two axes from the tree, Preview, then where the components are.
void NgShell::debug_asm_axis() {
    QFile log(qEnvironmentVariable("CADCAT_DEBUG_ASMAXIS"));
    log.open(QIODevice::WriteOnly | QIODevice::Text);
    const auto say = [&log](const QString &text) {
        log.write(text.toUtf8() + '\n');
        log.flush();
    };
    QFile spec_file(qEnvironmentVariable("CADCAT_DEBUG_ASMAXIS_SPEC"));
    spec_file.open(QIODevice::ReadOnly);
    const QJsonObject spec = QJsonDocument::fromJson(spec_file.readAll()).object();
    const QString folder = spec.value(QStringLiteral("dir")).toString();
    QStringList files, axes;
    QString product_file;
    try {
        for (const char *side : {"a", "b"}) {
            const QString source = spec.value(QLatin1String(side)).toString();
            std::unique_ptr<NgDocument> part = NgDocument::open(source.toStdString());
            const QString body = QJsonDocument::fromJson(QByteArray::fromStdString(part->query(R"({"query":"bodies"})"))).array().at(0).toObject().value(QStringLiteral("uid")).toString();
            QString face;
            for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(part->query(QStringLiteral(R"({"query":"faces","body":"%1","limit":1000})").arg(body).toStdString())))
                                               .object().value(QStringLiteral("faces")).toArray()) {
                if (face.isEmpty() && value.toObject().value(QStringLiteral("surface")).toString() == QLatin1String("cylinder")) {
                    face = value.toObject().value(QStringLiteral("names")).toArray().at(0).toString();
                }
            }
            const QJsonObject def{{QStringLiteral("type"), QStringLiteral("construction_axis")},
                                  {QStringLiteral("definition"), QJsonObject{{QStringLiteral("type"), QStringLiteral("circular_face")},
                                                                             {QStringLiteral("face"), QJsonObject{{QStringLiteral("body"), body}, {QStringLiteral("face"), face}}}}}};
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(part->command(
                QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}).toJson(QJsonDocument::Compact).toStdString()))).object();
            say(QStringLiteral("axis in %1 on %2: uid %3 error '%4'").arg(QFileInfo(source).fileName(), face, result.value(QStringLiteral("uid")).toString(), result.value(QStringLiteral("error")).toString()));
            axes << result.value(QStringLiteral("uid")).toString();
            const QString target = QDir(folder).filePath(QStringLiteral("%1_ax%2").arg(QLatin1String(side), QFileInfo(source).fileName()));
            part->save_as(target.toStdString());
            files << target;
        }
        std::unique_ptr<NgDocument> product = NgDocument::new_product();
        for (const QString &file : files) {
            product->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("insert_component")}, {QStringLiteral("path"), file}, {QStringLiteral("link"), true}})
                                 .toJson(QJsonDocument::Compact).toStdString());
        }
        product_file = QDir(folder).filePath(QStringLiteral("axes.mitproduct"));
        product->save_as(product_file.toStdString());
    } catch (const KernelError &error) {
        say(QStringLiteral("failed: %1").arg(QString::fromStdString(error.what())));
        log.close();
        QCoreApplication::exit(0);
        return;
    }
    openPath(product_file);
    Doc *doc = active_doc();
    if (doc == nullptr || !doc->document->is_product()) {
        say(QStringLiteral("the product did not open"));
        log.close();
        QCoreApplication::exit(0);
        return;
    }
    rebuild_tree(*doc);
    const std::function<void(const QModelIndex &, int)> walk = [&](const QModelIndex &parent, int level) {
        for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
            const QModelIndex index = doc->tree_model->index(r, 0, parent);
            say(QStringLiteral("tree %1%2  [%3 | %4]").arg(QString(2 * level, QLatin1Char(' ')), index.data(Qt::DisplayRole).toString(), index.data(Qt::UserRole).toString(),
                                                         index.data(Qt::UserRole + 8).toString().right(40)));
            walk(index, level + 1);
        }
    };
    walk(QModelIndex(), 0);
    constraint_dialog(*doc, QStringLiteral("coincidence"));
    for (const QString &axis : axes) {
        QModelIndex found;
        const std::function<void(const QModelIndex &)> search = [&](const QModelIndex &parent) {
            for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                const QModelIndex index = doc->tree_model->index(r, 0, parent);
                if (index.data(Qt::UserRole + 8).toString().endsWith(QLatin1Char('|') + axis) && !found.isValid() && !files.isEmpty()) {
                    found = index;
                }
                search(index);
            }
        };
        search(QModelIndex());
        say(QStringLiteral("axis %1 row: %2").arg(axis, found.isValid() ? found.data(Qt::DisplayRole).toString() : QStringLiteral("none")));
        if (found.isValid()) {
            emit doc->tree->selection_changed(found);
            QCoreApplication::processEvents();
        }
    }
    for (QDialog *dialog : findChildren<QDialog *>()) {
        if (dialog->isVisible() && shown_as(dialog->windowTitle(), QStringLiteral("Constraint Definition"))) {
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (shown_as(button->text(), QStringLiteral("Preview"))) {
                    button->click();
                }
            }
            QCoreApplication::processEvents();
            for (QLineEdit *edit : dialog->findChildren<QLineEdit *>()) {
                say(QStringLiteral("field: %1").arg(edit->text()));
            }
            for (QLabel *label : dialog->findChildren<QLabel *>()) {
                if (!label->text().isEmpty() && !label->text().endsWith(QLatin1Char(':'))) {
                    say(QStringLiteral("label: %1").arg(label->text()));
                }
            }
        }
    }
    for (const QJsonValue &occurrence : QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})"))).object().value(QStringLiteral("occurrences")).toArray()) {
        const QJsonArray world = occurrence.toObject().value(QStringLiteral("world")).toArray();
        say(QStringLiteral("%1 at %2 %3 %4").arg(occurrence.toObject().value(QStringLiteral("name")).toString())
                .arg(world.at(0).toArray().at(3).toDouble()).arg(world.at(1).toArray().at(3).toDouble()).arg(world.at(2).toArray().at(3).toDouble()));
    }
    say(QStringLiteral("joints -> %1").arg(QString::fromStdString(doc->document->query(R"({"query":"joints"})"))).left(1500));
    log.close();
    QCoreApplication::exit(0);
}

} // namespace cadcat
