// SPDX-License-Identifier: MIT
//
// The classic Draft Definition (Basic Draft): Angle, Face(s) to draft, the Neutral Element, the Pulling Direction, Propagation (None / Smooth), Reverse and
// Draft both sides. The fields are the classic: a click in a field makes it the active one (drawn lit) and the next click in the view (a face, or a plane
// of the part: the origin planes, a plane made with the Wireframe bar - also picked in the tree) goes into it. Faces already picked when the command
// starts go into Face(s) to draft. The kernel's `draft` turns the faces about their intersection with the neutral plane, pulling along its normal (or
// from a neutral face into its material); a Pulling Direction picked (a face's outward normal, a plane's normal) only decides `flip`. The parting
// element, "Selection by neutral face" and Draft Form are left out (the kernel has no parting line draft).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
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
#include <QPushButton>
#include <QSet>
#include <QStyle>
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

} // namespace

void NgShell::insert_draft() {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        draft_dialog(*doc, QString());
    }
}

void NgShell::draft_dialog(Doc &doc_ref, const QString &edit_uid) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    close_form();   // a form before this one takes its preview back first
    // An element of the neutral or the pulling field: a face of a body, or a plane (an origin plane "xy", "yz", "zx", or a plane feature's uid).
    struct Element {
        QString body;   // a face: its body and name
        QString face;
        QString plane;  // a plane: the kernel's name for it
        bool empty() const { return face.isEmpty() && plane.isEmpty(); }
    };
    struct State {
        QStringList faces;           // the faces to draft
        QString body;
        Element neutral;
        Element pulling;             // optional: decides the direction, else the pulling is from the neutral element
        QSet<QString> seen;          // the picks already taken from the view
        int active = 0;              // the field a click in the view goes into: 0 faces, 1 neutral, 2 pulling
        QJsonObject old_def;
        QJsonValue angle_value;      // the angle as the feature has it (a number in radians, or the name of a parameter)
        double angle_number = -1;    // and its value in degrees: left as it is, the parameter stays
        QString made;
        bool preview = false;
        bool dirty = true;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };

    double angle = 5.0;
    bool smooth = true, reverse = false, both = false, parting = false;
    if (!edit_uid.isEmpty()) {
        try {
            state->old_def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        const QJsonObject &def = state->old_def;
        state->body = def.value(QStringLiteral("body")).toString();
        for (const QJsonValue &face : def.value(QStringLiteral("faces")).toArray()) {
            state->faces << face.toString();
        }
        smooth = def.value(QStringLiteral("tangent_chain")).toBool(true);
        reverse = def.value(QStringLiteral("flip")).toBool(false);
        both = def.value(QStringLiteral("symmetric")).toBool(false);
        // Parting = Neutral: the faces are split at the neutral plane (the kernel's symmetric draft, or a draft with a second angle that is next to nothing: one side only)
        parting = both || (def.contains(QStringLiteral("angle2")) && !def.value(QStringLiteral("angle2")).isNull());
        const QJsonValue plane = def.value(QStringLiteral("plane"));
        if (plane.isObject()) {
            state->neutral.body = plane.toObject().value(QStringLiteral("body")).toString();
            state->neutral.face = plane.toObject().value(QStringLiteral("face")).toString();
        } else if (plane.isString()) {
            state->neutral.plane = plane.toString();
        }
        state->angle_value = def.value(QStringLiteral("angle"));
        double radians = M_PI / 36.0;
        if (state->angle_value.isString()) {
            for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
                if (p.toObject().value(QStringLiteral("name")).toString() == state->angle_value.toString()) {
                    radians = p.toObject().value(QStringLiteral("value")).toDouble(radians);
                }
            }
        } else {
            radians = state->angle_value.toDouble(radians);
        }
        angle = state->angle_number = radians * 180.0 / M_PI;
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Draft Definition"));
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    auto *layout = new QVBoxLayout(dialog);
    dialog->setProperty("previews_in_document", true);
    auto *heading = new QLabel(dialog->windowTitle(), dialog);
    heading->setStyleSheet(QStringLiteral("font-weight: 600;"));
    layout->addWidget(heading);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    auto *angle_box = new QDoubleSpinBox(dialog);
    angle_box->setRange(-89.9, 89.9);
    angle_box->setDecimals(2);
    angle_box->setSuffix(QStringLiteral(" deg"));
    angle_box->setValue(angle);
    form->addRow(QCoreApplication::translate("cadcat", "Angle:"), angle_box);

    const auto make_field = [dialog](const QString &placeholder) {
        auto *edit = new QLineEdit(dialog);
        edit->setReadOnly(true);
        edit->setPlaceholderText(placeholder);
        edit->setProperty("active", false);
        return edit;
    };
    auto *faces_edit = make_field(QCoreApplication::translate("cadcat", "click here, then the faces to draft"));
    auto *clear = new QPushButton(QCoreApplication::translate("cadcat", "Clear"), dialog);
    clear->setToolTip(QCoreApplication::translate("cadcat", "Forget the picked faces"));
    auto *faces_row = new QHBoxLayout;
    faces_row->addWidget(faces_edit, 1);
    faces_row->addWidget(clear);
    form->addRow(QCoreApplication::translate("cadcat", "Face(s) to draft:"), faces_row);

    auto *neutral_edit = make_field(QCoreApplication::translate("cadcat", "click here, then a plane or a face"));
    neutral_edit->setObjectName(QStringLiteral("draft_neutral"));
    form->addRow(QCoreApplication::translate("cadcat", "Neutral element:"), neutral_edit);
    auto *pulling_edit = make_field(QCoreApplication::translate("cadcat", "none: from the neutral element"));
    pulling_edit->setToolTip(QCoreApplication::translate("cadcat", "Click here, then a plane or a face: the direction the part is pulled in (a face's outward normal, a plane's normal)"));
    form->addRow(QCoreApplication::translate("cadcat", "Pulling direction:"), pulling_edit);

    auto *propagation = new QComboBox(dialog);
    propagation->addItems({QCoreApplication::translate("cadcat", "None"), QCoreApplication::translate("cadcat", "Smooth")});
    propagation->setCurrentIndex(smooth ? 1 : 0);
    form->addRow(QCoreApplication::translate("cadcat", "Propagation:"), propagation);

    auto *reverse_box = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse the pulling direction"), dialog);
    reverse_box->setChecked(reverse);
    layout->addWidget(reverse_box);
    auto *parting_box = new QCheckBox(QCoreApplication::translate("cadcat", "Parting = Neutral"), dialog);
    parting_box->setChecked(parting);
    parting_box->setToolTip(QCoreApplication::translate("cadcat", "The neutral plane splits the faces and only the part on the pulling side is drafted (Reverse takes the other side). Without it the whole face turns about the neutral plane."));
    layout->addWidget(parting_box);
    auto *both_box = new QCheckBox(QCoreApplication::translate("cadcat", "Draft both sides"), dialog);
    both_box->setChecked(both);
    both_box->setEnabled(parting);
    both_box->setToolTip(QCoreApplication::translate("cadcat", "Both parts of the split faces lean away from the neutral plane by the angle"));
    layout->addWidget(both_box);
    connect(parting_box, &QCheckBox::toggled, both_box, &QCheckBox::setEnabled);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);

    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    ok->setDefault(true);
    ok->setObjectName(QStringLiteral("form_ok"));
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    buttons->addWidget(preview);
    layout->addLayout(buttons);
    layout->addStretch();   // in the panel on the right the form stays at the top

    // What a field shows for an element.
    const auto describe = [doc, query](const Element &element) -> QString {
        if (!element.face.isEmpty()) {
            // by the feature that made the body ("Extrude.1\Face"), not by the kernel's name of the face
            QString name = element.body;
            try {
                name = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(element.body.section(QLatin1Char('.'), 0, 0))).object().value(QStringLiteral("name")).toString(name);
            } catch (const KernelError &) {
            }
            return QStringLiteral("%1\\Face").arg(name);
        }
        if (element.plane.isEmpty()) {
            return QString();
        }
        if (element.plane == QLatin1String("xy") || element.plane == QLatin1String("yz") || element.plane == QLatin1String("zx")) {
            return QCoreApplication::translate("cadcat", "%1 plane").arg(element.plane);
        }
        try {
            const QString name = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(element.plane)).object().value(QStringLiteral("name")).toString();
            return QCoreApplication::translate("cadcat", "Plane %1").arg(name.isEmpty() ? element.plane : name);
        } catch (const KernelError &) {
            return QCoreApplication::translate("cadcat", "Plane %1").arg(element.plane);
        }
    };
    const auto show = [state, faces_edit, neutral_edit, pulling_edit, describe] {
        faces_edit->setText(state->faces.isEmpty() ? QString() : QCoreApplication::translate("cadcat", "%1 face(s)").arg(state->faces.size()));
        neutral_edit->setText(describe(state->neutral));
        pulling_edit->setText(describe(state->pulling));
    };
    // The active field is drawn lit; the planes under the cursor light up while a plane is wanted.
    const auto set_active = [state, viewer, faces_edit, neutral_edit, pulling_edit](int which) {
        state->active = which;
        const std::array<QLineEdit *, 3> fields{faces_edit, neutral_edit, pulling_edit};
        for (int i = 0; i < 3; ++i) {
            fields[i]->setProperty("active", i == which);
            fields[i]->style()->unpolish(fields[i]);
            fields[i]->style()->polish(fields[i]);
        }
        viewer->set_plane_hover(which != 0);
    };
    show();
    faces_edit->installEventFilter(new ClickFilter(dialog, [set_active] { set_active(0); }));
    neutral_edit->installEventFilter(new ClickFilter(dialog, [set_active] { set_active(1); }));
    pulling_edit->installEventFilter(new ClickFilter(dialog, [set_active] { set_active(2); }));
    set_active(state->neutral.empty() && !state->faces.isEmpty() ? 1 : 0);

    // A face picked in the view goes into the active field; a plane (a click on it, or its row in the tree) into the neutral or the pulling field.
    const auto take_picks = [state, viewer, status, show, set_active] {
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            if (name.kind != QLatin1String("face")) {
                continue;
            }
            const QString key = name.body + QLatin1Char('|') + name.name;
            if (state->seen.contains(key)) {
                continue;
            }
            state->seen.insert(key);
            if (state->active != 0) {
                (state->active == 1 ? state->neutral : state->pulling) = Element{name.body, name.name, QString()};
                state->dirty = true;
                if (state->active == 1 && state->pulling.empty()) {
                    set_active(0);
                }
                continue;
            }
            if (!state->body.isEmpty() && state->body != name.body) {
                status->setText(QCoreApplication::translate("cadcat", "A draft works on one body: that face belongs to another one"));
                continue;
            }
            if (state->neutral.face == name.name && state->neutral.body == name.body) {
                continue;   // the neutral face is not drafted
            }
            state->body = name.body;
            if (!state->faces.contains(name.name)) {
                state->faces << name.name;
                state->dirty = true;
            }
        }
        show();
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    doc->plane_listener = [state, show, set_active](const QString &plane) {
        if (state->active == 0) {
            state->neutral = Element{QString(), QString(), plane};   // a plane clicked with no plane field active: it is the neutral element
        } else {
            (state->active == 1 ? state->neutral : state->pulling) = Element{QString(), QString(), plane};
        }
        state->dirty = true;
        if (state->active == 1 && state->pulling.empty()) {
            set_active(0);
        }
        show();
    };
    connect(clear, &QPushButton::clicked, dialog, [state, viewer, show] {
        state->faces.clear();
        if (state->old_def.isEmpty()) {
            state->body.clear();
        }
        state->seen.clear();
        state->dirty = true;
        viewer->drop_picks();
        show();
    });
    connect(angle_box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
    connect(propagation, &QComboBox::currentIndexChanged, dialog, [state] { state->dirty = true; });
    connect(reverse_box, &QCheckBox::toggled, dialog, [state] { state->dirty = true; });
    connect(both_box, &QCheckBox::toggled, dialog, [state] { state->dirty = true; });
    connect(parting_box, &QCheckBox::toggled, dialog, [state] { state->dirty = true; });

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
        state->made.clear();
        refresh_document(*doc, false);
    };
    // The direction an element gives: a plane's normal, a planar face's outward normal (what the pull is measured along); nothing when it is not flat.
    const auto direction_of = [doc, viewer, query](const Element &element, bool into_material) -> std::optional<Vec> {
        Vec n{0, 0, 0};
        if (!element.face.isEmpty()) {
            const QJsonArray faces = query(QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"limit":100000})").arg(element.body)).object()
                                         .value(QStringLiteral("faces")).toArray();
            for (const QJsonValue &value : faces) {
                const QJsonObject face = value.toObject();
                bool mine = false;
                for (const QJsonValue &name : face.value(QStringLiteral("names")).toArray()) {
                    mine = mine || name.toString() == element.face;
                }
                const QJsonArray normal = face.value(QStringLiteral("normal")).toArray();
                if (mine && normal.size() == 3) {
                    for (int k = 0; k < 3; ++k) {
                        n[k] = normal.at(k).toDouble() * (into_material ? -1.0 : 1.0);
                    }
                    return n;
                }
            }
            return std::nullopt;
        }
        if (element.plane == QLatin1String("xy")) {
            return Vec{0, 0, 1};
        }
        if (element.plane == QLatin1String("yz")) {
            return Vec{1, 0, 0};
        }
        if (element.plane == QLatin1String("zx")) {
            return Vec{0, 1, 0};
        }
        for (const NgViewer::ConstructionItem &item : viewer->construction_items()) {
            if (item.uid == element.plane && item.kind == QLatin1String("plane")) {
                return Vec{item.b[1] * item.c[2] - item.b[2] * item.c[1], item.b[2] * item.c[0] - item.b[0] * item.c[2], item.b[0] * item.c[1] - item.b[1] * item.c[0]};
            }
        }
        (void)doc;
        return std::nullopt;
    };
    // The draft as the dialog stands, made in the kernel: "" when it worked, else what the kernel said.
    const auto apply = [this, doc, state, angle_box, propagation, reverse_box, parting_box, both_box, edit_uid, alive, take_back, viewer, direction_of]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->faces.isEmpty() || state->body.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Pick the faces to draft: click the Face(s) to draft field, then the faces in the view");
        }
        if (std::abs(angle_box->value()) < 1e-6) {
            return QCoreApplication::translate("cadcat", "The angle must not be zero");
        }
        if (state->neutral.empty()) {
            return QCoreApplication::translate("cadcat", "Pick the neutral element: click the Neutral element field, then a plane or a face");
        }
        QJsonValue plane;
        if (!state->neutral.face.isEmpty()) {
            plane = QJsonObject{{QStringLiteral("body"), state->neutral.body}, {QStringLiteral("face"), state->neutral.face}};
        } else {
            plane = state->neutral.plane;
        }
        // The pulling is along the neutral plane's normal, or from a neutral face into its material; a Pulling direction picked turns it the other way when it points against that.
        bool flip = reverse_box->isChecked();
        if (!state->pulling.empty()) {
            const std::optional<Vec> wanted = direction_of(state->pulling, false);
            const std::optional<Vec> natural = direction_of(state->neutral, !state->neutral.face.isEmpty());
            if (!wanted || !natural) {
                return QCoreApplication::translate("cadcat", "The pulling direction and the neutral element must be planes or flat faces");
            }
            const double dot = (*wanted)[0] * (*natural)[0] + (*wanted)[1] * (*natural)[1] + (*wanted)[2] * (*natural)[2];
            flip = flip != (dot < 0.0);
        }
        take_back();
        // an angle left as it was stays the parameter it is; a new one is a number (radians)
        const bool unchanged = state->angle_value.isString() && std::abs(angle_box->value() - state->angle_number) < 1e-9;
        QJsonObject def = state->old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("draft")}} : state->old_def;
        def.insert(QStringLiteral("body"), state->body);
        def.insert(QStringLiteral("faces"), QJsonArray::fromStringList(state->faces));
        def.insert(QStringLiteral("plane"), plane);
        def.insert(QStringLiteral("angle"), unchanged ? state->angle_value : QJsonValue(angle_box->value() * M_PI / 180.0));
        // The kernel drafts the faces whole about the plane; split at it (symmetric) they lean away on both sides; a second angle next to nothing leaves the other part as it is.
        const bool split = parting_box->isChecked();
        def.insert(QStringLiteral("symmetric"), split && both_box->isChecked());
        def.remove(QStringLiteral("angle2"));
        if (split && !both_box->isChecked()) {
            def.insert(QStringLiteral("angle2"), 1e-9);
        }
        def.insert(QStringLiteral("flip"), flip);
        def.insert(QStringLiteral("tangent_chain"), propagation->currentIndex() == 1);
        const QJsonObject command = edit_uid.isEmpty()
                                        ? QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}}
                                        : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid}, {QStringLiteral("def"), def}};
        const auto features = [doc] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object()
                .value(QStringLiteral("features")).toArray().size();
        };
        try {
            const int before = features();
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
            const QString error = result.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                if (features() > before || !edit_uid.isEmpty()) {
                    doc->document->command(R"({"cmd":"undo"})");   // a failed draft leaves nothing behind
                }
                refresh_document(*doc, false);
                const QJsonObject notice = result.value(QStringLiteral("error_notice")).toObject();
                QString words = notice.value(QStringLiteral("message")).toString();
                if (words.isEmpty()) {
                    words = error;
                }
                std::vector<NgViewer::Place> places;
                for (const QJsonValue &value : notice.value(QStringLiteral("places")).toArray()) {
                    const QJsonObject place = value.toObject();
                    places.push_back({place.value(QStringLiteral("kind")).toString(), place.value(QStringLiteral("body")).toString(),
                                      place.value(QStringLiteral("name")).toString()});
                }
                if (viewer != nullptr) {
                    viewer->set_places(places);
                }
                return words + (places.empty() ? QString() : QCoreApplication::translate("cadcat", "\n(The elements it is about are red in the view.)"))
                       + QCoreApplication::translate("cadcat", "\nTry a smaller angle, the other Propagation, or Reverse.");
            }
            if (viewer != nullptr) {
                viewer->set_places({});
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            if (placed >= 0) {
                text = text.left(placed);
            }
            return text;
        }
        return QString();
    };

    connect(preview, &QPushButton::clicked, dialog, [apply, status] {
        const QString error = apply();
        status->setStyleSheet(error.isEmpty() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the draft as it would be") : error);
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, status, state, doc, edit_uid, alive] {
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
            if (edit_uid.isEmpty() && !state->made.isEmpty()) {
                doc->feature_body.insert(state->made, state->body);   // the body the tree files it under
            }
            // what the program writes beside the design belongs to the command's Undo step
            into_last_step(*doc, [this, doc] { save_part_state(*doc); });
            refresh_document(*doc, false);
            activate_workbench(doc);
            hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Draft added") : QCoreApplication::translate("cadcat", "Draft edited"));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, dialog, doc, state, viewer, alive, take_back] {
        if (alive()) {
            QObject::disconnect(viewer, nullptr, dialog, nullptr);   // a closed form hears no more clicks
            doc->plane_listener = nullptr;
            viewer->set_plane_hover(false);
            viewer->set_chain_picking(false);
            viewer->drop_picks();
            viewer->set_places({});
            if (!state->committed) {
                take_back();   // Cancel or the window's close: what Preview made goes
            }
        }
    });

    if (edit_uid.isEmpty()) {
        take_picks();   // what is already picked when the command starts goes straight into the list of faces
        set_active(state->faces.isEmpty() ? 0 : 1);   // with faces in hand the neutral element is next
    }
    viewer->set_chain_picking(true);   // every click adds: no Ctrl needed for the next face
    dock_form(dialog);   // not modal: the faces are picked meanwhile
}

} // namespace cadcat
