// SPDX-License-Identifier: MIT
#include "MeasurePanel.hpp"
#include "NgDrawingStage.hpp"
#include "NgSheetSurface.hpp"
#include "NgChords.hpp"
#include "NgViewSketch.hpp"
#include "NgWindowTests.hpp"

#include "NgCommandIndex.hpp"
#include "NgCommandInfo.hpp"
#include "NgCommandSearch.hpp"
#include "NgCommands.hpp"
#include "NgShell.hpp"
#include "NgTreeOverlay.hpp"
#include "NgShellRoles.hpp"
#include "NgDocument.hpp"
#include "NgViewer.hpp"
#include "NgSketcher.hpp"
#include "mitcad/view/AnnotationDialogs.hpp"

#include <cmath>
#include <functional>
#include <optional>

#include "NgOptionsDialog.hpp"
#include <QMouseEvent>
#include <QAbstractButton>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QCheckBox>
#include <QDockWidget>
#include <QListWidget>
#include <QTableWidget>
#include <QRegularExpression>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QEventLoop>
#include <QSpinBox>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>

namespace cadcat {

namespace {

struct Run {
    QStringList *problems;
    int checks = 0;

    void check(bool condition, const QString &what) {
        ++checks;
        if (!condition) {
            *problems << what;
        }
    }
};

void settle() {
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();   // a command started with a timer of zero runs in the second turn
}

QDialog *search_window() {
    for (QWidget *top : QApplication::topLevelWidgets()) {
        auto *dialog = qobject_cast<QDialog *>(top);
        if (dialog != nullptr && dialog->isVisible() && dialog->findChild<QLineEdit *>() != nullptr && dialog->findChild<QTreeWidget *>() != nullptr) {
            return dialog;
        }
    }
    return nullptr;
}

void press(QWidget *to, int key) {
    QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(to, &down);
    QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(to, &up);
}

QStringList ids_of(const QTreeWidget *list) {
    QStringList ids;
    for (int i = 0; i < list->topLevelItemCount(); ++i) {
        ids << list->topLevelItem(i)->data(0, Qt::UserRole).toString();
    }
    return ids;
}

QAction *action_of(QMainWindow *window, const QString &id) {
    const NgCommandIndex index(window);
    const NgCommandEntry *entry = index.by_id(id);
    return entry != nullptr ? entry->action : nullptr;
}

// The search window: what it lists, in which order, and what Enter does.
void search_tests(QMainWindow *window, Run &run) {
    QAction *zoom = action_of(window, QStringLiteral("view.zoom_in"));
    run.check(zoom != nullptr && zoom->isEnabled(), QStringLiteral("search: the command view.zoom_in must exist and be enabled in the demo"));
    if (zoom == nullptr) {
        return;
    }
    int triggered = 0;
    QObject::connect(zoom, &QAction::triggered, window, [&triggered] { ++triggered; });

    ng_open_command_search(window);
    settle();
    QDialog *dialog = search_window();
    run.check(dialog != nullptr, QStringLiteral("search: Ctrl+K must open the search window"));
    if (dialog == nullptr) {
        return;
    }
    QPointer<QDialog> guard(dialog);
    auto *edit = dialog->findChild<QLineEdit *>();
    auto *list = dialog->findChild<QTreeWidget *>();
    run.check(list->topLevelItemCount() >= 80, QStringLiteral("search: an empty text must list every command (%1 listed)").arg(list->topLevelItemCount()));

    edit->setText(QStringLiteral("zoom in"));
    settle();
    run.check(list->topLevelItemCount() > 0 && list->topLevelItem(0)->data(0, Qt::UserRole).toString() == QLatin1String("view.zoom_in"),
              QStringLiteral("search: 'zoom in' must have view.zoom_in first, it has %1").arg(list->topLevelItemCount() > 0 ? list->topLevelItem(0)->data(0, Qt::UserRole).toString() : QStringLiteral("nothing")));
    run.check(list->currentItem() != nullptr && !list->currentItem()->data(0, Qt::UserRole + 1).toString().isEmpty(),
              QStringLiteral("search: the chosen command must show its description"));

    edit->setText(QStringLiteral("fillet"));   // the commands that can run stand before the greyed-out ones
    settle();
    bool seen_grey = false, order_broken = false;
    for (int i = 0; i < list->topLevelItemCount(); ++i) {
        const bool enabled = list->topLevelItem(i)->flags() & Qt::ItemIsEnabled;
        order_broken = order_broken || (enabled && seen_grey);
        seen_grey = seen_grey || !enabled;
    }
    run.check(ids_of(list).contains(QStringLiteral("solid.fillet")), QStringLiteral("search: 'fillet' must list solid.fillet"));
    run.check(!order_broken, QStringLiteral("search: a command that can run must not stand after a greyed-out one"));

    edit->setText(QStringLiteral("nothing like this xyzzy"));
    settle();
    run.check(list->topLevelItemCount() == 0, QStringLiteral("search: a text that fits nothing must list nothing"));

    edit->setText(QStringLiteral("zoom in"));
    settle();
    press(edit, Qt::Key_Return);
    settle();
    run.check(triggered == 1, QStringLiteral("search: Enter must run the chosen command once (it ran %1 times)").arg(triggered));
    run.check(guard.isNull() || !guard->isVisible(), QStringLiteral("search: the window must close when a command runs"));
    run.check(QSettings().value(QStringLiteral("commands/recent")).toStringList().value(0) == QLatin1String("view.zoom_in"),
              QStringLiteral("search: the command run must be first in the list of recent ones"));

    ng_open_command_search(window);   // the one run last comes first among equals
    settle();
    if (QDialog *again = search_window()) {
        auto *again_list = again->findChild<QTreeWidget *>();
        run.check(again_list->topLevelItemCount() > 0 && again_list->topLevelItem(0)->data(0, Qt::UserRole).toString() == QLatin1String("view.zoom_in"),
                  QStringLiteral("search: with no text the command run last must be first"));
        again->close();
    } else {
        run.check(false, QStringLiteral("search: it must open a second time"));
    }
    settle();
}

// The assistant's two tools.
void assistant_tests(QMainWindow *window, Run &run) {
    const QJsonObject found = ng_find_commands(window, QStringLiteral("round edge fillet"), 8);
    QStringList ids;
    for (const QJsonValue &match : found.value(QStringLiteral("matches")).toArray()) {
        ids << match.toObject().value(QStringLiteral("id")).toString();
        run.check(!match.toObject().value(QStringLiteral("runs")).toString().isEmpty(), QStringLiteral("find_commands: every match must say how it runs"));
    }
    run.check(ids.contains(QStringLiteral("solid.fillet")), QStringLiteral("find_commands: 'round edge fillet' must find solid.fillet, it found %1").arg(ids.join(QLatin1Char(','))));
    run.check(ng_find_commands(window, QString(), 5).value(QStringLiteral("matches")).toArray().size() == 5, QStringLiteral("find_commands: the limit must hold"));
    run.check(ng_find_commands(window, QStringLiteral("xyzzy nothing"), 5).value(QStringLiteral("total")).toInt() == 0, QStringLiteral("find_commands: a text that fits nothing must find nothing"));

    QAction *zoom = action_of(window, QStringLiteral("view.zoom_in"));
    int triggered = 0;
    if (zoom != nullptr) {
        QObject::connect(zoom, &QAction::triggered, window, [&triggered] { ++triggered; });
    }
    const auto all = [](const char *) { return true; };
    const auto none = [](const char *) { return false; };
    bool started = false;
    const QString said = ng_run_command(window, QStringLiteral("ViewBar/zoom_in"), none, &started);   // an old id, a command that only changes the view
    settle();
    run.check(started && triggered == 1, QStringLiteral("call_command: a command that only changes the view must start with no permission, by an old id too (%1)").arg(said));
    run.check(!ng_run_command(window, QStringLiteral("file.open"), all, &started).isEmpty() && !started, QStringLiteral("call_command: a command that asks in a system window must be refused"));
    run.check(!ng_run_command(window, QStringLiteral("solid.extrude"), none, &started).isEmpty() && !started, QStringLiteral("call_command: a command that changes the model needs the permission"));
    run.check(!ng_run_command(window, QStringLiteral("file.save"), none, &started).isEmpty() && !started, QStringLiteral("call_command: saving needs the permission"));
    run.check(ng_run_command(window, QStringLiteral("solid.nothing"), all, &started).contains(QStringLiteral("no command")) && !started, QStringLiteral("call_command: an unknown id must be answered with a hint"));
}

// The tooltip, the chosen look and its move to the stable ids.
void look_tests(QMainWindow *window, Run &run) {
    QAction *fillet = action_of(window, QStringLiteral("solid.fillet"));
    run.check(fillet != nullptr, QStringLiteral("look: solid.fillet must exist"));
    if (fillet == nullptr) {
        return;
    }
    ng_apply_command_look(window);
    const QString description = ng_command_info(QStringLiteral("solid.fillet")).description;
    run.check(!description.isEmpty() && fillet->toolTip().contains(description), QStringLiteral("look: the tooltip of solid.fillet must hold its description, it is '%1'").arg(fillet->toolTip()));

    // A look saved by an earlier version names the command by the old id.
    QSettings settings;
    settings.setValue(QStringLiteral("look/commands/PartDesignBar/fillet/name"), QStringLiteral("Rounder"));
    settings.setValue(QStringLiteral("commands/recent"), QStringList{QStringLiteral("PartDesignBar/fillet"), QStringLiteral("view.fit")});
    ng_migrate_command_ids();
    run.check(settings.value(QStringLiteral("look/commands/solid.fillet/name")).toString() == QLatin1String("Rounder"), QStringLiteral("look: a name saved under the old id must move to solid.fillet"));
    run.check(!settings.contains(QStringLiteral("look/commands/PartDesignBar/fillet/name")), QStringLiteral("look: the old key must be gone after the move"));
    run.check(settings.value(QStringLiteral("commands/recent")).toStringList() == QStringList({QStringLiteral("solid.fillet"), QStringLiteral("view.fit")}),
              QStringLiteral("look: the recent list must hold the stable ids"));
    ng_apply_command_look(window);
    run.check(fillet->text().remove(QLatin1Char('&')).startsWith(QStringLiteral("Rounder")), QStringLiteral("look: the chosen name must show on the button, it shows '%1'").arg(fillet->text()));
    settings.remove(QStringLiteral("look/commands"));
    ng_apply_command_look(window);
    run.check(!fillet->text().contains(QStringLiteral("Rounder")), QStringLiteral("look: taking the chosen name back must restore the program's own"));
}

// The window of a drawing's text: the words in their own letters, the
// family, bold, italic, underline and the height, and what it gives back.
void text_editor_tests(Run &run) {
    const auto drive = [](const std::function<void(QDialog &)> &act) {
        auto *poll = new QTimer;
        poll->setInterval(20);
        QObject::connect(poll, &QTimer::timeout, poll, [poll, act] {
            for (QWidget *top : QApplication::topLevelWidgets()) {
                if (top->objectName() == QLatin1String("drawingTextEditor") && top->isVisible()) {
                    poll->stop();
                    act(*qobject_cast<QDialog *>(top));
                    poll->deleteLater();
                    return;
                }
            }
        });
        poll->start();
    };
    // A picture of the editor with a text box in it, when asked for (MODELETA_SHOT=file.png).
    if (const QString shot = qEnvironmentVariable("MODELETA_SHOT"); !shot.isEmpty()) {
        drive([shot](QDialog &dialog) {
            dialog.resize(760, 420);
            dialog.grab().save(shot);
            dialog.reject();
        });
        mitcad::FormattedText sample;
        sample.text = QStringLiteral("Tolerance ⌀12 ± 0,1 bold red");
        sample.width = 70;
        sample.rich = QJsonDocument::fromJson(
            R"([{"align":"justify","runs":[{"text":"Tolerance ⌀12 ± 0,1 ⌖ A "},{"text":"bold red","bold":true,"color":[200,0,0]},{"text":" and a longer text that wraps onto more lines, α ≤ 5 °."}]},
                {"align":"right","runs":[{"text":"Right ","strike":true},{"text":"aligned","italic":true,"underline":true}]},
                {"align":"center","runs":[{"text":"Centered ","font":"mono"},{"text":"Droid","font":"droid","height":5}]}])").array();
        mitcad::askFormattedText(nullptr, QStringLiteral("Text"), QStringLiteral("shot"), sample, 3.5, false, true);
    }
    mitcad::FormattedText start;
    start.text = QStringLiteral("old");
    start.bold = true;
    drive([](QDialog &dialog) {
        auto *edit = dialog.findChild<QTextEdit *>(QStringLiteral("drawingTextEdit"));
        auto *family = dialog.findChild<QComboBox *>(QStringLiteral("drawingTextFont"));
        auto *italic = dialog.findChild<QToolButton *>(QStringLiteral("drawingTextItalic"));
        auto *underline = dialog.findChild<QToolButton *>(QStringLiteral("drawingTextUnderline"));
        auto *height = dialog.findChild<QDoubleSpinBox *>(QStringLiteral("drawingTextHeight"));
        auto *bold = dialog.findChild<QToolButton *>(QStringLiteral("drawingTextBold"));
        if (edit == nullptr || family == nullptr || italic == nullptr || underline == nullptr || height == nullptr || bold == nullptr
            || edit->toPlainText() != QLatin1String("old") || !bold->isChecked() || edit->currentCharFormat().fontWeight() < QFont::Bold) {
            dialog.reject();
            return;
        }
        edit->setPlainText(QStringLiteral("line one\nline two"));
        edit->selectAll();
        family->setCurrentIndex(family->findData(QStringLiteral("serif")));
        italic->setChecked(true);
        underline->setChecked(true);
        bold->setChecked(false);
        height->setValue(6.0);
        dialog.accept();
    });
    const std::optional<mitcad::FormattedText> got = mitcad::askFormattedText(nullptr, QStringLiteral("Text"), QStringLiteral("test"), start, 3.5, false);
    run.check(got.has_value(), QStringLiteral("text editor: its window must open with the text given and the bold on, and give an answer"));
    if (got) {
        run.check(got->text == QLatin1String("line one\nline two") && got->font == QLatin1String("serif") && !got->bold && got->italic && got->underline
                      && std::abs(got->height - 6.0) < 1e-9,
                  QStringLiteral("text editor: the answer must hold the words and letters chosen"));
        const QJsonObject format = got->formatJson();
        run.check(format.value(QStringLiteral("font")).toString() == QLatin1String("serif") && format.value(QStringLiteral("italic")).toBool()
                      && !format.value(QStringLiteral("bold")).toBool(),
                  QStringLiteral("text editor: the format sent to the model must say what was chosen"));
    }
    // A height left as the usual one stays the usual.
    drive([](QDialog &dialog) { dialog.accept(); });
    mitcad::FormattedText usual;
    usual.text = QStringLiteral("x");
    const std::optional<mitcad::FormattedText> same = mitcad::askFormattedText(nullptr, QStringLiteral("Text"), QStringLiteral("test"), usual, 3.5, false);
    run.check(same && same->height == 0.0, QStringLiteral("text editor: a height left as the usual one must stay 0 (the usual)"));
    // Cancelled: no answer.
    drive([](QDialog &dialog) { dialog.reject(); });
    run.check(!mitcad::askFormattedText(nullptr, QStringLiteral("Text"), QStringLiteral("test"), usual, 3.5, false).has_value(),
              QStringLiteral("text editor: Cancel must give no answer"));
    const mitcad::FormattedText read = mitcad::FormattedText::of(QStringLiteral("t"), QJsonObject{{QStringLiteral("font"), QStringLiteral("mono")}, {QStringLiteral("underline"), true}}, 4.0);
    run.check(read.font == QLatin1String("mono") && read.underline && !read.bold && read.height == 4.0, QStringLiteral("text editor: a format of the model must be read back"));
}

} // namespace

// The File menu's commands of this version can be clicked: the version's limit greys every command it does not name.
void file_menu_tests(QMainWindow *window, Run &run) {
    for (const QString &text : {QStringLiteral("&Open..."), QStringLiteral("&Import...")}) {
        bool found = false;
        const QList<QAction *> actions = window->findChildren<QAction *>();
        for (const QAction *action : actions) {
            if (action->text() == text) {
                found = true;
                run.check(action->isEnabled(), QStringLiteral("File: %1 is greyed").arg(text));
            }
        }
        run.check(found, QStringLiteral("File: %1 is missing").arg(text));
    }
}

// A new part: File > New > Part and the start page start it, it saves to a file and the file opens again.
// The plate of 0.3: a rectangle about the origin, two dimensions, nothing left free. The clicks are the ones the view
// sends, in the sketch's millimetres.
void plate_sketch_tests(QMdiSubWindow *part, Run &run) {
    auto *sketcher = part->findChild<NgSketcher *>();   // the new part's own, not the one of the window behind it
    auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
    run.check(viewer != nullptr && sketcher->active(), QStringLiteral("plate: no sketch to draw in"));
    if (viewer == nullptr || !sketcher->active()) {
        return;
    }
    QString status;
    QString failure;
    const auto heard = QObject::connect(sketcher, &NgSketcher::status, [&status](const QString &text) { status = text; });
    const auto failed = QObject::connect(sketcher, &NgSketcher::error, [&failure](const QString &text) { failure = text; });
    double typed = 0;
    int asked = 0;
    sketcher->set_prompt([&typed, &asked](const QString &, double &value, bool) {
        ++asked;
        value = typed;
        return true;
    });
    const auto click = [viewer](double u, double v) {
        viewer->sketch_moved(u, v);
        viewer->sketch_clicked(u, v);
        settle();
    };
    sketcher->set_tool(NgSketcher::Tool::RectCentered);
    click(0, 0);
    click(70, 40);
    run.check(failure.isEmpty(), QStringLiteral("plate: the rectangle: %1").arg(failure));
    run.check(!sketcher->regions().isEmpty(), QStringLiteral("plate: the rectangle closes no region"));
    sketcher->set_tool(NgSketcher::Tool::Dimension);
    // A new dimension asks for its value at once.
    typed = 150;
    click(20, 40);    // the top side
    click(20, 65);    // where the dimension stands (beside the axes)
    typed = 100;
    click(75, 10);    // the right side, where the first dimension put it
    click(100, 20);
    run.check(asked == 2, QStringLiteral("plate: %1 of 2 new dimensions asked for a value (%2)").arg(asked).arg(status));
    sketcher->set_tool(NgSketcher::Tool::Select);
    // A double click on a value changes it.
    typed = 160;
    viewer->sketch_double_clicked(20, 65);   // the value stands where it was put
    settle();
    run.check(asked == 3, QStringLiteral("plate: a double click did not open the value (%1)").arg(status));
    run.check(failure.isEmpty(), QStringLiteral("plate: the dimensions: %1").arg(failure));
    run.check(status == QCoreApplication::translate("cadcat", "fully constrained"),
              QStringLiteral("plate: the sketch is not fully constrained: %1").arg(status));
    QObject::disconnect(heard);
    QObject::disconnect(failed);
}

// Extrude on the panel: Cancel leaves nothing behind (the preview neither), OK makes the plate 20 mm thick.
void plate_extrude_tests(QMainWindow *window, Run &run) {
    QAction *extrude = action_of(window, QStringLiteral("solid.extrude"));
    run.check(extrude != nullptr && extrude->isVisible() && extrude->isEnabled(), QStringLiteral("plate: solid.extrude must be shown and enabled after the sketch"));
    if (extrude == nullptr) {
        return;
    }
    for (const char *answer : {"extrude_cancel", "extrude_ok"}) {
        extrude->trigger();
        settle();
        auto *length = window->findChild<QDoubleSpinBox *>(QStringLiteral("extrude_length"));
        auto *button = window->findChild<QPushButton *>(QString::fromLatin1(answer));
        run.check(length != nullptr && button != nullptr && length->isVisibleTo(window), QStringLiteral("plate: the Extrude panel did not open"));
        if (length == nullptr || button == nullptr) {
            return;
        }
        length->setValue(20);
        settle();
        button->click();
        settle();
        run.check(!length->isVisibleTo(window), QStringLiteral("plate: the Extrude panel stays after %1").arg(QString::fromLatin1(answer)));
    }
}

// The pocket: 80 x 50, 8 deep, its walls narrowing by 10 degrees, cut into the plate on the same panel. The first
// direction is turned away from the plate (3 mm into the air), so the cut is made by the second one alone.
void plate_pocket_tests(QMainWindow *window, QMdiSubWindow *part, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *sketcher = part->findChild<NgSketcher *>();
    auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
    run.check(viewer != nullptr && shell->sketch_on(QStringLiteral("xy")), QStringLiteral("plate: no sketch for the pocket"));
    if (viewer == nullptr || !sketcher->active()) {
        return;
    }
    settle();
    sketcher->set_tool(NgSketcher::Tool::RectCentered);
    for (const QPointF &at : {QPointF(0, 0), QPointF(40, 25)}) {
        viewer->sketch_moved(at.x(), at.y());
        viewer->sketch_clicked(at.x(), at.y());
        settle();
    }
    if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
        leave->trigger();
        settle();
    }
    QAction *cut = action_of(window, QStringLiteral("solid.extrude_cut"));
    run.check(cut != nullptr && cut->isVisible() && cut->isEnabled(), QStringLiteral("plate: solid.extrude_cut must be shown and enabled"));
    if (cut == nullptr) {
        return;
    }
    cut->trigger();
    settle();
    auto *length = window->findChild<QDoubleSpinBox *>(QStringLiteral("extrude_length"));
    auto *taper = window->findChild<QDoubleSpinBox *>(QStringLiteral("extrude_taper2"));
    auto *ok = window->findChild<QPushButton *>(QStringLiteral("extrude_ok"));
    run.check(length != nullptr && taper != nullptr && ok != nullptr && length->isVisibleTo(window), QStringLiteral("plate: the panel of the cut did not open"));
    if (length == nullptr || taper == nullptr || ok == nullptr) {
        return;
    }
    auto *second = window->findChild<QDoubleSpinBox *>(QStringLiteral("extrude_length2"));
    auto *reverse = window->findChild<QCheckBox *>(QStringLiteral("extrude_reverse"));
    run.check(second != nullptr && reverse != nullptr, QStringLiteral("plate: the panel has no second depth"));
    if (second == nullptr || reverse == nullptr) {
        return;
    }
    length->setValue(3);
    second->setValue(8);
    reverse->setChecked(!reverse->isChecked());
    // Nothing is carried over from the plate: no taper, no thin wall, until their ticks are set.
    auto *tapered = window->findChild<QCheckBox *>(QStringLiteral("extrude_taper_on2"));
    auto *thin = window->findChild<QGroupBox *>(QStringLiteral("extrude_thin"));
    run.check(tapered != nullptr && thin != nullptr && !tapered->isChecked() && !thin->isChecked() && !taper->isEnabled()
                  && taper->value() == 0.0,
              QStringLiteral("plate: a new panel must start without a taper and a thin wall"));
    if (tapered == nullptr) {
        return;
    }
    tapered->setChecked(true);
    taper->setValue(10);
    settle();
    ok->click();
    settle();
}

// The saved sketch: its corners stand at 160 x 100 about the origin.
void plate_file_tests(const QString &path, Run &run) {
    const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
    const auto ask = [&document](const QString &json) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(json.toStdString()))).object();
    };
    double width = 0, height = 0;
    for (const QJsonValue &feature : ask(QStringLiteral(R"({"query":"timeline"})")).value(QStringLiteral("features")).toArray()) {
        if (feature.toObject().value(QStringLiteral("type")).toString() != QLatin1String("sketch")) {
            continue;
        }
        const QString uid = feature.toObject().value(QStringLiteral("uid")).toString();
        for (const QJsonValue &entity : ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid)).value(QStringLiteral("entities")).toArray()) {
            const QJsonArray at = entity.toObject().value(QStringLiteral("at")).toArray();
            if (at.size() == 2) {
                width = std::max(width, std::abs(at.at(0).toDouble()));
                height = std::max(height, std::abs(at.at(1).toDouble()));
            }
        }
    }
    int extrudes = 0;
    for (const QJsonValue &feature : ask(QStringLiteral(R"({"query":"timeline"})")).value(QStringLiteral("features")).toArray()) {
        extrudes += feature.toObject().value(QStringLiteral("type")).toString() == QLatin1String("extrude");
    }
    run.check(extrudes == 2, QStringLiteral("plate: %1 extrudes in the saved part, not 2").arg(extrudes));
    double volume = 0;
    for (const QJsonValue &body : ask(QStringLiteral(R"({"query":"properties"})")).value(QStringLiteral("bodies")).toArray()) {
        volume += body.toObject().value(QStringLiteral("volume")).toDouble();
    }
    // 320000 less the pocket: the integral of (80 - 2 z t)(50 - 2 z t) over 8 mm, t = tan 10 degrees.
    run.check(std::abs(volume - 289445.8) < 2.0, QStringLiteral("plate: volume %1, not 289445.8").arg(volume, 0, 'f', 1));
    run.check(std::abs(width - 80) < 1e-6 && std::abs(height - 50) < 1e-6,
              QStringLiteral("plate: the corners stand at %1, %2, not at 80, 50").arg(width).arg(height));
}

// The plate is changed afterwards: a sketch dimension and the thickness, each through the tree, with Undo and Redo. One
// action of the person is one step. The volume is read from the saved file.
void plate_edit_tests(QMainWindow *window, QMdiSubWindow *part, const QString &path, Run &run) {
    auto *tree = part->findChild<NgTreeOverlay *>();
    auto *model = tree != nullptr ? tree->findChild<QStandardItemModel *>() : nullptr;
    if (model == nullptr && tree != nullptr && tree->parent() != nullptr) {
        model = part->findChild<QStandardItemModel *>();
    }
    auto *sketcher = part->findChild<NgSketcher *>();
    auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    QAction *redo = action_of(window, QStringLiteral("edit.redo"));
    run.check(model != nullptr && viewer != nullptr && save != nullptr && undo != nullptr && redo != nullptr,
              QStringLiteral("plate: the tree or a command is missing"));
    if (model == nullptr || viewer == nullptr || save == nullptr || undo == nullptr || redo == nullptr) {
        return;
    }
    const auto saved = [&](const char *what, double expected) {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        double volume = 0;
        const QJsonObject properties = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})"))).object();
        for (const QJsonValue &body : properties.value(QStringLiteral("bodies")).toArray()) {
            volume += body.toObject().value(QStringLiteral("volume")).toDouble();
        }
        run.check(std::abs(volume - expected) < 2.0, QStringLiteral("plate: %1: volume %2, not %3")
                                                         .arg(QLatin1String(what)).arg(volume, 0, 'f', 1).arg(expected, 0, 'f', 1));
    };
    const auto step = [&](QAction *action) {
        action->trigger();
        settle();
    };
    // The nth feature of a type, as its row in the tree.
    const auto row_of = [&](const QString &type, int nth) {
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"timeline"})"))).object();
        QString uid;
        for (const QJsonValue &feature : timeline.value(QStringLiteral("features")).toArray()) {
            if (feature.toObject().value(QStringLiteral("type")).toString() == type && nth-- == 0) {
                uid = feature.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        const QModelIndexList rows = model->match(model->index(0, 0), UidRole, uid, 1, Qt::MatchRecursive | Qt::MatchExactly);
        return uid.isEmpty() || rows.isEmpty() ? QModelIndex() : rows.first();
    };

    saved("as made", 289445.8);
    step(undo);
    saved("one Undo takes back the whole cut", 320000);
    step(redo);
    saved("one Redo brings the cut back", 289445.8);

    // The width of the plate's sketch, 160 to 180.
    const QModelIndex sketch = row_of(QStringLiteral("sketch"), 0);
    run.check(sketch.isValid(), QStringLiteral("plate: no row of the sketch in the tree"));
    if (!sketch.isValid()) {
        return;
    }
    emit tree->activated(sketch);
    settle();
    run.check(sketcher->active(), QStringLiteral("plate: a double click on the sketch's row did not open it"));
    if (!sketcher->active()) {
        return;
    }
    sketcher->set_prompt([](const QString &, double &value, bool) {
        value = 180;
        return true;
    });
    viewer->sketch_double_clicked(20, 65);
    settle();
    // Inside the sketch Undo takes back the sketch's own steps and no further.
    for (int i = 0; i < 4; ++i) {
        step(undo);
    }
    run.check(sketcher->active(), QStringLiteral("plate: Undo inside the sketch left it or took it away"));
    saved("Undo inside the sketch", 289445.8);
    step(redo);
    if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
        step(leave);
    }
    saved("width 180", 329445.8);
    step(undo);
    saved("Undo of the width", 289445.8);
    step(redo);
    saved("Redo of the width", 329445.8);

    // The thickness, 20 to 25, on the panel; Cancel first.
    for (const bool keep : {false, true}) {
        const QModelIndex row = row_of(QStringLiteral("extrude"), 0);
        run.check(row.isValid(), QStringLiteral("plate: no row of the extrude in the tree"));
        if (!row.isValid()) {
            return;
        }
        emit tree->activated(row);
        settle();
        auto *length = window->findChild<QDoubleSpinBox *>(QStringLiteral("extrude_length"));
        auto *button = window->findChild<QPushButton *>(keep ? QStringLiteral("extrude_ok") : QStringLiteral("extrude_cancel"));
        const bool open = length != nullptr && button != nullptr && length->isVisibleTo(window);
        run.check(open && std::abs(length->value() - 20) < 1e-9, QStringLiteral("plate: a double click on the extrude did not show its 20 mm"));
        if (!open) {
            return;
        }
        length->setValue(keep ? 25 : 40);
        settle();
        button->click();
        settle();
        saved(keep ? "thickness 25" : "Cancel of the edit", keep ? 419445.8 : 329445.8);
    }
    step(undo);
    saved("Undo of the thickness", 329445.8);
    step(redo);
    saved("Redo of the thickness", 419445.8);
}

// Every further tool of the palette makes something in a sketch of its own part: the saved sketch has more in it after.
void more_tool_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *create = action_of(window, QStringLiteral("file.new"));
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || create == nullptr || save == nullptr || !folder.isValid()) {
        return;
    }
    create->trigger();
    settle();
    QMdiSubWindow *part = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().last();
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    auto *sketcher = part->findChild<NgSketcher *>();
    auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
    run.check(viewer != nullptr && sketcher->active(), QStringLiteral("tools: no sketch"));
    if (viewer == nullptr || !sketcher->active()) {
        return;
    }
    QString failure;
    const auto failed = QObject::connect(sketcher, &NgSketcher::error, [&failure](const QString &text) { failure = text; });
    double typed = 5;
    sketcher->set_prompt([&typed](const QString &, double &value, bool) {
        value = typed;
        return true;
    });
    const QString path = folder.filePath(QStringLiteral("tools.mlpart"));
    const auto items = [&] {
        qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());
        save->trigger();
        settle();
        qunsetenv("MODELETA_DEBUG_SAVE_AS");
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"timeline"})"))).object();
        const QString uid = timeline.value(QStringLiteral("features")).toArray().first().toObject().value(QStringLiteral("uid")).toString();
        const std::string query = QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid).toStdString();
        const QJsonObject sketch = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(query))).object();
        return QString::fromUtf8(QJsonDocument(sketch.value(QStringLiteral("entities")).toArray()).toJson())
                   + QString::fromUtf8(QJsonDocument(sketch.value(QStringLiteral("constraints")).toArray()).toJson());
    };
    const auto click = [viewer](double u, double v) {
        viewer->sketch_moved(u, v);
        viewer->sketch_clicked(u, v);
        settle();
    };
    using T = NgSketcher::Tool;
    // Before the last click the shape is already under the pointer.
    const auto previews = [&](const char *what, T tool, std::initializer_list<QPointF> clicks, QPointF pointer, int curves) {
        sketcher->set_tool(tool);
        for (const QPointF &p : clicks) {
            click(p.x(), p.y());
        }
        viewer->sketch_moved(pointer.x(), pointer.y());
        settle();
        run.check(sketcher->preview_size() >= curves,
                  QStringLiteral("preview: %1 shows %2 curves, not %3").arg(QLatin1String(what)).arg(sketcher->preview_size()).arg(curves));
        sketcher->escape();
        sketcher->set_tool(T::Select);
    };
    previews("slot", T::Slot, {{100, 600}, {160, 600}}, {130, 615}, 5);
    previews("centre slot", T::SlotCenter, {{300, 600}, {330, 600}}, {310, 612}, 5);
    previews("overall slot", T::SlotOverall, {{500, 600}, {580, 600}}, {540, 610}, 5);
    previews("arc slot", T::SlotArc, {{700, 600}, {740, 600}, {700, 640}}, {746, 600}, 5);
    previews("three point arc slot", T::Slot3Arc, {{940, 600}, {900, 640}, {928, 628}}, {934, 634}, 5);
    previews("ellipse", T::Ellipse, {{1100, 600}, {1140, 600}}, {1100, 620}, 2);
    previews("hexagon", T::Hexagon, {{1300, 600}}, {1330, 600}, 6);
    previews("polygon by a side", T::PolygonEdge, {{1500, 600}}, {1520, 600}, 6);
    previews("three point circle", T::Circle3, {{1700, 600}, {1740, 600}}, {1720, 620}, 1);
    previews("conic", T::Conic, {{1900, 600}, {1940, 600}}, {1920, 640}, 1);
    previews("spline", T::Spline, {{2100, 600}, {2120, 640}}, {2140, 600}, 1);
    {   // a spline drawn through more points than its shape needs is simplified, picked by a click as a person does
        const auto spline_points = [&] {   // of the spline at x 2400, not of the one the preview check left
            const QString text = items();
            const QJsonArray entities = QJsonDocument::fromJson(text.left(text.indexOf(QStringLiteral("]\n[")) + 1).toUtf8()).array();
            for (const QJsonValue &value : entities) {
                const QJsonObject entity = value.toObject();
                const QJsonArray control = entity.value(QStringLiteral("geometry")).toObject().value(QStringLiteral("control")).toArray();
                if (entity.value(QStringLiteral("type")).toString().contains(QStringLiteral("spline")) && !control.isEmpty()
                    && control.first().toArray().first().toDouble() > 2300) {
                    return static_cast<int>(entity.value(QStringLiteral("points")).toArray().size());
                }
            }
            return 0;
        };
        sketcher->set_tool(T::Spline);
        for (int i = 0; i < 7; ++i) {
            click(2400 + 40 * i, 900 + (i % 2 == 0 ? 0 : 1));
        }
        sketcher->escape();
        sketcher->set_tool(T::Select);
        const int before = spline_points();
        failure.clear();
        typed = 5;
        click(2420, 901);
        sketcher->tidy(QStringLiteral("simplify"));
        settle();
        const int after = spline_points();
        run.check(failure.isEmpty() && before == 7 && after > 1 && after < before,
                  QStringLiteral("simplify: %1 points became %2 %3").arg(before).arg(after).arg(failure));
    }
    const auto use = [&](const char *what, T tool, std::initializer_list<QPointF> at, double value) {
        const QString before = items();
        failure.clear();
        typed = value;
        sketcher->set_tool(tool);
        for (const QPointF &p : at) {
            click(p.x(), p.y());
        }
        sketcher->set_tool(T::Select);
        run.check(failure.isEmpty() && items() != before,
                  QStringLiteral("tools: %1 made nothing %2").arg(QLatin1String(what), failure));
    };
    use("line from the middle", T::LineMid, {{200, 200}, {230, 220}}, 0);
    use("overall slot", T::SlotOverall, {{2000, 200}, {2060, 200}, {2030, 208}}, 0);
    use("three point arc slot", T::Slot3Arc, {{2240, 200}, {2200, 240}, {2228, 228}, {2234, 234}}, 0);
    use("polygon by a side", T::PolygonEdge, {{2400, 200}, {2420, 200}}, 6);
    use("rounded rectangle", T::RectRounded, {{600, 200}, {660, 240}}, 5);
    use("slot from its centre", T::SlotCenter, {{800, 200}, {830, 200}, {810, 210}}, 0);
    use("arc slot", T::SlotArc, {{1000, 200}, {1040, 200}, {1000, 240}, {1045, 200}}, 0);
    use("two point circle", T::Circle2, {{1200, 200}, {1240, 200}}, 0);
    use("polygon, corners", T::PolygonIn, {{1400, 200}, {1430, 200}}, 5);
    use("polygon, sides", T::PolygonOut, {{1600, 200}, {1630, 200}}, 8);
    use("conic", T::Conic, {{1800, 200}, {1840, 200}, {1820, 240}}, 0);
    use("a line", T::Line, {{200, 400}, {240, 400}}, 0);
    use("tangent arc", T::ArcTangent, {{240, 400}, {260, 430}}, 0);
    use("a rectangle", T::Rectangle, {{400, 400}, {460, 440}}, 0);
    {   // a line started on the H axis and ended on the V axis is held on both
        const auto held = [&] { return items().count(QStringLiteral("coincident")); };
        const int before = held();
        failure.clear();
        sketcher->set_tool(T::Line);
        viewer->sketch_moved(-300, 1);
        settle();
        run.check(sketcher->hovering(), QStringLiteral("snap: the H axis does not light up"));
        click(-300, 1);
        click(1, -300);
        sketcher->set_tool(T::Select);
        run.check(failure.isEmpty() && held() == before + 2,
                  QStringLiteral("snap: %1 coincidences of a line between the axes %2").arg(held() - before).arg(failure));
    }
    {   // an outline is closed square to its first point
        failure.clear();
        sketcher->set_tool(T::Line);
        click(-600, 700);
        click(-550, 700);
        click(-550, 750);
        viewer->sketch_moved(-601, 790);
        settle();
        run.check(sketcher->guide_count() >= 1, QStringLiteral("align: no guide to the first point"));
        click(-601, 790);
        click(-600, 700);
        sketcher->set_tool(T::Select);
        run.check(failure.isEmpty() && items().contains(QStringLiteral("vertical_points")),
                  QStringLiteral("align: the end is not held above the first point %1").arg(failure));
    }
    {   // a point the pointer rests at is remembered, and a place above it is held above it
        const int before = items().count(QStringLiteral("vertical_points"));
        failure.clear();
        sketcher->set_tool(T::Line);
        viewer->sketch_moved(-600, 700);
        settle();
        QEventLoop rest;
        QTimer::singleShot(800, &rest, &QEventLoop::quit);
        rest.exec();
        run.check(sketcher->tracked_count() == 1, QStringLiteral("track: the point is not remembered"));
        click(-750, 900);
        click(-599, 1000);
        sketcher->set_tool(T::Select);
        run.check(failure.isEmpty() && items().count(QStringLiteral("vertical_points")) == before + 1,
                  QStringLiteral("track: the end is not held above the point %1").arg(failure));
    }
    {   // a line drawn almost level keeps its start on the axis
        const int before = items().count(QStringLiteral("coincident"));
        sketcher->set_tool(T::Line);
        click(1, -600);
        click(-150, -598);
        sketcher->set_tool(T::Select);
        run.check(items().count(QStringLiteral("coincident")) == before + 1,
                  QStringLiteral("snap: the start of an almost level line is not held on the axis"));
    }
    {   // the preview of a Translate stays when the view moves and when the count changes
        sketcher->set_tool(T::Line);
        click(3800, 900);
        click(3900, 900);
        sketcher->escape();
        sketcher->set_tool(T::Select);
        click(3820, 900);   // beside the middle, where the H sign stands
        sketcher->translate_selection();
        settle();
        const int shown = sketcher->preview_size();
        emit viewer->sketch_view_changed();
        settle();
        run.check(shown > 0 && sketcher->preview_size() == shown,
                  QStringLiteral("translate: the preview of %1 curves became %2 after the view moved").arg(shown).arg(sketcher->preview_size()));
        for (QDialog *dialog : viewer->findChildren<QDialog *>()) {
            if (dialog->isVisible()) {
                for (QSpinBox *count : dialog->findChildren<QSpinBox *>()) {
                    if (count->isEnabled()) {
                        count->setValue(count->value() + 2);
                        break;
                    }
                }
            }
        }
        emit viewer->sketch_view_changed();
        viewer->sketch_moved(3700, 700);
        settle();
        run.check(sketcher->preview_size() >= shown,
                  QStringLiteral("translate: the preview is gone after the count changed, %1 curves").arg(sketcher->preview_size()));
        sketcher->escape();
        sketcher->set_tool(T::Select);
        run.check(sketcher->preview_size() == 0, QStringLiteral("translate: the preview stays after the command ended"));
    }
    {   // two fixed splines stay as they are when the curve that connects them is dragged
        sketcher->set_tool(T::Spline);
        click(5000, 900); click(5040, 950); click(5100, 900);
        sketcher->escape();
        sketcher->set_tool(T::Spline);
        click(5200, 900); click(5260, 950); click(5300, 900);
        sketcher->escape();
        sketcher->set_tool(T::Select);
        QStringList ids;
        // The fixed splines' control points and whether both are fully constrained.
        const auto shapes = [&](bool *full) {
            const QString text = items();
            const QJsonArray entities = QJsonDocument::fromJson(text.left(text.indexOf(QStringLiteral("]\n[")) + 1).toUtf8()).array();
            std::vector<double> numbers;
            for (const QJsonValue &value : entities) {
                const QJsonObject entity = value.toObject();
                const QJsonArray control = entity.value(QStringLiteral("geometry")).toObject().value(QStringLiteral("control")).toArray();
                if (entity.value(QStringLiteral("type")).toString() != QLatin1String("fitted_spline") || control.isEmpty()
                    || control.first().toArray().first().toDouble() < 4900) {
                    continue;
                }
                const QString id = entity.value(QStringLiteral("id")).toString();
                if (!ids.contains(id)) {
                    ids << id;
                }
                if (full != nullptr) {
                    *full = *full && entity.value(QStringLiteral("fully_constrained")).toBool();
                }
                for (const QJsonValue &point : control) {
                    numbers.push_back(point.toArray().at(0).toDouble());
                    numbers.push_back(point.toArray().at(1).toDouble());
                }
            }
            return numbers;
        };
        shapes(nullptr);
        sketcher->select_items(ids);
        sketcher->apply_constraint(QStringLiteral("fix"));
        const std::vector<double> before = shapes(nullptr);
        failure.clear();
        sketcher->set_tool(T::Connect);
        click(5098, 901);
        click(5202, 901);
        for (const auto *buttons : viewer->findChildren<QDialogButtonBox *>()) {
            if (buttons->isVisible()) {
                buttons->button(QDialogButtonBox::Ok)->click();
                break;
            }
        }
        settle();
        sketcher->set_tool(T::Select);
        emit viewer->sketch_drag_begin(5150, 880.3);   // the middle of the connecting curve
        emit viewer->sketch_drag_to(5150, 840);
        emit viewer->sketch_drag_end(5150, 840);
        settle();
        bool full = true;
        const std::vector<double> after = shapes(&full);
        double moved = before.size() == after.size() && !before.empty() ? 0.0 : 1e9;
        for (std::size_t i = 0; moved < 1e9 && i < before.size(); ++i) {
            moved = std::max(moved, std::abs(before[i] - after[i]));
        }
        run.check(failure.isEmpty() && full && moved < 1e-6,
                  QStringLiteral("connect: the fixed splines moved by %1, fully constrained %2 %3").arg(moved).arg(full).arg(failure));
        // The drag took the rest of the sketch with it: back by the same way, for the checks below.
        emit viewer->sketch_drag_begin(5150, 861.6);
        emit viewer->sketch_drag_to(5150, 901.9);
        emit viewer->sketch_drag_end(5150, 901.9);
        settle();
    }
    {   // a connecting curve between the ends of two lines
        const auto splines = [&] { return items().count(QStringLiteral("spline\"")); };
        sketcher->set_tool(T::Line);
        click(3400, 900);
        click(3500, 900);
        sketcher->escape();
        sketcher->set_tool(T::Line);
        click(3560, 960);
        click(3660, 960);
        sketcher->escape();
        const int before = splines();
        failure.clear();
        sketcher->set_tool(T::Connect);
        click(3498, 900);
        click(3562, 960);
        QDialogButtonBox *buttons = nullptr;
        for (QDialog *dialog : viewer->findChildren<QDialog *>()) {
            if (dialog->isVisible()) {
                buttons = dialog->findChild<QDialogButtonBox *>();
            }
        }
        run.check(buttons != nullptr && buttons->button(QDialogButtonBox::Ok)->isEnabled(), QStringLiteral("connect: the window is not ready"));
        if (buttons != nullptr) {
            buttons->button(QDialogButtonBox::Ok)->click();
            settle();
        }
        sketcher->set_tool(T::Select);
        run.check(failure.isEmpty() && splines() == before + 1,
                  QStringLiteral("connect: %1 splines became %2 %3").arg(before).arg(splines()).arg(failure));
    }
    {   // Break splits a line where another crosses it, not where it is clicked
        const auto lines = [&] { return items().count(QStringLiteral("\"line\"")); };
        sketcher->set_tool(T::Line);
        click(3000, 900);
        click(3200, 910);
        sketcher->escape();
        sketcher->set_tool(T::Line);
        click(3100, 850);
        click(3110, 960);
        sketcher->escape();
        const int before = lines();
        failure.clear();
        sketcher->set_tool(T::Break);
        click(3040, 902);
        sketcher->set_tool(T::Select);
        run.check(failure.isEmpty() && lines() == before + 1,
                  QStringLiteral("break: %1 lines became %2 %3").arg(before).arg(lines()).arg(failure));
    }
    {   // the axis of a mirror lights up before it is clicked
        sketcher->set_tool(T::Mirror);
        viewer->sketch_moved(30 * viewer->sketch_scale(), 0);
        settle();
        run.check(sketcher->hovering(), QStringLiteral("mirror: the H axis does not light up"));
        sketcher->set_tool(T::Select);
    }
    {   // the line under the pointer lights up, and the first picked stays lit, as with Fillet
        sketcher->set_tool(T::Chamfer);
        viewer->sketch_moved(430, 400);
        settle();
        run.check(sketcher->hovering(), QStringLiteral("chamfer: the line under the pointer is not lit"));
        click(430, 400);
        run.check(sketcher->lit_count() == 1, QStringLiteral("chamfer: the first line does not stay lit"));
        sketcher->escape();
        sketcher->set_tool(T::Select);
    }
    use("chamfer", T::Chamfer, {{430, 400}, {460, 420}}, 5);
    use("another rectangle", T::Rectangle, {{600, 400}, {660, 440}}, 0);
    use("circle tangent to two lines", T::CircleTan2, {{630, 400}, {600, 420}}, 8);
    use("a short line", T::Line, {{800, 400}, {820, 400}}, 0);
    use("a line across", T::Line, {{850, 380}, {850, 420}}, 0);
    use("extend", T::Extend, {{818, 400}}, 0);
    use("first to meet", T::Line, {{1000, 400}, {1020, 400}}, 0);
    use("second to meet", T::Line, {{1040, 420}, {1040, 440}}, 0);
    use("extend to meet", T::ExtendMeet, {{1015, 400}, {1040, 425}}, 0);
    use("a line to split", T::Line, {{1400, 400}, {1440, 400}}, 0);
    use("split at a point", T::SplitPoint, {{1420, 400}}, 0);
    use("a region", T::Rectangle, {{1600, 400}, {1660, 440}}, 0);
    use("a line through it", T::Line, {{1630, 400}, {1630, 440}}, 0);
    {
        const QString before = items();
        failure.clear();
        sketcher->set_tool(T::SplineControl);
        for (const QPointF &p : {QPointF(1800, 400), QPointF(1820, 440), QPointF(1840, 380), QPointF(1860, 420)}) {
            click(p.x(), p.y());
        }
        sketcher->finish_drawing();
        settle();
        run.check(failure.isEmpty() && items() != before, QStringLiteral("tools: control point spline %1").arg(failure));
    }
    const auto edited = [&](const char *what, const std::function<void()> &action) {
        const QString before = items();
        failure.clear();
        action();
        settle();
        run.check(failure.isEmpty() && items() != before, QStringLiteral("tools: %1 changed nothing %2").arg(QLatin1String(what), failure));
    };
    edited("equation curve", [&] {
        sketcher->add_equation_curve(QStringLiteral("2000 mm + t * 10 mm"), QStringLiteral("400 mm + sin(t * 1 rad) * 10 mm"), 0, 6.283);
    });
    edited("open ends for close", [&] { sketcher->tidy(QStringLiteral("close_line")); });
    typed = 2;
    use("first of a gap", T::Line, {{2200, 400}, {2220, 400}}, 0);
    use("second of a gap", T::Line, {{2232, 400}, {2232, 430}}, 0);
    edited("join open ends", [&] {
        typed = 13;
        sketcher->tidy(QStringLiteral("join_ends"));
    });
    use("a line", T::Line, {{2400, 400}, {2440, 400}}, 0);
    use("its twin", T::Line, {{2440, 400}, {2400, 400}}, 0);
    edited("remove duplicates", [&] { sketcher->tidy(QStringLiteral("duplicates")); });
    {   // an offset of an ellipse is a spline of many computed points, none of them marked
        use("an ellipse to offset", T::Ellipse, {{3000, 600}, {3040, 600}, {3000, 620}}, 0);
        sketcher->set_tool(T::Select);
        click(3000 + 40 * 0.7071, 600 + 20 * 0.7071);
        const int marks = sketcher->point_marks();
        const QString before = items();
        sketcher->set_tool(T::Offset);
        settle();
        for (const auto *buttons : viewer->findChildren<QDialogButtonBox *>()) {
            if (buttons->isVisible()) {   // not of a window closed before
                buttons->button(QDialogButtonBox::Ok)->click();
                break;
            }
        }
        settle();
        run.check(items() != before, QStringLiteral("offset: nothing made %1").arg(failure));
        run.check(sketcher->point_marks() <= marks + 2,
                  QStringLiteral("offset: %1 marks of computed points").arg(sketcher->point_marks() - marks));
    }
    failure.clear();
    run.check(sketcher->add_text(1200, 400, QStringLiteral("AB"), 10), QStringLiteral("tools: text: %1").arg(failure));
    run.check(sketcher->text_pieces() > 0, QStringLiteral("tools: the text is not drawn"));
    {   // the tree lists the text in the sketch's geometry
        bool listed = false;
        if (auto *model = part->findChild<QStandardItemModel *>()) {
            const std::function<void(const QStandardItem *)> look = [&](const QStandardItem *item) {
                listed = listed || item->text() == QLatin1String("Text.1 (AB)");
                for (int i = 0; i < item->rowCount(); ++i) {
                    look(item->child(i));
                }
            };
            look(model->invisibleRootItem());
        }
        run.check(listed, QStringLiteral("tools: the text is not in the tree"));
    }
    {   // a text is picked with Select and dragged
        sketcher->set_tool(T::Select);
        click(1205, 404);
        run.check(!sketcher->selected_text().isEmpty(), QStringLiteral("tools: the text cannot be picked"));
        const QString before = items();
        failure.clear();
        viewer->sketch_drag_begin(1205, 404);
        viewer->sketch_drag_to(1225, 424);
        viewer->sketch_drag_end(1225, 424);
        settle();
        click(1205, 404);
        const bool left = sketcher->selected_text().isEmpty();
        click(1225, 424);
        run.check(failure.isEmpty() && left && !sketcher->selected_text().isEmpty(), QStringLiteral("tools: the text did not move %1").arg(failure));
    }
    const QString drawing = folder.filePath(QStringLiteral("line.svg"));
    QFile svg(drawing);
    if (svg.open(QIODevice::WriteOnly)) {
        svg.write("<svg xmlns='http://www.w3.org/2000/svg' width='30mm' height='20mm' viewBox='0 0 30 20'><rect x='0' y='0' width='30' height='20'/></svg>");
        svg.close();
        const QString before = items();
        failure.clear();
        sketcher->import_drawing(drawing);
        settle();
        run.check(failure.isEmpty() && items() != before, QStringLiteral("tools: svg: %1").arg(failure));
    }
    failure.clear();
    sketcher->auto_constrain();
    settle();
    run.check(failure.isEmpty(), QStringLiteral("tools: constrain automatically: %1").arg(failure));
    QObject::disconnect(failed);
    items();   // saved, so that closing asks nothing
    part->close();
    settle();
}

// Two circles apart, extruded once: one body and one feature, as one Pad of a text is.
void one_body_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *create = action_of(window, QStringLiteral("file.new"));
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || create == nullptr || save == nullptr || !folder.isValid()) {
        return;
    }
    create->trigger();
    settle();
    QMdiSubWindow *part = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().last();
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    auto *sketcher = part->findChild<NgSketcher *>();
    auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
    if (viewer == nullptr || !sketcher->active()) {
        run.check(false, QStringLiteral("one body: no sketch"));
        return;
    }
    sketcher->set_tool(NgSketcher::Tool::Circle2);
    for (const QPointF &at : {QPointF(0, 0), QPointF(20, 0), QPointF(60, 0), QPointF(80, 0)}) {
        viewer->sketch_moved(at.x(), at.y());
        viewer->sketch_clicked(at.x(), at.y());
        settle();
    }
    if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
        leave->trigger();
        settle();
    }
    QAction *extrude = action_of(window, QStringLiteral("solid.extrude"));
    if (extrude != nullptr) {
        extrude->trigger();
        settle();
    }
    if (auto *ok = window->findChild<QPushButton *>(QStringLiteral("extrude_ok"))) {
        ok->click();
        settle();
    }
    const QString path = folder.filePath(QStringLiteral("two.mlpart"));
    qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());
    save->trigger();
    settle();
    qunsetenv("MODELETA_DEBUG_SAVE_AS");
    const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
    const QJsonObject properties = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})"))).object();
    const qsizetype bodies = properties.value(QStringLiteral("bodies")).toArray().size();
    run.check(bodies == 1, QStringLiteral("one body: %1 bodies from one Pad of two circles").arg(bodies));
    // A further sketch standing apart is padded into the same body.
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    sketcher->set_tool(NgSketcher::Tool::Circle2);
    for (const QPointF &at : {QPointF(140, 0), QPointF(160, 0)}) {
        viewer->sketch_moved(at.x(), at.y());
        viewer->sketch_clicked(at.x(), at.y());
        settle();
    }
    if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
        leave->trigger();
        settle();
    }
    if (extrude != nullptr) {
        extrude->trigger();
        settle();
    }
    if (auto *ok = window->findChild<QPushButton *>(QStringLiteral("extrude_ok"))) {
        ok->click();
        settle();
    }
    save->trigger();
    settle();
    {
        const std::unique_ptr<NgDocument> saved = NgDocument::open(path.toStdString());
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(saved->query(R"({"query":"properties"})")))
                                    .object().value(QStringLiteral("bodies")).toArray();
        const double volume = rows.isEmpty() ? 0.0 : rows.first().toObject().value(QStringLiteral("volume")).toDouble();
        // Three circles of 20 mm, 20 mm high: 3 * pi * 100 * 20.
        run.check(rows.size() == 1 && std::abs(volume - 18849.6) < 1.0,
                  QStringLiteral("one body: %1 bodies, volume %2 after a second Pad apart").arg(rows.size()).arg(volume, 0, 'f', 1));
    }
    part->close();
    settle();
}

// Revolve and Revolved Cut in the panel on the right: preview, commit, Undo.
void revolve_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *create = action_of(window, QStringLiteral("file.new"));
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || create == nullptr || save == nullptr || undo == nullptr || !folder.isValid()) {
        return;
    }
    create->trigger();
    settle();
    QMdiSubWindow *part = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().last();
    QString path = folder.filePath(QStringLiteral("turned.mlpart"));
    NgSketcher *sketcher = nullptr;
    const auto rectangle = [&](const QPointF &from, const QPointF &to) {
        shell->sketch_on(QStringLiteral("xy"));
        settle();
        sketcher = part->findChild<NgSketcher *>();
        auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
        if (viewer == nullptr || !sketcher->active()) {
            return false;
        }
        sketcher->set_tool(NgSketcher::Tool::RectCentered);
        for (const QPointF &at : {from, to}) {
            viewer->sketch_moved(at.x(), at.y());
            viewer->sketch_clicked(at.x(), at.y());
            settle();
        }
        if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
            leave->trigger();
            settle();
        }
        return true;
    };
    const auto saved = [&](const char *what, double expected) {
        qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());
        save->trigger();
        settle();
        qunsetenv("MODELETA_DEBUG_SAVE_AS");
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        double volume = 0;
        const QJsonObject properties = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})"))).object();
        for (const QJsonValue &body : properties.value(QStringLiteral("bodies")).toArray()) {
            volume += body.toObject().value(QStringLiteral("volume")).toDouble();
        }
        run.check(std::abs(volume - expected) < 2.0, QStringLiteral("revolve: %1: volume %2, not %3")
                                                         .arg(QLatin1String(what)).arg(volume, 0, 'f', 1).arg(expected, 0, 'f', 1));
    };
    const auto start = [&](const char *id) {
        QAction *action = action_of(window, QString::fromLatin1(id));
        run.check(action != nullptr && action->isEnabled() && action->isVisible(), QStringLiteral("revolve: %1 is not offered").arg(QLatin1String(id)));
        if (action != nullptr) {
            action->trigger();
            settle();
        }
        auto *axis = window->findChild<QComboBox *>(QStringLiteral("revolve_axis"));
        run.check(axis != nullptr, QStringLiteral("revolve: no panel after %1").arg(QLatin1String(id)));
        if (axis != nullptr) {
            axis->setCurrentIndex(axis->findData(QVariant::fromValue(QJsonValue(QStringLiteral("y")))));
            settle();
        }
    };
    const auto ok = [&] {
        if (auto *button = window->findChild<QPushButton *>(QStringLiteral("revolve_ok"))) {
            button->click();
            settle();
        }
    };
    // 10..20 from the Y axis, 30 high.
    if (!rectangle(QPointF(15, 20), QPointF(20, 35))) {
        run.check(false, QStringLiteral("revolve: no sketch"));
        return;
    }
    start("solid.revolve");
    ok();
    saved("a full ring", 28274.3);
    undo->trigger();
    settle();
    saved("one Undo takes the whole ring back", 0.0);
    start("solid.revolve");
    if (auto *angle = window->findChild<QDoubleSpinBox *>(QStringLiteral("revolve_angle1"))) {
        angle->setValue(180.0);
        settle();
    }
    saved("the preview leaves nothing in the part", 0.0);
    ok();
    saved("half a ring", 14137.2);
    // A groove 10..15 from the axis, 10 high, half way round.
    if (!rectangle(QPointF(12.5, 20), QPointF(15, 25))) {
        return;
    }
    start("solid.revolve_cut");
    if (auto *button = window->findChild<QPushButton *>(QStringLiteral("revolve_cancel"))) {
        button->click();
        settle();
    }
    saved("Cancel cuts nothing", 14137.2);
    start("solid.revolve_cut");
    ok();
    saved("the groove through half a ring", 12173.7);
    // The Axis drawn from the origin upwards holds itself there, upright, without being told.
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    sketcher = part->findChild<NgSketcher *>();
    if (auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr; viewer != nullptr && sketcher->active()) {
        sketcher->set_tool(NgSketcher::Tool::Axis);
        for (const QPointF &at : {QPointF(0, 0), QPointF(0.05, 40)}) {
            viewer->sketch_moved(at.x(), at.y());
            viewer->sketch_clicked(at.x(), at.y());
            settle();
        }
        if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
            leave->trigger();
            settle();
        }
        qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());
        save->trigger();
        settle();
        qunsetenv("MODELETA_DEBUG_SAVE_AS");
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        QString uid;
        const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"timeline"})"))).object();
        for (const QJsonValue &feature : timeline.value(QStringLiteral("features")).toArray()) {
            if (feature.toObject().value(QStringLiteral("type")).toString() == QLatin1String("sketch")) {
                uid = feature.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        const QByteArray sketch = QByteArray::fromStdString(document->query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(uid).toStdString()));
        // The origin holds its start and the upright axis its end: only its length is left free.
        const int free = QJsonDocument::fromJson(sketch).object().value(QStringLiteral("dof")).toInt(-1);
        run.check(free == 1, QStringLiteral("axis: drawn from the origin upwards %1 freedoms are left, not 1").arg(free));
    }
    // Two upright bars: the geometry left of the solid.
    {
        auto *geometry = window->findChild<QToolBar *>(QStringLiteral("GeometryBar"));
        auto *solid = window->findChild<QToolBar *>(QStringLiteral("PartDesignBar"));
        window->resize(1400, 900);
        settle();
        window->grab();   // lays the bars out without a screen
        settle();
        run.check(geometry != nullptr && solid != nullptr && !geometry->isHidden() && !solid->isHidden()
                      && geometry->width() > 0 && geometry->x() < solid->x(),
                  QStringLiteral("bars: geometry %1 at %2 width %3, solid %4 at %5")
                      .arg(geometry != nullptr && geometry->isVisible()).arg(geometry != nullptr ? geometry->x() : -1).arg(geometry != nullptr ? geometry->width() : -1)
                      .arg(solid != nullptr && solid->isVisible()).arg(solid != nullptr ? solid->x() : -1));
    }
    // A plane off the XY plane: its form stands in the panel on the right, and OK makes it.
    QAction *plane = action_of(window, QStringLiteral("solid.plane"));
    run.check(plane != nullptr && plane->isEnabled() && plane->isVisible(), QStringLiteral("plane: the command is not offered"));
    if (plane != nullptr) {
        plane->trigger();
        settle();
        auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
        auto *form = dock != nullptr ? qobject_cast<QDialog *>(dock->widget()) : nullptr;
        run.check(form != nullptr && !dock->isHidden() && !form->isWindow(), QStringLiteral("plane: no form in the panel on the right"));
        if (form != nullptr) {
            form->reject();
            settle();
            run.check(dock->isHidden(), QStringLiteral("plane: the panel stays after Cancel"));
        }
    }
    qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());
    save->trigger();   // a changed part would ask before it closes
    settle();
    qunsetenv("MODELETA_DEBUG_SAVE_AS");
    part->close();
    settle();
    // Thin: walls of 1 mm along one open line 10 from the axis, 30 high.
    create->trigger();
    settle();
    part = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().last();
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    sketcher = part->findChild<NgSketcher *>();
    if (auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr; viewer != nullptr && sketcher->active()) {
        sketcher->set_tool(NgSketcher::Tool::Line);
        for (const QPointF &at : {QPointF(10, 10), QPointF(10, 40)}) {
            viewer->sketch_moved(at.x(), at.y());
            viewer->sketch_clicked(at.x(), at.y());
            settle();
        }
        // A double click ends the chain: the next click starts another line, it does not go on.
        viewer->sketch_double_clicked(10, 40);
        settle();
        run.check(!sketcher->chain_in_flight(), QStringLiteral("line: a double click does not end the chain"));
        sketcher->set_tool(NgSketcher::Tool::Select);
        if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
            leave->trigger();
            settle();
        }
        const QString thin_path = folder.filePath(QStringLiteral("thin.mlpart"));
        const QString ring_path = std::exchange(path, thin_path);
        start("solid.revolve");
        auto *thin = window->findChild<QGroupBox *>(QStringLiteral("revolve_thin"));
        run.check(thin != nullptr && !thin->isChecked(), QStringLiteral("revolve: a new one starts thin, or has no thin walls"));
        if (thin != nullptr) {
            thin->setChecked(true);
            settle();
            saved("the preview of walls leaves nothing", 0.0);
            ok();
            saved("walls along an open line", 1979.2);
        }
        path = ring_path;
        part->close();
        settle();
    }
    // A closed profile as walls: the middle of the wall on the profile.
    create->trigger();
    settle();
    part = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().last();
    if (rectangle(QPointF(15, 20), QPointF(20, 35))) {
        const QString ring_path = std::exchange(path, folder.filePath(QStringLiteral("walls.mlpart")));
        start("solid.revolve");
        auto *thin = window->findChild<QGroupBox *>(QStringLiteral("revolve_thin"));
        auto *neutral = thin != nullptr ? thin->findChildren<QCheckBox *>().value(0) : nullptr;
        if (thin != nullptr && neutral != nullptr) {
            thin->setChecked(true);
            neutral->setChecked(true);
            settle();
            ok();
            saved("walls along a closed profile", 7539.8);
        }
        path = ring_path;
        part->close();
        settle();
    }
}

// Options > Commands: a whole icon set at once.
void icon_set_tests(QMainWindow *window, Run &run) {
    NgOptionsDialog dialog(window);
    auto *sets = dialog.findChild<QComboBox *>(QStringLiteral("icon_set"));
    auto *assign = dialog.findChild<QPushButton *>(QStringLiteral("icon_set_apply"));
    auto *told = dialog.findChild<QLabel *>(QStringLiteral("icon_set_told"));
    run.check(sets != nullptr && assign != nullptr && told != nullptr, QStringLiteral("icon set: no choice on the Commands page"));
    if (sets == nullptr || assign == nullptr || told == nullptr) {
        return;
    }
    for (const char *source : {"mitcad", "solidcraft", ""}) {
        sets->setCurrentIndex(sets->findData(QString::fromLatin1(source)));
        assign->click();
        const int done = told->text().section(QLatin1Char(' '), 0, 0).toInt();
        run.check(done > (*source == '\0' || *source == 'm' ? 20 : 0), QStringLiteral("icon set '%1': %2").arg(QLatin1String(source), told->text()));
    }
}

// Edge Fillet and Chamfer on the right: a plate 80 x 50 x 20, the whole top face.
void dress_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *create = action_of(window, QStringLiteral("file.new"));
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    QAction *fillet = action_of(window, QStringLiteral("solid.fillet"));
    QAction *chamfer = action_of(window, QStringLiteral("solid.chamfer"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || create == nullptr || save == nullptr || undo == nullptr || fillet == nullptr || chamfer == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("dress: no window to work in"));
        return;
    }
    create->trigger();
    settle();
    QMdiSubWindow *part = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().last();
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    auto *sketcher = part->findChild<NgSketcher *>();
    auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
    if (viewer == nullptr || !sketcher->active()) {
        run.check(false, QStringLiteral("dress: no sketch"));
        return;
    }
    sketcher->set_tool(NgSketcher::Tool::RectCentered);
    for (const QPointF &at : {QPointF(0, 0), QPointF(40, 25)}) {
        viewer->sketch_moved(at.x(), at.y());
        viewer->sketch_clicked(at.x(), at.y());
        settle();
    }
    sketcher->set_tool(NgSketcher::Tool::Select);
    if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
        leave->trigger();
        settle();
    }
    const auto press = [window](const char *name) {
        if (auto *button = window->findChild<QPushButton *>(QString::fromLatin1(name))) {
            button->click();
        }
        settle();
    };
    if (QAction *extrude = action_of(window, QStringLiteral("solid.extrude"))) {
        extrude->trigger();
        settle();
        if (auto *length = window->findChild<QDoubleSpinBox *>(QStringLiteral("extrude_length"))) {
            length->setValue(20);
            settle();
        }
        press("extrude_ok");
    }
    const QString path = folder.filePath(QStringLiteral("dressed.mlpart"));
    qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());
    save->trigger();
    settle();
    qunsetenv("MODELETA_DEBUG_SAVE_AS");

    QString body, face, made;
    int features = 0;
    double volume = 0;
    const auto read = [&]() {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const auto ask = [&document](const QString &json) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(json.toStdString())));
        };
        const QJsonArray rows = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray();
        features = static_cast<int>(rows.size());
        made = rows.isEmpty() ? QString() : rows.last().toObject().value(QStringLiteral("uid")).toString();
        volume = 0;
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"properties"})")).object().value(QStringLiteral("bodies")).toArray()) {
            volume += row.toObject().value(QStringLiteral("volume")).toDouble();
            body = row.toObject().value(QStringLiteral("uid")).toString();
        }
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(body)).array()) {
            const QString name = row.toObject().value(QStringLiteral("names")).toArray().first().toString();
            if (name.section(QLatin1Char(':'), 1).startsWith(QLatin1String("end("))) {
                face = name;
            }
        }
    };
    const auto expect = [&](const char *what, double wanted) {
        read();
        run.check(std::abs(volume - wanted) < 0.5, QStringLiteral("dress: %1: volume %2, not %3").arg(QLatin1String(what)).arg(volume, 0, 'f', 2).arg(wanted, 0, 'f', 2));
    };
    const auto box = [window](const char *name) { return window->findChild<QDoubleSpinBox *>(QString::fromLatin1(name)); };
    const auto note = [window] {
        const auto *label = window->findChild<QLabel *>(QStringLiteral("dress_note"));
        return label != nullptr ? label->text() : QString();
    };

    expect("the plate", 80000.0);
    if (face.isEmpty()) {
        run.check(false, QStringLiteral("dress: the top face was not found"));
        return;
    }
    const int plain = features;

    // The commands are there for the person: their buttons and their menu entries.
    run.check(fillet->isVisible() && fillet->isEnabled() && chamfer->isVisible() && chamfer->isEnabled(), QStringLiteral("dress: the buttons are not offered"));
    int offered = 0;
    for (QMenu *menu : window->findChildren<QMenu *>()) {
        for (QAction *entry : menu->actions()) {
            const QString name = entry->text();
            if (entry->isEnabled() && entry->isVisible() && (name.startsWith(QLatin1String("Edge Fillet...")) || name.startsWith(QLatin1String("Chamfer...")))) {
                ++offered;
            }
        }
    }
    run.check(offered >= 2, QStringLiteral("dress: %1 entries in the menu").arg(offered));

    // Cancel leaves nothing.
    chamfer->trigger();
    settle();
    shell->dress_pick(body, face, false);
    settle();
    press("dress_cancel");
    expect("cancel", 80000.0);
    run.check(features == plain, QStringLiteral("dress: Cancel left a feature"));

    // A 2 mm chamfer at 45 degrees; typed again it stays one feature and one Undo step.
    chamfer->trigger();
    settle();
    shell->dress_pick(body, face, false);
    if (auto *length = box("dress_length1")) {
        length->setValue(3);
        settle();
        length->setValue(2);
        settle();
    }
    press("dress_ok");
    expect("a chamfer", 80000.0 - 509.33);
    run.check(features == plain + 1, QStringLiteral("dress: the chamfer is %1 features").arg(features - plain));
    const QString chamfered = made;
    undo->trigger();
    settle();
    expect("one Undo", 80000.0);
    if (QAction *redo = action_of(window, QStringLiteral("edit.redo"))) {
        redo->trigger();
        settle();
    }
    expect("Redo", 80000.0 - 509.33);

    // Opened again: the values are there; two lengths, then Cancel puts the old one back.
    shell->dress_edit(chamfered);
    settle();
    run.check(box("dress_length1") != nullptr && std::abs(box("dress_length1")->value() - 2) < 1e-9, QStringLiteral("dress: the length is not kept"));
    if (auto *length = box("dress_length1")) {
        length->setValue(5);
        settle();
    }
    press("dress_cancel");
    expect("cancelled edit", 80000.0 - 509.33);
    undo->trigger();
    settle();

    // A fillet of 2 mm; a radius that cannot be keeps the panel open with the reason.
    fillet->trigger();
    settle();
    shell->dress_pick(body, face, false);
    if (auto *radius = box("dress_radius")) {
        radius->setValue(40);
        settle();
        run.check(!note().isEmpty(), QStringLiteral("dress: a radius too big says nothing"));
        press("dress_ok");
        run.check(box("dress_radius") != nullptr && box("dress_radius")->isVisibleTo(window), QStringLiteral("dress: OK closed a failed fillet"));
        radius->setValue(2);
        settle();
    }
    press("dress_ok");
    expect("a fillet", 80000.0 - 220.1);
    const QString filleted = made;
    shell->dress_edit(filleted);
    settle();
    if (auto *radius = box("dress_radius")) {
        radius->setValue(3);
        settle();
        radius->setValue(2);
        settle();
    }
    press("dress_ok");
    expect("a radius changed and changed back", 80000.0 - 220.1);
    part->close();
    settle();
}

// Mirror and the rectangular pattern on a plate 80 x 50 x 20: their form on the right, Cancel, one Undo step, Undo and Save
// while the preview stands.
void pattern_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *create = action_of(window, QStringLiteral("file.new"));
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    QAction *mirror = action_of(window, QStringLiteral("pattern.mirror"));
    QAction *repeat = action_of(window, QStringLiteral("pattern.repeat"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || create == nullptr || save == nullptr || undo == nullptr || mirror == nullptr || repeat == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("pattern: the commands are not there"));
        return;
    }
    create->trigger();
    settle();
    QMdiSubWindow *part = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().last();
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    auto *sketcher = part->findChild<NgSketcher *>();
    auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
    if (viewer == nullptr || !sketcher->active()) {
        run.check(false, QStringLiteral("pattern: no sketch"));
        return;
    }
    sketcher->set_tool(NgSketcher::Tool::RectCentered);
    for (const QPointF &at : {QPointF(0, 0), QPointF(40, 25)}) {
        viewer->sketch_moved(at.x(), at.y());
        viewer->sketch_clicked(at.x(), at.y());
        settle();
    }
    sketcher->set_tool(NgSketcher::Tool::Select);
    if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
        leave->trigger();
        settle();
    }
    if (QAction *extrude = action_of(window, QStringLiteral("solid.extrude"))) {
        extrude->trigger();
        settle();
        if (auto *length = window->findChild<QDoubleSpinBox *>(QStringLiteral("extrude_length"))) {
            length->setValue(20);
            settle();
        }
        if (auto *button = window->findChild<QPushButton *>(QStringLiteral("extrude_ok"))) {
            button->click();
            settle();
        }
    }
    const QString path = folder.filePath(QStringLiteral("repeated.mlpart"));
    qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());
    save->trigger();
    settle();
    qunsetenv("MODELETA_DEBUG_SAVE_AS");

    QString body, face;
    int features = 0;
    double volume = 0;
    const auto read = [&]() {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const auto ask = [&document](const QString &json) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(json.toStdString())));
        };
        features = static_cast<int>(ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().size());
        volume = 0;
        body.clear();
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"properties"})")).object().value(QStringLiteral("bodies")).toArray()) {
            volume += row.toObject().value(QStringLiteral("volume")).toDouble();
            body = row.toObject().value(QStringLiteral("uid")).toString();
        }
        for (const QJsonValue &row : body.isEmpty() ? QJsonArray() : ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(body)).array()) {
            const QString name = row.toObject().value(QStringLiteral("names")).toArray().first().toString();
            if (face.isEmpty() && name.section(QLatin1Char(':'), 1).startsWith(QLatin1String("end("))) {
                face = name;
            }
        }
    };
    const auto expect = [&](const char *what, double wanted) {
        read();
        run.check(std::abs(volume - wanted) < 0.5, QStringLiteral("pattern: %1: volume %2, not %3").arg(QLatin1String(what)).arg(volume, 0, 'f', 2).arg(wanted, 0, 'f', 2));
    };
    expect("the plate", 80000.0);
    if (face.isEmpty()) {
        run.check(false, QStringLiteral("pattern: the top face was not found"));
        return;
    }
    const int plain = features;
    run.check(mirror->isVisible() && mirror->isEnabled() && repeat->isVisible() && repeat->isEnabled(), QStringLiteral("pattern: the buttons are not offered"));
    QStringList entries;
    for (QMenu *menu : window->findChildren<QMenu *>()) {
        for (QAction *entry : menu->actions()) {
            const QString name = entry->text();
            if (entry->isEnabled() && entry->isVisible()
                && (name == QLatin1String("Mirror...") || name == QLatin1String("Rectangular Pattern...") || name == QLatin1String("Circular Pattern..."))
                && !entries.contains(name)) {
                entries << name;
            }
        }
    }
    const int offered = static_cast<int>(entries.size());
    run.check(offered == 3, QStringLiteral("pattern: %1 entries in the menu").arg(offered));

    const auto form = [window]() -> QDialog * {
        const auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
        auto *held = dock != nullptr && !dock->isHidden() ? qobject_cast<QDialog *>(dock->widget()) : nullptr;
        return held != nullptr && !held->isHidden() ? held : nullptr;
    };
    const auto press = [&form](const QString &text) {
        if (QDialog *dialog = form()) {
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (button->objectName() == text || button->text() == text) {
                    button->click();
                    break;
                }
            }
        }
        settle();
    };
    const auto pick_top = [&]() {
        NgViewer::PickedName pick;
        pick.body = body;
        pick.kind = QStringLiteral("face");
        pick.name = face;
        viewer->replay(pick);
        settle();
    };

    // Mirror about the top face: the current solid joined to its image.
    mirror->trigger();
    settle();
    run.check(form() != nullptr, QStringLiteral("pattern: Mirror has no form on the right"));
    pick_top();
    press(QStringLiteral("Preview"));
    if (QDialog *dialog = form()) {
        dialog->reject();
    }
    settle();
    expect("a cancelled mirror", 80000.0);
    mirror->trigger();
    settle();
    pick_top();
    press(QStringLiteral("Preview"));
    undo->trigger();
    settle();
    run.check(form() == nullptr, QStringLiteral("pattern: Undo left the form open"));
    expect("Undo with a preview", 80000.0);
    mirror->trigger();
    settle();
    pick_top();
    press(QStringLiteral("Preview"));
    expect("Save with a preview", 160000.0);
    run.check(form() == nullptr && features == plain + 1, QStringLiteral("pattern: Save did not finish the mirror (%1 features)").arg(features - plain));
    undo->trigger();
    settle();
    expect("one Undo of the mirror", 80000.0);

    // Three plates one above another.
    repeat->trigger();
    settle();
    if (QDialog *dialog = form()) {
        if (auto *reference = dialog->findChild<QLineEdit *>(QStringLiteral("reference0"))) {
            QMouseEvent down(QEvent::MouseButtonPress, QPointF(5, 5), reference->mapToGlobal(QPointF(5, 5)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(reference, &down);
        }
        pick_top();
        if (auto *count = dialog->findChild<QSpinBox *>(QStringLiteral("count0"))) {
            count->setValue(3);
        }
        if (auto *spacing = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("spacing0"))) {
            spacing->setValue(20);
        }
        settle();
    } else {
        run.check(false, QStringLiteral("pattern: the pattern has no form on the right"));
    }
    press(QStringLiteral("form_ok"));
    expect("a pattern of three", 240000.0);
    run.check(features == plain + 1, QStringLiteral("pattern: the pattern is %1 features").arg(features - plain));
    undo->trigger();
    settle();
    expect("one Undo of the pattern", 80000.0);
    part->close();
    settle();
}

void draft_shell_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *create = action_of(window, QStringLiteral("file.new"));
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    QAction *draft = action_of(window, QStringLiteral("solid.draft"));
    QAction *hollow = action_of(window, QStringLiteral("solid.shell"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || create == nullptr || save == nullptr || undo == nullptr || draft == nullptr || hollow == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("draft/shell: the commands are not there"));
        return;
    }
    create->trigger();
    settle();
    QMdiSubWindow *part = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().last();
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    auto *sketcher = part->findChild<NgSketcher *>();
    auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
    if (viewer == nullptr || !sketcher->active()) {
        run.check(false, QStringLiteral("draft/shell: no sketch"));
        return;
    }
    sketcher->set_tool(NgSketcher::Tool::RectCentered);
    for (const QPointF &at : {QPointF(0, 0), QPointF(40, 25)}) {
        viewer->sketch_moved(at.x(), at.y());
        viewer->sketch_clicked(at.x(), at.y());
        settle();
    }
    sketcher->set_tool(NgSketcher::Tool::Select);
    if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
        leave->trigger();
        settle();
    }
    if (QAction *extrude = action_of(window, QStringLiteral("solid.extrude"))) {
        extrude->trigger();
        settle();
        if (auto *length = window->findChild<QDoubleSpinBox *>(QStringLiteral("extrude_length"))) {
            length->setValue(20);
            settle();
        }
        if (auto *button = window->findChild<QPushButton *>(QStringLiteral("extrude_ok"))) {
            button->click();
            settle();
        }
    }
    const QString path = folder.filePath(QStringLiteral("hollowed.mlpart"));
    qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());
    save->trigger();
    settle();
    qunsetenv("MODELETA_DEBUG_SAVE_AS");

    QString body, face, bottom, side;
    int features = 0;
    double volume = 0;
    const auto read = [&]() {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const auto ask = [&document](const QString &json) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(json.toStdString())));
        };
        features = static_cast<int>(ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray().size());
        volume = 0;
        body.clear();
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"properties"})")).object().value(QStringLiteral("bodies")).toArray()) {
            volume += row.toObject().value(QStringLiteral("volume")).toDouble();
            body = row.toObject().value(QStringLiteral("uid")).toString();
        }
        for (const QJsonValue &row : body.isEmpty() ? QJsonArray() : ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(body)).array()) {
            const QString name = row.toObject().value(QStringLiteral("names")).toArray().first().toString();
            if (face.isEmpty() && name.section(QLatin1Char(':'), 1).startsWith(QLatin1String("end("))) {
                face = name;
            }
            if (bottom.isEmpty() && name.section(QLatin1Char(':'), 1).startsWith(QLatin1String("start("))) {
                bottom = name;
            }
            if (side.isEmpty() && name.section(QLatin1Char(':'), 1).startsWith(QLatin1String("side"))) {
                side = name;
            }
        }
    };
    const auto expect = [&](const char *what, double wanted) {
        read();
        run.check(std::abs(volume - wanted) < 0.5, QStringLiteral("draft/shell: %1: volume %2, not %3").arg(QLatin1String(what)).arg(volume, 0, 'f', 2).arg(wanted, 0, 'f', 2));
    };
    expect("the plate", 80000.0);
    if (face.isEmpty()) {
        run.check(false, QStringLiteral("draft/shell: the top face was not found"));
        return;
    }
    const int plain = features;
    run.check(!bottom.isEmpty() && !side.isEmpty(), QStringLiteral("draft/shell: the bottom or a side face was not found"));
    run.check(draft->isVisible() && draft->isEnabled() && hollow->isVisible() && hollow->isEnabled(), QStringLiteral("draft/shell: the buttons are not offered"));
    const auto form = [window]() -> QDialog * {
        const auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
        auto *held = dock != nullptr && !dock->isHidden() ? qobject_cast<QDialog *>(dock->widget()) : nullptr;
        return held != nullptr && !held->isHidden() ? held : nullptr;
    };
    const auto press = [&form](const QString &text) {
        if (QDialog *dialog = form()) {
            for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
                if (button->objectName() == text || button->text() == text) {
                    button->click();
                    break;
                }
            }
        }
        settle();
    };
    const auto pick = [&](const QString &name) {
        NgViewer::PickedName picked;
        picked.body = body;
        picked.kind = QStringLiteral("face");
        picked.name = name;
        viewer->replay(picked);
        settle();
    };

    // Shell: the top face away, walls 3 mm.
    const double shelled = 80000.0 - 74.0 * 44.0 * 17.0;
    hollow->trigger();
    settle();
    run.check(form() != nullptr, QStringLiteral("draft/shell: Shell has no form on the right"));
    pick(face);
    press(QStringLiteral("Preview"));
    undo->trigger();
    settle();
    run.check(form() == nullptr, QStringLiteral("draft/shell: Undo left the form open"));
    expect("shell, Undo with a preview", 80000.0);
    hollow->trigger();
    settle();
    pick(face);
    press(QStringLiteral("Preview"));
    expect("shell, Save with a preview", shelled);
    run.check(form() == nullptr && features == plain + 1, QStringLiteral("draft/shell: Save did not finish the shell"));
    undo->trigger();
    settle();
    expect("one Undo of the shell", 80000.0);

    // Draft: one side face by 5 degrees about the bottom face.
    draft->trigger();
    settle();
    run.check(form() != nullptr, QStringLiteral("draft/shell: Draft has no form on the right"));
    pick(side);
    if (QDialog *dialog = form()) {
        if (auto *neutral = dialog->findChild<QLineEdit *>(QStringLiteral("draft_neutral"))) {
            QMouseEvent down(QEvent::MouseButtonPress, QPointF(5, 5), neutral->mapToGlobal(QPointF(5, 5)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(neutral, &down);
        }
    }
    pick(bottom);
    press(QStringLiteral("form_ok"));
    read();
    const double moved = std::abs(volume - 80000.0);
    const double wedge = 400.0 * std::tan(5.0 * 3.14159265358979323846 / 180.0) / 2.0;   // per mm of the edge
    run.check(std::abs(moved - 80.0 * wedge) < 0.5 || std::abs(moved - 50.0 * wedge) < 0.5, QStringLiteral("draft/shell: a drafted side changes the volume by %1").arg(moved, 0, 'f', 2));
    run.check(features == plain + 1, QStringLiteral("draft/shell: the draft is %1 features").arg(features - plain));
    undo->trigger();
    settle();
    expect("one Undo of the draft", 80000.0);

    // A shell's thin wall drafted through itself: one way of the angle grows the part, the other is refused.
    hollow->trigger();
    settle();
    pick(face);
    press(QStringLiteral("form_ok"));
    expect("shell again", shelled);
    int refused = 0;
    for (const double angle : {20.0, -20.0}) {
        draft->trigger();
        settle();
        pick(side);
        if (QDialog *dialog = form()) {
            if (auto *box = dialog->findChild<QDoubleSpinBox *>()) {
                box->setValue(angle);
            }
            if (auto *neutral = dialog->findChild<QLineEdit *>(QStringLiteral("draft_neutral"))) {
                QMouseEvent down(QEvent::MouseButtonPress, QPointF(5, 5), neutral->mapToGlobal(QPointF(5, 5)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(neutral, &down);
            }
        }
        pick(bottom);
        press(QStringLiteral("Preview"));
        if (QDialog *dialog = form()) {
            for (const QLabel *label : dialog->findChildren<QLabel *>()) {
                if (label->text().contains(QLatin1String("passes through"))) {
                    ++refused;
                }
            }
            dialog->reject();
        }
        settle();
    }
    run.check(refused == 1, QStringLiteral("draft/shell: a draft through the wall was refused %1 times, not once").arg(refused));
    expect("after the refused draft", shelled);

    // Thickness and Move Face on the plate again: the right volume, one Undo, and a change that cannot be made leaves nothing.
    undo->trigger();
    settle();
    expect("the shell undone", 80000.0);
    const auto offer = [window](const char *text) -> QAction * {
        for (QAction *action : window->findChildren<QAction *>()) {
            if (action->isVisible() && action->isEnabled() && action->text() == QLatin1String(text)) {
                return action;
            }
        }
        return nullptr;
    };
    const auto change = [&](const char *command, const QString &on, double distance, const char *button) {
        QAction *action = offer(command);
        run.check(action != nullptr, QStringLiteral("faces: %1 is not offered").arg(QLatin1String(command)));
        if (action == nullptr) {
            return;
        }
        action->trigger();
        settle();
        pick(on);
        if (QDialog *dialog = form()) {
            if (auto *box = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("face_distance"))) {
                box->setValue(distance);
            }
        } else {
            run.check(false, QStringLiteral("faces: %1 has no form on the right").arg(QLatin1String(command)));
        }
        press(QLatin1String(button));
    };
    change("Thickness", bottom, 2.0, "form_ok");
    expect("thickness of the bottom", 88000.0);
    run.check(features == plain + 1, QStringLiteral("faces: Thickness is %1 features").arg(features - plain));
    undo->trigger();
    settle();
    expect("one Undo of the thickness", 80000.0);
    change("Thickness", bottom, -25.0, "face_preview");
    run.check(form() != nullptr, QStringLiteral("faces: a thickness through the plate closed the form"));
    press(QStringLiteral("face_cancel"));
    expect("a thickness through the plate", 80000.0);
    run.check(features == plain, QStringLiteral("faces: a refused thickness left a feature"));
    change("Move Face", side, 3.0, "form_ok");
    read();
    run.check(std::abs(volume - 83000.0) < 0.5 || std::abs(volume - 84800.0) < 0.5, QStringLiteral("faces: a moved side gives volume %1").arg(volume, 0, 'f', 2));
    undo->trigger();
    settle();
    expect("one Undo of the move", 80000.0);
    // Editing a move of a slanted face (no axis fits its normal) shows the distance it was made with.
    draft->trigger();
    settle();
    pick(side);
    if (QDialog *dialog = form()) {
        if (auto *neutral = dialog->findChild<QLineEdit *>(QStringLiteral("draft_neutral"))) {
            QMouseEvent down(QEvent::MouseButtonPress, QPointF(5, 5), neutral->mapToGlobal(QPointF(5, 5)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(neutral, &down);
        }
    }
    pick(bottom);
    press(QStringLiteral("form_ok"));
    change("Move Face", side, 3.0, "form_ok");
    read();
    const double slanted = volume;
    const auto edit_move = [&]() {
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const QJsonArray listed = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"timeline"})")))
                                      .object().value(QStringLiteral("features")).toArray();
        emit viewer->face_double_clicked(listed.last().toObject().value(QStringLiteral("uid")).toString());
        settle();
    };
    edit_move();
    double shown = 0.0;
    if (QDialog *dialog = form()) {
        if (auto *box = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("face_distance"))) {
            shown = box->value();
        }
    }
    run.check(std::abs(shown - 3.0) < 0.001, QStringLiteral("faces: editing a move shows %1, not 3").arg(shown));
    press(QStringLiteral("form_ok"));
    expect("an edited move left as it was", slanted);
    undo->trigger();   // the edit
    undo->trigger();   // the move
    undo->trigger();   // the draft
    settle();
    expect("the slanted face taken back", 80000.0);
    // Save with a preview standing finishes the command, as in the other panels.
    change("Thickness", bottom, 2.0, "face_preview");
    expect("thickness, Save with a preview", 88000.0);
    run.check(form() == nullptr && features == plain + 1, QStringLiteral("faces: Save did not finish the thickness"));
    undo->trigger();
    settle();
    expect("one Undo after that Save", 80000.0);

    // The part's material: chosen in the mass properties, one step of Undo, and on the drawing's title block.
    // Through the menu's entry, as a person opens it.
    for (QAction *action : window->findChildren<QAction *>()) {
        if (action->isVisible() && QString(action->text()).remove(QLatin1Char('&')).startsWith(QLatin1String("Measure Inertia..."))) {
            action->trigger();
            settle();
            break;
        }
    }
    auto *panel = window->findChild<modeleta::MeasurePanel *>();
    if (panel == nullptr) {
        run.check(false, QStringLiteral("material: no measure panel"));
    } else {
        const auto saved = [&]() {
            save->trigger();
            settle();
            return NgDocument::open(path.toStdString());
        };
        const auto ask = [](NgDocument &document, const char *query) { return QString::fromStdString(document.query(query)); };
        panel->set_material(QStringLiteral("modeleta_stainless"));
        settle();
        for (QPushButton *button : panel->findChildren<QPushButton *>()) {
            if (button->text().contains(QLatin1String("part's material"))) {
                button->click();
                settle();
            }
        }
        {
            const std::unique_ptr<NgDocument> document = saved();
            run.check(ask(*document, R"({"query":"properties"})").contains(QLatin1String("modeleta_stainless")), QStringLiteral("material: not assigned"));
            document->command(R"({"cmd":"add_drawing","size":"A4","template":"iso"})");
            document->command(R"({"cmd":"add_drawing_view","drawing":"D1","type":"base","subject":{"type":"design"},"scale":"1:1","at":[100,150]})");
            const QString svg = folder.filePath(QStringLiteral("titled.svg"));
            document->command(QStringLiteral(R"({"cmd":"export_drawing","drawing":"D1","path":"%1","format":"svg"})").arg(svg).toStdString());
            QFile file(svg);
            const QString drawn = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
            run.check(drawn.contains(QLatin1String("Stainless")), QStringLiteral("material: not in the title block (%1 characters of the sheet)").arg(drawn.size()));
        }
        undo->trigger();
        settle();
        run.check(!ask(*saved(), R"({"query":"properties"})").contains(QLatin1String("modeleta_stainless")), QStringLiteral("material: one Undo did not take it back"));
    }
    part->close();
    settle();
}

// A hole in a plate 80 x 50 x 20: the panel on the right, Cancel, one Undo step, the head, a thread. Volumes are read
// from the saved file.
void hole_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *create = action_of(window, QStringLiteral("file.new"));
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || create == nullptr || save == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("hole: no window to work in"));
        return;
    }
    qputenv("CADCAT_THREADS", folder.filePath(QStringLiteral("threads")).toUtf8());   // never the person's tables
    create->trigger();
    settle();
    QMdiSubWindow *part = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().last();
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    auto *sketcher = part->findChild<NgSketcher *>();
    auto *viewer = sketcher != nullptr ? qobject_cast<NgViewer *>(sketcher->parent()) : nullptr;
    if (viewer == nullptr || !sketcher->active()) {
        run.check(false, QStringLiteral("hole: no sketch"));
        return;
    }
    sketcher->set_tool(NgSketcher::Tool::RectCentered);
    for (const QPointF &at : {QPointF(0, 0), QPointF(40, 25)}) {
        viewer->sketch_moved(at.x(), at.y());
        viewer->sketch_clicked(at.x(), at.y());
        settle();
    }
    sketcher->set_tool(NgSketcher::Tool::Select);
    if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
        leave->trigger();
        settle();
    }
    const auto press = [window](const char *name) {
        if (auto *button = window->findChild<QPushButton *>(QString::fromLatin1(name))) {
            button->click();
        }
        settle();
    };
    if (QAction *extrude = action_of(window, QStringLiteral("solid.extrude"))) {
        extrude->trigger();
        settle();
        if (auto *length = window->findChild<QDoubleSpinBox *>(QStringLiteral("extrude_length"))) {
            length->setValue(20);
            settle();
        }
        press("extrude_ok");
    }
    const QString path = folder.filePath(QStringLiteral("holed.mlpart"));
    qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());
    save->trigger();
    settle();
    qunsetenv("MODELETA_DEBUG_SAVE_AS");

    QString body, face, hole;
    int features = 0;
    const auto read = [&]() {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const auto ask = [&document](const QString &json) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(json.toStdString())));
        };
        const QJsonArray rows = ask(QStringLiteral(R"({"query":"timeline"})")).object().value(QStringLiteral("features")).toArray();
        features = static_cast<int>(rows.size());
        for (const QJsonValue &row : rows) {
            if (row.toObject().value(QStringLiteral("type")).toString() == QLatin1String("hole")) {
                hole = row.toObject().value(QStringLiteral("uid")).toString();
            }
        }
        double volume = 0;
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"properties"})")).object().value(QStringLiteral("bodies")).toArray()) {
            volume += row.toObject().value(QStringLiteral("volume")).toDouble();
            body = row.toObject().value(QStringLiteral("uid")).toString();
        }
        for (const QJsonValue &row : ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(body)).array()) {
            const QString name = row.toObject().value(QStringLiteral("names")).toArray().first().toString();
            if (name.contains(QLatin1String(":end"))) {
                face = name;
            }
        }
        return volume;
    };
    const auto expect = [&](const char *what, double wanted) {
        const double volume = read();
        run.check(std::abs(volume - wanted) < 0.5, QStringLiteral("hole: %1: volume %2, not %3").arg(QLatin1String(what)).arg(volume, 0, 'f', 1).arg(wanted, 0, 'f', 1));
    };
    expect("the plate", 80000.0);
    const int plain = features;
    run.check(!face.isEmpty(), QStringLiteral("hole: the top face of the plate is not found"));
    const auto box = [window](const char *name) { return window->findChild<QDoubleSpinBox *>(QString::fromLatin1(name)); };
    const auto combo = [window](const char *name) { return window->findChild<QComboBox *>(QString::fromLatin1(name)); };
    const auto new_hole = [&]() {
        run.check(shell->hole_at(body, face, {10, 5, 20}), QStringLiteral("hole: not made"));
        settle();
        auto *diameter = box("hole_diameter");
        run.check(diameter != nullptr && diameter->isVisibleTo(window), QStringLiteral("hole: the panel did not open"));
        if (auto *bottom = combo("hole_bottom")) {
            bottom->setCurrentIndex(0);
            settle();
        }
    };
    const double drilled = 80000.0 - 785.398;

    // Placed from two edges of the face that meet: the distances stand in the panel and are changed there.
    {
        std::vector<std::pair<QString, QString>> edges;
        {
            const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
            const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(
                                        QStringLiteral(R"({"query":"edges","body":"%1"})").arg(body).toStdString()))).array();
            QMap<int, QString> sides;   // the sketch curve of a side -> its edge with the top face
            static const QRegularExpression side(QStringLiteral(":side\\(c(\\d+)"));
            for (const QJsonValue &row : rows) {
                const QString name = row.toObject().value(QStringLiteral("name")).toString();
                const QRegularExpressionMatch match = side.match(name);
                if (match.hasMatch() && name.contains(QLatin1String(":end"))) {
                    sides.insert(match.captured(1).toInt(), name);
                }
            }
            for (const QString &name : sides.values().mid(0, 2)) {
                edges.push_back({body, name});
            }
        }
        run.check(edges.size() == 2, QStringLiteral("hole: the edges of the top face are not found"));
        run.check(shell->hole_at(body, face, {10, 5, 20}, edges), QStringLiteral("hole: not made from two edges"));
        settle();
        auto *first = box("hole_position1");
        auto *second = box("hole_position2");
        run.check(first != nullptr && second != nullptr && first->value() > 1.0 && second->value() > 1.0,
                  QStringLiteral("hole: the panel does not show two distances"));
        if (first != nullptr && second != nullptr) {
            first->setValue(12);
            settle();
            press("hole_ok");
            read();
            shell->hole_edit(hole);
            settle();
            first = box("hole_position1");
            run.check(first != nullptr && std::abs(first->value() - 12) < 1e-6,
                      QStringLiteral("hole: a changed distance is not kept (%1)").arg(first != nullptr ? first->value() : -1));
            press("hole_cancel");
        }
        if (QAction *back = action_of(window, QStringLiteral("edit.undo"))) {
            back->trigger();
            settle();
        }
        expect("one Undo of a hole from edges", 80000.0);
        run.check(features == plain, QStringLiteral("hole: one Undo leaves %1 features, not %2").arg(features).arg(plain));
    }

    new_hole();
    press("hole_cancel");
    expect("Cancel", 80000.0);
    run.check(features == plain, QStringLiteral("hole: Cancel leaves %1 features, not %2").arg(features).arg(plain));

    new_hole();
    press("hole_ok");
    expect("OK", drilled);
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    QAction *redo = action_of(window, QStringLiteral("edit.redo"));
    run.check(undo != nullptr && redo != nullptr, QStringLiteral("hole: no Undo or Redo command"));
    if (undo != nullptr && redo != nullptr) {
        undo->trigger();
        settle();
        expect("one Undo", 80000.0);
        run.check(features == plain, QStringLiteral("hole: one Undo leaves %1 features, not %2").arg(features).arg(plain));
        redo->trigger();
        settle();
        expect("Redo", drilled);
    }

    // Counterbore: 18 across, 6 deep.
    shell->hole_edit(hole);
    settle();
    if (auto *type = combo("hole_type")) {
        type->setCurrentIndex(2);
        settle();
    }
    press("hole_ok");
    expect("counterbore", drilled - 1055.575);
    if (undo != nullptr) {
        undo->trigger();
        settle();
        expect("Undo of the edit", drilled);
    }

    shell->hole_edit(hole);
    settle();
    if (auto *extent = combo("hole_extent")) {
        extent->setCurrentIndex(1);
        settle();
    }
    press("hole_cancel");
    expect("Cancel of an edit", drilled);

    // A marked M6: the bore is the thread's minor diameter, 4.9175 mm; its depth can be typed.
    shell->hole_edit(hole);
    settle();
    auto *thread = window->findChild<QGroupBox *>(QStringLiteral("hole_thread"));
    run.check(thread != nullptr && !thread->isChecked(), QStringLiteral("hole: a plain hole shows a thread"));
    if (thread != nullptr) {
        thread->setChecked(true);
        settle();
    }
    press("hole_ok");
    expect("a thread M6", 80000.0 - 189.925);
    shell->hole_edit(hole);
    settle();
    thread = window->findChild<QGroupBox *>(QStringLiteral("hole_thread"));
    auto *size = combo("hole_thread_size");
    run.check(thread != nullptr && thread->isChecked() && size != nullptr && size->currentText() == QLatin1String("M6"),
              QStringLiteral("hole: the thread is not found again"));
    // The hole is 10 deep: an M6 thread is offered 6 mm shorter. It follows the hole's depth until it is typed.
    auto *reach = box("hole_thread_length");
    run.check(reach != nullptr && reach->isEnabled() && std::abs(reach->value() - 4) < 1e-9,
              QStringLiteral("hole: the thread depth offered is %1, not 4").arg(reach != nullptr ? reach->value() : -1));
    if (auto *deep = box("hole_depth"); deep != nullptr && reach != nullptr) {
        deep->setValue(16);
        settle();
        run.check(std::abs(reach->value() - 10) < 1e-9, QStringLiteral("hole: the thread depth does not follow the hole"));
        deep->setValue(10);
        settle();
        press("hole_ok");
        expect("a depth changed and changed back", 80000.0 - 189.925);
        shell->hole_edit(hole);
        settle();
        reach = box("hole_thread_length");
    }
    if (reach != nullptr) {
        reach->setValue(8);
        settle();
        press("hole_ok");
        shell->hole_edit(hole);
        settle();
        reach = box("hole_thread_length");
        run.check(reach != nullptr && std::abs(reach->value() - 8) < 1e-9, QStringLiteral("hole: the thread depth is not kept"));
    }
    if (auto *modeled = window->findChild<QCheckBox *>(QStringLiteral("hole_modeled"))) {
        modeled->setChecked(true);
        settle();
    }
    auto *note = window->findChild<QLabel *>(QStringLiteral("hole_note"));
    run.check(note != nullptr && note->text().isEmpty(), QStringLiteral("hole: a modelled thread: %1").arg(note != nullptr ? note->text() : QString()));
    press("hole_ok");
    const double threaded = read();
    run.check(threaded < 80000.0 - 190.0 && threaded > 80000.0 - 290.0, QStringLiteral("hole: modelled thread: volume %1").arg(threaded, 0, 'f', 1));
    // The marked thread reaches a drawing: the callout names it.
    shell->hole_edit(hole);
    settle();
    if (auto *modeled = window->findChild<QCheckBox *>(QStringLiteral("hole_modeled"))) {
        modeled->setChecked(false);
        settle();
    }
    press("hole_ok");
    read();
    {
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const auto send = [&document](const QJsonObject &json) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->command(QJsonDocument(json).toJson().toStdString()))).object();
        };
        QString told;
        try {
            const QString drawing = send({{QStringLiteral("cmd"), QStringLiteral("add_drawing")}, {QStringLiteral("size"), QStringLiteral("A4")}}).value(QStringLiteral("drawing")).toString();
            const int view = send({{QStringLiteral("cmd"), QStringLiteral("add_drawing_view")}, {QStringLiteral("drawing"), drawing},
                                   {QStringLiteral("type"), QStringLiteral("base")}, {QStringLiteral("direction"), QJsonObject{{QStringLiteral("toward_eye"), QJsonArray{0, 0, 1}}, {QStringLiteral("up"), QJsonArray{0, 1, 0}}}},
                                   {QStringLiteral("scale"), QStringLiteral("1:1")}, {QStringLiteral("at"), QJsonArray{100, 150}},
                                   {QStringLiteral("subject"), QJsonObject{{QStringLiteral("type"), QStringLiteral("design")}}}})
                                 .value(QStringLiteral("view")).toInt();
            const QString occurrence = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"components"})")))
                                           .object().value(QStringLiteral("occurrences")).toArray().first().toObject().value(QStringLiteral("uid")).toString();
            send({{QStringLiteral("cmd"), QStringLiteral("add_drawing_annotation")}, {QStringLiteral("drawing"), drawing},
                  {QStringLiteral("view"), view}, {QStringLiteral("type"), QStringLiteral("hole_callout")},
                  {QStringLiteral("picks"), QJsonArray{QJsonObject{{QStringLiteral("body"), body}, {QStringLiteral("occurrence"), occurrence}, {QStringLiteral("face"), hole + QStringLiteral(":hole0.wall")}}}},
                  {QStringLiteral("at"), QJsonArray{140, 190}}});
            told = QString::fromStdString(document->query(QStringLiteral(R"({"query":"drawing","drawing":"%1"})").arg(drawing).toStdString()));
        } catch (const KernelError &error) {
            told = QString::fromStdString(error.what());
        }
        // The thread mark: a center mark with a thin circle of its own.
        QString marked;
        try {
            const QString drawing = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"drawings"})")))
                                        .array().first().toObject().value(QStringLiteral("drawing")).toString();
            const QString occurrence = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"components"})")))
                                           .object().value(QStringLiteral("occurrences")).toArray().first().toObject().value(QStringLiteral("uid")).toString();
            send({{QStringLiteral("cmd"), QStringLiteral("add_drawing_annotation")}, {QStringLiteral("drawing"), drawing},
                  {QStringLiteral("view"), 1}, {QStringLiteral("type"), QStringLiteral("center_mark")}, {QStringLiteral("thread_arc"), 6.0},
                  {QStringLiteral("picks"), QJsonArray{QJsonObject{{QStringLiteral("body"), body}, {QStringLiteral("occurrence"), occurrence},
                                                                   {QStringLiteral("face"), hole + QStringLiteral(":hole0.wall")}}}}});
            marked = QString::fromStdString(document->query(QStringLiteral(R"({"query":"drawing","drawing":"%1"})").arg(drawing).toStdString()));
        } catch (const KernelError &error) {
            run.check(false, QStringLiteral("hole: the thread mark is refused: %1").arg(QString::fromStdString(error.what())));
        }
        run.check(marked.contains(QLatin1String("\"thread_arc\":6.0")), QStringLiteral("hole: the thread mark is not on the drawing"));
        run.check(told.contains(QLatin1String("M6")), QStringLiteral("hole: the callout on the drawing does not name the thread: %1").arg(told.left(300)));
    }
    qunsetenv("CADCAT_THREADS");
    part->close();
    settle();
}

void new_part_tests(QMainWindow *window, Run &run) {
    bool start_button = false;
    for (const QPushButton *button : window->findChildren<QPushButton *>()) {
        if (button->text() == QLatin1String("New &Part")) {
            start_button = true;
            run.check(button->isEnabled(), QStringLiteral("new part: the start page's button is greyed"));
        }
    }
    run.check(start_button, QStringLiteral("new part: the start page's button is missing"));

    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *create = action_of(window, QStringLiteral("file.new"));
    QAction *save = action_of(window, QStringLiteral("file.save"));
    const bool ready = shell != nullptr && mdi != nullptr && create != nullptr && save != nullptr && create->isEnabled();
    run.check(ready, QStringLiteral("new part: file.new must exist and be enabled"));
    QTemporaryDir folder;
    if (!ready || !folder.isValid()) {
        return;
    }
    const qsizetype before = mdi->subWindowList().size();
    create->trigger();
    settle();
    run.check(mdi->subWindowList().size() == before + 1, QStringLiteral("new part: file.new must open one window"));
    QMdiSubWindow *made = mdi->activeSubWindow() != nullptr ? mdi->activeSubWindow() : mdi->subWindowList().value(before);
    if (made == nullptr) {
        return;
    }
    // A sketch on it: New Sketch can be run, the sketcher's bar stands with a picture on every button.
    QAction *sketch = action_of(window, QStringLiteral("sketch.new"));
    run.check(sketch != nullptr && sketch->isVisible() && sketch->isEnabled(), QStringLiteral("sketch: sketch.new must be shown and enabled on a new part"));
    run.check(shell->sketch_on(QStringLiteral("xy")), QStringLiteral("sketch: a sketch must start on the plane xy"));
    settle();
    const auto *bar = window->findChild<QToolBar *>(QStringLiteral("SketcherBar"));
    run.check(bar != nullptr && !bar->isHidden() && bar->maximumWidth() > 0, QStringLiteral("sketch: the sketcher's bar must be shown"));
    if (bar != nullptr) {
        for (const QToolButton *button : bar->findChildren<QToolButton *>()) {
            if (button->defaultAction() != nullptr) {
                run.check(!button->defaultAction()->icon().isNull(), QStringLiteral("sketch: %1 has no icon").arg(button->defaultAction()->text()));
            }
            if (button->menu() != nullptr) {
                for (const QAction *entry : button->menu()->actions()) {
                    if (entry->isSeparator()) {
                        continue;
                    }
                    run.check(entry->isEnabled() && !entry->icon().isNull() && entry->isIconVisibleInMenu(),
                              QStringLiteral("sketch: %1 is greyed or shows no icon").arg(entry->text()));
                }
            }
        }
    }
    plate_sketch_tests(made, run);
    if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
        leave->trigger();
        settle();
    }
    plate_extrude_tests(window, run);
    plate_pocket_tests(window, made, run);
    const QString path = folder.filePath(QStringLiteral("plate.mlpart"));
    qputenv("MODELETA_DEBUG_SAVE_AS", path.toUtf8());   // no system dialog
    save->trigger();
    settle();
    qunsetenv("MODELETA_DEBUG_SAVE_AS");
    run.check(QFileInfo(path).size() > 0, QStringLiteral("new part: saving must write the file"));
    plate_file_tests(path, run);
    plate_edit_tests(window, made, path, run);
    made->close();
    settle();
    run.check(shell->openPath(path), QStringLiteral("new part: the saved file must open again"));
    settle();
    if (QMdiSubWindow *again = mdi->activeSubWindow()) {
        again->close();
        settle();
    }
}

// The part's sketcher in a drawing's view: a line drawn by real mouse events goes into the view's layer.
// Add on two overlapping bodies: the panel on the right, one Undo, Save with a preview standing.
void boolean_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || save == nullptr || undo == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("boolean: the commands are missing"));
        return;
    }
    // Two pads of their own: 40x20x10 and 10x10x30, overlapping in 10x10x10.
    const QString path = folder.filePath(QStringLiteral("bodies.mlpart"));
    QString second;
    QString second_face;
    {
        const std::unique_ptr<NgDocument> document = NgDocument::new_part();
        const auto command = [&document](const QJsonObject &what) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        };
        const auto pad = [&](double width, double height, double length) {
            const QString sketch = command({{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
            command({{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{0, 0}}, {"b", QJsonArray{width, height}}});
            const QString region = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(
                                       QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toStdString())))
                                       .object().value(QStringLiteral("regions")).toArray().at(0).toObject().value(QStringLiteral("key")).toString();
            const QJsonObject def{{"type", "extrude"},
                                  {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
                                  {"extent", QJsonObject{{"type", "distance"}, {"distance", length}}},
                                  {"operation", "new_body"}};
            return command({{"cmd", "add_feature"}, {"def", def}}).value(QStringLiteral("uid")).toString();
        };
        pad(40, 20, 10);
        second = pad(10, 10, 30) + QStringLiteral(".b0");
        second_face = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(
                          QStringLiteral(R"({"query":"faces","body":"%1"})").arg(second).toStdString())))
                          .array().at(0).toObject().value(QStringLiteral("names")).toArray().at(0).toString();
        document->save_as(path.toStdString());
    }
    run.check(shell->openPath(path), QStringLiteral("boolean: the part does not open"));
    settle();
    QMdiSubWindow *part = mdi->activeSubWindow();
    auto *viewer = part != nullptr ? part->findChild<NgViewer *>() : nullptr;
    if (viewer == nullptr) {
        run.check(false, QStringLiteral("boolean: no view"));
        return;
    }
    const auto form = [window]() -> QDialog * {
        const auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
        auto *held = dock != nullptr && !dock->isHidden() ? qobject_cast<QDialog *>(dock->widget()) : nullptr;
        return held != nullptr && !held->isHidden() ? held : nullptr;
    };
    const auto bodies = [&](const char *what, qsizetype wanted, double volume) {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})")))
                                    .object().value(QStringLiteral("bodies")).toArray();
        double sum = 0.0;
        for (const QJsonValue &row : rows) {
            sum += row.toObject().value(QStringLiteral("volume")).toDouble();
        }
        run.check(rows.size() == wanted && std::abs(sum - volume) < 0.5,
                  QStringLiteral("boolean: %1: %2 bodies of volume %3").arg(QLatin1String(what)).arg(rows.size()).arg(sum, 0, 'f', 2));
    };
    const auto add = [&](const char *button) {
        QAction *action = action_of(window, QStringLiteral("solid.add"));
        run.check(action != nullptr, QStringLiteral("boolean: the command solid.add is not there"));
        if (action != nullptr) {
            action->trigger();
        }
        settle();
        NgViewer::PickedName picked;
        picked.body = second;
        picked.kind = QStringLiteral("face");
        picked.name = second_face;
        viewer->replay(picked);
        settle();
        QDialog *dialog = form();
        run.check(dialog != nullptr, QStringLiteral("boolean: Add has no panel on the right"));
        if (dialog != nullptr) {
            if (auto *found = dialog->findChild<QPushButton *>(QLatin1String(button))) {
                found->click();
            }
        }
        settle();
    };
    bodies("two pads", 2, 11000.0);
    // The way to it must be open to a person: the menu's entries and the bar's buttons (30. 12., they were not).
    for (const char *id : {"body.new", "solid.add"}) {
        const QAction *action = action_of(window, QLatin1String(id));
        run.check(action != nullptr && action->isVisible() && action->isEnabled(), QStringLiteral("boolean: %1 is not offered").arg(QLatin1String(id)));
    }
    for (const char *text : {"&Body", "Add...", "Remove...", "Intersect..."}) {
        bool offered = false;
        for (const QAction *action : window->findChildren<QAction *>()) {
            offered = offered || (action->text() == QLatin1String(text) && action->isEnabled());
        }
        run.check(offered, QStringLiteral("boolean: the menu entry %1 is greyed").arg(QLatin1String(text)));
    }
    // A new body: inserted, sketched in and extruded, it is a third one.
    if (QAction *insert = action_of(window, QStringLiteral("body.new"))) {
        insert->trigger();
        settle();
    }
    shell->sketch_on(QStringLiteral("xy"));
    settle();
    auto *sketcher = part->findChild<NgSketcher *>();
    if (sketcher != nullptr && sketcher->active()) {
        sketcher->set_tool(NgSketcher::Tool::Circle2);
        for (const QPointF &at : {QPointF(100, 100), QPointF(120, 100)}) {
            viewer->sketch_moved(at.x(), at.y());
            viewer->sketch_clicked(at.x(), at.y());
            settle();
        }
        if (QAction *leave = action_of(window, QStringLiteral("sketch.exit"))) {
            leave->trigger();
            settle();
        }
        if (QAction *extrude = action_of(window, QStringLiteral("solid.extrude"))) {
            extrude->trigger();
            settle();
        }
        if (auto *ok = window->findChild<QPushButton *>(QStringLiteral("extrude_ok"))) {
            ok->click();
            settle();
        }
    } else {
        run.check(false, QStringLiteral("boolean: no sketch in the new body"));
    }
    save->trigger();
    settle();
    const auto count = NgDocument::open(path.toStdString());
    run.check(QJsonDocument::fromJson(QByteArray::fromStdString(count->query(R"({"query":"bodies"})"))).array().size() == 3,
              QStringLiteral("boolean: the Pad in an inserted body did not make a body of its own"));
    while (undo->isEnabled()) {   // back to the two pads
        undo->trigger();
        settle();
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(
                                    [&] { save->trigger(); settle(); return NgDocument::open(path.toStdString())->query(R"({"query":"timeline"})"); }()))
                                    .object().value(QStringLiteral("features")).toArray();
        if (rows.size() == 4) {
            break;
        }
    }
    bodies("the new body undone", 2, 11000.0);
    add("form_ok");
    bodies("added", 1, 10000.0);
    run.check(form() == nullptr, QStringLiteral("boolean: OK left the panel open"));
    undo->trigger();
    settle();
    bodies("one Undo", 2, 11000.0);
    add("boolean_preview");
    bodies("Save with a preview", 1, 10000.0);
    run.check(form() == nullptr, QStringLiteral("boolean: Save did not finish the Add"));
    undo->trigger();
    settle();
    bodies("one Undo after that Save", 2, 11000.0);
    part->close();
    settle();
}

// Split of a solid by a plane: offered, a panel on the right, half of the volume, one Undo, Save with a preview standing.
void split_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || save == nullptr || undo == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("split: the commands are missing"));
        return;
    }
    // A pad of 40x20x10 lying over the yz plane, half on each side.
    const QString path = folder.filePath(QStringLiteral("halves.mlpart"));
    QString body;
    QString face;
    {
        const std::unique_ptr<NgDocument> document = NgDocument::new_part();
        const auto command = [&document](const QJsonObject &what) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        };
        const QString sketch = command({{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
        command({{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{-20, 0}}, {"b", QJsonArray{20, 20}}});
        const QString region = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(
                                   QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toStdString())))
                                   .object().value(QStringLiteral("regions")).toArray().at(0).toObject().value(QStringLiteral("key")).toString();
        const QJsonObject def{{"type", "extrude"},
                              {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
                              {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}},
                              {"operation", "new_body"}};
        body = command({{"cmd", "add_feature"}, {"def", def}}).value(QStringLiteral("uid")).toString() + QStringLiteral(".b0");
        face = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(body).toStdString())))
                   .array().at(0).toObject().value(QStringLiteral("names")).toArray().at(0).toString();
        document->save_as(path.toStdString());
    }
    run.check(shell->openPath(path), QStringLiteral("split: the part does not open"));
    settle();
    QMdiSubWindow *part = mdi->activeSubWindow();
    auto *viewer = part != nullptr ? part->findChild<NgViewer *>() : nullptr;
    if (viewer == nullptr) {
        run.check(false, QStringLiteral("split: no view"));
        return;
    }
    QAction *split = action_of(window, QStringLiteral("transform.split"));
    run.check(split != nullptr && split->isVisible() && split->isEnabled(), QStringLiteral("split: transform.split is not offered"));
    bool in_menu = false;
    for (const QAction *action : window->findChildren<QAction *>()) {
        in_menu = in_menu || (action->text() == QLatin1String("Split...") && action->isEnabled());
    }
    run.check(in_menu, QStringLiteral("split: the menu entry is greyed"));
    if (split == nullptr) {
        return;
    }
    const auto form = [window]() -> QDialog * {
        const auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
        auto *held = dock != nullptr && !dock->isHidden() ? qobject_cast<QDialog *>(dock->widget()) : nullptr;
        return held != nullptr && !held->isHidden() ? held : nullptr;
    };
    const auto volume = [&](const char *what, double wanted) {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})")))
                                    .object().value(QStringLiteral("bodies")).toArray();
        double sum = 0.0;
        for (const QJsonValue &row : rows) {
            sum += row.toObject().value(QStringLiteral("volume")).toDouble();
        }
        run.check(rows.size() == 1 && std::abs(sum - wanted) < 0.5,
                  QStringLiteral("split: %1: %2 bodies of volume %3").arg(QLatin1String(what)).arg(rows.size()).arg(sum, 0, 'f', 2));
    };
    const auto cut = [&](const char *button) {
        split->trigger();
        settle();
        NgViewer::PickedName picked;
        picked.body = body;
        picked.kind = QStringLiteral("face");
        picked.name = face;
        viewer->replay(picked);
        settle();
        emit viewer->body_picked(QStringLiteral("datum:yz"));
        settle();
        QDialog *dialog = form();
        run.check(dialog != nullptr, QStringLiteral("split: no panel on the right"));
        if (dialog != nullptr) {
            if (auto *found = dialog->findChild<QPushButton *>(QLatin1String(button))) {
                found->click();
            }
        }
        settle();
    };
    volume("the pad", 8000.0);
    cut("form_ok");
    volume("cut in half", 4000.0);
    run.check(form() == nullptr, QStringLiteral("split: OK left the panel open"));
    undo->trigger();
    settle();
    volume("one Undo", 8000.0);
    {   // The body is taken from its row of the tree as well, when the row is selected before and after the command.
        auto *tree = part->findChild<NgTreeOverlay *>();
        auto *model = tree != nullptr ? tree->findChild<QStandardItemModel *>() : nullptr;
        // A person's click on a row: the row is selected and said.
        const auto click = [tree, model](const QString &uid) {
            if (tree == nullptr || model == nullptr) {
                return;
            }
            const QModelIndexList rows = uid.isEmpty() ? QModelIndexList()
                                                       : model->match(model->index(0, 0), Qt::UserRole + 1, uid, 1, Qt::MatchExactly | Qt::MatchRecursive);
            tree->select_by_data(Qt::UserRole + 1, uid);
            emit tree->selection_changed(rows.isEmpty() ? QModelIndex() : rows.first());
            settle();
        };
        const auto element = [&form] {
            QDialog *dialog = form();
            const QList<QLineEdit *> fields = dialog != nullptr ? dialog->findChildren<QLineEdit *>() : QList<QLineEdit *>();
            return fields.isEmpty() ? QString() : fields.first()->text();
        };
        for (const bool before : {true, false}) {
            viewer->drop_picks();
            click(before ? body : QString());
            split->trigger();
            settle();
            if (!before) {
                click(body);
            }
            run.check(!element().isEmpty(), QStringLiteral("split: the tree's body is not taken (%1)").arg(before ? QStringLiteral("selected before") : QStringLiteral("clicked after")));
            if (QDialog *dialog = form()) {
                dialog->reject();
                settle();
            }
        }
        click(QString());   // nothing selected for what follows
        viewer->drop_picks();
    }
    cut("split_preview");
    volume("Save with a preview", 4000.0);
    run.check(form() == nullptr, QStringLiteral("split: Save did not finish the cut"));
    undo->trigger();
    settle();
    volume("one Undo after that Save", 8000.0);
    {   // Copy of the body and Paste at the top of the part, then Paste Special as a result: each a body of its own, one Undo.
        auto *tree = part->findChild<NgTreeOverlay *>();
        auto *model = tree != nullptr ? tree->findChild<QStandardItemModel *>() : nullptr;
        const auto click = [tree, model](const QString &uid) {
            const QModelIndexList rows = uid.isEmpty() || model == nullptr
                                             ? QModelIndexList()
                                             : model->match(model->index(0, 0), Qt::UserRole + 1, uid, 1, Qt::MatchExactly | Qt::MatchRecursive);
            if (tree != nullptr) {
                tree->select_by_data(Qt::UserRole + 1, uid);
                emit tree->selection_changed(rows.isEmpty() ? QModelIndex() : rows.first());
                settle();
            }
        };
        const auto entry = [window](const char *text) -> QAction * {
            for (QAction *action : window->findChildren<QAction *>()) {
                if (action->text() == QLatin1String(text)) {
                    return action;
                }
            }
            return nullptr;
        };
        const auto bodies = [&](const char *what, int wanted) {
            save->trigger();
            settle();
            const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
            const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})")))
                                        .object().value(QStringLiteral("bodies")).toArray();
            bool same = rows.size() == wanted;
            for (const QJsonValue &row : rows) {
                same = same && std::abs(row.toObject().value(QStringLiteral("volume")).toDouble() - 8000.0) < 0.5;
            }
            run.check(same, QStringLiteral("copy: %1: %2 bodies").arg(QLatin1String(what)).arg(rows.size()));
        };
        QAction *copy = entry("&Copy");
        QAction *paste = entry("&Paste");
        QAction *special = entry("Paste &Special...");
        run.check(copy != nullptr && copy->isEnabled() && paste != nullptr && paste->isEnabled() && special != nullptr && special->isEnabled(),
                  QStringLiteral("copy: Copy, Paste or Paste Special is greyed in the menu"));
        if (copy != nullptr && paste != nullptr && special != nullptr) {
            click(body);
            copy->trigger();
            settle();
            click(QString());
            paste->trigger();
            settle();
            bodies("a plain Paste", 2);
            undo->trigger();
            settle();
            bodies("one Undo of it", 1);
            QTimer::singleShot(200, window, [] {
                for (QWidget *top : QApplication::topLevelWidgets()) {
                    if (auto *dialog = qobject_cast<QDialog *>(top); dialog != nullptr && dialog->objectName() == QLatin1String("paste_special")) {
                        dialog->accept();   // as it opens: As Result
                    }
                }
            });
            special->trigger();
            settle();
            bodies("Paste Special as a result", 2);
            undo->trigger();
            settle();
            bodies("one Undo of that", 1);
        }
    }
    part->close();
    settle();
}

// Check Geometry, Healing and Join: a surface with two open ends is listed with them, and the three panels open.
void check_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    QTemporaryDir folder;
    if (shell == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("check: the commands are missing"));
        return;
    }
    const QString path = folder.filePath(QStringLiteral("open.mlpart"));
    {
        const std::unique_ptr<NgDocument> document = NgDocument::new_part();
        const auto command = [&document](const QJsonObject &what) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        };
        const QString sketch = command({{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
        command({{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{0, 0}}, {"b", QJsonArray{20, 10}}});
        const QString region = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(
                                   QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toStdString())))
                                   .object().value(QStringLiteral("regions")).toArray().at(0).toObject().value(QStringLiteral("key")).toString();
        const QJsonObject def{{"type", "extrude"},
                              {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
                              {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}},
                              {"surface", true},
                              {"operation", "new_body"}};
        run.check(command({{"cmd", "add_feature"}, {"def", def}}).value(QStringLiteral("error")).toString().isEmpty(), QStringLiteral("check: no surface to check"));
        document->save_as(path.toStdString());
    }
    run.check(shell->openPath(path), QStringLiteral("check: the part does not open"));
    settle();
    const auto form = [window](const char *name) -> QDialog * {
        const auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
        auto *held = dock != nullptr && !dock->isHidden() ? qobject_cast<QDialog *>(dock->widget()) : nullptr;
        return held != nullptr && !held->isHidden() && held->objectName() == QLatin1String(name) ? held : nullptr;
    };
    for (const char *id : {"surface.check", "surface.heal", "surface.join"}) {
        QAction *action = action_of(window, QString::fromLatin1(id));
        run.check(action != nullptr && action->isVisible() && action->isEnabled(), QStringLiteral("check: %1 is not offered").arg(QLatin1String(id)));
    }
    for (const char *text : {"Check &Geometry...", "Healing...", "Join..."}) {
        bool in_menu = false;
        for (const QAction *action : window->findChildren<QAction *>()) {
            in_menu = in_menu || (action->text() == QLatin1String(text) && action->isEnabled());
        }
        run.check(in_menu, QStringLiteral("check: the menu entry %1 is greyed").arg(QLatin1String(text)));
    }
    const auto open = [&](const char *id, const char *name) -> QDialog * {
        if (QAction *action = action_of(window, QString::fromLatin1(id))) {
            action->trigger();
        }
        settle();
        QDialog *panel = form(name);
        run.check(panel != nullptr, QStringLiteral("check: %1 opens no panel").arg(QLatin1String(id)));
        return panel;
    };
    const auto close = [](QDialog *panel) {
        panel->reject();
        settle();
    };
    if (QDialog *panel = open("surface.check", "check_panel")) {
        const auto *list = panel->findChild<QListWidget *>(QStringLiteral("check_list"));
        run.check(list != nullptr && list->count() == 3 && list->item(0)->text().contains(QLatin1String("surface")),
                  QStringLiteral("check: an open surface is not listed with its two open edges"));
        close(panel);
    }
    // The surface's row of the tree goes into the panel, OK makes the step, one Undo takes it back.
    auto *mdi = window->findChild<QMdiArea *>();
    QMdiSubWindow *part = mdi != nullptr ? mdi->activeSubWindow() : nullptr;
    auto *tree = part != nullptr ? part->findChild<NgTreeOverlay *>() : nullptr;
    auto *model = tree != nullptr ? tree->findChild<QStandardItemModel *>() : nullptr;
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    if (model == nullptr || save == nullptr || undo == nullptr) {
        run.check(false, QStringLiteral("check: no tree"));
        return;
    }
    const auto count = [&] {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"bodies"})"))).array().size();
    };
    const std::pair<const char *, const char *> panels[] = {{"surface.heal", "heal_panel"}, {"surface.join", "join_panel"}};
    for (const auto &[id, name] : panels) {
        QDialog *panel = open(id, name);
        if (panel == nullptr) {
            continue;
        }
        const QModelIndexList rows = model->match(model->index(0, 0), Qt::UserRole + 1, QStringLiteral("F2"), 1, Qt::MatchExactly | Qt::MatchRecursive);
        run.check(!rows.isEmpty(), QStringLiteral("check: the surface has no row in the tree"));
        const auto *list = panel->findChild<QListWidget *>();
        if (list != nullptr && list->count() == 0) {   // else it was selected before the command and is in already
            tree->select_by_data(Qt::UserRole + 1, QStringLiteral("F2"));
            emit tree->selection_changed(rows.isEmpty() ? QModelIndex() : rows.first());
            settle();
        }
        run.check(list != nullptr && list->count() == 1, QStringLiteral("check: the row of a surface does not go into %1").arg(QLatin1String(name)));
        if (auto *ok = panel->findChild<QPushButton *>(QStringLiteral("form_ok"))) {
            ok->click();
        }
        settle();
        run.check(form(name) == nullptr && count() == 2, QStringLiteral("check: %1 makes no surface on OK").arg(QLatin1String(name)));
        if (QDialog *still = form(name)) {
            close(still);
        }
        undo->trigger();
        settle();
        run.check(count() == 1, QStringLiteral("check: one Undo does not take %1 back").arg(QLatin1String(name)));
    }
}

// Point, Line, Polyline and Circle: each opens as the panel on the right, OK makes one step, one Undo takes it back, and a
// made one opens again with what it was made of.
// File > Export: the menu entry can be used and writes STEP and IGES, wireframe and curves beside the body.
void export_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    QTemporaryDir folder;
    if (shell == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("export: no shell"));
        return;
    }
    const QString path = folder.filePath(QStringLiteral("export.mlpart"));
    {
        const std::unique_ptr<NgDocument> document = NgDocument::new_part();
        document->command(R"({"cmd":"add_feature","def":{"type":"construction_point","definition":{"type":"fixed","point":[0,0,0]}}})");
        document->command(R"({"cmd":"add_feature","def":{"type":"helix_curve","axis":"z","radius":20,"pitch":5,"revolutions":3}})");
        const QString sketch = QJsonDocument::fromJson(QByteArray::fromStdString(document->command(R"({"cmd":"sketch.create","plane":"xy"})"))).object().value(QStringLiteral("uid")).toString();
        document->command(QStringLiteral(R"({"cmd":"sketch.rectangle","sketch":"%1","mode":"two_point","a":[0,0],"b":[40,30]})").arg(sketch).toStdString());
        const QString region = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toStdString())))
                                   .object().value(QStringLiteral("regions")).toArray().at(0).toObject().value(QStringLiteral("key")).toString();
        const QJsonObject box{{"type", "extrude"}, {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
                              {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}}, {"operation", "new_body"}};
        document->command(QJsonDocument(QJsonObject{{"cmd", "add_feature"}, {"def", box}}).toJson(QJsonDocument::Compact).toStdString());
        document->save_as(path.toStdString());
    }
    run.check(shell->openPath(path), QStringLiteral("export: the part does not open"));
    settle();
    QAction *entry = nullptr;
    for (QAction *action : window->findChildren<QAction *>()) {
        if (action->text() == QLatin1String("E&xport...")) {
            entry = action;
        }
    }
    run.check(entry != nullptr && entry->isEnabled(), QStringLiteral("export: the menu entry is missing or greyed"));
    if (entry == nullptr) {
        return;
    }
    for (int format = 0; format < 2; ++format) {
        entry->trigger();
        settle();
        QDialog *dialog = nullptr;
        for (QDialog *each : window->findChildren<QDialog *>(QStringLiteral("export_dialog"))) {
            if (each->isVisible()) {
                dialog = each;
            }
        }
        run.check(dialog != nullptr, QStringLiteral("export: no window"));
        if (dialog == nullptr) {
            return;
        }
        const QString out = folder.filePath(format == 0 ? QStringLiteral("out.stp") : QStringLiteral("out.igs"));
        dialog->findChildren<QComboBox *>().at(0)->setCurrentIndex(format);
        dialog->findChild<QLineEdit *>()->setText(out);
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        settle();
        run.check(QFileInfo(out).size() > 1000, QStringLiteral("export: %1 is not written").arg(QFileInfo(out).fileName()));
        if (format == 0) {
            QFile file(out);
            run.check(file.open(QIODevice::ReadOnly) && file.readAll().contains("MANIFOLD_SOLID_BREP"), QStringLiteral("export: the STEP file holds no solid"));
        }
    }
    if (auto *mdi = window->findChild<QMdiArea *>(); mdi != nullptr && mdi->activeSubWindow() != nullptr) {
        mdi->activeSubWindow()->close();
    }
    settle();
}

// Trim in the kernel: two crossing walls, and two crossing lines, in every choice of sides.
void trim_kernel_tests(Run &run) {
    const std::unique_ptr<NgDocument> document = NgDocument::new_part();
    const auto command = [&document](const QJsonObject &what) {
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        } catch (const KernelError &error) {
            return QJsonObject{{"error", QString::fromStdString(error.what())}};
        }
    };
    const auto add = [&command](const QJsonObject &def) { return command({{"cmd", "add_feature"}, {"def", def}}); };
    const auto made = [&add](const QJsonObject &def) { return add(def).value(QStringLiteral("uid")).toString(); };
    const auto line = [&made](double x1, double y1, double x2, double y2) {
        return made({{"type", "line"}, {"definition", QJsonObject{{"type", "two_points"}, {"point1", QJsonObject{{"point", QJsonArray{x1, y1, 0}}}},
                                                                 {"point2", QJsonObject{{"point", QJsonArray{x2, y2, 0}}}}}}});
    };
    const auto wall = [&made](const QString &curve) {
        return made({{"type", "curve_extrude"}, {"curve", curve}, {"direction", QJsonObject{{"origin", QJsonArray{0, 0, 0}}, {"direction", QJsonArray{0, 0, 1}}}}, {"distance", 10}});
    };
    const auto bodies = [&document] {
        QHash<QString, double> areas;
        for (const QJsonValue &body : QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})"))).object().value(QStringLiteral("bodies")).toArray()) {
            const QJsonObject o = body.toObject();
            areas.insert(o.value(QStringLiteral("uid")).toString(o.value(QStringLiteral("body")).toString()), o.value(QStringLiteral("area")).toDouble());
        }
        return areas;
    };
    const QString across = line(0, 10, 40, 10), along = line(20, 0, 20, 30), short_one = line(20, 10, 20, 30), away = line(60, 0, 60, 30);
    wall(across);
    wall(along);
    wall(short_one);
    const QStringList walls = bodies().keys();
    QString a, b, stub;
    const QHash<QString, double> three = bodies();
    for (auto it = three.constBegin(); it != three.constEnd(); ++it) {
        if (std::abs(it.value() - 400) < 0.01) {
            a = it.key();
        } else if (std::abs(it.value() - 300) < 0.01) {
            b = it.key();
        } else if (std::abs(it.value() - 200) < 0.01) {
            stub = it.key();
        }
    }
    run.check(!a.isEmpty() && !b.isEmpty() && !stub.isEmpty(), QStringLiteral("trim: the walls are not made (%1)").arg(walls.size()));
    // The areas of the four choices: 20 mm of the first wall either side, 10 or 20 mm of the second.
    const auto check_four = [&](const char *type, const QString &first, const QString &second, const std::function<double(const QJsonObject &)> &size, const QString &what) {
        QList<double> sizes;
        for (int sides = 0; sides < 4; ++sides) {
            const QJsonObject def{{"type", type}, {"first", first}, {"second", second}, {"first_other", (sides & 1) != 0}, {"second_other", (sides & 2) != 0}};
            const QJsonObject answer = add(def);
            run.check(answer.value(QStringLiteral("error")).toString().isEmpty(), QStringLiteral("trim: %1 %2: %3").arg(what).arg(sides).arg(answer.value(QStringLiteral("error")).toString()));
            sizes << size(answer);
            command({{"cmd", "undo"}});
        }
        std::sort(sizes.begin(), sizes.end());
        run.check(sizes.size() == 4 && std::abs(sizes[0] - 300) < 0.1 && std::abs(sizes[1] - 300) < 0.1 && std::abs(sizes[2] - 400) < 0.1 && std::abs(sizes[3] - 400) < 0.1,
                  QStringLiteral("trim: %1 sizes %2 %3 %4 %5").arg(what).arg(sizes.value(0)).arg(sizes.value(1)).arg(sizes.value(2)).arg(sizes.value(3)));
    };
    const auto new_area = [&](const QJsonObject &) {
        const QHash<QString, double> now = bodies();
        double area = 0;
        for (auto it = now.constBegin(); it != now.constEnd(); ++it) {
            area += walls.contains(it.key()) ? 0 : it.value();
        }
        return area;
    };
    check_four("trim", a, b, new_area, QStringLiteral("walls"));
    // The curves' length, read from a wall pulled from the trimmed curve.
    const auto new_length = [&](const QJsonObject &answer) {
        wall(answer.value(QStringLiteral("uid")).toString());
        const double length = new_area({}) / 10 * 10;
        command({{"cmd", "undo"}});
        return length;
    };
    check_four("trim_curve", across, along, new_length, QStringLiteral("lines"));
    // A flat strip narrower than the wavy surface it crosses is continued for the cut: the strip is pulled 8 mm, the wave 20 mm.
    {
        const auto ids = [&bodies] {
            const QStringList keys = bodies().keys();
            return QSet<QString>(keys.constBegin(), keys.constEnd());
        };
        const auto added = [&ids](const QSet<QString> &before) {
            const QSet<QString> fresh = ids() - before;
            return fresh.isEmpty() ? QString() : *fresh.constBegin();
        };
        const QString wave = made({{"type", "spline"}, {"points", QJsonArray{QJsonObject{{"point", QJsonObject{{"point", QJsonArray{100, 0, 0}}}}}, QJsonObject{{"point", QJsonObject{{"point", QJsonArray{112, 12, 0}}}}},
                                                                           QJsonObject{{"point", QJsonObject{{"point", QJsonArray{100, 24, 0}}}}}, QJsonObject{{"point", QJsonObject{{"point", QJsonArray{96, 36, 0}}}}}}}});
        const QString flat = line(80, 12, 140, 12);
        QSet<QString> before = ids();
        made({{"type", "curve_extrude"}, {"curve", wave}, {"direction", QJsonObject{{"origin", QJsonArray{0, 0, 0}}, {"direction", QJsonArray{0, 0, 1}}}}, {"distance", 20}});
        const QString curved = added(before);
        before = ids();
        made({{"type", "curve_extrude"}, {"curve", flat}, {"direction", QJsonObject{{"origin", QJsonArray{0, 0, 0}}, {"direction", QJsonArray{0, 0, 1}}}}, {"distance", 8}});
        const QString strip = added(before);
        for (int sides = 0; sides < 4; ++sides) {
            const QJsonObject answer = add({{"type", "trim"}, {"first", curved}, {"second", strip}, {"first_other", (sides & 1) != 0}, {"second_other", (sides & 2) != 0}});
            run.check(!wave.isEmpty() && !curved.isEmpty() && !strip.isEmpty() && answer.value(QStringLiteral("error")).toString().isEmpty(),
                      QStringLiteral("trim: a narrow strip across a wave, sides %1: %2 (%3 %4 %5)").arg(sides).arg(answer.value(QStringLiteral("error")).toString(), wave, curved, strip));
            command({{"cmd", "undo"}});
        }
    }
    // A surface curved both ways (a spline turned by 90 degrees about a line), crossed by a flat one: wide, so the curved one is
    // continued for the cut, and narrow, so that it cuts and the flat one does the rest.
    {
        const auto ids = [&bodies] {
            const QStringList keys = bodies().keys();
            return QSet<QString>(keys.constBegin(), keys.constEnd());
        };
        const auto pulled = [&](const QString &curve, double height, double z) {
            const QSet<QString> before = ids();
            made({{"type", "curve_extrude"}, {"curve", curve}, {"direction", QJsonObject{{"origin", QJsonArray{0, 0, z}}, {"direction", QJsonArray{0, 0, 1}}}}, {"distance", height}});
            const QSet<QString> fresh = ids() - before;
            return fresh.isEmpty() ? QString() : *fresh.constBegin();
        };
        const auto at = [](double x, double y, double z) { return QJsonObject{{"point", QJsonObject{{"point", QJsonArray{x, y, z}}}}}; };
        const QString profile = made({{"type", "spline"}, {"points", QJsonArray{at(220, 0, 0), at(230, 0, 12), at(222, 0, 24), at(228, 0, 36)}}});
        const QString axis = made({{"type", "line"}, {"definition", QJsonObject{{"type", "two_points"}, {"point1", QJsonObject{{"point", QJsonArray{200, 0, 0}}}},
                                                                               {"point2", QJsonObject{{"point", QJsonArray{200, 0, 40}}}}}}});
        const QSet<QString> before = ids();
        const QJsonObject turned = add({{"type", "curve_revolve"}, {"curve", profile}, {"axis", axis}, {"angle1", "90 deg"}});
        const QSet<QString> fresh = ids() - before;
        const QString dome = fresh.isEmpty() ? QString() : *fresh.constBegin();
        run.check(!dome.isEmpty(), QStringLiteral("trim: the doubly curved surface is not made: %1").arg(turned.value(QStringLiteral("error")).toString()));
        // Upright flat walls along x through the turned surface, pulled along z.
        const QString inner = line(195, 15, 250, 15), outer = line(195, 12, 250, 12);
        const QString wide = pulled(inner, 60, -10), narrow = pulled(outer, 20, 8);
        for (const QString &flat : {wide, narrow}) {
            for (int sides = 0; sides < 4; ++sides) {
                const QJsonObject answer = add({{"type", "trim"}, {"first", dome}, {"second", flat}, {"first_other", (sides & 1) != 0}, {"second_other", (sides & 2) != 0}});
                run.check(answer.value(QStringLiteral("error")).toString().isEmpty(),
                          QStringLiteral("trim: a doubly curved surface and a %1 wall, sides %2: %3").arg(flat == wide ? QStringLiteral("wide") : QStringLiteral("narrow")).arg(sides)
                              .arg(answer.value(QStringLiteral("error")).toString()));
                command({{"cmd", "undo"}});
            }
        }
    }
    // Four lines of a 20 mm square pulled 10 mm, joined and made a solid.
    {
        const auto ids = [&bodies] {
            const QStringList keys = bodies().keys();
            return QSet<QString>(keys.constBegin(), keys.constEnd());
        };
        const QString sides[] = {line(300, 0, 320, 0), line(320, 0, 320, 20), line(320, 20, 300, 20), line(300, 20, 300, 0)};
        QJsonArray elements;
        for (const QString &side : sides) {
            const QSet<QString> before = ids();
            wall(side);
            const QSet<QString> fresh = ids() - before;
            elements.append(QJsonObject{{"body", fresh.isEmpty() ? QString() : *fresh.constBegin()}});
        }
        QSet<QString> before = ids();
        const QJsonObject joined = add({{"type", "join"}, {"elements", elements}});
        QSet<QString> fresh = ids() - before;
        const QString tube = fresh.isEmpty() ? QString() : *fresh.constBegin();
        before = ids();
        const QJsonObject closed = add({{"type", "close_surface"}, {"body", tube}});
        fresh = ids() - before;
        double volume = 0;
        for (const QJsonValue &body : QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})"))).object().value(QStringLiteral("bodies")).toArray()) {
            const QJsonObject o = body.toObject();
            if (!fresh.isEmpty() && o.value(QStringLiteral("uid")).toString(o.value(QStringLiteral("body")).toString()) == *fresh.constBegin()) {
                volume = o.value(QStringLiteral("volume")).toDouble();
            }
        }
        run.check(std::abs(volume - 4000) < 0.01, QStringLiteral("solid from surfaces: four joined walls give %1 mm3 (%2 %3)").arg(volume)
                      .arg(joined.value(QStringLiteral("error")).toString(), closed.value(QStringLiteral("error")).toString()));
    }
    // Neither a wall that only reaches the other nor one away from it is trimmed.
    run.check(!add({{"type", "trim"}, {"first", a}, {"second", stub}}).value(QStringLiteral("error")).toString().isEmpty(),
              QStringLiteral("trim: a wall that only reaches the other is taken"));
    run.check(!add({{"type", "trim_curve"}, {"first", across}, {"second", away}}).value(QStringLiteral("error")).toString().isEmpty(),
              QStringLiteral("trim: lines that do not meet are taken"));
}

// Projection, intersection, boundary and extract (docs/PLAN-0.6.md, step 5): each opens as a panel, makes its feature from
// clicked elements, opens again to edit and goes back by one Undo.
void surface_curve_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    QTemporaryDir folder;
    if (shell == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("surface curves: no shell"));
        return;
    }
    const QString path = folder.filePath(QStringLiteral("surfaces.mlpart"));
    QString box, line, plane, body, top, sheet, sheet_face, axis, circle, outline, joined, cutter, tube;
    {
        const std::unique_ptr<NgDocument> document = NgDocument::new_part();
        const auto command = [&document](const QJsonObject &what) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        };
        const auto ask = [&document](const QString &what) { return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(what.toStdString()))); };
        const QString sketch = command({{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
        command({{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{0, 0}}, {"b", QJsonArray{40, 30}}});
        const QString region = ask(QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch)).object().value(QStringLiteral("regions")).toArray().at(0).toObject().value(QStringLiteral("key")).toString();
        box = command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "extrude"}, {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
                                                                  {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}}, {"operation", "new_body"}}}})
                  .value(QStringLiteral("uid")).toString();
        const auto point = [&command](double x, double y) {
            return command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "construction_point"}, {"definition", QJsonObject{{"type", "fixed"}, {"point", QJsonArray{x, y, 30}}}}}}})
                .value(QStringLiteral("uid")).toString();
        };
        const QString a = point(5, 5), b = point(30, 20);
        line = command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "line"}, {"definition", QJsonObject{{"type", "two_points"}, {"point1", a}, {"point2", b}}}}}}).value(QStringLiteral("uid")).toString();
        plane = command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "construction_plane"}, {"definition", QJsonObject{{"type", "offset"}, {"plane", "xy"}, {"distance", 5}}}}}})
                    .value(QStringLiteral("uid")).toString();
        body = ask(QStringLiteral(R"({"query":"bodies"})")).array().at(0).toObject().value(QStringLiteral("uid")).toString();
        const QJsonDocument faces = ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(body));
        for (const QJsonValue &face : faces.isArray() ? faces.array() : faces.object().value(QStringLiteral("faces")).toArray()) {
            const QJsonArray names = face.toObject().value(QStringLiteral("names")).toArray();
            const QString name = names.isEmpty() ? face.toObject().value(QStringLiteral("name")).toString() : names.at(0).toString();
            if (top.isEmpty() || name.contains(QLatin1String("top"))) {
                top = name;
            }
        }
        if (top.isEmpty()) {
            run.check(false, QStringLiteral("faces: %1").arg(QString::fromUtf8(faces.toJson(QJsonDocument::Compact).left(300))));
        }
        run.check(!box.isEmpty() && !line.isEmpty() && !plane.isEmpty() && !top.isEmpty(), QStringLiteral("surface curves: the part is not made (%1 %2 %3 %4)").arg(box, line, plane, top));
        const QString profile = command({{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
        command({{"cmd", "sketch.rectangle"}, {"sketch", profile}, {"mode", "two_point"}, {"a", QJsonArray{60, 0}}, {"b", QJsonArray{90, 20}}});
        const QString wall = command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "extrude"}, {"surface", true}, {"operation", "new_body"},
                                                                                 {"curves", QJsonObject{{"sketch", profile}, {"curves", QJsonArray{"c1"}}}},
                                                                                 {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}}}}})
                                 .value(QStringLiteral("uid")).toString();
        sheet = wall + QStringLiteral(".b0");
        const QJsonDocument walls = ask(QStringLiteral(R"({"query":"faces","body":"%1"})").arg(sheet));
        for (const QJsonValue &face : walls.isArray() ? walls.array() : walls.object().value(QStringLiteral("faces")).toArray()) {
            const QJsonArray names = face.toObject().value(QStringLiteral("names")).toArray();
            sheet_face = names.isEmpty() ? face.toObject().value(QStringLiteral("name")).toString() : names.at(0).toString();
        }
        const QString c = point(0, 60), d = point(40, 60);
        axis = command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "line"}, {"definition", QJsonObject{{"type", "two_points"}, {"point1", c}, {"point2", d}}}}}}).value(QStringLiteral("uid")).toString();
        circle = command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "circle"}, {"mode", "three_points"},
                                                                     {"points", QJsonArray{QJsonObject{{"point", QJsonArray{100, 0, 0}}}, QJsonObject{{"point", QJsonArray{120, 0, 0}}},
                                                                                           QJsonObject{{"point", QJsonArray{110, 10, 0}}}}}}}})
                     .value(QStringLiteral("uid")).toString();
        const auto segment = [&command, &point](double x1, double y1, double x2, double y2) {
            const QString from = point(x1, y1), to = point(x2, y2);
            return command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "line"}, {"definition", QJsonObject{{"type", "two_points"}, {"point1", from}, {"point2", to}}}}}}).value(QStringLiteral("uid")).toString();
        };
        joined = segment(30, 20, 50, 20);
        cutter = segment(5, 20, 30, 5);
        const QString ring = command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "circle"}, {"mode", "three_points"},
                                                                                  {"points", QJsonArray{QJsonObject{{"point", QJsonArray{300, 0, 0}}}, QJsonObject{{"point", QJsonArray{320, 0, 0}}},
                                                                                                        QJsonObject{{"point", QJsonArray{310, 10, 0}}}}}}}})
                                 .value(QStringLiteral("uid")).toString();
        tube = command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "curve_extrude"}, {"curve", ring}, {"direction", QJsonObject{{"origin", QJsonArray{0, 0, 0}}, {"direction", QJsonArray{0, 0, 1}}}}, {"distance", 10}}}})
                   .value(QStringLiteral("uid")).toString();
        outline = command({{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
        command({{"cmd", "sketch.rectangle"}, {"sketch", outline}, {"mode", "two_point"}, {"a", QJsonArray{200, 0}}, {"b", QJsonArray{230, 20}}});
        document->save_as(path.toStdString());
    }
    run.check(shell->openPath(path), QStringLiteral("surface curves: the part does not open"));
    settle();
    auto *mdi = window->findChild<QMdiArea *>();
    QMdiSubWindow *part = mdi != nullptr ? mdi->activeSubWindow() : nullptr;
    auto *tree = part != nullptr ? part->findChild<NgTreeOverlay *>() : nullptr;
    auto *model = tree != nullptr ? tree->findChild<QStandardItemModel *>() : nullptr;
    auto *viewer = part != nullptr ? part->findChild<NgViewer *>() : nullptr;
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    if (model == nullptr || viewer == nullptr || save == nullptr || undo == nullptr) {
        run.check(false, QStringLiteral("surface curves: no view"));
        return;
    }
    const auto form = [window](const char *name) -> QDialog * {
        const auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
        auto *held = dock != nullptr && !dock->isHidden() ? qobject_cast<QDialog *>(dock->widget()) : nullptr;
        return held != nullptr && !held->isHidden() && held->objectName() == QLatin1String(name) ? held : nullptr;
    };
    const auto features = [&]() -> qsizetype {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray().size();
    };
    const auto row_of = [model](const QString &uid) {
        const QModelIndexList rows = model->match(model->index(0, 0), UidRole, uid, 1, Qt::MatchExactly | Qt::MatchRecursive);
        return rows.isEmpty() ? QModelIndex() : rows.first();
    };
    const auto pick = [&](const QString &uid) {
        if (uid.startsWith(QLatin1String("plane:"))) {   // the origin planes carry their own role in the tree
            tree->select_by_data(PlaneRole, uid.mid(6));
            const QModelIndexList rows = model->match(model->index(0, 0), PlaneRole, uid.mid(6), 1, Qt::MatchExactly | Qt::MatchRecursive);
            emit tree->selection_changed(rows.isEmpty() ? QModelIndex() : rows.first());
        } else {
            tree->select_by_data(UidRole, uid);
        }
        emit tree->selection_changed(row_of(uid));
        settle();
    };
    const auto face = [&](const QString &of, const QString &name) {
        NgViewer::PickedName picked;
        picked.body = of;
        picked.kind = QStringLiteral("face");
        picked.name = name;
        viewer->replay(picked);
        settle();
    };
    // A field of the open panel clicked, so that the next pick goes into it.
    const auto click_field = [window](int which) {
        const auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
        const QList<QLineEdit *> fields = dock != nullptr && dock->widget() != nullptr ? dock->widget()->findChildren<QLineEdit *>(Qt::FindDirectChildrenOnly) : QList<QLineEdit *>();
        if (which < fields.size()) {
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(2, 2), fields[which]->mapToGlobal(QPointF(2, 2)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(fields[which], &press);
        }
        settle();
    };
    const auto menu_entry = [window](const char *text) -> QAction * {
        for (QAction *action : window->findChildren<QAction *>()) {
            if (action->text() == QLatin1String(text)) {
                return action;
            }
        }
        return nullptr;
    };
    for (const char *id : {"surface.project", "surface.intersect", "curve.boundary", "surface.extrude", "surface.revolve", "surface.fill", "surface.solid", "surface.join", "transform.split", "surface.trim"}) {
        QAction *action = action_of(window, QString::fromLatin1(id));
        run.check(action != nullptr && action->isVisible() && action->isEnabled(), QStringLiteral("surface curves: %1 is not offered").arg(QLatin1String(id)));
    }
    struct Case {
        const char *menu;
        const char *panel;
        std::function<void()> picks;
    };
    const std::vector<Case> cases{
        {"Pro&jection...", "project_panel", [&] { pick(line); pick(box); pick(plane); }},
        {"&Intersection...", "intersect_panel", [&] { pick(box); pick(plane); }},
        {"&Boundary...", "boundary_panel", [&] { face(sheet, sheet_face); }},
        {"E&xtract...", "extract_panel", [&] { face(body, top); }},
        {"Extruded S&urface...", "extrude_panel", [&] { emit tree->activated(QModelIndex()); click_field(0); pick(line); click_field(1); pick(QStringLiteral("plane:xy")); }},
        {"Revol&ved Surface...", "revolve_panel", [&] { pick(line); click_field(1); pick(axis); }},
        {"&Fill...", "fill_panel", [&] { pick(circle); }},
        {"&Fill...", "fill_panel", [&] { emit tree->activated(QModelIndex()); pick(outline); }},
        {"&Join...", "join_panel", [&] { pick(line); pick(joined); }},
        {"S&plit...", "split_panel", [&] { pick(line); pick(cutter); }},
        {"&Trim...", "trim_panel", [&] { pick(line); pick(cutter); }},
        {"Solid from Surfaces...", "solid_panel", [&] { pick(tube); }},
    };
    const qsizetype before = features();
    for (const Case &one : cases) {
        const QString label = QLatin1String(one.panel);
        emit tree->selection_changed(QModelIndex());
        viewer->drop_picks();
        settle();
        QAction *entry = menu_entry(one.menu);
        run.check(entry != nullptr && entry->isEnabled(), QStringLiteral("surface curves: the menu entry for %1 is missing or greyed").arg(label));
        if (entry != nullptr) {
            entry->trigger();
        }
        settle();
        QDialog *panel = form(one.panel);
        run.check(panel != nullptr, QStringLiteral("surface curves: %1 does not open").arg(label));
        if (panel == nullptr) {
            continue;
        }
        one.picks();
        if (const QString shots = qEnvironmentVariable("MODELETA_SHOTS"); !shots.isEmpty()) {
            window->grab().save(shots + QLatin1Char('/') + label + QStringLiteral(".png"));
        }
        panel->findChild<QPushButton *>(QStringLiteral("form_ok"))->click();
        settle();
        QString said;
        for (const QLabel *text : panel->findChildren<QLabel *>()) {
            said += text->styleSheet().isEmpty() ? QString() : text->text();
        }
        run.check(form(one.panel) == nullptr && features() == before + 1, QStringLiteral("surface curves: %1 makes nothing on OK: %2").arg(label, said));
        if (QDialog *still = form(one.panel)) {
            still->reject();
            settle();
        }
        if (features() != before + 1) {
            continue;
        }
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray();
        const QModelIndex made = row_of(rows.last().toObject().value(QStringLiteral("uid")).toString());
        run.check(made.isValid(), QStringLiteral("surface curves: what %1 made has no row in the tree").arg(label));
        if (made.isValid()) {
            emit tree->activated(made);
            settle();
            QDialog *again = form(one.panel);
            run.check(again != nullptr, QStringLiteral("surface curves: %1 does not open to edit").arg(label));
            if (again != nullptr) {
                again->reject();
                settle();
            }
        }
        run.check(features() == before + 1, QStringLiteral("surface curves: a cancelled edit of %1 changes the part").arg(label));
        undo->trigger();
        settle();
        run.check(features() == before, QStringLiteral("surface curves: one Undo does not take %1 back").arg(label));
    }
    part->close();
    settle();
}

void curve_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    QTemporaryDir folder;
    if (shell == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("curves: the commands are missing"));
        return;
    }
    const QString path = folder.filePath(QStringLiteral("curves.mlpart"));
    {
        const std::unique_ptr<NgDocument> document = NgDocument::new_part();
        for (const QJsonArray &at : {QJsonArray{0, 0, 0}, QJsonArray{30, 0, 0}, QJsonArray{30, 20, 0}}) {
            const QJsonObject def{{"type", "construction_point"}, {"definition", QJsonObject{{"type", "fixed"}, {"point", at}}}};
            document->command(QJsonDocument(QJsonObject{{"cmd", "add_feature"}, {"def", def}}).toJson(QJsonDocument::Compact).toStdString());
        }
        document->command(R"({"cmd":"add_feature","def":{"type":"line","definition":{"type":"two_points","point1":"F1","point2":"F2"}}})");   // F4: an axis
        document->save_as(path.toStdString());
    }
    run.check(shell->openPath(path), QStringLiteral("curves: the part does not open"));
    settle();
    auto *mdi = window->findChild<QMdiArea *>();
    QMdiSubWindow *part = mdi != nullptr ? mdi->activeSubWindow() : nullptr;
    auto *tree = part != nullptr ? part->findChild<NgTreeOverlay *>() : nullptr;
    auto *model = tree != nullptr ? tree->findChild<QStandardItemModel *>() : nullptr;
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    if (model == nullptr || save == nullptr || undo == nullptr) {
        run.check(false, QStringLiteral("curves: no tree"));
        return;
    }
    const auto form = [window](const char *name) -> QDialog * {
        const auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
        auto *held = dock != nullptr && !dock->isHidden() ? qobject_cast<QDialog *>(dock->widget()) : nullptr;
        return held != nullptr && !held->isHidden() && held->objectName() == QLatin1String(name) ? held : nullptr;
    };
    const auto features = [&]() -> qsizetype {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(path.toStdString());
        return QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"timeline"})"))).object().value(QStringLiteral("features")).toArray().size();
    };
    const auto row_of = [model](const QString &uid) {
        const QModelIndexList rows = model->match(model->index(0, 0), Qt::UserRole + 1, uid, 1, Qt::MatchExactly | Qt::MatchRecursive);
        return rows.isEmpty() ? QModelIndex() : rows.first();
    };
    const auto pick = [&](const QString &uid) {
        if (uid.startsWith(QLatin1String("plane:"))) {   // a row of the origin's planes
            const QModelIndexList rows = model->match(model->index(0, 0), PlaneRole, uid.mid(6), 1, Qt::MatchExactly | Qt::MatchRecursive);
            tree->select_by_data(PlaneRole, uid.mid(6));
            emit tree->selection_changed(rows.isEmpty() ? QModelIndex() : rows.first());
            settle();
            return;
        }
        tree->select_by_data(Qt::UserRole + 1, uid);
        emit tree->selection_changed(row_of(uid));
        settle();
    };
    const auto menu_entry = [window](const char *text) -> QAction * {
        for (QAction *action : window->findChildren<QAction *>()) {
            if (action->text() == QLatin1String(text)) {
                return action;
            }
        }
        return nullptr;
    };
    for (const char *id : {"curve.point", "curve.line", "curve.circle", "curve.spline", "curve.helix"}) {
        QAction *action = action_of(window, QString::fromLatin1(id));
        run.check(action != nullptr && action->isVisible() && action->isEnabled(), QStringLiteral("curves: %1 is not offered").arg(QLatin1String(id)));
    }
    for (const char *text : {"&Point...", "&Line...", "Pol&yline...", "&Circle...", "&Spline...", "&Helix...", "Spi&ral..."}) {
        const QAction *entry = menu_entry(text);
        run.check(entry != nullptr && entry->isEnabled(), QStringLiteral("curves: the menu entry %1 is missing or greyed").arg(QLatin1String(text)));
    }
    struct Case {
        const char *menu;
        const char *panel;
        int type;                // the row of the panel's type list, -1: none
        QStringList picks;
    };
    const std::vector<Case> cases{{"&Point...", "point_panel", -1, {}},
                                  {"&Line...", "line_panel", -1, {QStringLiteral("F1"), QStringLiteral("F2")}},
                                  {"Pol&yline...", "polyline_panel", -1, {QStringLiteral("F1"), QStringLiteral("F2"), QStringLiteral("F3")}},
                                  {"&Circle...", "circle_panel", 3, {QStringLiteral("F1"), QStringLiteral("F2"), QStringLiteral("F3")}},
                                  {"&Spline...", "spline_panel", -1, {QStringLiteral("F1"), QStringLiteral("F2"), QStringLiteral("F3")}},
                                  {"&Helix...", "helix_panel", -1, {QStringLiteral("F3"), QStringLiteral("F4")}},
                                  {"Spi&ral...", "spiral_panel", -1, {QStringLiteral("plane:xy")}}};
    for (const Case &one : cases) {
        const QString label = QLatin1String(one.panel);
        // Nothing selected before the command: a selected element would go into the panel's first field.
        emit tree->selection_changed(QModelIndex());
        if (auto *viewer = part->findChild<NgViewer *>()) {
            viewer->drop_picks();
        }
        settle();
        if (QAction *entry = menu_entry(one.menu)) {
            entry->trigger();
        }
        settle();
        QDialog *panel = form(one.panel);
        run.check(panel != nullptr, QStringLiteral("curves: %1 does not open").arg(label));
        if (panel == nullptr) {
            continue;
        }
        if (one.type >= 0) {
            if (auto *type = panel->findChild<QComboBox *>()) {
                type->setCurrentIndex(one.type);
                settle();
            }
        }
        for (const QString &uid : one.picks) {
            pick(uid);
        }
        if (const QString shots = qEnvironmentVariable("MODELETA_SHOTS"); !shots.isEmpty()) {
            window->grab().save(shots + QLatin1Char('/') + label + QStringLiteral(".png"));
        }
        if (auto *ok = panel->findChild<QPushButton *>(QStringLiteral("form_ok"))) {
            ok->click();
        }
        settle();
        run.check(form(one.panel) == nullptr && features() == 5, QStringLiteral("curves: %1 makes nothing on OK").arg(label));
        if (QDialog *still = form(one.panel)) {
            still->reject();
            settle();
        }
        // The made one opens again in its panel.
        const QModelIndex made = row_of(QStringLiteral("F5"));
        run.check(made.isValid(), QStringLiteral("curves: what %1 made has no row in the tree").arg(label));
        if (made.isValid()) {
            emit tree->activated(made);
            settle();
            QDialog *again = form(one.panel);
            run.check(again != nullptr, QStringLiteral("curves: %1 does not open to edit").arg(label));
            if (again != nullptr) {
                again->reject();
                settle();
            }
        }
        run.check(features() == 5, QStringLiteral("curves: a cancelled edit of %1 changes the part").arg(label));
        undo->trigger();
        settle();
        run.check(features() == 4, QStringLiteral("curves: one Undo does not take %1 back").arg(label));
    }
    part->close();
    settle();
}

// A circle drawn through the corners of a body: a click on a corner takes the corner, not the circle. It needs a 3D view
// that renders, so it is left out where there is none (the offscreen run).
void corner_over_curve_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    QTemporaryDir folder;
    if (shell == nullptr || !folder.isValid() || QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return;
    }
    const QString path = folder.filePath(QStringLiteral("corner.mlpart"));
    {
        const std::unique_ptr<NgDocument> document = NgDocument::new_part();
        const auto command = [&document](const QJsonObject &what) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(document->command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
        };
        const QString sketch = command({{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
        command({{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{0, 0}}, {"b", QJsonArray{40, 30}}});
        const QString region = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(
                                   QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toStdString())))
                                   .object().value(QStringLiteral("regions")).toArray().at(0).toObject().value(QStringLiteral("key")).toString();
        command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "extrude"},
                                                            {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
                                                            {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}},
                                                            {"operation", "new_body"}}}});
        const QJsonArray corners{QJsonObject{{"point", QJsonArray{0, 0, 10}}}, QJsonObject{{"point", QJsonArray{40, 0, 10}}},
                                 QJsonObject{{"point", QJsonArray{40, 30, 10}}}};
        run.check(command({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "circle"}, {"mode", "three_points"}, {"points", corners}}}})
                          .value(QStringLiteral("error")).toString().isEmpty(),
                  QStringLiteral("corner: no circle through the corners"));
        const QString outline = command({{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
        command({{"cmd", "sketch.rectangle"}, {"sketch", outline}, {"mode", "two_point"}, {"a", QJsonArray{70, 0}}, {"b", QJsonArray{100, 20}}});
        document->save_as(path.toStdString());
    }
    window->show();   // the 3D view comes to life only in a window on the screen
    settle();
    run.check(shell->openPath(path), QStringLiteral("corner: the part does not open"));
    settle();
    auto *mdi = window->findChild<QMdiArea *>();
    QMdiSubWindow *part = mdi != nullptr ? mdi->activeSubWindow() : nullptr;
    auto *viewer = part != nullptr ? part->findChild<NgViewer *>() : nullptr;
    QAction *line = action_of(window, QStringLiteral("curve.line"));
    if (viewer == nullptr || line == nullptr) {
        run.check(false, QStringLiteral("corner: no view"));
        return;
    }
    line->trigger();
    settle();
    viewer->fit_all();
    settle();
    const auto send = [viewer](QEvent::Type type, const QPoint &at, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, QPointF(at), QPointF(viewer->mapToGlobal(at)), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(viewer, &event);
        settle();
    };
    const auto *dock = window->findChild<QDockWidget *>(QStringLiteral("form_panel"));
    for (const std::array<double, 3> &corner : {std::array<double, 3>{0, 0, 10}, std::array<double, 3>{40, 0, 10}}) {
        const QPoint at = viewer->window_of(corner[0], corner[1], corner[2]);
        send(QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton);
        send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
    }
    int corners = 0;
    QStringList held{QStringLiteral("view %1x%2, corner at %3,%4").arg(viewer->width()).arg(viewer->height()).arg(viewer->window_of(0, 0, 10).x()).arg(viewer->window_of(0, 0, 10).y())};
    if (dock != nullptr && dock->widget() != nullptr) {
        for (const QLineEdit *edit : dock->widget()->findChildren<QLineEdit *>()) {
            corners += QRegularExpression(QStringLiteral("^Vertex \\d+$")).match(edit->text()).hasMatch() ? 1 : 0;
            if (!edit->text().isEmpty()) {
                held << edit->text();
            }
        }
    }
    run.check(corners == 2, QStringLiteral("corner: the corners under a circle are not picked: %1").arg(held.join(QLatin1String(" | "))));
    if (auto *form = dock != nullptr ? qobject_cast<QDialog *>(dock->widget()) : nullptr) {
        form->reject();
    }
    settle();
    // A sketch is taken by a click on one of its curves, not only in the tree.
    for (QAction *action : window->findChildren<QAction *>()) {
        if (action->text() == QLatin1String("&Fill...")) {
            action->trigger();
            settle();
            const QPoint at = viewer->window_of(85, 0, 0);
            send(QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton);
            send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
            const auto *table = dock != nullptr && dock->widget() != nullptr ? dock->widget()->findChild<QTableWidget *>() : nullptr;
            run.check(table != nullptr && table->rowCount() == 1 && table->item(0, 1)->text().startsWith(QLatin1String("Sketch")),
                      QStringLiteral("fill: a click on a sketch's curve does not take the sketch"));
            if (auto *form = dock != nullptr ? qobject_cast<QDialog *>(dock->widget()) : nullptr) {
                form->reject();
            }
            settle();
            break;
        }
    }
    // The same corner in a polyline's list: its place, short enough for the panel.
    if (QAction *polyline = [window]() -> QAction * {
            for (QAction *action : window->findChildren<QAction *>()) {
                if (action->text() == QLatin1String("Pol&yline...")) {
                    return action;
                }
            }
            return nullptr;
        }()) {
        polyline->trigger();
        settle();
        const QPoint at = viewer->window_of(0, 0, 10);
        send(QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton);
        send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
        auto *form = dock != nullptr ? qobject_cast<QDialog *>(dock->widget()) : nullptr;
        const auto *table = form != nullptr ? form->findChild<QTableWidget *>() : nullptr;
        const QString listed = table != nullptr && table->rowCount() > 0 ? table->item(0, 1)->text() : QString();
        run.check(QRegularExpression(QStringLiteral("^Vertex \\d+$")).match(listed).hasMatch(), QStringLiteral("corner: the polyline lists the corner as '%1'").arg(listed));
        // A click on the row marks its point in the view.
        if (auto *rows = form != nullptr ? form->findChild<QTableWidget *>() : nullptr; rows != nullptr && rows->rowCount() > 0) {
            rows->selectRow(0);
            settle();
            QEventLoop blinked;   // the mark blinks first, then stays
            QTimer::singleShot(1300, &blinked, &QEventLoop::quit);
            blinked.exec();
            run.check(viewer->end_mark_count() == 1, QStringLiteral("corner: the marked row of the polyline lights no point"));
        }
        if (const QString shots = qEnvironmentVariable("MODELETA_SHOTS"); !shots.isEmpty()) {
            window->grab().save(shots + QStringLiteral("/polyline_corner.png"));
        }
        if (form != nullptr) {
            form->reject();
        }
        settle();
    }
    if (QAction *save = action_of(window, QStringLiteral("file.save"))) {
        save->trigger();   // else closing asks whether to save, and the test would stand there
        settle();
    }
    part->close();
    settle();
}

// A body copied out of one part of an assembly and pasted into another, both edited in the assembly: it comes where the
// assembly has it, with its history or as a result, one Undo each.
void assembly_copy_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    QAction *save = action_of(window, QStringLiteral("file.save"));
    QAction *undo = action_of(window, QStringLiteral("edit.undo"));
    QTemporaryDir folder;
    if (shell == nullptr || mdi == nullptr || save == nullptr || undo == nullptr || !folder.isValid()) {
        run.check(false, QStringLiteral("assembly copy: the commands are missing"));
        return;
    }
    const QString alpha = folder.filePath(QStringLiteral("Alpha.mlpart"));
    const QString beta = folder.filePath(QStringLiteral("Beta.mlpart"));
    const QString whole = folder.filePath(QStringLiteral("Both.mlasm"));
    const auto command = [](NgDocument &document, const QJsonObject &what) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(document.command(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
    };
    const auto block = [&](const QString &file, double side) {
        const std::unique_ptr<NgDocument> document = NgDocument::new_part();
        const QString sketch = command(*document, {{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
        command(*document, {{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{0, 0}}, {"b", QJsonArray{side, side}}});
        const QString region = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(
                                   QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toStdString())))
                                   .object().value(QStringLiteral("regions")).toArray().at(0).toObject().value(QStringLiteral("key")).toString();
        const QJsonObject def{{"type", "extrude"},
                              {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
                              {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}},
                              {"operation", "new_body"}};
        const QString uid = command(*document, {{"cmd", "add_feature"}, {"def", def}}).value(QStringLiteral("uid")).toString();
        document->save_as(file.toStdString());
        return uid + QStringLiteral(".b0");
    };
    const QString body = block(alpha, 20);
    block(beta, 30);
    {
        const std::unique_ptr<NgDocument> product = NgDocument::new_product();
        command(*product, {{"cmd", "insert_component"}, {"path", alpha}, {"link", true}, {"name", "Alpha"}});
        command(*product, {{"cmd", "insert_component"}, {"path", beta}, {"link", true}, {"name", "Beta"},
                           {"transform", QJsonObject{{"translation", QJsonArray{50, 50, -30}}}}});
        product->save_as(whole.toStdString());
    }
    run.check(shell->openPath(whole), QStringLiteral("assembly copy: the assembly does not open"));
    settle();
    QMdiSubWindow *assembly = mdi->activeSubWindow();
    auto *tree = assembly != nullptr ? assembly->findChild<NgTreeOverlay *>() : nullptr;
    auto *model = tree != nullptr ? tree->findChild<QStandardItemModel *>() : nullptr;
    if (model == nullptr) {
        run.check(false, QStringLiteral("assembly copy: no tree"));
        return;
    }
    const auto row = [model](int role, const QString &value, Qt::MatchFlags how) {
        const QModelIndexList rows = model->match(model->index(0, 0), role, value, 1, how | Qt::MatchRecursive);
        return rows.isEmpty() ? QModelIndex() : rows.first();
    };
    const auto edit = [&](const char *part) {
        const QModelIndex found = row(Qt::DisplayRole, QLatin1String(part), Qt::MatchContains);
        run.check(found.isValid(), QStringLiteral("assembly copy: no row of %1").arg(QLatin1String(part)));
        if (found.isValid()) {
            emit tree->activated(found);   // the double-click: the part is edited in the assembly
            settle();
        }
    };
    const auto click = [&](const QString &uid) {
        const QModelIndex found = uid.isEmpty() ? QModelIndex() : row(Qt::UserRole + 1, uid, Qt::MatchExactly);
        tree->select_by_data(Qt::UserRole + 1, uid);
        emit tree->selection_changed(found);
        settle();
    };
    const auto entry = [window](const char *text) -> QAction * {
        for (QAction *action : window->findChildren<QAction *>()) {
            if (action->text() == QLatin1String(text)) {
                return action;
            }
        }
        return nullptr;
    };
    // Beta as its file has it: how many bodies, and where the copied 20 x 20 x 10 block lies.
    const auto check = [&](const char *what, bool pasted) {
        save->trigger();
        settle();
        const std::unique_ptr<NgDocument> document = NgDocument::open(beta.toStdString());
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})")))
                                    .object().value(QStringLiteral("bodies")).toArray();
        QString seen;
        bool placed = false;
        for (const QJsonValue &one : rows) {
            const double volume = one.toObject().value(QStringLiteral("volume")).toDouble();
            const QJsonArray c = one.toObject().value(QStringLiteral("center_of_mass")).toArray();
            seen += QStringLiteral(" %1 at %2,%3,%4").arg(volume, 0, 'f', 0).arg(c.at(0).toDouble()).arg(c.at(1).toDouble()).arg(c.at(2).toDouble());
            placed = placed || (std::abs(volume - 4000.0) < 0.5 && std::abs(c.at(0).toDouble() + 40.0) < 1e-6
                                && std::abs(c.at(1).toDouble() + 40.0) < 1e-6 && std::abs(c.at(2).toDouble() - 35.0) < 1e-6);
        }
        run.check(rows.size() == (pasted ? 2 : 1) && placed == pasted, QStringLiteral("assembly copy: %1:%2").arg(QLatin1String(what), seen));
    };
    QAction *copy = entry("&Copy");
    QAction *paste = entry("&Paste");
    QAction *special = entry("Paste &Special...");
    if (copy == nullptr || paste == nullptr || special == nullptr) {
        run.check(false, QStringLiteral("assembly copy: no Copy or Paste"));
        return;
    }
    edit("Alpha");
    click(body);
    copy->trigger();
    settle();
    edit("Beta");
    click(QString());
    paste->trigger();
    settle();
    check("Paste into the other part", true);
    undo->trigger();
    settle();
    check("one Undo of it", false);
    QTimer::singleShot(200, window, [] {
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (auto *dialog = qobject_cast<QDialog *>(top); dialog != nullptr && dialog->objectName() == QLatin1String("paste_special")) {
                dialog->accept();   // as it opens: As Result
            }
        }
    });
    special->trigger();
    settle();
    check("Paste Special as a result into the other part", true);
    undo->trigger();
    settle();
    check("one Undo of that", false);
    // With Link: the copy follows its source.
    QTimer::singleShot(200, window, [] {
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (auto *dialog = qobject_cast<QDialog *>(top); dialog != nullptr && dialog->objectName() == QLatin1String("paste_special")) {
                if (auto *list = dialog->findChild<QListWidget *>()) {
                    list->setCurrentRow(1);   // As Result With Link
                }
                dialog->accept();
            }
        }
    });
    special->trigger();
    settle();
    check("Paste Special with link into the other part", true);
    QTimer::singleShot(200, window, [] {
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (auto *box = qobject_cast<QMessageBox *>(top); box != nullptr && box->isVisible()) {
                if (QAbstractButton *discard = box->button(QMessageBox::Discard)) {
                    discard->click();   // "has changed. Save it?"
                } else if (QAbstractButton *no = box->button(QMessageBox::No)) {
                    no->click();
                }
            }
        }
    });
    assembly->close();
    settle();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);   // the window really goes before its file is opened again
    settle();
    // The source made half as tall again while the assembly is closed; Update of the assembly brings the copy to it.
    {
        const std::unique_ptr<NgDocument> source = NgDocument::open(alpha.toStdString());
        const QString uid = body.section(QLatin1Char('.'), 0, 0);
        QJsonObject def = QJsonDocument::fromJson(QByteArray::fromStdString(source->query(QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toStdString())))
                              .object().value(QStringLiteral("def")).toObject();
        def.insert(QStringLiteral("extent"), QJsonObject{{"type", "distance"}, {"distance", 15}});
        command(*source, {{"cmd", "edit_feature"}, {"uid", uid}, {"def", def}});
        source->save_as(alpha.toStdString());
    }
    QAction *update = entry("&Update");
    QAction *links = entry("Lin&ks...");
    run.check(update != nullptr && update->isEnabled() && links != nullptr && links->isEnabled(), QStringLiteral("assembly copy: Update or Links is greyed"));
    run.check(shell->openPath(whole), QStringLiteral("assembly copy: the assembly does not open again"));
    settle();
    QMdiSubWindow *again = mdi->activeSubWindow();
    if (update != nullptr) {
        update->trigger();
        settle();
    }
    {
        const std::unique_ptr<NgDocument> document = NgDocument::open(beta.toStdString());
        const QJsonArray rows = QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"properties"})")))
                                    .object().value(QStringLiteral("bodies")).toArray();
        QString seen;
        bool followed = false;
        for (const QJsonValue &one : rows) {
            const double volume = one.toObject().value(QStringLiteral("volume")).toDouble();
            const QJsonArray c = one.toObject().value(QStringLiteral("center_of_mass")).toArray();
            seen += QStringLiteral(" %1 at %2,%3,%4").arg(volume, 0, 'f', 0).arg(c.at(0).toDouble()).arg(c.at(1).toDouble()).arg(c.at(2).toDouble());
            followed = followed || (std::abs(volume - 6000.0) < 0.5 && std::abs(c.at(0).toDouble() + 40.0) < 1e-6
                                    && std::abs(c.at(1).toDouble() + 40.0) < 1e-6 && std::abs(c.at(2).toDouble() - 37.5) < 1e-6);
        }
        run.check(rows.size() == 2 && followed, QStringLiteral("assembly copy: Update after the source changed:%1").arg(seen));
    }
    if (again != nullptr) {
        QTimer::singleShot(200, window, [] {
            for (QWidget *top : QApplication::topLevelWidgets()) {
                if (auto *box = qobject_cast<QMessageBox *>(top); box != nullptr && box->isVisible()) {
                    if (QAbstractButton *discard = box->button(QMessageBox::Discard)) {
                        discard->click();
                    }
                }
            }
        });
        again->close();
        settle();
    }
}

void view_sketch_tests(Run &run) {
    const auto made = NgDocument::new_part();
    NgDocument &document = *made;
    const auto say = [&](const char *command) { return QString::fromStdString(document.command(command)); };
    say(R"({"cmd":"add_drawing"})");
    say(R"({"cmd":"add_drawing_view","drawing":"D1","type":"base","subject":{"type":"empty"},"scale":"2:1","at":[150,100]})");
    NgDrawingStage stage(&document, QStringLiteral("test"));
    stage.resize(1000, 700);
    stage.show();
    stage.open(QStringLiteral("D1"));
    settle();
    NgViewSketch *view = NgViewSketch::attach(stage, document);
    QString told;
    stage.status = [&](const QString &text) { told = text; };
    const bool opened = view->open(1);
    settle();
    run.check(opened && view->sketcher() != nullptr && view->surface() != nullptr,
              QStringLiteral("view sketch: the sketcher does not open in the view: %1").arg(told));
    if (view->sketcher() == nullptr || view->surface() == nullptr) {
        return;
    }
    view->sketcher()->set_tool(NgSketcher::Tool::Line);   // (the toolbar picks the tool in the program)
    QWidget *sheet = view->surface()->widget();
    const auto send = [&](QEvent::Type type, double u, double v, Qt::MouseButton button, Qt::MouseButtons buttons) {
        const QPointF at = view->surface()->to_widget(u, v);
        QMouseEvent event(type, at, sheet->mapToGlobal(at), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(sheet, &event);
    };
    const auto click = [&](double u, double v) {
        send(QEvent::MouseMove, u, v, Qt::NoButton, Qt::NoButton);
        send(QEvent::MouseButtonPress, u, v, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, u, v, Qt::LeftButton, Qt::NoButton);
        settle();
    };
    click(10, 10);
    click(30, 10.2);
    click(30, 30);   // the chain goes on: the view gets a box to double-click
    const QString sketch = QString::fromStdString(document.query(R"({"query":"sketch","uid":"F999999"})"));
    run.check(sketch.contains(QStringLiteral("\"type\":\"line\"")) && sketch.contains(QStringLiteral("horizontal")),
              QStringLiteral("view sketch: the line is not in the layer: %1 %2").arg(told, sketch.left(200)));
    // The classic zoom: the middle button held, the left one clicked, then the mouse drawn up.
    {
        const double before = view->surface()->sketch_scale();
        const QPointF middle = QRectF(sheet->rect()).center();
        const auto mouse = [&](QEvent::Type type, const QPointF &at, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent event(type, at, sheet->mapToGlobal(at), button, buttons, Qt::NoModifier);
            QApplication::sendEvent(sheet, &event);
        };
        mouse(QEvent::MouseButtonPress, middle, Qt::MiddleButton, Qt::MiddleButton);
        mouse(QEvent::MouseButtonPress, middle, Qt::LeftButton, Qt::MiddleButton | Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, middle, Qt::LeftButton, Qt::MiddleButton);
        mouse(QEvent::MouseMove, middle - QPointF(0, 60), Qt::NoButton, Qt::MiddleButton);
        mouse(QEvent::MouseButtonRelease, middle - QPointF(0, 60), Qt::MiddleButton, Qt::NoButton);
        settle();
        run.check(!NgMouseScheme::load().classic() || view->surface()->sketch_scale() < before * 0.9,
                  QStringLiteral("view sketch: the classic zoom does not reach the sheet"));
    }
    const QPointF inside = view->surface()->to_widget(18, 20);
    view->close();
    settle();
    // A double click on the view only makes it the active one: the sketch is not opened by it (27. 12., the user).
    {
        const auto mouse = [&](QEvent::Type type, Qt::MouseButtons buttons) {
            QMouseEvent event(type, inside, sheet->mapToGlobal(inside), Qt::LeftButton, buttons, Qt::NoModifier);
            QApplication::sendEvent(sheet, &event);
        };
        mouse(QEvent::MouseButtonPress, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, Qt::NoButton);
        mouse(QEvent::MouseButtonDblClick, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, Qt::NoButton);
        settle();
        run.check(view->sketcher() == nullptr, QStringLiteral("view sketch: a double click must not open the sketch"));
    }
    const QString drawn = QString::fromStdString(document.query(R"({"query":"drawing","drawing":"D1"})"));
    run.check(view->sketcher() == nullptr && drawn.contains(QStringLiteral("\"sketches\"")),
              QStringLiteral("view sketch: the layer is not in the drawing after Done"));
}

// A view of a box in its sketch: a click takes the box's corner and holds it, an edge is projected as an auxiliary line.
void view_edge_tests(Run &run) {
    const auto made = NgDocument::new_part();
    NgDocument &document = *made;
    const auto say = [&](const QJsonObject &command) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(
            document.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
    };
    const QString sketch = say({{"cmd", "sketch.create"}, {"plane", "xy"}}).value(QStringLiteral("uid")).toString();
    say({{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{0, 0}}, {"b", QJsonArray{100, 60}}});
    const QString region = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(
        QJsonDocument(QJsonObject{{"query", "sketch"}, {"uid", sketch}}).toJson(QJsonDocument::Compact).toStdString())))
        .object().value(QStringLiteral("regions")).toArray().at(0).toObject().value(QStringLiteral("key")).toString();
    say({{"cmd", "add_feature"}, {"def", QJsonObject{{"type", "extrude"}, {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", region}}}},
        {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}}, {"flip", false}, {"operation", "new_body"}}}});
    const QString drawing = say({{"cmd", "add_drawing"}, {"size", "A4"}}).value(QStringLiteral("drawing")).toString();
    say({{"cmd", "add_drawing_view"}, {"drawing", drawing}, {"type", "base"}, {"scale", "1:1"},
         {"direction", QJsonObject{{"toward_eye", QJsonArray{0, 0, 1}}, {"up", QJsonArray{0, 1, 0}}}}, {"at", QJsonArray{130, 100}}});
    NgDrawingStage stage(&document, QStringLiteral("edges"));
    stage.resize(1100, 800);
    stage.show();
    stage.open(drawing);
    settle();
    NgViewSketch *view = NgViewSketch::attach(stage, document);
    QString told;
    stage.status = [&](const QString &text) { told = text; };
    run.check(view->open(1) && view->sketcher() != nullptr, QStringLiteral("view edges: the sketcher does not open: %1").arg(told));
    if (view->sketcher() == nullptr) {
        return;
    }
    view->sketcher()->set_tool(NgSketcher::Tool::Line);
    QWidget *sheet = view->surface()->widget();
    const auto click = [&](double u, double v) {
        const QPointF at = view->surface()->to_widget(u, v);
        const auto mouse = [&](QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent event(type, at, sheet->mapToGlobal(at), button, buttons, Qt::NoModifier);
            QApplication::sendEvent(sheet, &event);
        };
        mouse(QEvent::MouseMove, Qt::NoButton, Qt::NoButton);
        mouse(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
        settle();
    };
    const auto read = [&] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"sketch","uid":"F999999"})"))).object();
    };
    click(100.8, 59.5);   // beside the box's corner
    click(130, 85);
    bool corner = false;
    for (const QJsonValue &value : read().value(QStringLiteral("entities")).toArray()) {
        const QJsonObject point = value.toObject();
        const QJsonArray at = point.value(QStringLiteral("at")).toArray();
        corner = corner || (std::abs(at.at(0).toDouble() - 100) < 1e-6 && std::abs(at.at(1).toDouble() - 60) < 1e-6
                            && point.value(QStringLiteral("fixed")).toBool());
    }
    run.check(corner, QStringLiteral("view edges: the line does not start at the view's corner, held there: %1 %2")
                          .arg(told, QString::fromUtf8(QJsonDocument(read()).toJson(QJsonDocument::Compact)).left(600)));
    view->sketcher()->set_tool(NgSketcher::Tool::ProjectEdge);
    const int before = read().value(QStringLiteral("entities")).toArray().size();
    const QString text_before = QString::fromUtf8(QJsonDocument(read()).toJson(QJsonDocument::Compact));
    click(40, 0.4);   // beside the lower edge
    const QString text_after = QString::fromUtf8(QJsonDocument(read()).toJson(QJsonDocument::Compact));
    run.check(text_after.count(QStringLiteral("\"type\":\"line\"")) == text_before.count(QStringLiteral("\"type\":\"line\"")) + 1
                  && text_after.contains(QStringLiteral("\"construction\":true")),
              QStringLiteral("view edges: the edge is not projected (%1): %2 %3").arg(before).arg(told, text_after.left(600)));
    // Without an active view the drawing goes onto the sheet itself, and takes a view's corner from there.
    view->close();
    settle();
    const bool on_sheet = view->open(0) && view->sketcher() != nullptr;
    run.check(on_sheet, QStringLiteral("sheet drawing: the sketcher does not open: %1").arg(told));
    if (on_sheet) {
        view->sketcher()->set_tool(NgSketcher::Tool::Line);
        sheet = view->surface()->widget();
        click(20, 20);
        click(60, 45);
        const QJsonArray entities = read().value(QStringLiteral("entities")).toArray();
        run.check(entities.size() == 3, QStringLiteral("sheet drawing: the line is not on the sheet: %1").arg(told));
        // A colour chosen in the graphic bar is the colour of the next line, on the screen too.
        NgDrawingStage *stage = view->stage();
        stage->set_color(QColor(220, 0, 0));
        view->pen_changed();
        sheet = view->surface()->widget();
        click(100, 100);
        click(190, 100);
        view->sketcher()->set_tool(NgSketcher::Tool::Select);
        settle();
        const QImage shot = sheet->grab().toImage();
        int red = 0;
        for (int y = 0; y < shot.height(); ++y) {
            for (int x = 0; x < shot.width(); ++x) {
                const QColor c = shot.pixelColor(x, y);
                red += c.red() > 170 && c.green() < 90 && c.blue() < 90 ? 1 : 0;
            }
        }
        run.check(red > 50, QStringLiteral("sheet drawing: the line is not drawn in the chosen colour (%1 red pixels)").arg(red));
        // Picked, it takes another colour.
        click(120, 100);   // (its middle carries the H sign)
        run.check(view->sketcher()->selected_curves().size() == 1, QStringLiteral("sheet drawing: the line is not picked: %1").arg(told));
        stage->set_color(QColor(0, 0, 220));
        view->pen_changed();
        view->pen_to_selection(NgViewSketch::Pen::Color);
        view->sketcher()->select_items({});
        settle();
        const QImage after = sheet->grab().toImage();
        int blue = 0;
        for (int y = 0; y < after.height(); ++y) {
            for (int x = 0; x < after.width(); ++x) {
                const QColor c = after.pixelColor(x, y);
                blue += c.blue() > 170 && c.red() < 90 && c.green() < 90 ? 1 : 0;
            }
        }
        run.check(blue > 50, QStringLiteral("sheet drawing: the picked line is not recoloured (%1 blue pixels): %2").arg(blue).arg(told));
        // A window dragged over them picks them all, and all take the colour.
        const auto mouse = [&](QEvent::Type type, double u, double v, Qt::MouseButton button, Qt::MouseButtons held) {
            const QPointF at = view->surface()->to_widget(u, v);
            QMouseEvent event(type, at, sheet->mapToGlobal(at), button, held, Qt::NoModifier);
            QApplication::sendEvent(sheet, &event);
            settle();
        };
        mouse(QEvent::MouseButtonPress, 5, 5, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseMove, 120, 80, Qt::NoButton, Qt::LeftButton);
        mouse(QEvent::MouseMove, 240, 160, Qt::NoButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, 240, 160, Qt::LeftButton, Qt::NoButton);
        const qsizetype picked = view->sketcher()->selected_curves().size();
        run.check(picked == 3, QStringLiteral("sheet drawing: the window picked %1 lines of 3").arg(picked));
        stage->set_color(QColor(0, 160, 0));
        view->pen_to_selection(NgViewSketch::Pen::Color);
        view->sketcher()->select_items({});
        settle();
        const QImage all = sheet->grab().toImage();
        int still = 0, green = 0;
        for (int y = 0; y < all.height(); ++y) {
            for (int x = 0; x < all.width(); ++x) {
                const QColor c = all.pixelColor(x, y);
                still += c.blue() > 170 && c.red() < 90 && c.green() < 90 ? 1 : 0;
                green += c.green() > 120 && c.red() < 90 && c.blue() < 90 ? 1 : 0;
            }
        }
        run.check(still == 0 && green > 100,
                  QStringLiteral("sheet drawing: not every picked line was recoloured (%1 blue, %2 green pixels)").arg(still).arg(green));
        // A spline is drawn on the sheet like any other curve (the print has it, not only the screen while drawing).
        stage->set_color(QColor(220, 0, 0));
        view->pen_changed();
        view->sketcher()->set_tool(NgSketcher::Tool::Spline);
        click(120, 160);
        click(150, 140);
        click(180, 160);
        click(220, 130);
        view->sketcher()->finish_drawing();
        view->sketcher()->set_tool(NgSketcher::Tool::Select);
        settle();
        const QImage curved = sheet->grab().toImage();
        int printed = 0;
        for (int y = 0; y < curved.height(); ++y) {
            for (int x = 0; x < curved.width(); ++x) {
                const QColor c = curved.pixelColor(x, y);
                printed += c.red() > 170 && c.green() < 90 && c.blue() < 90 ? 1 : 0;
            }
        }
        run.check(printed > 100, QStringLiteral("sheet drawing: the spline is not on the sheet (%1 red pixels): %2").arg(printed).arg(told));
        // Copied on the sheet, pasted into a sketch of a part.
        mouse(QEvent::MouseButtonPress, 5, 5, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseMove, 120, 90, Qt::NoButton, Qt::LeftButton);
        mouse(QEvent::MouseMove, 250, 180, Qt::NoButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, 250, 180, Qt::LeftButton, Qt::NoButton);
        const qsizetype copied = view->sketcher()->selected_curves().size();
        view->sketcher()->copy_selection();
        auto part = NgDocument::new_part();
        NgViewer viewer;
        NgViewerSurface surface(viewer);
        NgSketcher target(*part, surface);
        run.check(target.begin(QStringLiteral("xy")), QStringLiteral("sheet drawing: no part sketch to paste into"));
        target.paste_selection();
        const qsizetype pasted = target.selected_curves().size();
        run.check(copied > 0 && pasted == copied,
                  QStringLiteral("sheet drawing: %1 curves copied, %2 pasted into the part: %3").arg(copied).arg(pasted).arg(told));
        // And back: what a part's sketch copies goes onto the sheet.
        const auto curves_on_sheet = [&] {
            int count = 0;
            for (const QJsonValue &entity : read().value(QStringLiteral("entities")).toArray()) {
                count += entity.toObject().value(QStringLiteral("type")).toString() != QLatin1String("point") ? 1 : 0;
            }
            return count;
        };
        const int before = curves_on_sheet();
        target.copy_selection();
        view->sketcher()->paste_selection();
        settle();
        run.check(curves_on_sheet() == before + pasted,
                  QStringLiteral("sheet drawing: the part's %1 curves are not pasted on the sheet (%2 -> %3): %4")
                      .arg(pasted).arg(before).arg(curves_on_sheet()).arg(told));
        // Grabbed, the pasted shape follows the mouse; a text is printed, copied and pasted like a curve.
        {
            const auto entities = [&] { return QJsonDocument(read().value(QStringLiteral("entities")).toArray()).toJson(QJsonDocument::Compact); };
            view->sketcher()->set_tool(NgSketcher::Tool::Select);
            view->sketcher()->select_items({});
            sheet = view->surface()->widget();
            mouse(QEvent::MouseButtonPress, 120, 100, Qt::LeftButton, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, 120, 100, Qt::LeftButton, Qt::NoButton);
            const QByteArray was = entities();
            const QImage before_drag = sheet->grab().toImage();
            mouse(QEvent::MouseButtonPress, 120, 100, Qt::LeftButton, Qt::LeftButton);
            mouse(QEvent::MouseMove, 120, 80, Qt::NoButton, Qt::LeftButton);
            mouse(QEvent::MouseMove, 120, 60, Qt::NoButton, Qt::LeftButton);
            const bool moving = sheet->grab().toImage() != before_drag;   // already while the button is held
            mouse(QEvent::MouseButtonRelease, 120, 60, Qt::LeftButton, Qt::NoButton);
            run.check(moving && entities() != was, QStringLiteral("sheet drawing: a picked line is not dragged (%1): %2").arg(moving).arg(told));
            run.check(target.begin(QStringLiteral("xy")), QStringLiteral("sheet drawing: no part sketch for the text"));
            target.add_text(10, 10, QStringLiteral("ABC"), 10);
            const QStringList texts = target.text_ids();
            target.select_items(texts);
            target.copy_selection();
            const QImage before_text = sheet->grab().toImage();
            view->sketcher()->paste_selection();
            settle();
            // a window round the pasted text takes it, so it is lit and Copy knows of it
            view->sketcher()->set_tool(NgSketcher::Tool::Select);
            view->sketcher()->select_items({});
            sheet = view->surface()->widget();
            const QImage unlit = sheet->grab().toImage();
            mouse(QEvent::MouseButtonPress, 2, 2, Qt::LeftButton, Qt::LeftButton);
            mouse(QEvent::MouseMove, sheet->width() - 2, sheet->height() - 2, Qt::NoButton, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, sheet->width() - 2, sheet->height() - 2, Qt::LeftButton, Qt::NoButton);
            run.check(view->sketcher()->text_picked(view->sketcher()->text_ids().value(0)) && view->sketcher()->has_copyable()
                          && sheet->grab().toImage() != unlit,
                      QStringLiteral("sheet drawing: a window does not light the text: %1").arg(told));
            view->sketcher()->select_items({});
            run.check(!texts.isEmpty() && view->sketcher()->text_ids().size() == 1 && sheet->grab().toImage() != before_text,
                      QStringLiteral("sheet drawing: the text is not pasted (%1, %2): %3").arg(texts.size()).arg(view->sketcher()->text_ids().size()).arg(told));
            target.end();
        }
        target.end();
    }
    view->close();
    settle();
}

// The program's Sketcher toolbar over a view of a drawing: shown, its tools drive the view's sketcher, gone after it.
void view_sketch_bar_tests(QMainWindow *window, Run &run) {
    auto *shell = qobject_cast<NgShell *>(window);
    auto *mdi = window->findChild<QMdiArea *>();
    if (shell == nullptr || mdi == nullptr) {
        return;
    }
    NgViewSketch *view = shell->view_sketch_trial();
    settle();
    run.check(view != nullptr && view->sketcher() == nullptr, QStringLiteral("view bar: a new drawing must not be sketching yet"));
    if (view == nullptr) {
        return;
    }
    const auto *bar = window->findChild<QToolBar *>(QStringLiteral("SketcherBar"));
    run.check(bar != nullptr && !bar->isHidden(), QStringLiteral("view bar: the sketcher's toolbar must stand over the drawing"));
    // Parts were sketched before this drawing: the two bars still stand in two columns, the Sketcher one on the left.
    const auto *drafting = window->findChild<QToolBar *>(QStringLiteral("DraftingBar"));
    run.check(bar != nullptr && drafting != nullptr && !drafting->isHidden() && bar->x() + bar->width() <= drafting->x(),
              QStringLiteral("view bar: the Sketcher and Drawing toolbars do not stand side by side (%1, %2)")
                  .arg(bar != nullptr ? bar->x() : -1).arg(drafting != nullptr ? drafting->x() : -1));
    if (bar != nullptr) {
        QAction *circle = nullptr;
        for (QToolButton *button : bar->findChildren<QToolButton *>()) {
            if (button->menu() == nullptr) {
                continue;
            }
            for (QAction *entry : button->menu()->actions()) {
                if (entry->text() == QCoreApplication::translate("cadcat", "Circle")) {
                    circle = entry;
                }
            }
        }
        run.check(circle != nullptr, QStringLiteral("view bar: no Circle in the toolbar's menus"));
        if (circle != nullptr) {
            circle->trigger();
            run.check(view->sketcher() != nullptr && view->sketcher()->tool() == NgSketcher::Tool::Circle,
                      QStringLiteral("view bar: a tool of the toolbar does not start the sketcher on the drawing"));
        }
    }
    if (bar != nullptr) {
        int left = 0;   // the point, axis, dimension, grid and projection entries have no place on a sheet
        for (const QAction *action : bar->actions()) {
            const QString text = action->text();
            left += action->isVisible()
                    && (text == QCoreApplication::translate("cadcat", "Point")
                        || text == QCoreApplication::translate("cadcat", "Axis (the line a Revolve or a Revolve Cut turns about)")
                        || text == QCoreApplication::translate("cadcat", "Dimension (double-click a value to change it)")
                        || text == QCoreApplication::translate("cadcat", "Grid (shown, clicks snap to it)"));
        }
        for (const QToolButton *button : bar->findChildren<QToolButton *>()) {
            left += button->isVisibleTo(bar) && button->toolTip() == QCoreApplication::translate("cadcat", "Projection and parameters");
        }
        run.check(left == 0, QStringLiteral("view bar: %1 entries of the part's sketcher are shown").arg(left));
    }
    // Copy and Paste are on over a drawing: Ctrl+C takes what is drawn on the sheet.
    for (const QAction *action : window->findChildren<QAction *>()) {
        if (action->shortcuts().contains(QKeySequence(QKeySequence::Copy)) || action->shortcuts().contains(QKeySequence(QKeySequence::Paste))) {
            run.check(action->isEnabled(), QStringLiteral("view bar: '%1' is off over a drawing").arg(action->text()));
        }
    }
    view->close();
    settle();
    run.check(bar != nullptr && !bar->isHidden() && view->sketcher() == nullptr, QStringLiteral("view bar: the toolbar stays over the drawing"));
    if (QMdiSubWindow *drawing = mdi->activeSubWindow()) {
        // The new drawing is not saved: the question it asks is answered "no".
        QTimer::singleShot(200, qApp, [] {
            for (QWidget *top : QApplication::topLevelWidgets()) {
                if (auto *box = qobject_cast<QMessageBox *>(top); box != nullptr && box->isVisible()) {
                    if (QAbstractButton *no = box->button(QMessageBox::Discard) != nullptr ? box->button(QMessageBox::Discard) : box->button(QMessageBox::No)) {
                        no->click();
                    } else {
                        box->reject();
                    }
                }
            }
        });
        drawing->close();
        settle();
    }
}

bool ng_window_tests(QMainWindow *window, QStringList *problems) {
    QStringList found;
    Run run{&found};
    file_menu_tests(window, run);
    search_tests(window, run);
    assistant_tests(window, run);
    look_tests(window, run);
    text_editor_tests(run);
    more_tool_tests(window, run);
    one_body_tests(window, run);
    revolve_tests(window, run);
    icon_set_tests(window, run);
    view_sketch_tests(run);
    view_edge_tests(run);
    view_sketch_bar_tests(window, run);
    new_part_tests(window, run);   // last: it opens and closes windows of its own
    hole_tests(window, run);
    dress_tests(window, run);
    pattern_tests(window, run);
    draft_shell_tests(window, run);
    boolean_tests(window, run);
    split_tests(window, run);
    assembly_copy_tests(window, run);
    check_tests(window, run);
    export_tests(window, run);
    surface_curve_tests(window, run);
    trim_kernel_tests(run);
    curve_tests(window, run);
    corner_over_curve_tests(window, run);
    found << QStringLiteral("window tests: %1 checks, %2 failed").arg(run.checks).arg(found.size());
    const bool ok = found.size() == 1;
    if (problems != nullptr) {
        *problems = found;
    }
    return ok;
}

} // namespace cadcat
