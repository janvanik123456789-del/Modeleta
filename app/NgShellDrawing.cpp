// SPDX-License-Identifier: MIT
//
// Drawings in the shell (docs/VYKRESY.md): File > Drawing, and a window per drawing. A drawing is kept in the part or product it
// shows (the kernel's Drawings folder), so the window works on that document's kernel and its Undo, Redo and Save are the document's.

#include "NgShell.hpp"
#include "NgPartDrawings.hpp"
#include "NgShellRoles.hpp"
#include "NgCommandSearch.hpp"
#include <QSettings>
#include "NgLog.hpp"
#include <QUrl>
#include <QMessageBox>
#include <QDesktopServices>
#include <QToolButton>

#include "NgDimensionStyles.hpp"

#include "NgDocument.hpp"
#include "NgDrawing.hpp"
#include "NgDrawingStage.hpp"
#include "NgViewSketch.hpp"
#include "NgIconLibrary.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"
#include "drawings/DrawingSheetView.hpp"
#include "drawings/DrawingWorkspace.hpp"
#include "framework/Icons.hpp"
#include "NgIcons.hpp"

#include <QCoreApplication>
#include <QCursor>
#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QEventLoop>
#include <QFileDialog>
#include <QInputDialog>
#include <QPushButton>
#include <QFileInfo>
#include <QStandardPaths>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPointer>
#include <QFrame>
#include <QHBoxLayout>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QToolBar>
#include <QActionGroup>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>

namespace cadcat {

// The sheet template chosen in Options; the ISO title block is the Czech one when the program speaks Czech.
static QString chosen_template(const QSettings &settings) {
    const QString chosen = settings.value("drawing/template", "iso").toString();
    return chosen == QLatin1String("iso") && qgetenv("MODELETA_DRAWING_LANG") == "cs" ? QStringLiteral("iso-cs") : chosen;
}

namespace {

// A group of tools in one button that opens sideways (the classic flyout): the button shows the tool used last and a click runs it; the small
// triangle (or the right button) opens a row of the group's tools beside the bar, on the side that has room.
class NgFlyoutButton : public QToolButton {
public:
    NgFlyoutButton(const QList<QAction *> &actions, QWidget *parent) : QToolButton(parent), actions_(actions) {
        setAutoRaise(true);
        setToolButtonStyle(Qt::ToolButtonIconOnly);
        show_action(actions_.first());
        connect(this, &QToolButton::clicked, this, [this] {
            if (current_ != nullptr) {
                current_->trigger();
            }
        });
        for (QAction *action : actions_) {
            connect(action, &QAction::triggered, this, [this, action] { show_action(action); });
        }
    }

protected:
    void paintEvent(QPaintEvent *event) override {
        QToolButton::paintEvent(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0x30, 0x30, 0x30));
        const bool left = opens_left();
        const QPointF tip = left ? QPointF(4, height() - 8) : QPointF(width() - 4, height() - 8);
        const double side = left ? 4 : -4;
        painter.drawPolygon(QPolygonF() << tip << QPointF(tip.x() + side, tip.y() - 3.5) << QPointF(tip.x() + side, tip.y() + 3.5));
    }
    void mousePressEvent(QMouseEvent *event) override {
        const bool corner = opens_left() ? event->pos().x() < width() / 3 : event->pos().x() > width() * 2 / 3;
        if (event->button() == Qt::RightButton || (event->button() == Qt::LeftButton && corner && event->pos().y() > height() / 2)) {
            open_row();
            return;
        }
        QToolButton::mousePressEvent(event);
    }

private:
    bool opens_left() const { return mapToGlobal(rect().center()).x() > screen_middle(); }
    int screen_middle() const {
        const QScreen *screen = this->screen();
        return screen == nullptr ? 0 : screen->geometry().center().x();
    }
    void show_action(QAction *action) {
        current_ = action;
        setIcon(action->icon());
        setToolTip(action->toolTip());
    }
    void open_row() {
        auto *row = new QFrame(nullptr, Qt::Popup);
        row->setAttribute(Qt::WA_DeleteOnClose);
        row->setFrameShape(QFrame::StyledPanel);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(2, 2, 2, 2);
        layout->setSpacing(2);
        for (QAction *action : actions_) {
            auto *button = new QToolButton(row);
            button->setDefaultAction(action);
            button->setAutoRaise(true);
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
            button->setIconSize(iconSize());
            connect(action, &QAction::triggered, row, &QWidget::close);
            layout->addWidget(button);
        }
        row->adjustSize();
        const QPoint corner = mapToGlobal(QPoint(0, 0));
        row->move(opens_left() ? QPoint(corner.x() - row->width(), corner.y()) : QPoint(corner.x() + width(), corner.y()));
        row->show();
    }

    QList<QAction *> actions_;
    QAction *current_ = nullptr;
};

} // namespace

NgShell::DrawingWindow *NgShell::active_drawing() {
    QMdiSubWindow *window = mdi_->activeSubWindow();
    if (window == nullptr) {
        return nullptr;
    }
    for (DrawingWindow &drawing : drawings_) {
        if (drawing.window == window) {
            return &drawing;
        }
    }
    return nullptr;
}

NgShell::Doc *NgShell::working_doc() {
    if (Doc *doc = active_doc(); doc != nullptr) {
        return doc;
    }
    const DrawingWindow *drawing = active_drawing();
    return drawing == nullptr ? nullptr : drawing->owner;
}

void NgShell::refresh_drawings(const Doc *owner) {
    for (DrawingWindow &drawing : drawings_) {
        if (drawing.owner == owner && drawing.window->isVisible()) {
            drawing.content->refresh();
        }
    }
}

void NgShell::close_drawings_of(const Doc *owner) {
    if (orientation_.doc == owner) {
        cancel_orientation();
    }
    const std::vector<DrawingWindow> mine = [&] {
        std::vector<DrawingWindow> found;
        for (const DrawingWindow &drawing : drawings_) {
            if (drawing.owner == owner) {
                found.push_back(drawing);
            }
        }
        return found;
    }();
    drawings_.erase(std::remove_if(drawings_.begin(), drawings_.end(), [owner](const DrawingWindow &drawing) { return drawing.owner == owner; }),
                    drawings_.end());
    // Deleted at once, not later: the environment in the window reads the document that is about to go.
    // Silently: the document's own window may be on its way out, and an activation would reach for it.
    const QSignalBlocker silent(mdi_);
    for (const DrawingWindow &drawing : mine) {
        delete drawing.window;
    }
}

void NgShell::rebuild_drawing_menu() {
    drawing_menu_->clear();
    Doc *doc = working_doc();
    // With nothing open a drawing still starts the work: in a file of its own, of a model chosen.
    drawing_menu_->addAction(QCoreApplication::translate("cadcat", "&Drawing"), this, [this] { add_drawing(); });
    if (doc == nullptr) {
        return;
    }
    QJsonArray rows;
    try {
        rows = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"drawings"})"))).array();
    } catch (const KernelError &) {
        return;
    }
    if (rows.isEmpty()) {
        return;
    }
    drawing_menu_->addSeparator();
    for (const QJsonValue &value : rows) {
        const QJsonObject row = value.toObject();
        const QString uid = row.value(QStringLiteral("drawing")).toString();
        const QString name = row.value(QStringLiteral("name")).toString();
        drawing_menu_->addAction(name, this, [this, doc, uid] { open_drawing(*doc, uid); });
    }
}

namespace {

// Where a new drawing file of `model` is offered: beside it, under its name, not over one already there.
QString proposed_drawing_file(const QString &model) {
    const QFileInfo info(model);
    QString path = info.absoluteDir().filePath(info.completeBaseName() + QStringLiteral(".mldrw"));
    for (int n = 2; QFileInfo::exists(path); ++n) {
        path = info.absoluteDir().filePath(QStringLiteral("%1_%2.mldrw").arg(info.completeBaseName()).arg(n));
    }
    return path;
}

} // namespace

// Drawing: a sheet at once; in a drawing file, one more drawing of it.
void NgShell::add_drawing() {
    Doc *doc = working_doc();
    if (doc != nullptr && doc->document->drawing_file()) {
        new_drawing();
    } else {
        new_sheet();
    }
}

NgViewSketch *NgShell::view_sketch_trial() {
    new_sheet();
    DrawingWindow *drawing = active_drawing();
    if (drawing == nullptr || drawing->view_sketch == nullptr) {
        return nullptr;
    }
    const QString added = QStringLiteral(R"({"cmd":"add_drawing_view","drawing":"%1","type":"base","subject":{"type":"empty"},"scale":"1:1","at":[100,100]})");
    drawing->owner->document->command(added.arg(drawing->content->drawing()).toStdString());
    drawing->content->refresh();
    return drawing->view_sketch;
}

void NgShell::new_sheet() {
    QString model;
    if (Doc *doc = active_doc(); doc != nullptr) {
        const QString path = QString::fromStdString(doc->document->path());
        if (!path.isEmpty() && !in_session(path)) {
            // The drawing shows the model as its file holds it.
            if (doc->document->modified() && !save_doc(*doc, false)) {
                return;
            }
            model = path;
        }
    }
    // Kept with the session's files until the user says where (classic CAD: a new drawing is a window, not a file).
    const QString folder = QDir(session_root()).filePath(QStringLiteral("drawing-%1").arg(++sheet_count_));
    const QString name = model.isEmpty() ? QCoreApplication::translate("cadcat", "Drawing%1").arg(sheet_count_) : QFileInfo(model).completeBaseName();
    const QString path = QDir(folder).filePath(name + QStringLiteral(".mldrw"));
    QDir().mkpath(folder);
    QString error;
    if (!NgDocument::write_drawing_file(path, model, "[]", &error)) {
        report_error(error);
        return;
    }
    openPath(path);
}

void NgShell::add_part_drawings() {
    Doc *doc = working_doc();
    if (doc == nullptr || !doc->document->is_product() || doc->document->drawing_file()) {
        return;
    }
    const QString model = QString::fromStdString(doc->document->path());
    // The drawing shows the model as its file holds it.
    if (model.isEmpty() || in_session(model) || (doc->document->modified() && !save_doc(*doc, false))) {
        report_error(QCoreApplication::translate("cadcat", "Save the assembly first."));
        return;
    }
    const QString folder = QDir(session_root()).filePath(QStringLiteral("drawing-%1").arg(++sheet_count_));
    const QString path = QDir(folder).filePath(QFileInfo(model).completeBaseName() + QStringLiteral(".mldrw"));
    QDir().mkpath(folder);
    QString error;
    if (!NgDocument::write_drawing_file(path, model, "[]", &error)) {
        report_error(error);
        return;
    }
    const QSettings settings;
    QJsonObject add{{"projection", settings.value("drawing/projection", "first_angle").toString()},
                    {"dimension_style", current_dimension_style()}};
    const QString sheet_template = chosen_template(settings);
    if (sheet_template != QLatin1String("simple")) {
        add.insert("template", sheet_template);
    }
    const QString author = settings.value("drawing/author").toString();
    if (!author.isEmpty()) {
        add.insert("title_block", QJsonObject{{"author", author}});
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    int sheets = 0;
    try {
        std::unique_ptr<NgDocument> drawing = NgDocument::open(path.toStdString());
        sheets = make_part_drawings(*drawing, add, &error);
        if (sheets > 0) {
            drawing->save_as(path.toStdString());
        }
    } catch (const KernelError &failure) {
        error = QString::fromStdString(failure.what());
    }
    QApplication::restoreOverrideCursor();
    if (sheets == 0 || !error.isEmpty()) {
        report_error(error);
        return;
    }
    openPath(path);
}

void NgShell::merge_drawings_back() {
    Doc *source = working_doc();
    if (source == nullptr || !source->document->drawing_file() || source->document->model_path().empty()) {   // nothing to save into
        return;
    }
    const QString model = QString::fromStdString(source->document->model_path());
    const std::string drawings = source->document->drawings_json();
    const QString file = QString::fromStdString(source->document->path());
    Doc *target = model_window(model);
    if (target == nullptr) {
        return;
    }
    try {
        target->document->merge_drawings(drawings);
        source->document->command(R"({"cmd":"mark_saved"})");
    } catch (const KernelError &failure) {
        report_error(QString::fromStdString(failure.what()));
        return;
    }
    if (!save_doc(*target, false)) {
        return;   // the model holds them unsaved, the drawing window stays
    }
    // They live in the model now: the drawing file's windows go.
    close_drawings_of(source);
    drawing_docs_.erase(std::remove(drawing_docs_.begin(), drawing_docs_.end(), source), drawing_docs_.end());
    delete source;
    refresh_document(*target, false);
    try {
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(target->document->query(R"({"query":"drawings"})"))).array();
        if (!rows.isEmpty()) {
            open_drawing(*target, rows.last().toObject().value(QStringLiteral("drawing")).toString());
        }
    } catch (const KernelError &) {
    }
    hint_->setText(in_session(file)
                       ? QCoreApplication::translate("cadcat", "The drawing was saved into %1.").arg(QFileInfo(model).fileName())
                       : QCoreApplication::translate("cadcat", "The drawing was saved into %1. The file %2 stays on the disk.")
                             .arg(QFileInfo(model).fileName(), QFileInfo(file).fileName()));
}

NgShell::Doc *NgShell::model_window(const QString &model) {
    const auto opened = [this, &model]() -> Doc * {
        for (Doc *doc : docs_) {
            if (QFileInfo(QString::fromStdString(doc->document->path())) == QFileInfo(model)) {
                return doc;
            }
        }
        return nullptr;
    };
    Doc *found = opened();
    if (found == nullptr && openPath(model)) {
        found = opened();
    }
    return found;
}

bool NgShell::give_drawing_a_model(Doc &drawing) {
    // The 3D files open beside the drawing come first; with none, a file is asked for.
    std::vector<Doc *> open;
    for (Doc *doc : docs_) {
        const QString path = QString::fromStdString(doc->document->path());
        if (!path.isEmpty() && !in_session(path)) {
            open.push_back(doc);
        }
    }
    Doc *chosen = open.size() == 1 ? open.front() : nullptr;
    if (open.size() > 1) {
        QStringList names;
        for (const Doc *doc : open) {
            names << doc->base_name;
        }
        bool ok = false;
        const QString name = QInputDialog::getItem(this, QCoreApplication::translate("cadcat", "Model of the Drawing"),
                                                   QCoreApplication::translate("cadcat", "Draw which of the open files?"), names, 0, false, &ok);
        if (!ok) {
            return false;
        }
        chosen = open[size_t(names.indexOf(name))];
    }
    QString model;
    if (chosen != nullptr) {
        // The drawing shows the model as its file holds it.
        if (chosen->document->modified() && !save_doc(*chosen, false)) {
            return false;
        }
        model = QString::fromStdString(chosen->document->path());
    } else {
        model = QFileDialog::getOpenFileName(this, QCoreApplication::translate("cadcat", "Model of the Drawing"),
                                             QFileInfo(QString::fromStdString(drawing.document->path())).absolutePath(),
                                             QCoreApplication::translate("cadcat", "Modeleta designs (*.mlpart *.mlasm *.mitpart *.mitproduct *.mitcad);;All files (*)"));
        if (model.isEmpty()) {
            return false;
        }
    }
    QString error;
    if (!drawing.document->attach_model(model, &error)) {
        report_error(error);
        return false;
    }
    hint_->setText(QCoreApplication::translate("cadcat", "The drawing now draws %1.").arg(QFileInfo(model).fileName()));
    return true;
}

bool NgShell::open_drawing_file(const QString &path) {
    const QFileInfo wanted(path);
    for (const DrawingWindow &drawing : drawings_) {
        if (drawing.owner->document->drawing_file() && QFileInfo(QString::fromStdString(drawing.owner->document->path())) == wanted) {
            mdi_->setActiveSubWindow(drawing.window);
            return true;
        }
    }
    std::unique_ptr<NgDocument> document;
    try {
        document = NgDocument::open(path.toStdString());
    } catch (const KernelError &error) {
        QApplication::restoreOverrideCursor();
        report_error(wanted.fileName() + QStringLiteral(": ") + QString::fromStdString(error.what()));
        QApplication::setOverrideCursor(Qt::WaitCursor);
        return false;
    }
    remember_recent(path);
    auto *doc = new Doc;
    doc->document = std::move(document);
    doc->base_name = wanted.fileName();
    drawing_docs_.push_back(doc);
    show_start_page(false);
    open_first_drawing(*doc);
    if (std::none_of(drawings_.begin(), drawings_.end(), [doc](const DrawingWindow &drawing) { return drawing.owner == doc; })) {
        drawing_docs_.pop_back();
        delete doc;
        if (docs_.empty() && drawings_.empty()) {
            show_start_page(true);
        }
        return false;
    }
    update_titles();
    show_document_name();
    hint_->setText(QStringLiteral("%1 %2").arg(QCoreApplication::translate("cadcat", "Opened"), doc->base_name));
    return true;
}

void NgShell::update_drawing_from_model() {
    DrawingWindow *drawing = active_drawing();
    if (drawing == nullptr) {
        return;
    }
    Doc *owner = drawing->owner;
    const bool reload = owner->document->drawing_file() && owner->document->model_stale();
    if (reload) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        QString error;
        const bool done = owner->document->reload_model(&error);
        QApplication::restoreOverrideCursor();
        if (!done) {
            report_error(error);
            return;
        }
    }
    for (DrawingWindow &each : drawings_) {
        if (each.owner == owner) {
            each.content->refresh();
        }
    }
    update_titles();
    if (reload) {
        hint_->setText(QCoreApplication::translate("cadcat", "The model was read again."));
    }
}

bool NgShell::save_drawing(Doc &doc, bool as) {
    QString path = QString::fromStdString(doc.document->path());
    if (as || in_session(path)) {
        if (in_session(path)) {   // never saved: offered beside its model, else among the documents
            const QString model = QString::fromStdString(doc.document->model_path());
            path = proposed_drawing_file(!model.isEmpty() ? model
                                             : QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(doc.base_name));
        }
        path = qEnvironmentVariableIsSet("MODELETA_DEBUG_SAVE_AS")
                   ? qEnvironmentVariable("MODELETA_DEBUG_SAVE_AS")
                   : QFileDialog::getSaveFileName(this, QStringLiteral("Save"), path, QCoreApplication::translate("cadcat", "Drawing (*.mldrw)"));
        if (path.isEmpty()) {
            return false;
        }
    }
    try {
        doc.document->save_as(path.toStdString());
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
        return false;
    }
    doc.base_name = QFileInfo(path).fileName();
    remember_recent(path);
    hint_->setText(QCoreApplication::translate("cadcat", "Saved %1").arg(doc.base_name));
    if (doc.document->model_changed()) {
        const QString model = QString::fromStdString(doc.document->model_path());
        report_error(model.isEmpty()
                         ? QCoreApplication::translate("cadcat", "Only the drawings were saved. A drawing file does not keep a 3D model: make it in a part and draw that.")
                         : QCoreApplication::translate("cadcat", "Only the drawings were saved. The changes of the model are not saved from a drawing file: make them in the file of the model, %1.")
                               .arg(QFileInfo(model).fileName()));
    }
    for (DrawingWindow &drawing : drawings_) {
        if (drawing.owner == &doc) {
            drawing.title = doc.base_name;
            drawing.content->set_title(QFileInfo(doc.base_name).completeBaseName());
            drawing.content->refresh();
        }
    }
    update_titles();
    show_document_name();
    return true;
}

void NgShell::open_first_drawing(Doc &doc) {
    try {
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(R"({"query":"drawings"})"))).array();
        if (!rows.isEmpty()) {
            open_drawing(doc, rows.first().toObject().value(QStringLiteral("drawing")).toString());
        } else {
            new_drawing_in(doc);   // a drawing file is never an empty window
        }
    } catch (const KernelError &) {
    }
}

bool NgShell::find_drawing_model(const QString &path) {
    QString model;
    std::string drawings;
    QString error;
    if (!NgDocument::read_drawing_file(path, &model, &drawings, &error)) {
        report_error(QFileInfo(path).fileName() + QStringLiteral(": ") + error);
        return false;
    }
    if (model.isEmpty() || QFileInfo::exists(model)) {
        return true;
    }
    const QString found = QFileDialog::getOpenFileName(
        this, QCoreApplication::translate("cadcat", "Where is the model %1?").arg(QFileInfo(model).fileName()),
        QFileInfo(path).absolutePath(), QCoreApplication::translate("cadcat", "Modeleta designs (*.mlpart *.mlasm *.mitpart *.mitproduct *.mitcad);;All files (*)"));
    if (found.isEmpty()) {
        return false;
    }
    if (!NgDocument::write_drawing_file(path, found, drawings, &error)) {
        report_error(error);
        return false;
    }
    return true;
}

void NgShell::debug_drawing_file(const QString &file) {
    const auto say = [](const QString &text) {
        QFile out(qEnvironmentVariable("MODELETA_DEBUG_DRAWING_OUT"));
        if (out.open(QIODevice::Append)) {
            out.write((text + QLatin1Char('\n')).toUtf8());
        }
    };
    const auto bytes = [](const QString &path) {
        QFile in(path);
        return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
    };
    const auto count = [](Doc &doc, const char *query) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(doc.document->query(query))).array().size();
    };
    say(QStringLiteral("open %1").arg(openPath(file) ? 1 : 0));
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_MENUS")) {
        const std::function<void(QMenu *, int)> list = [&](QMenu *menu, int depth) {
            emit menu->aboutToShow();
            for (QAction *action : menu->actions()) {
                if (action->isSeparator() || !action->isVisible()) {
                    continue;
                }
                say(QString(depth * 2, QLatin1Char(' ')) + action->text() + (action->isEnabled() ? QString() : QStringLiteral("  (grey)")));
                if (action->menu() != nullptr && depth < 2) {
                    list(action->menu(), depth + 1);
                }
            }
        };
        for (QAction *top : menuBar()->actions()) {
            if (top->isVisible() && top->menu() != nullptr) {
                say(top->text());
                if (top->menu() == app_tools_menu_ || top->menu() == help_menu_) {
                    list(top->menu(), 1);
                }
            }
        }
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_PART_DRAWINGS")) {
        add_part_drawings();
        if (const Doc *set = working_doc()) {
            say(QStringLiteral("set %1, drawing file %2").arg(set->base_name).arg(set->document->drawing_file()));
        }
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_NEW_SHEET")) {
        new_sheet();
        if (const Doc *sheet = working_doc()) {
            say(QStringLiteral("sheet %1, unsaved %2").arg(sheet->base_name).arg(in_session(QString::fromStdString(sheet->document->path()))));
        }
    }
    Doc *doc = working_doc();
    if (doc == nullptr) {
        return;
    }
    const QString model = QString::fromStdString(doc->document->model_path());
    const QByteArray before = bytes(model);
    say(QStringLiteral("3D documents %1, MDI windows %2").arg(docs_.size()).arg(mdi_->subWindowList().size()));
    say(QStringLiteral("model %1, drawings %2, windows %3, changed %4").arg(QFileInfo(model).fileName())
            .arg(count(*doc, R"({"query":"drawings"})")).arg(drawings_.size()).arg(doc->document->model_changed()));
    {
        QEventLoop loop;
        QTimer::singleShot(12000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (count(*doc, R"({"query":"drawings"})") == 0) {
        new_drawing();
        doc->document->command(R"({"cmd":"add_drawing_annotation","drawing":"D1","sheet":0,"type":"text","at":[100,150],"text":"Test"})");
        QEventLoop loop;
        QTimer::singleShot(4000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_DRAWING_COMMAND")) {
        doc->document->command(qEnvironmentVariable("MODELETA_DEBUG_DRAWING_COMMAND").toStdString());
        QEventLoop loop;
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_DRAWING_MODEL")) {
        const bool model_open = openPath(qEnvironmentVariable("MODELETA_DEBUG_DRAWING_MODEL"));
        say(QStringLiteral("model opened %1, attached %2").arg(model_open).arg(give_drawing_a_model(*doc)));
        say(QStringLiteral("model now %1, 3D documents %2").arg(QFileInfo(QString::fromStdString(doc->document->model_path())).fileName()).arg(docs_.size()));
        for (DrawingWindow &drawing : drawings_) {
            if (drawing.owner == doc) {
                drawing.content->refresh();
                mdi_->setActiveSubWindow(drawing.window);
            }
        }
        const QByteArray made = QByteArray::fromStdString(doc->document->command(
            R"({"cmd":"add_drawing_view","drawing":"D1","sheet":0,"type":"base","direction":"top","at":[100,180]})"));
        say(QStringLiteral("view: %1").arg(QString::fromUtf8(made).left(160)));
        for (DrawingWindow &drawing : drawings_) {
            if (drawing.owner == doc) {
                drawing.content->refresh();
            }
        }
        QEventLoop loop;
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_MODEL_SWAP")) {
        // Another part written over the model, as a save in another window would do.
        QFile out(QString::fromStdString(doc->document->model_path()));
        const QByteArray other = bytes(qEnvironmentVariable("MODELETA_DEBUG_MODEL_SWAP"));
        const bool stale_before = doc->document->model_stale();
        if (!other.isEmpty() && out.open(QIODevice::WriteOnly)) {
            out.write(other);
            out.close();
        }
        say(QStringLiteral("stale before %1, after %2").arg(stale_before).arg(doc->document->model_stale()));
        grab().save(file + QStringLiteral(".before.png"));
        update_drawing_from_model();
        say(QStringLiteral("updated, stale %1, modified %2").arg(doc->document->model_stale()).arg(doc->document->modified()));
        QEventLoop loop;
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    grab().save(file + QStringLiteral(".png"));
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_DRAWING_PROPS")) {
        for (DrawingWindow &drawing : drawings_) {
            if (drawing.owner == doc) {
                drawing.content->workspace().showProperties();
            }
        }
        QEventLoop loop;
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        loop.exec();
        grab().save(file + QStringLiteral(".props.png"));
        if (auto *ok = findChild<QPushButton *>(QStringLiteral("drawingPanelOk"))) {
            say(QStringLiteral("ok button visible %1").arg(ok->isVisible()));
            ok->click();
            say(QStringLiteral("after OK visible %1").arg(ok->isVisible()));
        }
    }
    if (const QString tool = qEnvironmentVariable("MODELETA_DEBUG_DRAWING_TOOL"); !tool.isEmpty()) {
        for (DrawingWindow &drawing : drawings_) {
            if (drawing.owner == doc) {
                drawing.content->workspace().startTool(tool);
            }
        }
        QEventLoop loop;
        QTimer::singleShot(2000, &loop, &QEventLoop::quit);
        loop.exec();
        if (auto *panel = findChild<QWidget *>(QStringLiteral("drawingPanel"))) {
            say(QStringLiteral("tool %1 form visible %2").arg(tool).arg(panel->isVisible()));
        }
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_DRAWING_NORMAL")) {
        if (QMdiSubWindow *window = mdi_->activeSubWindow() != nullptr ? mdi_->activeSubWindow() : mdi_->currentSubWindow()) {
            window->showNormal();
            window->resize(mdi_->viewport()->width() / 2, mdi_->viewport()->height());
            QEventLoop loop;
            QTimer::singleShot(3000, &loop, &QEventLoop::quit);
            loop.exec();
            grab().save(file + QStringLiteral(".half.png"));
        }
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_DRAWING_TABLE")) {
        // The parts list's window pictured: the tool opens the table already there.
        QTimer::singleShot(3000, this, [file] {
            if (QWidget *window = QApplication::activeModalWidget()) {
                window->grab().save(file + QStringLiteral(".table.png"));
                window->close();
            }
        });
        QStringList seen;
        bool done = false;
        for (QAbstractButton *button : findChildren<QAbstractButton *>()) {
            const QString name = button->text() + QLatin1Char('|') + button->toolTip().left(30) + QLatin1Char('|') + button->objectName();
            seen << name;
            if (!done && (name.contains(QStringLiteral("Kusovn")) || name.contains(QStringLiteral("parts_list")))) {
                done = true;
                button->click();
                break;   // the click may rebuild the panel and its buttons
            }
        }
        if (!done) {
            say(seen.join(QStringLiteral("; ")));
        }
        QEventLoop loop;
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    doc->document->command(R"({"cmd":"add_drawing_sheet","drawing":"D1"})");
    say(QStringLiteral("edited: modified %1, model changed %2").arg(doc->document->modified()).arg(doc->document->model_changed()));
    say(QStringLiteral("saved %1, model file same %2, modified %3").arg(save_doc(*doc, false)).arg(bytes(model) == before).arg(doc->document->modified()));
    merge_drawings_back();
    Doc *target = working_doc();
    say(QStringLiteral("merged: window %1, drawings %2, model file same %3").arg(target == nullptr ? QString() : target->base_name)
            .arg(target == nullptr ? -1 : count(*target, R"({"query":"drawings"})")).arg(bytes(model) == before));
    for (const std::vector<Doc *> *list : {&docs_, &drawing_docs_}) {
        for (Doc *open : *list) {
            open->document->command(R"({"cmd":"mark_saved"})");
        }
    }
}

void NgShell::new_drawing() {
    if (Doc *doc = working_doc(); doc != nullptr) {
        new_drawing_in(*doc);
    }
}

void NgShell::new_drawing_in(Doc &target) {
    Doc *doc = &target;
    try {
        // What the Options page Drawing says: the format, the orientation, the projection, the standard, the author.
        const QSettings settings;
        const QString size = settings.value("drawing/size", "A3").toString();
        const QString usual = size == QLatin1String("A4") ? QStringLiteral("portrait") : QStringLiteral("landscape");
        QJsonObject add{{"cmd", "add_drawing"}, {"size", size},
                        {"orientation", settings.value("drawing/orientation", usual).toString()},
                        {"projection", settings.value("drawing/projection", "first_angle").toString()},
                        {"dimension_style", current_dimension_style()}};
        const QString sheet_template = chosen_template(settings);
        if (sheet_template != QLatin1String("simple")) {
            add.insert("template", sheet_template);   // a built-in template of the kernel (iso, ansi, blank)
        }
        const QString author = settings.value("drawing/author").toString();
        if (!author.isEmpty()) {
            add.insert("title_block", QJsonObject{{"author", author}});
        }
        const QJsonObject made = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(
            QJsonDocument(add).toJson(QJsonDocument::Compact).toStdString()))).object();
        const QString error = made.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            report_error(error);
            return;
        }
        open_drawing(*doc, made.value(QStringLiteral("drawing")).toString());
    } catch (const KernelError &error) {
        report_error(QString::fromStdString(error.what()));
    }
}

void NgShell::open_drawing(Doc &doc, const QString &uid) {
    for (DrawingWindow &drawing : drawings_) {
        if (drawing.owner == &doc && drawing.content->drawing() == uid) {
            mdi_->setActiveSubWindow(drawing.window);
            return;
        }
    }
    auto *content = new NgDrawingStage(doc.document.get(), QFileInfo(doc.base_name).completeBaseName());
    NgViewSketch *view_sketch = NgViewSketch::attach(*content, *doc.document);
    QMdiSubWindow *window = mdi_->addSubWindow(content);
    window->setAttribute(Qt::WA_DeleteOnClose);
    DrawingWindow entry;
    entry.window = window;
    entry.content = content;
    entry.owner = &doc;
    entry.title = doc.base_name;
    entry.view_sketch = view_sketch;
    drawings_.push_back(entry);
    connect(view_sketch, &NgViewSketch::opened, this, [this, view_sketch] {
        NgSketcher *sketcher = view_sketch->sketcher();
        connect(sketcher, &NgSketcher::tool_changed, this, [this](int tool) {
            if (QAction *action = sketch_tool_actions_.value(tool)) {
                action->setChecked(true);
            }
        });
        // The right click of a drawing tool: how a line's chain goes on, and the Construction switch.
        connect(sketcher, &NgSketcher::chain_menu_requested, this, [this, sketcher](const QPoint &pos) {
            QMenu menu(this);
            if (sketcher->chain_in_flight()) {
                menu.addAction(tr("Continue with a line"), this, [sketcher] { sketcher->continue_chain(NgSketcher::ChainArc::None); });
                menu.addAction(tr("Continue with a tangent arc"), this, [sketcher] { sketcher->continue_chain(NgSketcher::ChainArc::Tangent); })
                    ->setEnabled(sketcher->tangent_possible());
                menu.addAction(tr("Continue with an arc through three points"), this,
                               [sketcher] { sketcher->continue_chain(NgSketcher::ChainArc::ThreePoint); });
                menu.addSeparator();
            }
            QAction *construction = menu.addAction(tr("Construction element"));
            construction->setCheckable(true);
            construction->setChecked(sketcher->construction());
            connect(construction, &QAction::toggled, this, [this](bool on) { sketch_construction_action_->setChecked(on); });
            menu.exec(pos);
        });
        if (sketch_construction_action_ != nullptr) {
            sketcher->set_construction(sketch_construction_action_->isChecked());
            sketcher->set_snap_to_grid(sketch_snap_action_->isChecked());
        }
        sync_view_sketch_bar();
    });
    connect(view_sketch, &NgViewSketch::closed, this, [this] {
        // No tool is in hand any more.
        for (QAction *action : sketch_tool_actions_) {
            if (action->isChecked() && action->actionGroup() != nullptr) {
                action->actionGroup()->setExclusive(false);
                action->setChecked(false);
                action->actionGroup()->setExclusive(true);
            }
        }
        sync_view_sketch_bar();
    });
    content->status = [this](const QString &text) { hint_->setText(text); };
    content->state_changed = [this] { sync_drawing_bars(); };
    content->hidden_changed = [this, content, uid, owner = &doc] {
        const QJsonObject state = content->hidden_state();
        if (state.isEmpty()) {
            owner->drawing_hidden.remove(uid);
        } else {
            owner->drawing_hidden.insert(uid, state);
        }
        if (!owner->document->drawing_file()) {
            save_part_state(*owner);
        }
    };
    connect(window, &QObject::destroyed, this, [this, window, owner = &doc] {
        if (orientation_.active && orientation_.window == window) {
            cancel_orientation();
        }
        drawings_.erase(std::remove_if(drawings_.begin(), drawings_.end(), [window](const DrawingWindow &drawing) { return drawing.window == window; }),
                        drawings_.end());
        // Later: while the program ends the windows go one by one and there is no start page to show.
        QTimer::singleShot(0, this, [this, owner] {
            // A drawing file goes with its last drawing window.
            const auto found = std::find(drawing_docs_.begin(), drawing_docs_.end(), owner);
            if (found != drawing_docs_.end()
                && std::none_of(drawings_.begin(), drawings_.end(), [owner](const DrawingWindow &other) { return other.owner == owner; })) {
                delete *found;
                drawing_docs_.erase(found);
                show_document_name();
            }
            if (drawings_.empty() && docs_.empty()) {
                show_start_page(true);
            }
        });
    });
    window->resize(qMax(480, mdi_->viewport()->width() / 2), qMax(320, mdi_->viewport()->height() / 2));
    window->showMaximized();
    mdi_->setActiveSubWindow(window);
    if (!content->open(uid)) {
        report_error(QCoreApplication::translate("cadcat", "The drawing %1 does not open").arg(uid));
        window->close();
        return;
    }
    content->set_hidden_state(doc.drawing_hidden.value(uid).toObject());
    window->setWindowTitle(QStringLiteral("%1 - %2").arg(doc.base_name, content->name().isEmpty() ? uid : content->name()));
    window->installEventFilter(this);   // closing a drawing file's last drawing asks to save it
}

bool NgShell::dump_drawing(const QString &path) {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        return false;
    }
    new_drawing();
    DrawingWindow *drawing = active_drawing();
    if (drawing == nullptr) {
        return false;
    }
    // The first view as a user makes it: the View icon, a plane picked in the 3D window, a click on the sheet.
    pick_view_orientation(*drawing);
    QCoreApplication::processEvents();
    plane_selected(*doc, QStringLiteral("zx"));
    QCoreApplication::processEvents();
    drawing = active_drawing();
    auto *sheet = drawing == nullptr ? nullptr : drawing->content->findChild<mitcad::drawings::DrawingSheetView *>();
    if (sheet == nullptr) {
        report_error(QCoreApplication::translate("cadcat", "The plane pick did not bring the sheet back"));
        return false;
    }
    const QPointF at = sheet->toWidget(QPointF(120, 150));
    QMouseEvent press(QEvent::MouseButtonPress, at, sheet->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(sheet, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, sheet->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(sheet, &release);
    QCoreApplication::processEvents();
    if (sheet->views().isEmpty()) {
        report_error(QCoreApplication::translate("cadcat", "The click did not place the view"));
        return false;
    }
    const bool saved = grab().save(path);   // the whole window: the Drawing bar stands where the design bars were

    // A length on the view by the toolbar's Dimension, taken back and made again by the shell's Undo and Redo; the window closed
    // and opened again, then the part closed. Each step is written to the log.
    const auto notes = [doc, uid = drawing->content->drawing()] {
        const QByteArray answer = QByteArray::fromStdString(doc->document->query(
            QStringLiteral(R"({"query":"drawing","drawing":"%1","geometry":true})").arg(uid).toStdString()));
        return answer.contains("\"annotations\":[1");
    };
    const auto click_sheet = [sheet](const QPointF &where) {
        const QPointF pixel = sheet->toWidget(where);
        for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent event(type, pixel, sheet->mapToGlobal(pixel), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(sheet, &event);
        }
        QCoreApplication::processEvents();
    };
    const QRectF box = sheet->views().first().box;
    const double low = std::min(box.top(), box.bottom());
    drawing->content->start_tool(QStringLiteral("drawing.dimension"), {{QStringLiteral("type"), QStringLiteral("auto")}});
    click_sheet(QPointF(box.center().x() - box.width() * 0.2, low));
    click_sheet(QPointF(box.center().x(), low - 12));
    qInfo().noquote() << (QStringLiteral("drawing check: dimension made %1").arg(notes()));
    undo_redo(false);
    qInfo().noquote() << (QStringLiteral("drawing check: after Undo %1").arg(notes()));
    undo_redo(true);
    qInfo().noquote() << (QStringLiteral("drawing check: after Redo %1").arg(notes()));
    const QString uid = drawing->content->drawing();
    drawing->window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
    open_drawing(*doc, uid);
    QCoreApplication::processEvents();
    qInfo().noquote() << (QStringLiteral("drawing check: reopened %1").arg(active_drawing() != nullptr && notes()));
    doc->document->command(R"({"cmd":"mark_saved"})");   // a check only: the program ends without asking to save
    // The part closed with its drawing open: the drawing's window goes with it.
    if (doc->window != nullptr) {
        doc->window->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::processEvents();
        qInfo().noquote() << (QStringLiteral("drawing check: part closed, drawings left %1").arg(drawings_.size()));
    }
    return saved;
}
} // namespace cadcat

// ---- the Drawing environment -----------------------------------------------------------------------------------------

namespace cadcat {

// The menu bar's Tools: what is no file, edit or view matter, its groups in submenus.
void NgShell::add_drawing_actions() {
    app_tools_menu_ = menuBar()->addMenu(tr("&Tools"));
    QAction *find = app_tools_menu_->addAction(QCoreApplication::translate("cadcat", "Find Command...") + QStringLiteral("\tCtrl+K"), this,
                                               [this] { ng_open_command_search(this); });
    Q_UNUSED(find);
    app_tools_menu_->addSeparator();
    QMenu *menu = app_tools_menu_->addMenu(QCoreApplication::translate("cadcat", "&Drawing"));
    QAction *set = menu->addAction(QCoreApplication::translate("cadcat", "Drawings of the &Parts"), this, [this] { add_part_drawings(); });
    QAction *hatching = menu->addAction(QCoreApplication::translate("cadcat", "Hatching by &Material..."), this, [this] {
        if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
            drawing->content->workspace().editHatchMaterials();
        }
    });
    connect(menu, &QMenu::aboutToShow, this, [this, set, hatching] {
        const Doc *doc = working_doc();
        set->setEnabled(doc != nullptr && doc->document->is_product() && !doc->document->drawing_file());   // of an assembly
        hatching->setEnabled(active_drawing() != nullptr);
    });
    app_tools_menu_->addSeparator();
    app_tools_menu_->addAction(tr("&Options..."), this, [this] { open_options(); });
}

// The menu bar's Help, its last menu.
void NgShell::add_help_menu() {
    help_menu_ = menuBar()->addMenu(tr("&Help"));
    help_menu_->addAction(tr("Open &Log Folder"), this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(log_folder())); });
    help_menu_->addSeparator();
    help_menu_->addAction(tr("&About Modeleta"), this, [this] {
        QMessageBox::about(this, tr("&About Modeleta").remove(QLatin1Char('&')),
                           tr("<h3>Modeleta %1</h3><p>A parametric 3D CAD: parts, assemblies and drawings.</p>"
                              "<p>Its kernel started as a changed copy of Mitcad (MIT License). It is built with Qt and Open CASCADE Technology.</p>"
                              "<p>MIT License.</p>")
                               .arg(QCoreApplication::applicationVersion()));
    });
    help_menu_->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);
}

void NgShell::build_drawing_bar() {
    drawing_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Drawing"), this);
    drawing_bar_->setObjectName(QStringLiteral("DraftingBar"));
    drawing_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    drawing_bar_->setMovable(true);
    addToolBar(Qt::RightToolBarArea, drawing_bar_);
    QList<QAction *> group;       // the tools of the group being built: they become one flyout button
    bool grouping = true;
    const auto end_group = [&] {
        if (!group.isEmpty()) {
            drawing_bar_->addWidget(new NgFlyoutButton(group, drawing_bar_));
            drawing_bar_->addSeparator();
            group.clear();
        }
    };
    const auto add = [&](const char *key, const QString &tip, const std::function<void(NgDrawingStage &)> &run) {
        const QString name = QString::fromLatin1(key);
        const QIcon icon = name.startsWith(QLatin1Char(':')) ? mitcad::themeIcon(name.mid(1)) : toolbar_icon(name);   // ":x": the environment's own
        QAction *action = grouping ? new QAction(icon, tip, drawing_bar_) : drawing_bar_->addAction(icon, tip);
        if (grouping) {
            group.append(action);
        }
        action->setToolTip(tip);
        connect(action, &QAction::triggered, this, [this, run] {
            if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
                if (drawing->view_sketch != nullptr) {
                    drawing->view_sketch->close();   // a tool of the drawing puts the sketcher away
                }
                run(*drawing->content);
            }
        });
    };
    const auto tool = [&](const char *key, const QString &tip, const char *id, const QHash<QString, QString> &options = {}) {
        add(key, tip, [id, options](NgDrawingStage &stage) { stage.start_tool(QString::fromLatin1(id), options); });
    };
    const auto dimension = [&](const char *key, const QString &tip, const char *type) {
        tool(key, tip, "drawing.dimension", {{QStringLiteral("type"), QString::fromLatin1(type)}});
    };
    add("drawing_view", QCoreApplication::translate("cadcat", "View: pick a plane or a flat face in the 3D window, then click on the sheet"), [this](NgDrawingStage &) {
        if (DrawingWindow *drawing = active_drawing()) {
            pick_view_orientation(*drawing);
        }
    });
    tool(":drawing-base-view", QCoreApplication::translate("cadcat", "Base View: the orientation chosen in the panel"), "drawing.base_view", {{QStringLiteral("direction"), QStringLiteral("front")}});
    tool("drawing_projection", QCoreApplication::translate("cadcat", "Projected View"), "drawing.projected_view");
    tool("drawing_section", QCoreApplication::translate("cadcat", "Section View"), "drawing.section_view");
    tool("drawing_detail", QCoreApplication::translate("cadcat", "Detail View"), "drawing.detail_view");
    tool(":drawing-break", QCoreApplication::translate("cadcat", "Break View"), "drawing.break");
    end_group();
    add("drawing_empty_view", QCoreApplication::translate("cadcat", "Empty View: click on the sheet where the blank view goes (for lines, texts, pictures)"),
        [](NgDrawingStage &stage) { stage.begin_tool(NgDrawingStage::Tool::EmptyView); });
    add("drawing_dxf", QCoreApplication::translate("cadcat", "Insert DXF: a 2D drawing file becomes a new view of its own lines, arcs and texts"),
        [](NgDrawingStage &stage) { stage.insert_dxf(); });
    end_group();
    add("drawing_picture", QCoreApplication::translate("cadcat", "Insert Picture: a JPG or PNG file, then click where its lower left corner goes"),
        [](NgDrawingStage &stage) { stage.insert_picture(); });
    add("drawing_picture_size", QCoreApplication::translate("cadcat", "Picture Size: the width of the selected picture on the sheet"), [](NgDrawingStage &stage) { stage.picture_size(); });
    add("drawing_picture_calibrate", QCoreApplication::translate("cadcat", "Calibrate Picture: the selected picture is scaled by a known horizontal and vertical distance"),
        [](NgDrawingStage &stage) { stage.begin_calibrate(); });
    end_group();
    // Dimensioning.
    dimension("drawing_dimension", QCoreApplication::translate("cadcat", "Dimension: one element and its place, or two elements and the dimension between them"), "auto");
    dimension("drawing_radius", QCoreApplication::translate("cadcat", "Radius"), "radius");
    dimension("drawing_diameter", QCoreApplication::translate("cadcat", "Diameter"), "diameter");
    dimension("drawing_angle", QCoreApplication::translate("cadcat", "Angle"), "angle");
    tool("drawing_ordinate", QCoreApplication::translate("cadcat", "Ordinate"), "drawing.ordinate");
    tool(":drawing-baseline", QCoreApplication::translate("cadcat", "Baseline and Chain Dimensions"), "drawing.baseline");
    tool(":drawing-model-items", QCoreApplication::translate("cadcat", "Model Items: the dimensions of the model's sketches"), "drawing.model_items");
    end_group();
    tool("drawing_center_mark", QCoreApplication::translate("cadcat", "Center Mark"), "drawing.center_mark");
    tool("drawing_thread_mark", QCoreApplication::translate("cadcat", "Thread Mark: click a hole to draw its thread"), "drawing.thread_mark");
    tool("drawing_centerline", QCoreApplication::translate("cadcat", "Centerline"), "drawing.centerline");
    end_group();
    tool("drawing_text", QCoreApplication::translate("cadcat", "Text"), "drawing.text");
    tool("drawing_note", QCoreApplication::translate("cadcat", "Note"), "drawing.note");
    tool("drawing_hole_callout", QCoreApplication::translate("cadcat", "Hole Callout: a hole's size, depth or thread on a leader to it"), "drawing.hole_callout");
    tool("drawing_datum", QCoreApplication::translate("cadcat", "Datum Label"), "drawing.datum");
    tool("drawing_frame", QCoreApplication::translate("cadcat", "Feature Control Frame"), "drawing.frame");
    tool("drawing_finish", QCoreApplication::translate("cadcat", "Surface Finish"), "drawing.finish");
    tool(":drawing-weld", QCoreApplication::translate("cadcat", "Weld Symbol"), "drawing.weld");
    end_group();
    tool("drawing_hole_table", QCoreApplication::translate("cadcat", "Hole Table"), "drawing.hole_table");
    tool("drawing_parts_list", QCoreApplication::translate("cadcat", "Bill of Materials"), "drawing.parts_list");
    tool("drawing_free_table", QCoreApplication::translate("cadcat", "Table"), "drawing.free_table");
    tool("drawing_balloon", QCoreApplication::translate("cadcat", "Balloon"), "drawing.balloon");
    end_group();
    grouping = false;
    add("drawing_view_delete", QCoreApplication::translate("cadcat", "Delete the selection"), [](NgDrawingStage &stage) { stage.remove_selected(); });
    drawing_bar_->addSeparator();
    {
        auto *styles = new QToolButton;
        styles->setText(QCoreApplication::translate("cadcat", "Dimension style"));
        styles->setToolButtonStyle(Qt::ToolButtonTextOnly);
        styles->setPopupMode(QToolButton::InstantPopup);
        auto *menu = new QMenu(styles);
        connect(menu, &QMenu::aboutToShow, this, [this, menu] {
            menu->clear();
            DrawingWindow *drawing = active_drawing();
            if (drawing == nullptr) {
                return;
            }
            for (const NgDimensionStyle &style : dimension_styles()) {
                menu->addAction(style.name, this, [this, values = style.values] {
                    DrawingWindow *target = active_drawing();
                    if (target == nullptr) {
                        return;
                    }
                    const QJsonObject edit{{"cmd", "edit_drawing"}, {"drawing", target->content->drawing()}, {"dimension_style", values}};
                    try {
                        const QJsonObject made = QJsonDocument::fromJson(QByteArray::fromStdString(target->owner->document->command(
                            QJsonDocument(edit).toJson(QJsonDocument::Compact).toStdString()))).object();
                        const QString error = made.value(QStringLiteral("error")).toString();
                        if (!error.isEmpty()) {
                            report_error(error);
                            return;
                        }
                        target->content->refresh();
                    } catch (const KernelError &error) {
                        report_error(QString::fromStdString(error.what()));
                    }
                });
            }
        });
        styles->setMenu(menu);
        drawing_bar_->addWidget(styles);
    }
    add("drawing_export", QCoreApplication::translate("cadcat", "Export Drawing: PDF, SVG, DXF or DWG"), [this](NgDrawingStage &stage) {
        QMenu menu(this);
        for (const char *format : {"pdf", "svg", "dxf", "dwg"}) {
            const QString name = QString::fromLatin1(format);
            if (name != QLatin1String("dxf")) {
                menu.addAction(name.toUpper(), this, [&stage, name] { stage.workspace().exportDrawing(name); });
                continue;
            }
            // DXF in the version the receiving program asks for.
            QMenu *versions = menu.addMenu(name.toUpper());
            for (const char *version : {"r2000", "r12", "r2004", "r2007", "r2010", "r2013", "r2018"}) {
                const QString v = QString::fromLatin1(version);
                versions->addAction(v.toUpper(), this, [&stage, name, v] { stage.workspace().exportDrawing(name, v); });
            }
        }
        menu.exec(QCursor::pos());
    });
    add("drawing_print", QCoreApplication::translate("cadcat", "Print the sheet at its own size"), [](NgDrawingStage &stage) { stage.print_sheet(); });
    add("drawing_update", QCoreApplication::translate("cadcat", "Update: project the views again from the model"),
        [this](NgDrawingStage &) { update_drawing_from_model(); });
    add("drawing_fit", QCoreApplication::translate("cadcat", "Fit the sheet in the window"), [](NgDrawingStage &stage) { stage.fit(); });

    // Beside the graphic bar: which frames and layers the sheet shows (the choice is kept).
    drawing_frame_bar_ = new QToolBar(QCoreApplication::translate("cadcat", "Frames"), this);
    drawing_frame_bar_->setObjectName(QStringLiteral("FramesBar"));
    drawing_frame_bar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    drawing_frame_bar_->setMovable(true);
    addToolBar(Qt::TopToolBarArea, drawing_frame_bar_);
    const auto toggle = [this](const char *icon, const QString &tip, const std::function<void(NgDrawingStage &, bool)> &run) {
        QAction *action = drawing_frame_bar_->addAction(toolbar_icon(QString::fromLatin1(icon)), tip);
        action->setCheckable(true);
        connect(action, &QAction::triggered, this, [this, run](bool on) {
            if (DrawingWindow *drawing = active_drawing(); drawing != nullptr) {
                run(*drawing->content, on);
            }
        });
        return action;
    };
    frames_action_ = toggle("drawing_frames", QCoreApplication::translate("cadcat", "Frames of the views: shown or hidden"),
                            [](NgDrawingStage &stage, bool on) { stage.set_frames_shown(on); });
    sheet_frame_action_ = toggle("drawing_sheet_frame", QCoreApplication::translate("cadcat", "Sheet border and title block: shown or hidden"),
                                 [](NgDrawingStage &stage, bool on) { stage.set_sheet_frame_shown(on); });
}

// The View bar, the frames bar and the graphic bar follow the active window.
void NgShell::sync_drawing_bars() {
    DrawingWindow *drawing = active_drawing();
    Doc *part = drawing == nullptr ? active_doc() : nullptr;
    if (hide_action_ != nullptr && swap_action_ != nullptr) {
        hide_action_->setEnabled(drawing != nullptr || part != nullptr);
        swap_action_->setEnabled(drawing != nullptr || part != nullptr);
        const QSignalBlocker block(swap_action_);
        swap_action_->setChecked(drawing != nullptr ? drawing->content->swapped() : (part != nullptr && part->swapped));
    }
    // A drawing keeps nothing of the 3D view in the bars: of the view's icons only hiding and the hidden space, no axes.
    if (view_modeleta_bar_ != nullptr) {
        for (QAction *action : view_modeleta_bar_->actions()) {
            action->setVisible(drawing == nullptr || action == hide_action_ || action == swap_action_);
        }
    }
    if (axis_bar_ != nullptr) {
        axis_bar_->setVisible(drawing == nullptr);
    }
    if (drawing_frame_bar_ != nullptr) {
        drawing_frame_bar_->setVisible(drawing != nullptr);
        if (drawing != nullptr) {
            const NgDrawingStage &stage = *drawing->content;
            frames_action_->setChecked(stage.frames_shown());
            sheet_frame_action_->setChecked(stage.sheet_frame_shown());
        }
    }
    update_graphic_bar();
}

void NgShell::update_drawing_bar() {
    // A view is sketched in only while its window is in front: the kernel's sketch commands go to that view until then.
    for (DrawingWindow &other : drawings_) {
        if (other.view_sketch != nullptr && other.view_sketch->sketcher() != nullptr && other.window != mdi_->currentSubWindow()) {
            other.view_sketch->close();
        }
    }
    DrawingWindow *drawing = active_drawing();
    if (drawing != nullptr && drawing_bar_ == nullptr) {
        build_drawing_bar();
    }
    if (measure_bar_ != nullptr) {
        measure_bar_->setVisible(drawing == nullptr);   // Measure works in the 3D window; a drawing has its own dimensions
    }
    if (drawing == nullptr) {
        for (QAction *action : sketch_part_only_) {
            action->setVisible(true);
        }
        for (QAction *action : sketch_view_only_) {
            action->setVisible(false);
        }
        if (Doc *part = active_doc(); sketcher_bar_ != nullptr && part != nullptr) {
            sketcher_bar_->setVisible(part->sketcher != nullptr && part->sketcher->active());
        }
        if (drawing_bar_ != nullptr) {
            drawing_bar_->setVisible(false);
        }
        sync_drawing_bars();
        return;
    }
    // The environment of a drawing: the icons of the design environments go, the Drawing ones take their place.
    for (QToolBar *bar : {part_bar_, geo_bar_, common_bar_, tools_bar_, assembly_bar_, sketcher_bar_}) {
        if (bar != nullptr) {
            bar->setVisible(false);
        }
    }
    drawing_bar_->setVisible(true);
    build_sketcher_bar();
    sync_view_sketch_bar();
    sync_drawing_bars();
    // The two bars of a drawing stand side by side: the Sketcher one left of the Drawing one. A sketcher bar made before the
    // drawing one (a part was sketched first) would else hold it under itself, in one column too low for both.
    if (!drawing_bar_->isFloating() && !sketcher_bar_->isFloating() && toolBarArea(drawing_bar_) == Qt::RightToolBarArea
        && toolBarArea(sketcher_bar_) == Qt::RightToolBarArea) {
        layout()->activate();
        if (drawing_bar_->x() == sketcher_bar_->x()) {
            removeToolBar(drawing_bar_);
            removeToolBar(sketcher_bar_);
            addToolBar(Qt::RightToolBarArea, drawing_bar_);
            addToolBarBreak(Qt::RightToolBarArea);
            addToolBar(Qt::RightToolBarArea, sketcher_bar_);
            drawing_bar_->show();
            sketcher_bar_->show();
        }
    }
}

void NgShell::sync_view_sketch_bar() {
    DrawingWindow *drawing = active_drawing();
    if (sketcher_bar_ == nullptr || drawing == nullptr) {
        return;
    }
    for (QAction *action : sketch_part_only_) {
        action->setVisible(false);
    }
    for (QAction *action : sketch_view_only_) {
        action->setVisible(true);
    }
    sketcher_bar_->setVisible(true);
    copy_action_->setEnabled(true);   // Ctrl+C and Ctrl+V work on what is drawn on the sheet
    paste_action_->setEnabled(true);
    for (QAction *action : sketch_constraint_actions_) {
        action->setEnabled(true);
    }
    for (const QToolButton *button : sketcher_bar_->findChildren<QToolButton *>()) {
        for (QAction *action : button->menu() != nullptr ? button->menu()->actions() : QList<QAction *>()) {
            action->setIconVisibleInMenu(true);
        }
    }
}

void NgShell::cancel_orientation() {
    if (!orientation_.active) {
        return;
    }
    QObject::disconnect(orientation_.connection);
    QObject::disconnect(orientation_.tree_connection);
    if (orientation_.doc != nullptr) {
        orientation_.doc->plane_listener = nullptr;
        if (orientation_.doc->viewer != nullptr) {
            orientation_.doc->viewer->set_chain_picking(false);   // (also ends the mixed picking)
        }
    }
    orientation_ = OrientationWait();
}

namespace {

// Every body of the occurrence and of those under it, each where it is placed: {"body", "occurrence": "O1/O4"}.
void add_occurrence_bodies(const QJsonArray &occurrences, const QHash<QString, QJsonArray> &own, const QString &wanted, const QString &above, bool inside,
                           QJsonArray &out) {
    for (const QJsonValue &value : occurrences) {
        const QJsonObject occurrence = value.toObject();
        const QString uid = occurrence.value(QStringLiteral("uid")).toString();
        const QString path = above.isEmpty() ? uid : above + QLatin1Char('/') + uid;
        const bool mine = inside || uid == wanted;
        if (mine) {
            for (const QJsonValue &body : own.value(occurrence.value(QStringLiteral("component")).toString())) {
                const QJsonObject placed{{"body", body.toString()}, {"occurrence", path}};
                if (!out.contains(placed)) {
                    out.append(placed);
                }
            }
        }
        add_occurrence_bodies(occurrence.value(QStringLiteral("children")).toArray(), own, wanted, path, mine, out);
    }
}

} // namespace

// The bodies and occurrences chosen in the tree are what the view shows; the top of the tree (or a click on nothing) takes the choice
// back; any other row (the plane picked for the direction) leaves it. Before the command only a choice of several counts: a single row
// left selected from earlier work would leave the rest of the assembly out unnoticed.
void NgShell::choose_view_subject(const QModelIndexList &rows, const QModelIndex &clicked, bool waiting) {
    if (!orientation_.active) {
        return;
    }
    // A row under an occurrence (a body or a part of a linked file) carries no id of this design's: it stands for the bodies kept in it.
    const auto inside = [](const QModelIndex &row) {
        const QString top = row.data(AssemblyTopRole).toString();
        return !top.isEmpty() && top != row.data(UidRole).toString() && !row.data(AssemblyBodiesRole).toStringList().isEmpty();
    };
    QModelIndexList parts;
    for (const QModelIndex &row : rows) {
        const QString kind = row.data(KindRole).toString();
        const QString uid = row.data(UidRole).toString();
        const bool body = (kind == QLatin1String("body") || kind == QLatin1String("part_body")) && !uid.startsWith(QLatin1Char('~'));
        const bool part = kind == QLatin1String("body") || kind == QLatin1String("part_body") || kind == QLatin1String("occurrence")
                          || kind == QLatin1String("component");
        if ((part && inside(row)) || (!uid.isEmpty() && (body || kind == QLatin1String("occurrence")))) {
            parts << row;
        }
    }
    const QString kind = clicked.isValid() ? clicked.data(KindRole).toString() : QString();
    const bool whole = kind == QLatin1String("root") || (kind == QLatin1String("component") && !inside(clicked));
    if (whole || (waiting && parts.isEmpty() && !clicked.isValid())) {
        orientation_.subject = QJsonObject();
    } else if (parts.size() >= (waiting ? 1 : 2)) {
        if (parts.size() == 1 && parts.first().data(KindRole).toString() == QLatin1String("occurrence") && !inside(parts.first())) {
            orientation_.subject = QJsonObject{{"type", "occurrence"}, {"occurrence", parts.first().data(UidRole).toString()}};
        } else {
            QHash<QString, QJsonArray> own;
            QJsonArray occurrences;
            try {
                const QJsonObject components =
                    QJsonDocument::fromJson(QByteArray::fromStdString(orientation_.doc->document->query(R"({"query":"components"})"))).object();
                for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
                    own.insert(value.toObject().value(QStringLiteral("uid")).toString(), value.toObject().value(QStringLiteral("bodies")).toArray());
                }
                occurrences = components.value(QStringLiteral("occurrences")).toArray();
            } catch (const KernelError &error) {
                report_error(QString::fromStdString(error.what()));
                return;
            }
            QJsonArray bodies;
            for (const QModelIndex &part : parts) {
                const QString uid = part.data(UidRole).toString();
                if (inside(part)) {
                    QJsonArray under;
                    add_occurrence_bodies(occurrences, own, part.data(AssemblyTopRole).toString(), QString(), false, under);
                    const QStringList its = part.data(AssemblyBodiesRole).toStringList();
                    for (const QJsonValue &each : under) {
                        if (its.contains(each.toObject().value(QStringLiteral("body")).toString()) && !bodies.contains(each)) {
                            bodies.append(each);
                        }
                    }
                } else if (part.data(KindRole).toString() == QLatin1String("occurrence")) {
                    add_occurrence_bodies(occurrences, own, uid, QString(), false, bodies);
                } else {
                    bodies.append(QJsonObject{{"body", uid}});
                }
            }
            orientation_.subject = bodies.isEmpty() ? QJsonObject() : QJsonObject{{"type", "bodies"}, {"bodies", bodies}};
        }
        orientation_.subject_label = parts.size() == 1 ? parts.first().data(Qt::DisplayRole).toString()
                                                       : QCoreApplication::translate("cadcat", "the chosen parts (%1)").arg(parts.size());
    } else if (!waiting) {
        orientation_.subject = QJsonObject();
    }
    hint_->setText((orientation_.subject.isEmpty()
                        ? QCoreApplication::translate("cadcat", "The view shows everything (parts clicked in the tree now: only those, Ctrl adds more). ")
                        : QCoreApplication::translate("cadcat", "The view shows only %1. ").arg(orientation_.subject_label))
                   + QCoreApplication::translate("cadcat", "Pick a plane or a flat face, or two edges, an edge and a point, or three points")
                   + QCoreApplication::translate("cadcat", ". Right click: the view as the 3D window shows it"));
}

void NgShell::pick_view_orientation(DrawingWindow &drawing) {
    cancel_orientation();
    Doc *doc = drawing.owner;
    Doc *const owner = drawing.owner;
    NgDrawingStage *content = drawing.content;
    QMdiSubWindow *sheet_window = drawing.window;
    if (doc != nullptr && doc->document->drawing_file()) {
        // A drawing file has no 3D of its own: the direction is picked in the window of its model.
        const QString model = QString::fromStdString(doc->document->model_path());
        if (model.isEmpty()) {
            if (!give_drawing_a_model(*doc)) {
                return;
            }
            content->refresh();
        }
        doc = model_window(QString::fromStdString(owner->document->model_path()));   // (drawing may move in the list from here on)
    }
    if (doc == nullptr || doc->viewer == nullptr || doc->window == nullptr) {
        return;
    }
    orientation_.doc = doc;
    orientation_.content = content;
    orientation_.window = sheet_window;
    orientation_.active = true;

    // What the first view shows: a body or an occurrence chosen in the tree, before the command or while it waits for the direction (as
    // in classic CAD); nothing chosen is the whole design, every body shown. The hint names the choice: a selection is easily overlooked.
    // The bodies of the choice (none: all): the first line picked is laid below their middle.
    const auto shown_uids = [this] {
        QStringList uids;
        for (const QJsonValue &each : orientation_.subject.value(QStringLiteral("bodies")).toArray()) {
            uids << each.toObject().value(QStringLiteral("body")).toString();
        }
        return uids;
    };

    using Vec = std::array<double, 3>;
    // The outward normal of a flat face (the view looks at it from outside).
    const auto face_normal = [doc](const QString &body, const QString &name) -> std::optional<Vec> {
        try {
            const QJsonArray faces = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(
                QStringLiteral(R"({"query":"faces","body":"%1","geometry":true,"limit":100000})").arg(body).toStdString())))
                                         .object().value(QStringLiteral("faces")).toArray();
            for (const QJsonValue &value : faces) {
                const QJsonObject face = value.toObject();
                bool mine = false;
                for (const QJsonValue &each : face.value(QStringLiteral("names")).toArray()) {
                    mine = mine || each.toString() == name;
                }
                const QJsonArray normal = face.value(QStringLiteral("normal")).toArray();
                if (mine && normal.size() == 3) {
                    return Vec{normal.at(0).toDouble(), normal.at(1).toDouble(), normal.at(2).toDouble()};
                }
            }
        } catch (const KernelError &) {
        }
        return std::nullopt;
    };
    const auto plane_normal = [doc](const QString &plane) -> std::optional<Vec> {
        if (plane == QLatin1String("xy")) {
            return Vec{0, 0, 1};
        }
        if (plane == QLatin1String("yz")) {
            return Vec{1, 0, 0};
        }
        if (plane == QLatin1String("zx") || plane == QLatin1String("xz")) {
            return Vec{0, 1, 0};
        }
        for (const NgViewer::ConstructionItem &item : doc->viewer->construction_items()) {
            if (item.uid == plane && item.kind == QLatin1String("plane")) {
                return Vec{item.b[1] * item.c[2] - item.b[2] * item.c[1], item.b[2] * item.c[0] - item.b[0] * item.c[2],
                           item.b[0] * item.c[1] - item.b[1] * item.c[0]};
            }
        }
        return std::nullopt;
    };
    // The listener that calls this is destroyed below: nothing of a closure is used after cancel_orientation().
    const auto finish_with = [this](const QJsonObject &direction) {
        NgShell *const shell = this;
        const QPointer<NgDrawingStage> content = orientation_.content;
        const QPointer<QMdiSubWindow> window = orientation_.window;
        // cancel_orientation() destroys this closure: what it holds, and what it was given, is copied first.
        const QJsonObject along = direction;
        const QJsonObject shows = orientation_.subject;
        if (orientation_.doc != nullptr && orientation_.doc->viewer != nullptr) {
            orientation_.doc->viewer->drop_picks();
        }
        shell->hint_->clear();
        shell->cancel_orientation();
        if (content != nullptr && window != nullptr) {
            shell->mdi_->setActiveSubWindow(window);
            content->begin_base_view(along, shows);
        }
    };
    const auto finish = [finish_with](Vec n) {
        const double length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length < 1e-9) {
            return;
        }
        for (double &component : n) {
            component /= length;
        }
        // "Up" on the sheet: the model's Z, or Y when the view looks along Z.
        const bool along_z = std::abs(n[2]) > 0.99;
        const QJsonArray up = along_z ? QJsonArray{0, 1, 0} : QJsonArray{0, 0, 1};
        finish_with(QJsonObject{{QStringLiteral("toward_eye"), QJsonArray{n[0], n[1], n[2]}}, {QStringLiteral("up"), up}});
    };
    // Edges and points picked in the 3D window (each click adds): two edges, an edge and a point, or three points give the direction.
    const auto take_geometry = [this, doc, finish_with, face_normal, shown_uids]() -> bool {
        QString problem;
        std::vector<NgPickedGeometry> picks = doc->viewer->picked_geometry();
        if (!picks.empty()) {
            // a flat face picked with them is the plane the view looks at
            for (const NgViewer::PickedName &name : doc->viewer->picked_names()) {
                if (name.kind == QLatin1String("face") && name.planar) {
                    if (const std::optional<Vec> n = face_normal(name.body, name.name)) {
                        NgPickedGeometry plane;
                        plane.plane = true;
                        plane.a = *n;
                        picks.push_back(plane);
                        break;
                    }
                }
            }
        }
        std::array<double, 3> middle{};
        std::array<double, 3> eye{};
        const bool known = doc->viewer->shown_center(shown_uids(), middle);
        const std::optional<QJsonObject> direction = direction_from_picks(picks, &problem, known ? &middle : nullptr, doc->viewer->toward_eye(eye) ? &eye : nullptr);
        if (!direction) {
            if (!problem.isEmpty()) {
                hint_->setText(problem);
            }
            return false;
        }
        finish_with(*direction);
        return true;
    };
    const auto take_face = [this, doc, face_normal, finish]() -> bool {
        // Edges and points in the selection mean the user is giving the direction by them: a face with them is the plane they are seen on
        // (take_geometry), it does not decide alone.
        if (!doc->viewer->picked_geometry().empty()) {
            return false;
        }
        const std::vector<NgViewer::PickedName> picked = doc->viewer->picked_names();
        for (auto it = picked.rbegin(); it != picked.rend(); ++it) {
            if (it->kind != QLatin1String("face") || !it->planar) {
                continue;
            }
            if (const std::optional<Vec> n = face_normal(it->body, it->name)) {
                finish(*n);
                return true;
            }
        }
        return false;
    };
    orientation_.menu = [this, doc, finish_with](const QPoint &at) {
        std::array<double, 3> eye{}, up{};
        if (!doc->viewer->toward_eye(eye) || !doc->viewer->screen_up(up)) {
            return;
        }
        std::optional<NgPickedGeometry> edge;   // the edge picked last
        for (const NgPickedGeometry &pick : doc->viewer->picked_geometry()) {
            if (pick.edge) {
                edge = pick;
            }
        }
        QMenu menu(this);
        QAction *upright = nullptr, *level = nullptr;
        if (edge) {
            upright = menu.addAction(QCoreApplication::translate("cadcat", "View from 3D: Picked Edge Upright"));
            level = menu.addAction(QCoreApplication::translate("cadcat", "View from 3D: Picked Edge Level"));
        }
        QAction *plain = menu.addAction(QCoreApplication::translate("cadcat", "View from 3D as Turned"));
        const QAction *chosen = menu.exec(at);
        if (chosen == nullptr) {
            return;
        }
        std::optional<QJsonObject> direction;
        QString problem;
        if (chosen == plain) {
            direction = direction_from_view(eye, up, nullptr, false);
        } else if (chosen == upright || chosen == level) {
            const std::array<double, 3> line{edge->b[0] - edge->a[0], edge->b[1] - edge->a[1], edge->b[2] - edge->a[2]};
            std::array<double, 3> normal{};
            const bool faced = doc->viewer->facing_normal(eye, edge->a, edge->b, normal);
            direction = direction_from_view(eye, up, &line, chosen == upright, faced ? &normal : nullptr, &problem);
        }
        if (direction) {
            finish_with(*direction);
        } else if (!problem.isEmpty()) {
            hint_->setText(problem);
        }
    };

    // A flat face that is already selected gives the direction at once.
    if (take_face() || take_geometry()) {
        return;
    }
    doc->viewer->set_chain_picking(true);   // every click adds: the second edge, the third point
    doc->viewer->set_mixed_picking(true);   // edges and points together
    orientation_.connection = connect(doc->viewer, &NgViewer::element_picked, this,
                                      [take_face, take_geometry](const QString &, const QString &, int, const QString &) { take_face() || take_geometry(); });
    doc->plane_listener = [doc, plane_normal, finish, finish_with, shown_uids](const QString &plane) {
        const std::optional<Vec> n = plane_normal(plane);
        if (!n) {
            return;
        }
        // a datum plane picked after an edge or two points is the plane the line is seen on
        std::vector<NgPickedGeometry> picks = doc->viewer->picked_geometry();
        NgPickedGeometry normal;
        normal.plane = true;
        normal.a = *n;
        picks.push_back(normal);
        std::array<double, 3> middle{};
        std::array<double, 3> eye{};
        const bool known = doc->viewer->shown_center(shown_uids(), middle);
        if (const std::optional<QJsonObject> direction = direction_from_picks(picks, nullptr, known ? &middle : nullptr, doc->viewer->toward_eye(eye) ? &eye : nullptr)) {
            finish_with(*direction);
        } else {
            finish(*n);
        }
    };
    orientation_.tree_connection = connect(doc->tree, &NgTreeOverlay::selection_changed, this, [this](const QModelIndex &row) {
        if (orientation_.doc != nullptr && orientation_.doc->tree != nullptr) {
            choose_view_subject(orientation_.doc->tree->selected_indexes(), row, true);
        }
    });
    mdi_->setActiveSubWindow(doc->window);
    choose_view_subject(doc->tree->selected_indexes(), QModelIndex(), false);
}

} // namespace cadcat
