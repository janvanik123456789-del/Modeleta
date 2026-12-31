// SPDX-License-Identifier: MIT
//
// The classic Split Definition, one form for the three kinds (the user's choice): what is picked first - a solid, a surface or a curve -
// says what happens. A solid is cut where it is; a surface or a curve gives a new Split element and the source is hidden. While the
// cutting elements are picked, the part that stays is shown and the part that goes is red and see-through (a surface or a solid);
// a click on the red part, or Other side, swaps them. A click on a face of a solid always means the whole solid as the element to cut.
// The kernel's features are `split` and `split_curve` (core/model/src/features/split.rs). Elements to keep and to remove, the support,
// "Ignore no intersecting elements" and "Keep elements in half space" stand grey for now.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPanel.hpp"
#include "NgNames.hpp"
#include "NgGraphics.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QDialog>
#include <QEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

namespace cadcat {

namespace {

class SplitClickFilter : public QObject {
public:
    SplitClickFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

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

struct SplitCutter {
    QString kind;      // "plane", "body", "curve", "point": the key the kernel takes
    QJsonValue value;
    QString label;
    bool other = false;
};

} // namespace

void NgShell::split_dialog(Doc &doc_ref, const QString &edit_uid) {
    close_form();   // a form before this one takes its preview back first
    Doc *doc = &doc_ref;
    const NgViewer::Preselection held_at_start = doc->viewer->preselection();   // before anything drops it
    NgViewer *viewer = doc->viewer;
    // The body's row selected before the command; noted now, the panel's opening clears the selection.
    const bool held_body_row = doc->sel_kind == QLatin1String("body") || doc->sel_kind == QLatin1String("part_body");
    const QString held_body = held_body_row ? doc->sel_uid : QString();
    const QString held_body_label = doc->sel_label;

    struct State {
        QString element_kind;      // "solid", "surface", "curve"; empty: nothing yet
        QJsonValue element;        // the body uid or the curve's feature uid
        QString element_label;
        std::vector<SplitCutter> cutters;
        bool cutting = false;      // the active field: the cutting elements (else the element to cut)
        int depth = -1;            // the undo depth before the preview
        QString kept;              // the preview's own features
        QString rest;
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };
    const auto feature_of = [query](const QString &uid) {
        return query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid)).object();
    };
    const auto name_of = [feature_of](const QString &uid) {
        try {
            return feature_of(uid).value(QStringLiteral("name")).toString(uid);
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
    const auto depth_now = [query] {
        return query(QStringLiteral(R"({"query":"document"})")).object().value(QStringLiteral("undo_depth")).toInt();
    };

    // ---- The form
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Split Definition"));
    dialog->setObjectName(QStringLiteral("split_panel"));
    dialog->setProperty("previews_in_document", true);
    dialog->setStyleSheet(QStringLiteral("QLineEdit[active=\"true\"], QListWidget[active=\"true\"] { background: #cfe3ff; border: 1px solid #3b78d8; }"));
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(QCoreApplication::translate("cadcat", "Split")), dialog));
    auto *says = new QLabel(QCoreApplication::translate("cadcat", "Pick the element to cut"), dialog);
    says->setStyleSheet(QStringLiteral("font-weight: bold;"));
    says->setWordWrap(true);
    layout->addWidget(says);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    auto *element = new QLineEdit(dialog);
    element->setReadOnly(true);
    element->setPlaceholderText(QCoreApplication::translate("cadcat", "a solid, a surface or a curve"));
    form->addRow(QCoreApplication::translate("cadcat", "Element to cut:"), element);
    layout->addLayout(form);

    auto *group = new QGroupBox(QCoreApplication::translate("cadcat", "Cutting elements"), dialog);
    auto *inside = new QVBoxLayout(group);
    inside->setContentsMargins(6, 4, 6, 4);
    inside->setSpacing(3);
    auto *list = new QListWidget(group);
    list->setMaximumHeight(70);
    inside->addWidget(list);
    auto *row = new QHBoxLayout;
    auto *remove = new QPushButton(QCoreApplication::translate("cadcat", "Remove", "list"), group);
    auto *replace = new QPushButton(QCoreApplication::translate("cadcat", "Replace"), group);
    replace->setCheckable(true);
    row->addWidget(remove);
    row->addWidget(replace);
    inside->addLayout(row);
    auto *other = new QPushButton(QCoreApplication::translate("cadcat", "Other side"), group);
    inside->addWidget(other);
    layout->addWidget(group);

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    status->setObjectName(QStringLiteral("split_status"));
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"), dialog);
    auto *cancel = new QPushButton(QCoreApplication::translate("cadcat", "Cancel"), dialog);
    auto *preview = new QPushButton(QCoreApplication::translate("cadcat", "Preview"), dialog);
    ok->setDefault(true);
    preview->setObjectName(QStringLiteral("split_preview"));
    ok->setObjectName(QStringLiteral("form_ok"));
    layout->addStretch();
    buttons->addWidget(preview);
    buttons->addStretch();
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);
    for (QPushButton *button : {remove, replace, other, cancel, preview}) {
        button->setAutoDefault(false);
    }

    const auto set_active = [state, element, list, viewer](bool cutting) {
        state->cutting = cutting;
        viewer->set_plane_hover(cutting);   // a base plane is taken over the edges of the body
        element->setProperty("active", !cutting);
        list->setProperty("active", cutting);
        for (QWidget *widget : {static_cast<QWidget *>(element), static_cast<QWidget *>(list)}) {
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
        }
    };
    const auto show = [state, element, list, says, remove, replace, other](int mark) {
        element->setText(state->element_label);
        const QString kind = state->element_kind;
        says->setText(kind == QLatin1String("solid")     ? QCoreApplication::translate("cadcat", "Split - Solid: the body is changed")
                      : kind == QLatin1String("surface") ? QCoreApplication::translate("cadcat", "Split - Surface: makes a new Split, hides the source")
                      : kind == QLatin1String("curve")   ? QCoreApplication::translate("cadcat", "Split - Curve: makes a new Split, hides the source")
                                                         : QCoreApplication::translate("cadcat", "Pick the element to cut"));
        const QSignalBlocker block(list);
        list->clear();
        for (const SplitCutter &cutter : state->cutters) {
            list->addItem(cutter.other ? QCoreApplication::translate("cadcat", "%1  (other side)").arg(cutter.label) : cutter.label);
        }
        if (!state->cutters.empty()) {
            list->setCurrentRow(mark >= 0 && mark < list->count() ? mark : list->count() - 1);
        }
        for (QPushButton *button : {remove, replace, other}) {
            button->setEnabled(!state->cutters.empty());
        }
    };

    // ---- The preview: what stays, and what goes in red
    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    const auto drop_red = [doc](const QString &rest) {
        for (const QString &body : bodies_of_feature(*doc->document, rest)) {
            clear_graphic(doc->graphics, body_key(body));
        }
    };
    const auto take_back = [this, doc, state, alive, depth_now, drop_red] {
        if (state->depth < 0 || !alive()) {
            return;
        }
        try {
            if (!state->rest.isEmpty()) {
                drop_red(state->rest);
            }
            for (int guard = 0; guard < 8 && depth_now() > state->depth; ++guard) {
                doc->document->command(R"({"cmd":"undo"})");
            }
        } catch (const KernelError &) {
        }
        state->depth = -1;
        state->kept.clear();
        state->rest.clear();
        rebuild_tree(*doc);
        refresh_document(*doc, false);
    };
    const auto definition = [state](bool rest) {
        QJsonArray tools;
        for (const SplitCutter &cutter : state->cutters) {
            QJsonObject tool{{cutter.kind, cutter.value}};
            if (cutter.other) {
                tool.insert(QStringLiteral("other"), true);
            }
            tools.append(tool);
        }
        const bool curve = state->element_kind == QLatin1String("curve");
        QJsonObject def{{QStringLiteral("type"), curve ? QStringLiteral("split_curve") : QStringLiteral("split")},
                        {curve ? QStringLiteral("curve") : QStringLiteral("body"), state->element},
                        {QStringLiteral("tools"), tools}};
        if (rest) {
            def.insert(QStringLiteral("rest"), true);
        }
        return def;
    };
    // One command; the kernel's refusal as a text, the usual one in the person's words.
    const auto worded = [](const QString &error) {
        return error.contains(QLatin1String("does not cut the element apart"))
                   ? QCoreApplication::translate("cadcat", "The cutting element does not cut the element in two.")
                   : error;
    };
    const auto send = [doc, worded](const QJsonObject &command, QString &uid) -> QString {
        try {
            const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString())))
                                           .object();
            uid = answer.value(QStringLiteral("uid")).toString();
            return worded(answer.value(QStringLiteral("error")).toString());
        } catch (const KernelError &error) {
            const QString text = QString::fromStdString(error.what());
            const int placed = text.indexOf(QLatin1String("\n[placed:"));
            return worded(placed >= 0 ? text.left(placed) : text);
        }
    };
    // The source of a surface or a curve goes out of the picture.
    const auto hide_source = [doc, state, send] {
        QString unused;
        if (state->element_kind == QLatin1String("surface")) {
            send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_body_visible")}, {QStringLiteral("uid"), state->element}, {QStringLiteral("visible"), false}}, unused);
        } else if (state->element_kind == QLatin1String("curve")) {
            send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("set_feature_visible")}, {QStringLiteral("uid"), state->element}, {QStringLiteral("visible"), false}}, unused);
        }
    };
    const auto add = [](const QJsonObject &def) {
        return QJsonObject{{QStringLiteral("cmd"), QStringLiteral("add_feature")}, {QStringLiteral("def"), def}};
    };
    const auto ready = [state] { return !state->element_kind.isEmpty() && !state->cutters.empty(); };
    // "" when it worked, else what to say.
    const auto draw_preview = [this, doc, state, alive, take_back, depth_now, definition, send, add, hide_source, ready, edit_uid]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        take_back();
        if (!ready()) {
            return QCoreApplication::translate("cadcat", "Pick the element to cut and a cutting element");
        }
        state->depth = depth_now();
        // The part that goes, first: a solid is cut where it is, so it has to be read before. Not for curves, and not over an edited solid.
        const bool ghost = state->element_kind == QLatin1String("surface") || (state->element_kind == QLatin1String("solid") && edit_uid.isEmpty());
        if (ghost) {
            QString uid;
            if (send(add(definition(true)), uid).isEmpty()) {
                state->rest = uid;
            } else if (!uid.isEmpty()) {
                send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("undo")}}, uid);
            }
        }
        QString uid;
        const QString error = send(edit_uid.isEmpty() ? add(definition(false))
                                                      : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid},
                                                                    {QStringLiteral("def"), definition(false)}},
                                   uid);
        if (!error.isEmpty()) {
            take_back();
            return error;
        }
        state->kept = edit_uid.isEmpty() ? uid : edit_uid;
        hide_source();
        if (!state->rest.isEmpty()) {
            for (const QString &body : bodies_of_feature(*doc->document, state->rest)) {
                set_graphic_field(doc->graphics, body_key(body), NgGraphicField::Color, QVariant::fromValue(QColor(230, 60, 40)));
                set_graphic_field(doc->graphics, body_key(body), NgGraphicField::Opacity, 35);
            }
        }
        rebuild_tree(*doc);
        refresh_document(*doc, false);
        return QString();
    };
    const auto draw = [draw_preview, ready, status, state] {
        const QString error = draw_preview();
        status->setStyleSheet(error.isEmpty() || !ready() ? QString() : QStringLiteral("color: #b00020;"));
        status->setText(!error.isEmpty() ? error : state->rest.isEmpty() ? QString() : QCoreApplication::translate("cadcat", "Red goes away. Click it, or Other side, to swap."));
    };

    // ---- Picks
    const auto own = [doc, state](const QString &uid) {
        const QString feature = uid.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('.'), 0, 0);
        return (!state->kept.isEmpty() && feature == state->kept) || (!state->rest.isEmpty() && feature == state->rest);
    };
    const auto flip = [state, list, show, draw] {
        const int at = list->currentRow();
        if (at >= 0 && at < static_cast<int>(state->cutters.size())) {
            state->cutters[at].other = !state->cutters[at].other;
            show(at);
            draw();
        }
    };
    const auto take_element = [state, show, set_active, draw](const QString &kind, const QJsonValue &value, const QString &label) {
        state->element_kind = kind;
        state->element = value;
        state->element_label = label;
        set_active(true);
        show(-1);
        draw();
    };
    const auto take_cutter = [state, list, show, draw, replace, status](const SplitCutter &cutter) {
        if (cutter.value == state->element) {
            status->setText(QCoreApplication::translate("cadcat", "An element cannot cut itself"));
            return;
        }
        if (cutter.kind == QLatin1String("point") && state->element_kind != QLatin1String("curve")) {
            status->setText(QCoreApplication::translate("cadcat", "A point cuts a curve only"));
            return;
        }
        int at = list->currentRow();
        if (replace->isChecked() && at >= 0 && at < static_cast<int>(state->cutters.size())) {
            state->cutters[at] = cutter;
            replace->setChecked(false);
        } else {
            for (const SplitCutter &held : state->cutters) {
                if (held.value == cutter.value) {
                    return;
                }
            }
            state->cutters.push_back(cutter);
            at = static_cast<int>(state->cutters.size()) - 1;
        }
        show(at);
        draw();
    };
    // An element of the part clicked: a curve, a point, a plane or a surface, by its uid.
    const auto take_uid = [query, feature_of, name_of, own, state, take_element, take_cutter, is_solid, doc](const QString &uid) {
        if (own(uid)) {
            return;
        }
        try {
            if (uid.startsWith(QLatin1Char('F')) && !uid.contains(QLatin1Char(':'))) {
                const QString type = feature_of(uid).value(QStringLiteral("type")).toString();
                if (type == QLatin1String("line") || is_feature_curve(type)) {
                    if (!state->cutting) {
                        take_element(QStringLiteral("curve"), uid, name_of(uid));
                    } else {
                        take_cutter(SplitCutter{QStringLiteral("curve"), uid, name_of(uid)});
                    }
                    return;
                }
                const QStringList bodies = bodies_of_feature(*doc->document, uid);
                if (!bodies.isEmpty()) {
                    if (!state->cutting) {
                        take_element(is_solid(bodies.first()) ? QStringLiteral("solid") : QStringLiteral("surface"), bodies.first(), name_of(uid));
                    } else if (!is_solid(bodies.first())) {
                        take_cutter(SplitCutter{QStringLiteral("body"), bodies.first(), name_of(uid)});
                    }
                    return;
                }
            }
            if (!state->cutting) {
                return;
            }
            const QJsonObject datum = query(QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid)).object();
            const QString type = datum.value(QStringLiteral("type")).toString();
            const bool origin = uid == QLatin1String("xy") || uid == QLatin1String("yz") || uid == QLatin1String("zx");
            const QString label = origin ? QCoreApplication::translate("cadcat", "%1 plane").arg(uid) : datum.value(QStringLiteral("name")).toString(uid);
            if (type == QLatin1String("plane")) {
                take_cutter(SplitCutter{QStringLiteral("plane"), uid, label});
            } else if (type == QLatin1String("point")) {
                take_cutter(SplitCutter{QStringLiteral("point"), uid, label});
            }
        } catch (const KernelError &) {
        }
    };
    const auto take_picks = [doc, viewer, state, name_of, is_solid, flip, take_element, take_cutter, own] {
        const std::vector<NgViewer::PickedName> names = viewer->picked_names();
        if (names.empty()) {
            return;
        }
        const NgViewer::PickedName &last = names.back();
        try {
            if (!state->rest.isEmpty() && last.body.section(QLatin1Char('.'), 0, 0) == state->rest) {
                flip();   // the red part clicked: it is the one to stay
                return;
            }
            if (own(last.body)) {
                return;
            }
            const QString label = name_of(last.body.section(QLatin1Char('.'), 0, 0));
            if (last.kind == QLatin1String("vertex") && state->cutting) {
                take_cutter(SplitCutter{QStringLiteral("point"), QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}}, vertex_label(*doc, last.body, last.name)});
            } else if (last.kind == QLatin1String("face")) {
                const bool solid = is_solid(last.body);
                if (!state->cutting) {
                    take_element(solid ? QStringLiteral("solid") : QStringLiteral("surface"), last.body, label);
                } else if (!solid) {
                    take_cutter(SplitCutter{QStringLiteral("body"), last.body, label});
                } else {
                    take_cutter(SplitCutter{QStringLiteral("plane"), QJsonObject{{QStringLiteral("body"), last.body}, {last.kind, last.name}}, QCoreApplication::translate("cadcat", "Face %1").arg(last.name)});
                }
            }
        } catch (const KernelError &) {
        }
    };
    connect(viewer, &NgViewer::element_picked, dialog, [take_picks](const QString &, const QString &, int, const QString &) { take_picks(); });
    // A body's row (PartBody, Body.2): the solid to cut, or a surface to cut with.
    const auto take_row_body = [state, take_element, take_cutter, is_solid, own](const QString &uid, const QString &label) {
        if (!uid.startsWith(QLatin1Char('F')) || own(uid)) {
            return;
        }
        try {
            const bool solid = is_solid(uid);
            if (!state->cutting) {
                if (uid != state->element.toString()) {
                    take_element(solid ? QStringLiteral("solid") : QStringLiteral("surface"), uid, label);
                }
            } else if (!solid) {
                take_cutter(SplitCutter{QStringLiteral("body"), uid, label});
            }
        } catch (const KernelError &) {
        }
    };
    connect(doc->tree, &NgTreeOverlay::selection_changed, dialog, [doc, dialog, take_uid, take_row_body](const QModelIndex &) {
        // surfaces and solids of the tree; the window's own handler, connected before, has noted what the row is
        if (doc->sel_kind == QLatin1String("body") || doc->sel_kind == QLatin1String("part_body")) {
            QTimer::singleShot(0, dialog, [take_row_body, uid = doc->sel_uid, label = doc->sel_label] { take_row_body(uid, label); });
            return;
        }
        if (doc->sel_kind != QLatin1String("feature") || doc->sel_uid.isEmpty()) {
            return;
        }
        const QString uid = doc->sel_uid;
        QTimer::singleShot(0, dialog, [doc, uid, take_uid] {
            if (!bodies_of_feature(*doc->document, uid).isEmpty()) {
                take_uid(uid);
            }
        });
    });
    doc->plane_listener = take_uid;
    doc->construction_listener = take_uid;

    // ---- The controls
    element->installEventFilter(new SplitClickFilter(dialog, [set_active] { set_active(false); }));
    list->viewport()->installEventFilter(new SplitClickFilter(dialog, [set_active] { set_active(true); }));
    connect(other, &QPushButton::clicked, dialog, flip);
    connect(remove, &QPushButton::clicked, dialog, [state, list, show, draw] {
        const int at = list->currentRow();
        if (at >= 0 && at < static_cast<int>(state->cutters.size())) {
            state->cutters.erase(state->cutters.begin() + at);
            show(at);
            draw();
        }
    });
    connect(preview, &QPushButton::clicked, dialog, draw);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(ok, &QPushButton::clicked, dialog,
            [this, dialog, doc, state, status, alive, take_back, ready, depth_now, definition, send, add, hide_source, edit_uid] {
                if (!alive()) {
                    dialog->reject();
                    return;
                }
                take_back();
                if (!ready()) {
                    status->setText(QCoreApplication::translate("cadcat", "Pick the element to cut and a cutting element"));
                    return;
                }
                const int depth = depth_now();
                QString uid;
                const QString error = send(edit_uid.isEmpty() ? add(definition(false))
                                                              : QJsonObject{{QStringLiteral("cmd"), QStringLiteral("edit_feature")}, {QStringLiteral("uid"), edit_uid},
                                                                            {QStringLiteral("def"), definition(false)}},
                                           uid);
                if (!error.isEmpty()) {
                    for (int guard = 0; guard < 4 && depth_now() > depth; ++guard) {
                        QString unused;
                        send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("undo")}}, unused);
                    }
                    status->setStyleSheet(QStringLiteral("color: #b00020;"));
                    status->setText(error);
                    return;
                }
                // a new surface or curve joins the Geometrical Set; a cut solid stays in its body
                if (edit_uid.isEmpty() && state->element_kind != QLatin1String("solid")) {
                    add_to_active_set(*doc);
                }
                hide_source();
                try {
                    if (depth_now() > depth + 1) {
                        doc->document->command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth},
                                                                        {QStringLiteral("label"), QStringLiteral("Split")}})
                                                   .toJson(QJsonDocument::Compact).toStdString());
                    }
                } catch (const KernelError &) {
                }
                state->committed = true;
                if (edit_uid.isEmpty() && state->element_kind == QLatin1String("solid")) {
                    doc->feature_body.insert(uid, state->element.toString());   // the row stands under the body it cuts
                    into_last_step(*doc, [this, doc] { save_part_state(*doc); });
                }
                rebuild_tree(*doc);
                refresh_document(*doc, false);
                update_part_bar();
                hint_->setText(edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", "Split added") : QCoreApplication::translate("cadcat", "Split edited"));
                dialog->accept();
            });
    connect(dialog, &QDialog::finished, this, [dialog, doc, viewer, state, alive, take_back] {
        if (!alive()) {
            return;
        }
        // A closed panel hears no more clicks: a pick would take its committed step back as if it were the preview.
        QObject::disconnect(viewer, nullptr, dialog, nullptr);
        QObject::disconnect(doc->tree, nullptr, dialog, nullptr);
        doc->plane_listener = nullptr;
        doc->construction_listener = nullptr;
        viewer->set_plane_hover(false);
        viewer->drop_picks();
        if (!state->committed) {
            take_back();
        }
    });
    viewer->set_chain_picking(false);
    set_active(false);

    // ---- What the dialog opens on
    if (!edit_uid.isEmpty()) {
        try {
            const QJsonObject def = feature_of(edit_uid).value(QStringLiteral("def")).toObject();
            if (def.value(QStringLiteral("type")).toString() == QLatin1String("split_curve")) {
                state->element_kind = QStringLiteral("curve");
                state->element = def.value(QStringLiteral("curve"));
                state->element_label = name_of(state->element.toString());
            } else {
                state->element = def.value(QStringLiteral("body"));
                // a cut solid keeps its body's id; a surface's split has a body of its own
                state->element_kind = bodies_of_feature(*doc->document, edit_uid).isEmpty() ? QStringLiteral("solid") : QStringLiteral("surface");
                state->element_label = name_of(state->element.toString().section(QLatin1Char('.'), 0, 0));
            }
            for (const QJsonValue &value : def.value(QStringLiteral("tools")).toArray()) {
                const QJsonObject tool = value.toObject();
                for (const QString &key : {QStringLiteral("plane"), QStringLiteral("body"), QStringLiteral("curve"), QStringLiteral("point")}) {
                    if (!tool.contains(key)) {
                        continue;
                    }
                    const QString text = tool.value(key).toString();
                    const QString label = text.startsWith(QLatin1Char('F')) ? name_of(text.section(QLatin1Char('.'), 0, 0).section(QLatin1Char(':'), 0, 0))
                                          : !text.isEmpty()                 ? QCoreApplication::translate("cadcat", "%1 plane").arg(text)
                                                                            : QCoreApplication::translate("cadcat", "(as defined)");
                    state->cutters.push_back(SplitCutter{key, tool.value(key), label, tool.value(QStringLiteral("other")).toBool(false)});
                }
            }
            set_active(true);
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            dialog->reject();   // never shown: its finished still lets go of what waits for its clicks
            dialog->deleteLater();
            return;
        }
    }
    show(-1);
    if (edit_uid.isEmpty()) {
        replay_preselection(*doc, held_at_start);   // selected before the command
        if (state->element_kind.isEmpty() && !held_body.isEmpty()) {
            take_row_body(held_body, held_body_label);
        }
    }
    fit_panel(dialog);
    dock_form(dialog);
    hint_->setText(QCoreApplication::translate("cadcat", "Split: pick the element to cut, then the cutting elements"));
}

} // namespace cadcat
