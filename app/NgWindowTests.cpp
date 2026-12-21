// SPDX-License-Identifier: MIT
#include "NgWindowTests.hpp"

#include "NgCommandIndex.hpp"
#include "NgCommandInfo.hpp"
#include "NgCommandSearch.hpp"
#include "NgCommands.hpp"
#include "mitcad/view/AnnotationDialogs.hpp"

#include <cmath>
#include <functional>
#include <optional>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMainWindow>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QPointer>
#include <QSettings>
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

bool ng_window_tests(QMainWindow *window, QStringList *problems) {
    QStringList found;
    Run run{&found};
    file_menu_tests(window, run);
    search_tests(window, run);
    assistant_tests(window, run);
    look_tests(window, run);
    text_editor_tests(run);
    found << QStringLiteral("window tests: %1 checks, %2 failed").arg(run.checks).arg(found.size());
    const bool ok = found.size() == 1;
    if (problems != nullptr) {
        *problems = found;
    }
    return ok;
}

} // namespace cadcat
