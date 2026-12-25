// SPDX-License-Identifier: MIT
// Insert Part (0.2, docs/SESTAVY.md): a narrow panel on the right holds the chosen file; every click in the view places
// one copy of it there, linked to the file.
#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgShellRoles.hpp"
#include "NgLog.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QApplication>

#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <QCheckBox>
#include <QListWidget>
#include <QDockWidget>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QStandardItemModel>
#include <QEventLoop>
#include <QMouseEvent>
#include <QTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QAbstractButton>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QShortcut>
#include <QVBoxLayout>

#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <mitcad/geometry/shape.hpp>
#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

namespace cadcat {

namespace {

QString say(const char *text) { return QCoreApplication::translate("cadcat", text); }

// The middle of what a design shows: a part is put so that its middle lies where the click fell, however far from its
// own origin it was drawn (the parts of a mould are drawn in the mould's coordinates).
bool middle_of(const NgDocument &document, double middle[3]) {
    Bnd_Box box;
    for (const NgBody &body : document.shown_bodies()) {
        TopoDS_Shape shape = body.shape->occt();
        if (shape.IsNull()) {
            continue;
        }
        const std::array<double, 16> &m = body.transform;
        gp_Trsf place;
        place.SetValues(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11]);
        Bnd_Box own;
        BRepBndLib::Add(shape, own);
        if (!own.IsVoid()) {
            box.Add(own.Transformed(place));
        }
    }
    if (box.IsVoid()) {
        return false;
    }
    double x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
    box.Get(x0, y0, z0, x1, y1, z1);
    middle[0] = 0.5 * (x0 + x1);
    middle[1] = 0.5 * (y0 + y1);
    middle[2] = 0.5 * (z0 + z1);
    return true;
}

} // namespace

void NgShell::open_insert(const QString &given) {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr || !doc->document->is_product()) {
        hint_->setText(say("Insert Part: open or make an assembly first"));
        return;
    }
    const QString path = !given.isEmpty() ? given : QFileDialog::getOpenFileName(
        this, say("Insert Part"), insert_folder_,
        say("Modeleta designs (*.mlpart *.mlasm *.mitpart *.mitproduct);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    NgDocument *part = read_part(QFileInfo(path).absoluteFilePath());
    if (part == nullptr) {
        report_error(say("%1 could not be read").arg(QDir::toNativeSeparators(path)));
        return;
    }
    close_insert();
    close_constraint();
    hold_pictures();
    close_measure();
    close_appearance();
    close_move();

    insert_path_ = QFileInfo(path).absoluteFilePath();
    insert_folder_ = QFileInfo(path).absolutePath();
    insert_placed_ = 0;
    insert_has_middle_ = middle_of(*part, insert_middle_);

    auto *panel = new QWidget;
    auto *box = new QVBoxLayout(panel);
    auto *title = new QLabel(say("Insert Part"));
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    box->addWidget(title);
    auto *file = new QLabel(QFileInfo(path).completeBaseName());
    file->setWordWrap(true);
    file->setToolTip(QDir::toNativeSeparators(path));
    box->addWidget(file);
    auto *how = new QLabel(say("Click in the view: each click places one copy."));
    how->setWordWrap(true);
    box->addWidget(how);
    insert_count_ = new QLabel(say("Placed: %1").arg(0));
    box->addWidget(insert_count_);
    auto *other = new QPushButton(say("Another File..."));
    auto *done = new QPushButton(say("Done"));
    auto *line = new QHBoxLayout;
    line->addWidget(other);
    line->addWidget(done);
    box->addLayout(line);
    box->addStretch(1);
    panel->setFixedWidth(230);

    insert_dock_ = new QDockWidget(this);
    insert_dock_->setObjectName(QStringLiteral("insert_panel"));
    insert_dock_->setTitleBarWidget(new QWidget(insert_dock_));
    insert_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
    insert_dock_->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, insert_dock_);
    connect(done, &QPushButton::clicked, this, [this] { close_insert(); });
    connect(other, &QPushButton::clicked, this, [this] { open_insert(); });
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), panel, nullptr, nullptr, Qt::WindowShortcut);
    connect(escape, &QShortcut::activated, this, [this] { close_insert(); });

    insert_viewer_ = doc->viewer;
    if (!insert_viewer_->property("insert_wired").toBool()) {
        insert_viewer_->setProperty("insert_wired", true);
        NgViewer *viewer = insert_viewer_;
        connect(viewer, &NgViewer::place_clicked, this, [this, viewer](double x, double y, double z) {
            if (insert_viewer_ == viewer) {
                place_part(x, y, z);
            }
        });
    }
    insert_viewer_->set_placing(true);

    // The first part of an empty assembly needs no click: it stands where it was drawn and holds the others.
    if (doc->document->top_occurrences().isEmpty()) {
        place_part(0, 0, 0);
    }
}

void NgShell::place_part(double x, double y, double z) {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer != insert_viewer_ || !doc->document->is_product() || insert_path_.isEmpty()) {
        return;
    }
    try {
        const bool first = doc->document->top_occurrences().isEmpty();
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("insert_component")},
                            {QStringLiteral("path"), insert_path_},
                            {QStringLiteral("link"), true}};
        if (!first && insert_has_middle_) {
            const double at[3] = {x - insert_middle_[0], y - insert_middle_[1], z - insert_middle_[2]};
            command.insert(QStringLiteral("transform"), QJsonArray{QJsonArray{1, 0, 0, at[0]}, QJsonArray{0, 1, 0, at[1]},
                                                                   QJsonArray{0, 0, 1, at[2]}});
        }
        doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
        if (first) {
            doc->document->fix_base();
        }
        refresh_document(*doc, first);   // the picture moves to the first part only
        rebuild_tree(*doc);
        activate_workbench(doc);
        update_titles();
        insert_count_->setText(say("Placed: %1").arg(++insert_placed_));
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::close_insert() {
    if (insert_viewer_ != nullptr) {
        insert_viewer_->set_placing(false);
        insert_viewer_ = nullptr;
    }
    insert_path_.clear();
    insert_count_ = nullptr;
    if (insert_dock_ != nullptr) {
        hold_pictures();
        insert_dock_->hide();
        insert_dock_->deleteLater();
        insert_dock_ = nullptr;
    }
}

// MODELETA_DEBUG_INSERT=<part file>: a new assembly, the part inserted and placed by two clicks sent to the view, one
// copy deleted again; what stands there after each step goes to the log.
void NgShell::debug_insert(const QString &file) {
    const auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    new_document(true);
    wait(1500);
    open_insert(file);
    wait(2000);
    Doc *doc = active_doc();
    if (doc == nullptr || insert_viewer_ == nullptr) {
        log_line(QStringLiteral("insert check: no panel"));
        return;
    }
    const auto say_state = [doc](const QString &step) {
        QStringList places;
        const QJsonArray instances = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"instances"})"))).array();
        for (const QJsonValue &value : instances) {
            const QJsonArray rows = value.toObject().value(QStringLiteral("transform")).toArray();
            places << QString::fromUtf8(QJsonDocument(rows).toJson(QJsonDocument::Compact));
        }
        log_line(QStringLiteral("insert check: %1: %2 placement(s), %3 body instance(s) %4")
                     .arg(step).arg(doc->document->top_occurrences().size()).arg(instances.size()).arg(places.join(QLatin1Char(' '))));
    };
    say_state(QStringLiteral("first"));
    const auto click = [this, &wait](double fx, double fy) {
        const QPointF at(insert_viewer_->width() * fx, insert_viewer_->height() * fy);
        const QPointF global = insert_viewer_->mapToGlobal(at.toPoint());
        QMouseEvent press(QEvent::MouseButtonPress, at, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(insert_viewer_, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, at, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(insert_viewer_, &release);
        wait(1500);
    };
    click(0.75, 0.35);
    say_state(QStringLiteral("click 1"));
    click(0.3, 0.7);
    say_state(QStringLiteral("click 2"));
    if (const QString picture = qEnvironmentVariable("MODELETA_DEBUG_CLASH"); !picture.isEmpty()) {
        click(0.752, 0.36);   // nearly where the first stands: they run into each other
        close_insert();
        open_clash();
        wait(1500);
        const auto row = [this, &wait](int at) {
            if (QListWidget *list = clash_dock_ == nullptr ? nullptr : clash_dock_->findChild<QListWidget *>(); list != nullptr && at >= 0 && at < list->count()) {
                list->setCurrentRow(at);
                wait(700);
                log_line(QStringLiteral("clash check: row %1: %2").arg(at).arg(list->item(at)->text().replace(QLatin1Char('\n'), QLatin1Char(' '))));
            }
        };
        row(0);
        doc->viewer->dump_to(picture);
        if (clash_dock_ != nullptr) {
            clash_dock_->findChild<QCheckBox *>()->setChecked(true);
            wait(1500);
            doc->viewer->dump_to(picture + QStringLiteral("_all.png"));
            grab().save(picture + QStringLiteral("_allwin.png"));
            clash_dock_->findChild<QCheckBox *>()->setChecked(false);
        }
        if (clash_dock_ != nullptr) {
            clash_dock_->findChildren<QRadioButton *>().value(1)->setChecked(true);
                    wait(1500);
                    clash_dock_->findChild<QCheckBox *>()->setChecked(true);
            wait(1500);
            QListWidget *list = clash_dock_->findChild<QListWidget *>();
            row(list->count() - 1);
            doc->viewer->dump_to(picture + QStringLiteral("_contact.png"));
            grab().save(picture + QStringLiteral("_window.png"));
        }
        close_clash();
        doc->document->command(R"({"cmd":"mark_saved"})");
        close();
        return;
    }
    if (const QString picture = qEnvironmentVariable("MODELETA_DEBUG_INSERT_SHOT"); !picture.isEmpty()) {
        grab().save(picture);
        doc->viewer->dump_to(picture + QStringLiteral("_view.png"));
    }
    close_insert();
    const QStringList top = doc->document->top_occurrences();
    // The preview of a move: the component's planes go with its bodies.
    if (const QString picture = qEnvironmentVariable("MODELETA_DEBUG_INSERT_SHOT"); !picture.isEmpty() && !top.isEmpty()) {
        doc->viewer->move_begin({}, {top.last()});
        gp_Trsf by;
        by.SetTranslation(gp_Vec(25, -25, 30));
        doc->viewer->move_place(by);
        wait(500);
        doc->viewer->dump_to(picture + QStringLiteral("_moved.png"));
        doc->viewer->move_end();
        wait(500);
        doc->viewer->dump_to(picture + QStringLiteral("_back.png"));
    }
    if (!top.isEmpty()) {
        QTimer::singleShot(700, this, [] {   // the question of the deletion, answered Yes
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                box->button(QMessageBox::Yes)->click();
            }
        });
        delete_components(*doc, {top.last()});
        say_state(QStringLiteral("deleted one"));
    }
    // Rigid Group and Ground: both chosen in the view, grouped; the move of one takes the other; grounded and released.
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_GROUP")) {
        const auto rows = [this, doc](const QString &step) {
            rebuild_tree(*doc);
            QStringList shown;
            const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
                for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                    const QModelIndex at = doc->tree_model->index(r, 0, parent);
                    if (at.data(KindRole).toString() == QLatin1String("constraint")) {
                        shown << at.data().toString();
                    }
                    walk(at);
                }
            };
            walk(QModelIndex());
            log_line(QStringLiteral("group check: %1: %2").arg(step, shown.join(QStringLiteral(" | "))));
        };
        const auto choose = [doc] {   // both components
            QStringList both = doc->document->top_occurrences();
            doc->tree->select_many_by_data(UidRole, both);
        };
        choose();
        log_line(QStringLiteral("group check: chosen %1").arg(chosen_components(*doc).size()));
        fix_together();
        wait(500);
        rows(QStringLiteral("grouped"));
        const QString second = doc->document->top_occurrences().value(1);
        doc->sel_kind = QStringLiteral("occurrence");
        doc->sel_uid = second;
        doc->viewer->drop_picks();
        open_move();
        wait(800);
        log_line(QStringLiteral("group check: the move carries %1 component(s)").arg(move_tops_.size()));
        close_move();
        choose();
        fix_component();
        wait(500);
        rows(QStringLiteral("grounded"));
        choose();
        fix_component();
        wait(500);
        rows(QStringLiteral("released"));
        doc->sel_kind = QStringLiteral("occurrence");
        doc->sel_uid = second;
        doc->viewer->drop_picks();
        open_move();
        wait(800);
        log_line(QStringLiteral("group check: free, the move carries %1 component(s)").arg(move_tops_.size()));
        close_move();
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_GROUP")) {
        const auto count = [this, doc](const QString &step) {
            rebuild_tree(*doc);
            QStringList ids;
            const std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
                for (int r = 0; r < doc->tree_model->rowCount(parent); ++r) {
                    const QModelIndex at = doc->tree_model->index(r, 0, parent);
                    if (at.data(KindRole).toString() == QLatin1String("constraint")) {
                        ids << at.data(SketchItemRole).toString();
                    }
                    walk(at);
                }
            };
            walk(QModelIndex());
            log_line(QStringLiteral("delete check: %1: %2 row(s) %3").arg(step).arg(ids.size()).arg(ids.join(QLatin1Char(' '))));
            return ids;
        };
        fix_component();   // a second row of its kind, beside the group
        wait(500);
        const QStringList all = count(QStringLiteral("before"));
        doc->tree->select_many_by_data(SketchItemRole, all);
        wait(300);
        log_line(QStringLiteral("delete check: chosen %1").arg(chosen_constraints(*doc).size()));
        delete_pressed();
        wait(800);
        count(QStringLiteral("after Del"));
        doc->document->command(R"({"cmd":"undo"})");
        refresh_document(*doc, false);
        count(QStringLiteral("after one undo"));
    }
    // The constraint panel: two flat faces picked in two copies, the preview, OK, the value edited, and undone.
    if (const QString picture = qEnvironmentVariable("MODELETA_DEBUG_CONSTRAIN"); !picture.isEmpty()) {
        const auto report = [doc](const QString &step) {
            const QJsonObject joints = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"joints"})"))).object();
            QStringList sets;
            for (const QJsonValue &value : joints.value(QStringLiteral("constraints")).toArray()) {
                const QJsonObject set = value.toObject();
                const QJsonObject row = set.value(QStringLiteral("rows")).toArray().first().toObject();
                sets << QStringLiteral("%1 %2 value %3 holds %4 state %5 %6").arg(set.value(QStringLiteral("uid")).toString(), row.value(QStringLiteral("type")).toString())
                            .arg(row.value(QStringLiteral("value")).toDouble()).arg(row.value(QStringLiteral("holds")).toBool())
                            .arg(set.value(QStringLiteral("state")).toString(), set.value(QStringLiteral("error")).toString());
            }
            log_line(QStringLiteral("constraint check: %1: %2 set(s) %3").arg(step).arg(sets.size()).arg(sets.join(QStringLiteral(" | "))));
        };
        const auto panel_text = [this](const QString &step) {
            QStringList texts;
            if (constraint_panel_ != nullptr) {
                for (QLineEdit *edit : constraint_panel_->findChildren<QLineEdit *>()) {
                    texts << edit->text();
                }
                for (QLabel *label : constraint_panel_->findChildren<QLabel *>()) {
                    texts << label->text();
                }
            }
            log_line(QStringLiteral("constraint check: panel %1: %2").arg(step, texts.join(QStringLiteral(" / "))));
        };
        const auto plane_of = [doc](const QString &body) {   // the biggest flat face
            QString name;
            double area = 0.0;
            const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                         QStringLiteral(R"({"query":"faces","body":"%1","limit":500})").arg(body).toStdString()))).object().value(QStringLiteral("faces")).toArray();
            for (const QJsonValue &value : faces) {
                const QJsonObject face = value.toObject();
                if (face.value(QStringLiteral("surface")).toString() == QLatin1String("plane") && face.value(QStringLiteral("area")).toDouble() >= area) {
                    area = face.value(QStringLiteral("area")).toDouble();
                    name = face.value(QStringLiteral("names")).toArray().first().toString();
                }
            }
            return name;
        };
        const auto press = [this](const QString &text) {
            if (constraint_panel_ != nullptr) {
                for (QPushButton *button : constraint_panel_->findChildren<QPushButton *>()) {
                    if (button->text() == QCoreApplication::translate("cadcat", text.toLatin1().constData())) {
                        button->click();
                        return;
                    }
                }
            }
        };
        const std::vector<NgBody> bodies = doc->document->shown_bodies();
        const QString body = bodies.empty() ? QString() : QString::fromStdString(bodies.front().uid).section(QLatin1Char('@'), 0, 0);
        const QString face = plane_of(body);
        log_line(QStringLiteral("constraint check: body %1 face %2 placements %3").arg(body, face).arg(bodies.size()));
        insert_constraint(QStringLiteral("offset"));
        wait(800);
        for (const NgBody &placed : bodies) {
            NgViewer::PickedName pick;
            pick.body = QString::fromStdString(placed.uid);
            pick.kind = QStringLiteral("face");
            pick.name = plane_of(pick.body);
            pick.occurrence = QString::fromStdString(placed.occurrence);
            doc->viewer->replay(pick);
            wait(700);
        }
        panel_text(QStringLiteral("after two picks"));
        report(QStringLiteral("preview"));
        press(QStringLiteral("OK"));
        wait(700);
        report(QStringLiteral("after OK"));
        const QJsonObject joints = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"joints"})"))).object();
        const QString set = joints.value(QStringLiteral("constraints")).toArray().first().toObject().value(QStringLiteral("uid")).toString();
        edit_constraint(*doc, set, 1, QStringLiteral("Offset.1"));
        wait(800);
        panel_text(QStringLiteral("edit"));
        if (constraint_panel_ != nullptr) {
            for (QDoubleSpinBox *box : constraint_panel_->findChildren<QDoubleSpinBox *>()) {
                box->setValue(box->value() + 15.0);
            }
        }
        wait(800);
        panel_text(QStringLiteral("after +15"));
        report(QStringLiteral("edit preview"));
        if (constraint_panel_ != nullptr) {
            grab().save(picture);
            doc->viewer->dump_to(picture + QStringLiteral("_view.png"));
            if (QAction *marks = findChild<QAction *>(QStringLiteral("ShowConstraintMarks"))) {
                marks->setChecked(false);
                doc->viewer->dump_to(picture + QStringLiteral("_nomarks.png"));
                marks->setChecked(true);
            }
            const auto marks_state = [this, doc](const char *when) {
                QStringList rows;
                for (const QStandardItem *item : doc->tree_model->findItems(QString(), Qt::MatchContains | Qt::MatchRecursive)) {
                    if (item->data(KindRole).toString() == QLatin1String("constraint")) {
                        rows << item->text() + (item->data(NgTreeOverlay::DimRole).toBool() ? QStringLiteral(" [grey]") : QString());
                    }
                }
                log_line(QStringLiteral("hide check: %1: %2").arg(QLatin1String(when), rows.join(QStringLiteral(" | "))));
            };
            marks_state("before");
            toggle_constraints(*doc, {});
            marks_state("all hidden");
            doc->viewer->dump_to(picture + QStringLiteral("_hidden.png"));
            toggle_constraints(*doc, {});
            marks_state("shown again");
            {
                // a part edited in the assembly: the picture stays, the marks step aside, and both come back
                const QJsonObject listed = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})"))).object();
                const QJsonObject top = listed.value(QStringLiteral("occurrences")).toArray().last().toObject();
                QString component, link;
                for (const QStandardItem *item : doc->tree_model->findItems(QString(), Qt::MatchContains | Qt::MatchRecursive)) {
                    if (item->data(UidRole).toString() == top.value(QStringLiteral("uid")).toString() && item->data(KindRole).toString() == QLatin1String("occurrence")) {
                        component = item->data(ComponentRole).toString();
                        link = item->data(LinkRole).toString();
                    }
                }
                doc->viewer->dump_to(picture + QStringLiteral("_asm.png"));
                enter_part(*doc, component, QStringLiteral("dil"), link, top.value(QStringLiteral("uid")).toString());
                wait(1500);
                log_line(QStringLiteral("context check: in part %1").arg(doc->context != nullptr ? QStringLiteral("yes") : QStringLiteral("no")));
                doc->viewer->dump_to(picture + QStringLiteral("_part.png"));
                log_line(QStringLiteral("context check: clicked %1, moved by %2 %3 %4").arg(clicked_instance(*doc)).arg(frame_of(*doc)[3]).arg(frame_of(*doc)[7]).arg(frame_of(*doc)[11]));
                leave_part(*doc);
                wait(1500);
                doc->viewer->dump_to(picture + QStringLiteral("_left.png"));
            }
        }
        press(QStringLiteral("OK"));
        wait(700);
        report(QStringLiteral("after edit OK"));
        doc->document->command(R"({"cmd":"undo"})");
        refresh_document(*doc, false);
        report(QStringLiteral("one undo"));
        // The other three: coincidence of two round faces, contact and angle of two flat ones.
        const auto face_of = [doc](const QString &body, const QString &surface) {
            const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                                         QStringLiteral(R"({"query":"faces","body":"%1","limit":500})").arg(body).toStdString()))).object().value(QStringLiteral("faces")).toArray();
            for (const QJsonValue &value : faces) {
                if (value.toObject().value(QStringLiteral("surface")).toString() == surface) {
                    return value.toObject().value(QStringLiteral("names")).toArray().first().toString();
                }
            }
            return QString();
        };
        for (const QString mode : {QStringLiteral("coincidence"), QStringLiteral("contact"), QStringLiteral("angle")}) {
            QStringList old;
            const QJsonArray there = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"joints"})"))).object()
                                         .value(QStringLiteral("constraints")).toArray();
            for (const QJsonValue &value : there) {
                old << value.toObject().value(QStringLiteral("uid")).toString() + QStringLiteral("/1");
            }
            if (!old.isEmpty()) {
                delete_constraints(*doc, old);
            }
            insert_constraint(mode);
            wait(500);
            for (const NgBody &placed : doc->document->shown_bodies()) {
                NgViewer::PickedName pick;
                pick.body = QString::fromStdString(placed.uid);
                pick.kind = QStringLiteral("face");
                pick.name = mode == QLatin1String("coincidence") ? face_of(pick.body, QStringLiteral("cylinder")) : plane_of(pick.body);
                pick.occurrence = QString::fromStdString(placed.occurrence);
                doc->viewer->replay(pick);
                wait(500);
            }
            panel_text(mode);
            press(QStringLiteral("OK"));
            wait(500);
            report(mode);
            if (mode == QLatin1String("contact")) {
                // the parts now touch: the interference check lists the faces
                open_clash();
                wait(1500);
                if (clash_dock_ != nullptr) {
                    clash_dock_->findChildren<QRadioButton *>().value(1)->setChecked(true);
                    wait(1500);
                    clash_dock_->findChild<QCheckBox *>()->setChecked(true);
                    wait(1500);
                    if (QListWidget *list = clash_dock_->findChild<QListWidget *>(); list != nullptr && list->count() > 0) {
                        list->setCurrentRow(list->count() - 1);
                        wait(700);
                        log_line(QStringLiteral("clash check: %1").arg(list->item(list->count() - 1)->text().replace(QLatin1Char('\n'), QLatin1Char(' '))));
                        doc->viewer->dump_to(picture + QStringLiteral("_touch.png"));
                        grab().save(picture + QStringLiteral("_touchwin.png"));
                    }
                }
                close_clash();
            }
            if (mode == QLatin1String("contact") || mode == QLatin1String("coincidence")) {
                // what is still free under this one constraint, and its handles
                open_dof();
                wait(1500);
                if (QListWidget *list = dof_dock_ == nullptr ? nullptr : dof_dock_->findChild<QListWidget *>(); list != nullptr && list->count() > 0) {
                    list->setCurrentRow(0);
                    doc->viewer->fit_all();
                    wait(1500);
                    doc->viewer->dump_to(picture + QStringLiteral("_dof_") + mode + QStringLiteral(".png"));
                    grab().save(picture + QStringLiteral("_dofwin_") + mode + QStringLiteral(".png"));
                    // a handle released 5 mm along and 0.3 rad around: the part must go there and the constraint hold
                    const auto state = [doc](const QString &when) {
                        const QJsonObject joints = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"joints"})"))).object();
                        const QJsonArray instances = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"instances"})"))).array();
                        log_line(QStringLiteral("dof drag %1: %2 | %3").arg(when,
                            QString::fromUtf8(QJsonDocument(instances.last().toObject().value(QStringLiteral("transform")).toArray()).toJson(QJsonDocument::Compact)),
                            QString::fromUtf8(QJsonDocument(joints.value(QStringLiteral("constraints")).toArray()).toJson(QJsonDocument::Compact))));
                    };
                    if (QCheckBox *all = dof_dock_->findChild<QCheckBox *>()) {
                        all->setChecked(true);
                        wait(1500);
                        doc->viewer->dump_to(picture + QStringLiteral("_dofall_") + mode + QStringLiteral(".png"));
                        all->setChecked(false);
                        wait(700);
                    }
                    state(QStringLiteral("before"));
                    gp_Trsf handle;
                    handle.SetTranslation(gp_Vec(mode == QLatin1String("contact") ? 5 : 0, 0, mode == QLatin1String("contact") ? 0 : 5));
                    emit doc->viewer->move_released(handle);
                    wait(2000);
                    state(QStringLiteral("after slide"));
                    gp_Trsf turn;
                    turn.SetRotation(gp_Ax1(doc->viewer->move_pivot(), gp_Dir(0, 0, 1)), 0.3);
                    emit doc->viewer->move_released(turn);
                    wait(2000);
                    state(QStringLiteral("after turn"));
                }
                close_dof();
            }
        }
    }
    if (const QString target = qEnvironmentVariable("MODELETA_DEBUG_INSERT_SAVE"); !target.isEmpty()) {
        save_into(target);
        log_line(QStringLiteral("insert check: saved: %1").arg(QDir(target).entryList(QDir::Files).join(QLatin1String(", "))));
    }
    log_line(QStringLiteral("insert check: done"));
}

} // namespace cadcat
