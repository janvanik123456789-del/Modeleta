// SPDX-License-Identifier: MIT
//
// The classic Edge Fillet, Variable Radius Fillet and Chordal Fillet Definition (docs/ZAOBLENI.md): Radius, Object(s) to fillet (edges or faces picked in the view while the dialog
// stays open), Propagation (Tangency / Minimal) and Preview. What the kernel cannot do stands greyed (Intersection, Edge(s) to keep,
// Limiting element(s), Conic parameter, Trim ribbons, Blend corner(s)).

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QHeaderView>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <array>
#include <functional>
#include <memory>

namespace cadcat {

void NgShell::insert_fillet(int kind) {
    Doc *doc = active_doc();
    if (doc != nullptr && !doc->document->is_product()) {
        fillet_dialog(*doc, QString(), kind);
    }
}

void NgShell::fillet_dialog(Doc &doc_ref, const QString &edit_uid, int kind) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;
    struct State {
        QStringList edges;
        QStringList faces;
        QString body;
        QJsonObject old_def;       // the definition being edited
        QJsonValue radius_value;   // the radius as the feature has it (a number, or the name of a parameter)
        double radius_number = -1; // and its value: left as it is, the parameter stays
        QJsonValue start_value, end_value;   // a variable fillet's end radii the same way
        double start_number = -1, end_number = -1;
        QVector<QPair<double, double>> mids;   // a variable fillet's radii between the ends: position 0..1 and radius
        // the chain the edge belongs to, sampled along its length (0 at its first end, 1 at its last): where the start and end are drawn
        NgViewer::ChainInfo chain;
        std::vector<std::array<double, 3>> chain_samples;
        bool have_chain = false;
        bool swapped = false;      // the start is the chain's last end
        QString old_start_vertex;  // an edited fillet keeps the start it had when the edge is gone from the body
        QString variation = QStringLiteral("linear");   // "linear" (the classic default) or "cubic"
        QJsonArray own_mids;       // what the last apply sent as the person's points (kept in the design with the variation)
        QString made;              // the feature a preview made
        bool preview = false;      // a fillet made by Preview stands in the timeline now (undone when anything else is asked)
        bool dirty = true;         // something changed since the preview
        bool committed = false;
    };
    const auto state = std::make_shared<State>();
    const auto query = [doc](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(json.toStdString())));
    };

    double radius = 5.0;
    double start_radius = 5.0, end_radius = 5.0;
    bool tangency = true;
    // A radius the feature keeps as a parameter's name is shown by its value.
    const auto number_of = [&query](const QJsonValue &value, double fallback) {
        if (!value.isString()) {
            return value.toDouble(fallback);
        }
        for (const QJsonValue &p : query(QStringLiteral(R"({"query":"parameters"})")).array()) {
            if (p.toObject().value(QStringLiteral("name")).toString() == value.toString()) {
                return p.toObject().value(QStringLiteral("value")).toDouble(fallback);
            }
        }
        return fallback;
    };
    if (!edit_uid.isEmpty()) {
        try {
            state->old_def = query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(edit_uid)).object().value(QStringLiteral("def")).toObject();
        } catch (const KernelError &error) {
            report_error(QString::fromStdString(error.what()));
            return;
        }
        const QJsonObject set = state->old_def.value(QStringLiteral("sets")).toArray().at(0).toObject();
        state->body = state->old_def.value(QStringLiteral("body")).toString();
        for (const QJsonValue &edge : set.value(QStringLiteral("edges")).toArray()) {
            state->edges << edge.toString();
        }
        for (const QJsonValue &face : set.value(QStringLiteral("faces")).toArray()) {
            state->faces << face.toString();
        }
        if (state->edges.isEmpty() && state->faces.isEmpty()) {
            for (const QJsonValue &edge : state->old_def.value(QStringLiteral("edges")).toArray()) {   // the short form
                state->edges << edge.toString();
            }
        }
        const QJsonObject size = set.value(QStringLiteral("size")).toObject();
        const QString size_type = size.value(QStringLiteral("type")).toString(QStringLiteral("constant"));
        tangency = set.value(QStringLiteral("tangent_chain")).toBool(true);
        if (size_type == QLatin1String("variable")) {
            kind = 1;
            state->old_start_vertex = size.value(QStringLiteral("start_vertex")).toString();
            state->start_value = size.value(QStringLiteral("start"));
            state->end_value = size.value(QStringLiteral("end"));
            start_radius = state->start_number = number_of(state->start_value, 5.0);
            end_radius = state->end_number = number_of(state->end_value, 5.0);
            for (const QJsonValue &mid : size.value(QStringLiteral("mid")).toArray()) {
                state->mids.append({mid.toObject().value(QStringLiteral("position")).toDouble(0.5),
                                    number_of(mid.toObject().value(QStringLiteral("radius")), 5.0)});
            }
            // The points the person gave and the variation they chose are kept apart (a linear one is sent as many points on the line).
            const QJsonObject meta = doc->fillet_meta.value(edit_uid).toObject();
            state->variation = meta.value(QStringLiteral("variation")).toString(QStringLiteral("cubic"));
            if (meta.contains(QStringLiteral("mids"))) {
                state->mids.clear();
                for (const QJsonValue &mid : meta.value(QStringLiteral("mids")).toArray()) {
                    state->mids.append({mid.toObject().value(QStringLiteral("position")).toDouble(0.5), mid.toObject().value(QStringLiteral("radius")).toDouble(5.0)});
                }
            }
        } else if (size_type == QLatin1String("chord_length")) {
            kind = 2;
            state->radius_value = size.value(QStringLiteral("length"));
            radius = state->radius_number = number_of(state->radius_value, 5.0);
        } else if (size_type == QLatin1String("constant") || !set.contains(QStringLiteral("size"))) {
            kind = 0;
            state->radius_value = size.contains(QStringLiteral("radius")) ? size.value(QStringLiteral("radius")) : state->old_def.value(QStringLiteral("radius"));
            radius = state->radius_number = number_of(state->radius_value, 5.0);
        } else {
            report_error(QCoreApplication::translate("cadcat", "This fillet has a size the dialog does not edit yet (%1)").arg(size_type));
            return;
        }
        state->dirty = false;
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(kind == 1 ? QCoreApplication::translate("cadcat", "Variable Radius Fillet Definition")
                           : kind == 2 ? QCoreApplication::translate("cadcat", "Chordal Fillet Definition") : QCoreApplication::translate("cadcat", "Edge Fillet Definition"));
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    auto *radius_box = new QDoubleSpinBox(dialog);
    radius_box->setRange(0.001, 100000.0);
    radius_box->setDecimals(3);
    radius_box->setSuffix(QStringLiteral(" mm"));
    radius_box->setValue(radius);
    if (kind != 1) {
        form->addRow(kind == 2 ? QCoreApplication::translate("cadcat", "Chordal length:") : QCoreApplication::translate("cadcat", "Radius:"), radius_box);
    } else {
        radius_box->hide();   // a variable fillet has the radii of its points
    }

    auto *objects = new QLineEdit(dialog);
    objects->setReadOnly(true);
    objects->setPlaceholderText(QCoreApplication::translate("cadcat", "pick edges or faces in the view"));
    auto *clear = new QPushButton(QCoreApplication::translate("cadcat", "Clear"), dialog);
    clear->setToolTip(QCoreApplication::translate("cadcat", "Forget the picked elements"));
    auto *objects_row = new QHBoxLayout;
    objects_row->addWidget(objects, 1);
    objects_row->addWidget(clear);
    form->addRow(QCoreApplication::translate("cadcat", "Object(s) to fillet:"), objects_row);

    auto *propagation = new QComboBox(dialog);
    propagation->addItems({QCoreApplication::translate("cadcat", "Tangency"), QCoreApplication::translate("cadcat", "Minimal"), QCoreApplication::translate("cadcat", "Intersection")});
    propagation->setCurrentIndex(tangency ? 0 : 1);
    if (auto *model = qobject_cast<QStandardItemModel *>(propagation->model())) {
        model->item(2)->setEnabled(false);   // Intersection: the edges where a feature meets the body (later)
    }
    propagation->setItemData(2, QCoreApplication::translate("cadcat", "Comes later"), Qt::ToolTipRole);
    form->addRow(QCoreApplication::translate("cadcat", "Propagation:"), propagation);

    // The start, the end and the points between drawn on the part (what the table says, where it lies on the picked edge).
    const auto marks = std::make_shared<std::function<void()>>([] {});
    // Variable radius: the two end points always, the points between them added by the person (positions along the edge, 0 to 1).
    QDoubleSpinBox *start_box = nullptr, *end_box = nullptr;
    QTableWidget *table = nullptr;
    QComboBox *variation_box = nullptr;
    const auto make_radius = [dialog](double value) {
        auto *box = new QDoubleSpinBox(dialog);
        box->setRange(0.0, 100000.0);
        box->setDecimals(3);
        box->setSuffix(QStringLiteral(" mm"));
        box->setValue(value);
        return box;
    };
    if (kind == 1) {
        start_box = make_radius(start_radius);
        end_box = make_radius(end_radius);
        auto *ends = new QHBoxLayout;
        auto *swap = new QPushButton(QCoreApplication::translate("cadcat", "Swap"), dialog);
        swap->setToolTip(QCoreApplication::translate("cadcat", "The start is the end of the edge the kernel starts from: swap the two ends (and the points between)"));
        form->addRow(QCoreApplication::translate("cadcat", "Start radius:"), start_box);
        form->addRow(QCoreApplication::translate("cadcat", "End radius:"), end_box);
        variation_box = new QComboBox(dialog);
        variation_box->addItems({QCoreApplication::translate("cadcat", "Linear"), QCoreApplication::translate("cadcat", "Cubic")});
        variation_box->setItemData(0, QCoreApplication::translate("cadcat", "The radius changes evenly along the edge between the points"), Qt::ToolTipRole);
        variation_box->setItemData(1, QCoreApplication::translate("cadcat", "The kernel's own smooth law: the radius changes slowly at the points and fastest between them"), Qt::ToolTipRole);
        variation_box->setCurrentIndex(state->variation == QLatin1String("cubic") ? 1 : 0);
        connect(variation_box, &QComboBox::currentIndexChanged, dialog, [state] { state->dirty = true; });
        form->addRow(QCoreApplication::translate("cadcat", "Variation:"), variation_box);
        table = new QTableWidget(0, 2, dialog);
        table->setHorizontalHeaderLabels({QCoreApplication::translate("cadcat", "Position 0-1"), QCoreApplication::translate("cadcat", "Radius")});
        table->horizontalHeader()->setStretchLastSection(true);
        table->setMinimumHeight(110);
        auto *table_buttons = new QHBoxLayout;
        auto *add_point = new QPushButton(QCoreApplication::translate("cadcat", "Add point"), dialog);
        auto *remove_point = new QPushButton(QCoreApplication::translate("cadcat", "Remove point"), dialog);
        table_buttons->addWidget(add_point);
        table_buttons->addWidget(remove_point);
        table_buttons->addStretch();
        table_buttons->addWidget(swap);
        form->addRow(QCoreApplication::translate("cadcat", "Points between:"), table);
        form->addRow(QString(), table_buttons);
        const auto add_row = [table, dialog, state, make_radius, marks](double position, double value) {
            const int row = table->rowCount();
            table->insertRow(row);
            auto *at = new QDoubleSpinBox(dialog);
            at->setRange(0.001, 0.999);
            at->setDecimals(3);
            at->setSingleStep(0.05);
            at->setValue(position);
            auto *size = make_radius(value);
            table->setCellWidget(row, 0, at);
            table->setCellWidget(row, 1, size);
            connect(at, &QDoubleSpinBox::valueChanged, dialog, [state, marks] { state->dirty = true; (*marks)(); });
            connect(size, &QDoubleSpinBox::valueChanged, dialog, [state, marks] { state->dirty = true; (*marks)(); });
            state->dirty = true;
        };
        for (const QPair<double, double> &mid : state->mids) {
            add_row(mid.first, mid.second);
        }
        connect(add_point, &QPushButton::clicked, dialog, [add_row, start_box, end_box, marks] {
            add_row(0.5, (start_box->value() + end_box->value()) / 2.0);
            (*marks)();
        });
        connect(remove_point, &QPushButton::clicked, dialog, [table, state, marks] {
            if (table->currentRow() >= 0) {
                table->removeRow(table->currentRow());
                state->dirty = true;
                (*marks)();
            }
        });
        connect(swap, &QPushButton::clicked, dialog, [table, start_box, end_box, state, marks] {
            if (state->have_chain && state->chain.open) {
                state->swapped = !state->swapped;   // the other end of the edge is the start now: its mark says so
            } else {
                // the edge is not known in the view (an edit): the values change places
                const double start = start_box->value();
                start_box->setValue(end_box->value());
                end_box->setValue(start);
                for (int row = 0; row < table->rowCount(); ++row) {
                    auto *at = qobject_cast<QDoubleSpinBox *>(table->cellWidget(row, 0));
                    at->setValue(1.0 - at->value());
                }
            }
            state->dirty = true;
            (*marks)();
        });
        connect(start_box, &QDoubleSpinBox::valueChanged, dialog, [state, marks] { state->dirty = true; (*marks)(); });
        connect(end_box, &QDoubleSpinBox::valueChanged, dialog, [state, marks] { state->dirty = true; (*marks)(); });
    }

    // The options classic CAD keeps under More: what the kernel cannot do stands greyed.
    auto *options = new QGroupBox(QCoreApplication::translate("cadcat", "Options"), dialog);
    auto *options_form = new QFormLayout(options);
    const QString later = QCoreApplication::translate("cadcat", "The kernel has no such option yet");
    auto *keep = new QLineEdit(QCoreApplication::translate("cadcat", "No selection"), options);
    keep->setEnabled(false);
    keep->setToolTip(later);
    options_form->addRow(QCoreApplication::translate("cadcat", "Edge(s) to keep:"), keep);
    auto *limiting = new QLineEdit(QCoreApplication::translate("cadcat", "No selection"), options);
    limiting->setEnabled(false);
    limiting->setToolTip(later);
    options_form->addRow(QCoreApplication::translate("cadcat", "Limiting element(s):"), limiting);
    auto *conic = new QCheckBox(QCoreApplication::translate("cadcat", "Conic parameter:"), options);
    auto *conic_value = new QDoubleSpinBox(options);
    conic_value->setValue(0.5);
    conic->setEnabled(false);
    conic_value->setEnabled(false);
    conic->setToolTip(later);
    options_form->addRow(conic, conic_value);
    auto *trim = new QCheckBox(QCoreApplication::translate("cadcat", "Trim ribbons"), options);
    trim->setEnabled(false);
    trim->setToolTip(later);
    options_form->addRow(trim);
    auto *blend = new QCheckBox(QCoreApplication::translate("cadcat", "Blend corner(s)"), options);
    blend->setEnabled(false);
    blend->setToolTip(later);
    options_form->addRow(blend);
    options->hide();
    layout->addWidget(options);

    auto *more = new QPushButton(QCoreApplication::translate("cadcat", "More >>"), dialog);
    more->setCheckable(true);
    auto *more_row = new QHBoxLayout;
    more_row->addStretch();
    more_row->addWidget(more);
    layout->addLayout(more_row);
    connect(more, &QPushButton::toggled, dialog, [more, options, dialog](bool on) {
        options->setVisible(on);
        more->setText(on ? QCoreApplication::translate("cadcat", "<< Less") : QCoreApplication::translate("cadcat", "More >>"));
        dialog->adjustSize();
    });

    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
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

    const auto show_objects = [state, objects] {
        QStringList parts;
        if (!state->edges.isEmpty()) {
            parts << QCoreApplication::translate("cadcat", "%1 edge(s)").arg(state->edges.size());
        }
        if (!state->faces.isEmpty()) {
            parts << QCoreApplication::translate("cadcat", "%1 face(s)").arg(state->faces.size());
        }
        objects->setText(parts.join(QStringLiteral(", ")));
    };
    show_objects();
    // The chain of the first picked edge: sampled, so that the marks can be drawn after the edge is gone (a preview)
    const auto refresh_chain = [state, viewer, kind] {
        if (kind != 1 || state->edges.isEmpty() || state->body.isEmpty()) {
            return;
        }
        std::vector<double> fractions;
        for (int i = 0; i <= 100; ++i) {
            fractions.push_back(i / 100.0);
        }
        const NgViewer::ChainInfo info = viewer->chain_of(state->body, state->edges.first(), fractions);
        if (info.ok) {
            state->chain = info;
            state->chain_samples = info.at;
            state->have_chain = true;
        }
    };
    *marks = [state, viewer, kind, start_box, end_box, table] {
        std::vector<NgViewer::MeasureMark> drawn;
        if (kind == 1 && state->have_chain && state->chain.open && state->chain_samples.size() == 101 && start_box != nullptr) {
            // a place along the chain, counted from the start (the chain's last end when swapped)
            const auto place = [state](double from_start) {
                const double q = std::max(0.0, std::min(1.0, state->swapped ? 1.0 - from_start : from_start)) * 100.0;
                const int i = std::min(99, int(q));
                const double t = q - i;
                std::array<double, 3> p;
                for (int k = 0; k < 3; ++k) {
                    p[k] = state->chain_samples[i][k] * (1.0 - t) + state->chain_samples[i + 1][k] * t;
                }
                return p;
            };
            const auto mark = [&drawn](const std::array<double, 3> &p, const QString &text) {
                NgViewer::MeasureMark m;
                for (int k = 0; k < 3; ++k) {
                    m.a[k] = m.b[k] = p[k];
                }
                m.text = text;
                drawn.push_back(m);
            };
            mark(place(0.0), QCoreApplication::translate("cadcat", "Start R%1").arg(start_box->value(), 0, 'g', 4));
            mark(place(1.0), QCoreApplication::translate("cadcat", "End R%1").arg(end_box->value(), 0, 'g', 4));
            for (int row = 0; table != nullptr && row < table->rowCount(); ++row) {
                mark(place(qobject_cast<QDoubleSpinBox *>(table->cellWidget(row, 0))->value()),
                     QStringLiteral("R%1").arg(qobject_cast<QDoubleSpinBox *>(table->cellWidget(row, 1))->value(), 0, 'g', 4));
            }
        }
        viewer->set_measure_marks(std::move(drawn));
    };

    // The picked elements of the view join the list (the view clears its marks when the part is drawn again, the list stays).
    connect(viewer, &NgViewer::element_picked, dialog, [state, viewer, show_objects, status, refresh_chain, marks](const QString &, const QString &, int, const QString &) {
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            if (name.kind != QLatin1String("edge") && name.kind != QLatin1String("face")) {
                continue;
            }
            if (!state->body.isEmpty() && state->body != name.body) {
                status->setText(QCoreApplication::translate("cadcat", "A fillet works on one body: that element belongs to another one"));
                continue;
            }
            state->body = name.body;
            QStringList &list = name.kind == QLatin1String("edge") ? state->edges : state->faces;
            if (!list.contains(name.name)) {
                list << name.name;
                state->dirty = true;
            }
        }
        show_objects();
        refresh_chain();
        (*marks)();
    });
    connect(clear, &QPushButton::clicked, dialog, [state, viewer, show_objects, marks] {
        state->edges.clear();
        state->faces.clear();
        if (state->old_def.isEmpty()) {
            state->body.clear();
        }
        state->dirty = true;
        state->have_chain = false;
        state->swapped = false;
        viewer->drop_picks();
        show_objects();
        (*marks)();
    });
    connect(radius_box, &QDoubleSpinBox::valueChanged, dialog, [state] { state->dirty = true; });
    objects->setPlaceholderText(kind == 1 ? QCoreApplication::translate("cadcat", "pick the edge in the view") : QCoreApplication::translate("cadcat", "pick edges or faces in the view"));
    connect(propagation, &QComboBox::currentIndexChanged, dialog, [state] { state->dirty = true; });

    const auto alive = [this, doc] { return std::find(docs_.begin(), docs_.end(), doc) != docs_.end(); };
    // The preview made so far is taken back (the view and the timeline as they were).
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
    // The fillet as the dialog stands, made in the kernel: "" when it worked, else what the kernel said.
    const auto apply = [this, doc, state, radius_box, propagation, edit_uid, alive, take_back, viewer, kind, start_box, end_box, table, variation_box]() -> QString {
        if (!alive()) {
            return QCoreApplication::translate("cadcat", "The window is closed");
        }
        if (state->edges.isEmpty() && state->faces.isEmpty()) {
            return QCoreApplication::translate("cadcat", "Pick the edges or the faces to fillet in the view first");
        }
        if (state->body.isEmpty()) {
            return QCoreApplication::translate("cadcat", "The elements name no body");
        }
        take_back();
        // A radius left as it was stays the parameter it is; a new one is a number.
        const auto kept = [](const QJsonValue &original, double number, double now) {
            return original.isString() && std::abs(now - number) < 1e-9 ? original : QJsonValue(now);
        };
        QJsonObject size;
        if (kind == 1) {
            if (start_box->value() <= 0.0 || end_box->value() <= 0.0) {
                return QCoreApplication::translate("cadcat", "The radii must be more than zero");
            }
            // The points the person gave, in order along the edge.
            QVector<QPair<double, double>> own;
            for (int row = 0; table != nullptr && row < table->rowCount(); ++row) {
                own.append({qobject_cast<QDoubleSpinBox *>(table->cellWidget(row, 0))->value(),
                            qobject_cast<QDoubleSpinBox *>(table->cellWidget(row, 1))->value()});
            }
            std::sort(own.begin(), own.end());
            QJsonArray mids;
            state->own_mids = QJsonArray();
            for (const QPair<double, double> &point : own) {
                state->own_mids.append(QJsonObject{{QStringLiteral("position"), point.first}, {QStringLiteral("radius"), point.second}});
            }
            const bool linear = variation_box != nullptr && variation_box->currentIndex() == 0;
            state->variation = linear ? QStringLiteral("linear") : QStringLiteral("cubic");
            if (!linear) {
                for (const QPair<double, double> &point : own) {
                    mids.append(QJsonObject{{QStringLiteral("position"), point.first}, {QStringLiteral("radius"), point.second}});
                }
            } else {
                // The kernel runs a smooth curve through the radii it is given. Points on the straight line between the person's
                // points make that curve the straight one (the radius changes evenly along the edge).
                QVector<QPair<double, double>> chain;
                chain.append({0.0, start_box->value()});
                chain += own;
                chain.append({1.0, end_box->value()});
                constexpr int kPieces = 8;
                for (int i = 0; i + 1 < chain.size(); ++i) {
                    const QPair<double, double> a = chain.at(i), b = chain.at(i + 1);
                    for (int k = 1; k < kPieces; ++k) {
                        const double t = double(k) / kPieces;
                        mids.append(QJsonObject{{QStringLiteral("position"), a.first + (b.first - a.first) * t},
                                                {QStringLiteral("radius"), a.second + (b.second - a.second) * t}});
                    }
                    if (i + 1 < chain.size() - 1) {
                        mids.append(QJsonObject{{QStringLiteral("position"), b.first}, {QStringLiteral("radius"), b.second}});
                    }
                }
            }
            size = QJsonObject{{QStringLiteral("type"), QStringLiteral("variable")},
                               {QStringLiteral("start"), kept(state->start_value, state->start_number, start_box->value())},
                               {QStringLiteral("end"), kept(state->end_value, state->end_number, end_box->value())}};
            if (!mids.isEmpty()) {
                size.insert(QStringLiteral("mid"), mids);
            }
            // The start is the end of the chain the person sees marked "Start" (the kernel counts the positions from it).
            if (state->have_chain && state->chain.open && !state->chain.first_vertex.isEmpty()) {
                size.insert(QStringLiteral("start_vertex"), state->swapped ? state->chain.last_vertex : state->chain.first_vertex);
            } else if (!state->old_start_vertex.isEmpty()) {
                size.insert(QStringLiteral("start_vertex"), state->old_start_vertex);
            }
        } else if (kind == 2) {
            size = QJsonObject{{QStringLiteral("type"), QStringLiteral("chord_length")},
                               {QStringLiteral("length"), kept(state->radius_value, state->radius_number, radius_box->value())}};
        } else {
            size = QJsonObject{{QStringLiteral("type"), QStringLiteral("constant")},
                               {QStringLiteral("radius"), kept(state->radius_value, state->radius_number, radius_box->value())}};
        }
        QJsonObject set{{QStringLiteral("size"), size},
                        {QStringLiteral("tangent_chain"), propagation->currentIndex() == 0}};
        if (!state->edges.isEmpty()) {
            set.insert(QStringLiteral("edges"), QJsonArray::fromStringList(state->edges));
        }
        if (!state->faces.isEmpty()) {
            set.insert(QStringLiteral("faces"), QJsonArray::fromStringList(state->faces));
        }
        QJsonObject def = state->old_def.isEmpty() ? QJsonObject{{QStringLiteral("type"), QStringLiteral("fillet")}} : state->old_def;
        def.remove(QStringLiteral("edges"));
        def.remove(QStringLiteral("radius"));
        def.insert(QStringLiteral("body"), state->body);
        def.insert(QStringLiteral("sets"), QJsonArray{set});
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
                    doc->document->command(R"({"cmd":"undo"})");   // a failed fillet leaves nothing behind
                }
                refresh_document(*doc, false);
                // what the kernel says about it, in its short words, and the elements it is about drawn red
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
                QString advice;
                if (words.contains(QLatin1String("wider than the face"))) {
                    advice = QCoreApplication::translate("cadcat", "Try a smaller radius, or fillet fewer edges at once.");
                } else if (kind == 2 && words.contains(QLatin1String("constant angle"))) {
                    advice = QCoreApplication::translate("cadcat", "A chordal fillet needs faces that meet at a constant angle along the edge.");
                } else if (words.contains(QLatin1String("greater than zero"))) {
                    advice = QCoreApplication::translate("cadcat", "The radius must be more than zero.");
                } else {
                    advice = QCoreApplication::translate("cadcat", "Try a smaller radius, or the other Propagation (Tangency or Minimal).");
                }
                return words + (places.empty() ? QString() : QCoreApplication::translate("cadcat", "\n(The elements it is about are red in the view.)")) + QStringLiteral("\n") + advice;
            }
            if (viewer != nullptr) {
                viewer->set_places({});
            }
            state->made = edit_uid.isEmpty() ? result.value(QStringLiteral("uid")).toString() : edit_uid;
            state->preview = true;
            state->dirty = false;
            refresh_document(*doc, false);
        } catch (const KernelError &error) {
            // a refusal ends in a line [placed: ...] for programs: the person reads the text before it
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
        status->setText(error.isEmpty() ? QCoreApplication::translate("cadcat", "Preview: the fillet as it would be") : error);
    });
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, apply, status, state, doc, edit_uid, alive, kind] {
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
            if (kind == 1 && !state->made.isEmpty()) {
                // the person's points and the variation stay with the design, so that Edit shows them as they were given
                doc->fillet_meta.insert(state->made, QJsonObject{{QStringLiteral("variation"), state->variation}, {QStringLiteral("mids"), state->own_mids}});
                into_last_step(*doc, [this, doc] { save_part_state(*doc); });
            }
            refresh_document(*doc, false);
            activate_workbench(doc);
            const QString what = kind == 1 ? QCoreApplication::translate("cadcat", "Variable Radius Fillet") : kind == 2 ? QCoreApplication::translate("cadcat", "Chordal Fillet") : QCoreApplication::translate("cadcat", "Edge Fillet");
            hint_->setText(what + (edit_uid.isEmpty() ? QCoreApplication::translate("cadcat", " added") : QCoreApplication::translate("cadcat", " edited")));
        }
        dialog->accept();
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, doc, state, viewer, alive, take_back] {
        if (alive()) {
            viewer->set_chain_picking(false);
            viewer->drop_picks();
            viewer->set_places({});
            viewer->set_measure_marks({});
            if (!state->committed) {
                take_back();   // Cancel or the window's close: what Preview made goes
            }
        }
    });

    // Edges and faces already picked in the view when the command starts go straight into the list (as in classic CAD: select first, then the command).
    if (edit_uid.isEmpty()) {
        for (const NgViewer::PickedName &name : viewer->picked_names()) {
            const bool is_edge = name.kind == QLatin1String("edge");
            if (!is_edge && name.kind != QLatin1String("face")) {
                continue;
            }
            if (kind == 1 && (!is_edge || !state->edges.isEmpty())) {
                continue;   // a variable fillet takes one edge
            }
            if (!state->body.isEmpty() && state->body != name.body) {
                continue;   // one body only: the first picked one decides
            }
            state->body = name.body;
            QStringList &list = is_edge ? state->edges : state->faces;
            if (!list.contains(name.name)) {
                list << name.name;
            }
        }
        show_objects();
        refresh_chain();
        (*marks)();
    }
    viewer->set_chain_picking(true);   // every click adds: no Ctrl needed for the next edge
    dialog->show();
}

} // namespace cadcat
