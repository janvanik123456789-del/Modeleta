// SPDX-License-Identifier: MIT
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
#include <QAbstractButton>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QCheckBox>
#include <QDockWidget>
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
    found << QStringLiteral("window tests: %1 checks, %2 failed").arg(run.checks).arg(found.size());
    const bool ok = found.size() == 1;
    if (problems != nullptr) {
        *problems = found;
    }
    return ok;
}

} // namespace cadcat
