// SPDX-License-Identifier: MIT
#include "NgCommands.hpp"

#include "NgCommandIndex.hpp"
#include "NgCommandInfo.hpp"
#include "NgIconLibrary.hpp"
#include "NgIcons.hpp"

#include <QCoreApplication>
#include <QAction>
#include <QMainWindow>
#include <QRegularExpression>
#include <QSettings>
#include <QToolBar>
#include <QWidgetAction>

#include <set>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace cadcat {

namespace {

constexpr const char *kDefaultName = "ng_default_name";
constexpr const char *kDefaultTip = "ng_default_tip";
constexpr const char *kDefaultIcon = "ng_default_icon";
constexpr const char *kDefaultIconKey = "ng_default_icon_key";
constexpr const char *kDefaultShortcut = "ng_default_shortcut";

QString slug(const QString &text) {
    QString out = text.toLower();
    out.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("_"));
    while (out.startsWith(QLatin1Char('_'))) {
        out.remove(0, 1);
    }
    while (out.endsWith(QLatin1Char('_'))) {
        out.chop(1);
    }
    return out;
}

QString plain(QString text) {
    text.remove(QLatin1Char('&'));
    return text;
}

QString settings_key(const QString &id, const char *what) {
    return QStringLiteral("look/commands/%1/%2").arg(id, QLatin1String(what));
}

} // namespace

void ng_migrate_command_ids() {
    QSettings settings;
    for (const QString &legacy : ng_command_info_legacy_ids()) {
        const QString stable = ng_command_stable_id(legacy);
        if (stable.isEmpty() || stable == legacy) {
            continue;
        }
        const QString from = QStringLiteral("look/commands/%1").arg(legacy);
        settings.beginGroup(from);
        const QStringList keys = settings.childKeys();
        QVariantList values;
        for (const QString &key : keys) {
            values.append(settings.value(key));
        }
        settings.endGroup();
        for (int i = 0; i < keys.size(); ++i) {
            const QString to = settings_key(stable, keys.at(i).toLatin1().constData());
            if (!settings.contains(to)) {   // what was chosen under the new id wins
                settings.setValue(to, values.at(i));
            }
        }
        if (!keys.isEmpty()) {
            settings.remove(from);
        }
    }
    QStringList recent = settings.value(QStringLiteral("commands/recent")).toStringList();
    bool changed = false;
    for (QString &id : recent) {
        const QString stable = ng_command_stable_id(id);
        if (!stable.isEmpty() && stable != id) {
            id = stable;
            changed = true;
        }
    }
    if (changed) {
        recent.removeDuplicates();
        settings.setValue(QStringLiteral("commands/recent"), recent);
    }
}

std::vector<NgCommand> ng_commands(QMainWindow *window) {
    static bool migrated = false;
    if (!migrated) {   // once a run: what an earlier version saved under the old ids moves to the stable ones
        migrated = true;
        ng_migrate_command_ids();
    }
    std::vector<NgCommand> all;
    if (window == nullptr) {
        return all;
    }
    std::set<QString> used;
    const QList<QToolBar *> bars = window->findChildren<QToolBar *>(QString(), Qt::FindDirectChildrenOnly);
    for (QToolBar *bar : bars) {
        if (bar->objectName() == QLatin1String("RibbonBar")) {
            continue;
        }
        const QString bar_id = bar->objectName().isEmpty() ? slug(bar->windowTitle()) : bar->objectName();
        for (QAction *action : bar->actions()) {
            if (action->isSeparator() || qobject_cast<QWidgetAction *>(action) != nullptr) {
                continue;
            }
            if (!action->property(kDefaultName).isValid()) {   // the first look: what the program itself says
                action->setProperty(kDefaultName, action->text());
                action->setProperty(kDefaultTip, action->toolTip());
                action->setProperty(kDefaultIcon, action->icon());
                action->setProperty(kDefaultIconKey, toolbar_icon_key(action->icon()));
                action->setProperty(kDefaultShortcut, action->shortcut().toString(QKeySequence::PortableText));
            }
            NgCommand command;
            command.action = action;
            command.bar_id = bar_id;
            command.bar_title = bar->windowTitle();
            command.icon_key = action->property(kDefaultIconKey).toString();   // as first made, whatever it shows now
            command.default_icon_key = command.icon_key;
            command.default_shortcut = QKeySequence(action->property(kDefaultShortcut).toString(), QKeySequence::PortableText);
            command.default_name = action->property(kDefaultName).toString();
            command.default_tip = action->property(kDefaultTip).toString();
            const QString stem = !command.icon_key.isEmpty() ? command.icon_key : slug(plain(command.default_name));
            if (stem.isEmpty()) {
                continue;   // nothing to call it by
            }
            QString id = bar_id + QLatin1Char('/') + stem;
            for (int n = 2; used.count(id) != 0; ++n) {
                id = QStringLiteral("%1/%2#%3").arg(bar_id, stem).arg(n);
            }
            used.insert(id);
            command.legacy_id = id;
            command.id = id;
            if (const NgCommandInfo info = ng_command_info(id); !info.id.isEmpty()) {
                command.id = info.id;   // the stable one; a command the table does not know keeps the made one
                command.description = info.description;
                command.keywords = info.keywords;
                command.kind = info.kind;
                command.default_tip = info.description;
            }
            all.push_back(command);
        }
    }
    return all;
}

QString ng_command_description(const NgCommand &command) {
    if (const QString own = QSettings().value(settings_key(command.id, "tip")).toString(); !own.isEmpty()) {
        return own;
    }
    if (!command.description.isEmpty()) {
        return command.description;
    }
    return plain(command.default_tip) == plain(command.default_name) ? QString() : command.default_tip;
}

QString ng_command_name_choice(const QString &id) {
    return QSettings().value(settings_key(id, "name")).toString();
}

QString ng_command_tip_choice(const QString &id) {
    return QSettings().value(settings_key(id, "tip")).toString();
}

QString ng_command_shortcut_choice(const QString &id) {
    return QSettings().value(settings_key(id, "shortcut")).toString();
}

QString ng_command_icon_choice(const QString &id) {
    return QSettings().value(settings_key(id, "icon")).toString();
}

QIcon ng_icon_of_choice(const QString &choice) {
    if (choice.startsWith(QLatin1String("key:"))) {
        return toolbar_icon(choice.mid(4));
    }
    if (choice.startsWith(QLatin1String("lib:"))) {
        return ng_library_icon(choice.mid(4));
    }
    if (choice.startsWith(QLatin1String("file:"))) {
        return QIcon(choice.mid(5));
    }
    return QIcon();
}

void ng_command_choose(const QString &id, const QString &name, const QString &tip, const QString &icon, const QString &shortcut) {
    QSettings settings;
    for (const auto &entry : {std::pair<const char *, QString>{"name", name}, {"tip", tip}, {"icon", icon}, {"shortcut", shortcut}}) {
        const QString key = settings_key(id, entry.first);
        if (entry.second.trimmed().isEmpty()) {
            settings.remove(key);
        } else {
            settings.setValue(key, entry.second);
        }
    }
}

void ng_command_forget_all() {
    QSettings().remove(QStringLiteral("look/commands"));
}

void ng_apply_command_look(QMainWindow *window) {
    for (const NgCommand &command : ng_commands(window)) {
        const QString name = ng_command_name_choice(command.id);
        const QString tip = ng_command_tip_choice(command.id);
        const QString want_name = name.isEmpty() ? command.default_name : name;
        QString want_tip = tip.isEmpty() ? command.default_tip : tip;
        if (tip.isEmpty() && !command.description.isEmpty()) {   // the name with its key, then what it does
            const QString key_text = command.action->shortcut().toString(QKeySequence::NativeText);
            want_tip = (key_text.isEmpty() ? plain(want_name) : QStringLiteral("%1 (%2)").arg(plain(want_name), key_text)) + QLatin1Char('\n') + command.description;
        }
        if (command.action->text() != want_name) {
            command.action->setText(want_name);
        }
        if (command.action->toolTip() != want_tip) {
            command.action->setToolTip(want_tip);
        }
        const QString key = ng_command_shortcut_choice(command.id);
        const QKeySequence want_key = key.isEmpty() ? command.default_shortcut : key == QLatin1String("-") ? QKeySequence() : QKeySequence(key, QKeySequence::PortableText);
        if (command.action->shortcut() != want_key) {
            command.action->setShortcut(want_key);
        }
        const QString chosen = ng_command_icon_choice(command.id);
        QIcon icon = chosen.isEmpty() ? command.action->property(kDefaultIcon).value<QIcon>() : ng_icon_of_choice(chosen);
        if (icon.isNull()) {   // a file that is gone: the program's own icon stands
            icon = command.action->property(kDefaultIcon).value<QIcon>();
        }
        if (command.action->property("ng_shown_icon").toString() != chosen) {   // only when the choice changed
            command.action->setIcon(icon);
            command.action->setProperty("ng_shown_icon", chosen);
        }
    }
}

bool ng_dump_commands(QMainWindow *window, const QString &path) {
    QJsonArray list;
    for (const NgCommand &command : ng_commands(window)) {
        QJsonObject entry{{"id", command.id},
                          {"legacy_id", command.legacy_id},
                          {"bar", command.bar_title},
                          {"name", plain(command.default_name)},
                          {"tip", command.default_tip},
                          {"described", !command.description.isEmpty()},
                          {"shortcut", command.default_shortcut.toString(QKeySequence::PortableText)},
                          {"icon", command.default_icon_key}};
        list.append(entry);
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(QJsonDocument(list).toJson(QJsonDocument::Indented));
    return true;
}

namespace {

QString cell(QString text) {
    text.replace(QLatin1Char('|'), QStringLiteral("\\|")).replace(QLatin1Char('\n'), QLatin1Char(' '));
    return text.trimmed();
}

QString kind_text(const QString &kind) {
    if (kind == QLatin1String("view")) {
        return QCoreApplication::translate("cadcat", "view");
    }
    if (kind == QLatin1String("edit")) {
        return QCoreApplication::translate("cadcat", "change");
    }
    if (kind == QLatin1String("save")) {
        return QCoreApplication::translate("cadcat", "save");
    }
    if (kind == QLatin1String("dialog")) {
        return QCoreApplication::translate("cadcat", "dialog");
    }
    return QCoreApplication::translate("cadcat", "form");
}

} // namespace

QString ng_commands_markdown(QMainWindow *window) {
    QString out;
    out += QStringLiteral("# ") + QCoreApplication::translate("cadcat", "Commands of Modeleta") + QStringLiteral("\n\n");
    out += QCoreApplication::translate("cadcat", "This page is made by the program (modeleta --write-commands-doc) and checked by the test commands.doc: do not edit it by hand.") + QStringLiteral("\n\n");
    out += QCoreApplication::translate("cadcat", "The id of a command never changes. The kind says what running it does: view (only what is shown), change (changes the design at once), form (opens a form or a tool, the person goes on), save (writes a file), dialog (asks in a window of the system; an assistant never starts it).") + QStringLiteral("\n");
    QString bar;
    for (const NgCommand &command : ng_commands(window)) {
        if (command.bar_title != bar) {
            bar = command.bar_title;
            out += QStringLiteral("\n## ") + cell(bar) + QStringLiteral("\n\n| ") + QCoreApplication::translate("cadcat", "Id") + QStringLiteral(" | ")
                   + QCoreApplication::translate("cadcat", "Name") + QStringLiteral(" | ") + QCoreApplication::translate("cadcat", "What it does") + QStringLiteral(" | ")
                   + QCoreApplication::translate("cadcat", "Key") + QStringLiteral(" | ") + QCoreApplication::translate("cadcat", "Kind") + QStringLiteral(" |\n|---|---|---|---|---|\n");
        }
        // Undo and Redo name the step they act on ("Undo Add Box1"): the page says only what the button is.
        QString name = plain(command.default_name);
        if (command.id == QLatin1String("edit.undo")) {
            name = QCoreApplication::translate("cadcat::NgShell", "Undo");
        } else if (command.id == QLatin1String("edit.redo")) {
            name = QCoreApplication::translate("cadcat::NgShell", "Redo");
        }
        out += QStringLiteral("| `%1` | %2 | %3 | %4 | %5 |\n")
                   .arg(command.id, cell(name), cell(command.description), cell(command.default_shortcut.toString(QKeySequence::PortableText)), kind_text(command.kind));
    }
    return out;
}

bool ng_write_commands_markdown(QMainWindow *window, const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(ng_commands_markdown(window).toUtf8());
    return true;
}

bool ng_check_commands_markdown(QMainWindow *window, const QString &path, QString *problem) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *problem = QStringLiteral("the page of commands cannot be read: %1 (make it: CADCAT_LANG=cs modeleta --demo --write-commands-doc <file>)").arg(path);
        return false;
    }
    const QString written = QString::fromUtf8(file.readAll()).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (written != ng_commands_markdown(window)) {
        *problem = QStringLiteral("%1 is not what the program says now: make it again (CADCAT_LANG=cs modeleta --demo --write-commands-doc %1)").arg(path);
        return false;
    }
    return true;
}

bool ng_check_commands(QMainWindow *window, const QString &baseline, QStringList *problems) {
    QStringList found = ng_command_info_problems();
    const std::vector<NgCommand> commands = ng_commands(window);
    QStringList ids;
    for (const NgCommand &command : commands) {
        ids.append(command.id);
    }
    for (const QString &id : ng_command_info_ids()) {
        if (!ids.contains(id)) {
            found << QStringLiteral("%1: the table has it, no command has this id (remove it or correct the id)").arg(id);
        }
    }
    QStringList allowed;
    QFile file(baseline);
    if (file.open(QIODevice::ReadOnly)) {
        for (const QString &line : QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'))) {
            const QString text = line.trimmed();
            if (!text.isEmpty() && !text.startsWith(QLatin1Char('#'))) {
                allowed.append(text);
            }
        }
    } else {
        found << QStringLiteral("the list of commands without a description cannot be read: %1").arg(baseline);
    }
    int described = 0;
    for (const NgCommand &command : commands) {
        if (!command.description.isEmpty()) {
            ++described;
            if (allowed.contains(command.id)) {
                found << QStringLiteral("%1: it has a description now, take it out of the list %2").arg(command.id, baseline);
            }
        } else if (!allowed.contains(command.id)) {
            found << QStringLiteral("%1 (%2): a command needs a description in NgCommandInfo.cpp").arg(command.id, plain(command.default_name));
        }
    }
    for (const QString &id : allowed) {
        if (!ids.contains(id)) {
            found << QStringLiteral("%1: the list %2 holds it, no command has this id").arg(id, baseline);
        }
    }
    // The search and the assistant's door: the order, and what is refused.
    {
        const NgCommandIndex index(window);
        const auto first = [&index](const char *text) {
            const auto hits = index.find(QString::fromLatin1(text), 1, true);
            return hits.empty() ? QString() : hits.front()->id;
        };
        const std::pair<const char *, const char *> expected[] = {{"fillet", "solid.fillet"}, {"fll", "solid.fillet"}, {"mirror", "pattern.mirror"},
                                                                    {"zoom in", "view.zoom_in"}, {"measure inertia", "measure.inertia"}};
        for (const auto &pair : expected) {
            if (first(pair.first) != QString::fromLatin1(pair.second)) {
                found << QStringLiteral("search: '%1' should find %2 first, it finds %3").arg(QString::fromLatin1(pair.first), QString::fromLatin1(pair.second), first(pair.first));
            }
        }
        bool started = true;
        const auto none = [](const char *) { return false; };
        const auto every = [](const char *) { return true; };
        if (ng_run_command(window, QStringLiteral("file.open"), every, &started).isEmpty() || started) {
            found << QStringLiteral("call_command: a command that asks the user in a system window must be refused");
        }
        if (ng_run_command(window, QStringLiteral("solid.extrude"), none, &started).isEmpty() || started) {
            found << QStringLiteral("call_command: a command that changes the model must be refused without the permission");
        }
        if (ng_run_command(window, QStringLiteral("DraftingBar/drawing_print"), every, &started).isEmpty() || started) {
            found << QStringLiteral("call_command: an old id must still be understood (and a print refused)");
        }
        if (ng_run_command(window, QStringLiteral("NoSuchBar/nothing"), every, &started).isEmpty() || started) {
            found << QStringLiteral("call_command: an unknown id must be refused");
        }
    }
    found << QStringLiteral("commands: %1, described: %2, without: %3").arg(commands.size()).arg(described).arg(allowed.size());
    const bool ok = found.size() == 1;
    if (problems != nullptr) {
        *problems = found;
    }
    return ok;
}

} // namespace cadcat
