// SPDX-License-Identifier: MIT

#include "NgDrawingStage.hpp"

#include "NgDocument.hpp"

#include "OcctViewer.hpp"
#include "drawings/DrawingSheetView.hpp"
#include "drawings/DrawingWorkspace.hpp"

#include <QCoreApplication>
#include <QApplication>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QKeySequence>
#include <QSettings>
#include <QHBoxLayout>
#include <QScrollBar>
#include <QSplitter>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

// The icons of the static library: asked for by name, or the linker leaves them out (outside every namespace, as Qt wants).
static void load_drawing_icons() {
    Q_INIT_RESOURCE(icons);
}

namespace cadcat {

namespace {

QString text_of(const QJsonObject &json) {
    return QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Compact));
}

} // namespace

NgDrawingStage::NgDrawingStage(NgDocument *document, const QString &title, QWidget *parent)
    : QWidget(parent), document_(document), model_([document](const std::string &json) { return document->query(json); }), title_(title) {
    load_drawing_icons();
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    viewer_ = new mitcad::OcctViewer(this);
    // The tree left of the sheet, and under both the button that takes it away.
    auto *split = new QSplitter(Qt::Horizontal, this);
    auto *tree_side = new QWidget(split);
    tree_ = new QTreeWidget(tree_side);
    tree_->setHeaderHidden(true);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setMinimumWidth(120);
    // Its scroll bar is narrow and at the left, as the tree of the 3D view has it: a bar of our own that follows the
    // hidden one of the list.
    tree_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    auto *bar = new QScrollBar(Qt::Vertical, tree_side);
    bar->setObjectName(QStringLiteral("drawing_tree_bar"));
    bar->setStyleSheet(QStringLiteral(
        "QScrollBar:vertical { width: 7px; margin: 0; background: rgba(128,128,128,40); border: none; }"
        "QScrollBar::handle:vertical { background: rgba(128,128,128,160); min-height: 24px; border: none; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"));
    QScrollBar *own = tree_->verticalScrollBar();
    bar->setVisible(false);
    QObject::connect(own, &QScrollBar::rangeChanged, bar, [bar, own](int low, int high) {
        bar->setRange(low, high);
        bar->setPageStep(own->pageStep());
        bar->setVisible(high > low);
    });
    QObject::connect(own, &QScrollBar::valueChanged, bar, &QScrollBar::setValue);
    QObject::connect(bar, &QScrollBar::valueChanged, own, &QScrollBar::setValue);
    auto *row = new QHBoxLayout(tree_side);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addWidget(bar);
    row->addWidget(tree_, 1);
    split->addWidget(tree_side);
    split->addWidget(viewer_);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({200, 800});
    split->setCollapsible(1, false);
    layout->setSpacing(0);
    layout->addWidget(split, 1);
    tree_side->setVisible(QSettings().value(QStringLiteral("drawing/tree"), true).toBool());
    auto *button = new QToolButton(this);
    button->setText(QCoreApplication::translate("cadcat", "Tree"));
    button->setCheckable(true);
    button->setChecked(!tree_side->isHidden());
    button->setAutoRaise(true);
    button->setToolTip(QCoreApplication::translate("cadcat", "The drawing's tree: sheets, views and annotations"));
    QObject::connect(button, &QToolButton::toggled, this, [tree_side](bool on) {
        tree_side->setVisible(on);
        QSettings().setValue(QStringLiteral("drawing/tree"), on);
    });
    layout->addWidget(button, 0, Qt::AlignLeft);
    workspace_ = new mitcad::drawings::DrawingWorkspace(
        viewer_, *this, [this] { return title_; },
        [this] { return direction_.isEmpty() ? QJsonObject{{"toward_eye", QJsonArray{1, -1, 1}}, {"up", QJsonArray{0, 0, 1}}} : direction_; },
        [](const QKeySequence &) { return false; });
    // CADCAT has its own toolbar: the environment keeps only the row with the drawing's sheets.
    workspace_->setRibbonTools([](const QString &) -> QWidget * { return nullptr; });
    setup_extras();
    setup_tree();
}

// The workspace keeps this as its host: it goes while the host is still whole, not with the widget's other children.
NgDrawingStage::~NgDrawingStage() {
    if (QWidget *sheet = workspace_->sheetView()) {
        sheet->removeEventFilter(this);
    }
    delete viewer_;
}

QString NgDrawingStage::drawing() const {
    return workspace_->drawing();
}

QString NgDrawingStage::name() const {
    return workspace_->name();
}

void NgDrawingStage::refresh() {
    workspace_->refresh();
}

void NgDrawingStage::start_tool(const QString &id, const QHash<QString, QString> &options) {
    if (options.isEmpty()) {
        workspace_->startTool(id);
    } else {
        workspace_->startToolWith(id, options);
    }
    if (QWidget *sheet = workspace_->sheetView()) {
        sheet->setFocus();
    }
}

void NgDrawingStage::begin_base_view(const QJsonObject &direction, const QJsonObject &subject) {
    direction_ = direction;
    QHash<QString, QString> options{{QStringLiteral("direction"), QStringLiteral("current")}};
    if (subject.isEmpty()) {
        options.insert(QStringLiteral("subject"), QStringLiteral("design"));
    } else {
        workspace_->setSelectionSubject(QStringLiteral("selection:") + text_of(subject), QCoreApplication::translate("cadcat", "The chosen part"));
    }
    start_tool(QStringLiteral("drawing.base_view"), options);
}

void NgDrawingStage::remove_selected() {
    if (QWidget *sheet = workspace_->sheetView()) {
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
        QApplication::sendEvent(sheet, &press);
    }
}

void NgDrawingStage::fit() {
    if (auto *sheet = qobject_cast<mitcad::drawings::DrawingSheetView *>(workspace_->sheetView())) {
        sheet->fit();
    }
}

bool NgDrawingStage::open(const QString &drawing) {
    return workspace_->open(drawing);
}

bool NgDrawingStage::runModelCommand(const QJsonObject &given, QJsonObject *result) {
    QJsonObject command = given;
    const QString type = command.value(QStringLiteral("type")).toString();
    if (pen_color_.isValid() && command.value(QStringLiteral("cmd")).toString() == QLatin1String("add_drawing_annotation")
        && (type == QLatin1String("line") || type == QLatin1String("arc") || type == QLatin1String("text"))) {
        command.insert(QStringLiteral("color"), pen_color_.name());
    }
    // A direction taken from the 3D window is in the design's axes. A view of one occurrence would otherwise look in the part's own axes,
    // and a part placed turned in the assembly would be seen from somewhere else than was picked.
    if (command.value(QStringLiteral("cmd")).toString() == QLatin1String("add_drawing_view")
        && command.value(QStringLiteral("direction")).toObject().contains(QStringLiteral("toward_eye"))
        && command.value(QStringLiteral("subject")).toObject().value(QStringLiteral("type")).toString() == QLatin1String("occurrence")
        && !command.contains(QStringLiteral("frame"))) {
        command.insert(QStringLiteral("frame"), QStringLiteral("assembly"));
    }
    try {
        const std::string answer = document_->command(text_of(command).toStdString());
        if (result != nullptr) {
            *result = QJsonDocument::fromJson(QByteArray::fromStdString(answer)).object();
        }
    } catch (const std::exception &e) {
        error_ = QString::fromUtf8(e.what());
        showStatus(error_, mitcad::NoticeLevel::Error);
        return false;
    }
    workspace_->refresh();
    return true;
}

bool NgDrawingStage::runModelCommands(const QJsonArray &commands, const QString &label) {
    const int depth = model_.queryObject({{"query", "document"}}).value(QStringLiteral("undo_depth")).toInt();
    int done = 0;
    for (const QJsonValue &each : commands) {
        if (!runModelCommand(each.toObject())) {
            const QString why = error_;
            for (; done > 0; --done) {
                runModelCommand({{"cmd", "undo"}});
            }
            error_ = why;
            return false;
        }
        ++done;
    }
    if (done > 1) {
        runModelCommand({{"cmd", "merge_undo"}, {"depth", depth}, {"label", label}});
    }
    return true;
}

void NgDrawingStage::showStatus(const QString &message, mitcad::NoticeLevel) {
    if (status) {
        status(message);
    }
}

} // namespace cadcat
