// SPDX-License-Identifier: MIT
#include "NgCommandIndex.hpp"

#include "NgCommandInfo.hpp"

#include <QAction>
#include <QCoreApplication>
#include <QJsonArray>
#include <QMainWindow>
#include <QSet>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <climits>
#include <tuple>

namespace cadcat {

namespace {

constexpr int kRecentCommands = 10;
const char *kRecentKey = "commands/recent";   // the ids of the commands run last, the newest first

// Lower case without accents, so "tlouska" finds "Tloušťka".
QString fold(const QString &text) {
    QString out;
    for (const QChar c : text.normalized(QString::NormalizationForm_D)) {
        if (c.category() != QChar::Mark_NonSpacing) {
            out.append(c.toLower());
        }
    }
    return out;
}

QString plain(QString text) {
    const int tab = text.indexOf(QLatin1Char('\t'));
    if (tab >= 0) {
        text.truncate(tab);
    }
    text.remove(QLatin1Char('&'));
    return text.trimmed();
}

// How well the typed text (folded) fits one name of a command: lower is better, -1 for no fit.
int name_score(const QString &name, const QStringList &keywords, const QString &text) {
    QString whole = name;
    if (whole.endsWith(QStringLiteral("..."))) {
        whole.chop(3);
    }
    if (whole.trimmed() == text) {
        return 0;
    }
    if (name.startsWith(text)) {
        return 1;
    }
    for (const QString &word : name.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (word.startsWith(text)) {
            return 2;
        }
    }
    if (name.contains(text)) {
        return 3;
    }
    for (const QString &keyword : keywords) {
        if (keyword.startsWith(text)) {
            return 4;
        }
    }
    qsizetype at = 0;
    for (const QChar c : text) {
        at = name.indexOf(c, at);
        if (at < 0) {
            return -1;
        }
        ++at;
    }
    return 5;
}

QString runs_text(const QString &kind) {
    if (kind == QLatin1String("view")) {
        return QStringLiteral("at once; changes only what is shown");
    }
    if (kind == QLatin1String("edit")) {
        return QStringLiteral("at once; changes the design");
    }
    if (kind == QLatin1String("save")) {
        return QStringLiteral("at once; writes a file");
    }
    if (kind == QLatin1String("dialog")) {
        return QStringLiteral("not by you: it asks the user in a window of the system");
    }
    return QStringLiteral("opens a form or a tool for the user, who picks the elements and confirms; you cannot fill it in");
}

} // namespace

NgCommandIndex::NgCommandIndex(QMainWindow *window) {
    QSet<QAction *> seen;
    for (const NgCommand &command : ng_commands(window)) {
        if (command.action == nullptr || seen.contains(command.action)) {
            continue;
        }
        seen.insert(command.action);
        NgCommandEntry entry;
        entry.action = command.action;
        entry.id = command.id;
        entry.name = plain(command.action->text());
        if (entry.name.isEmpty()) {
            entry.name = plain(command.default_name);
        }
        entry.bar = command.bar_title;
        entry.kind = command.kind.isEmpty() ? QStringLiteral("form") : command.kind;
        entry.tip = ng_command_description(command);
        entry.haystack = fold(entry.name + QLatin1Char(' ') + plain(command.default_name) + QLatin1Char(' ') + entry.tip + QLatin1Char(' ') + entry.bar + QLatin1Char(' ') +
                              command.keywords.join(QLatin1Char(' ')));
        entry.name_folded = fold(entry.name);
        entry.original_folded = fold(plain(command.default_name));   // the program's own name, whatever the person renamed it to
        entry.keywords = fold(command.keywords.join(QLatin1Char(' ')) + QLatin1Char(' ') + entry.tip + QLatin1Char(' ') + entry.bar).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        entries_.push_back(entry);
    }
}

const NgCommandEntry *NgCommandIndex::by_id(const QString &id) const {
    const QString stable = ng_command_stable_id(id);   // an old id (toolbar/icon) is understood too
    for (const NgCommandEntry &entry : entries_) {
        if (entry.id == id || (!stable.isEmpty() && entry.id == stable)) {
            return &entry;
        }
    }
    return nullptr;
}

void NgCommandIndex::remember(const QString &id) {
    QStringList recent = QSettings().value(QLatin1String(kRecentKey)).toStringList();
    recent.removeAll(id);
    recent.prepend(id);
    while (recent.size() > kRecentCommands) {
        recent.removeLast();
    }
    QSettings().setValue(QLatin1String(kRecentKey), recent);
}

std::vector<const NgCommandEntry *> NgCommandIndex::find(const QString &typed, int limit, bool by_fit_only) const {
    const QString text = fold(typed).trimmed();
    const QStringList recent = QSettings().value(QLatin1String(kRecentKey)).toStringList();
    struct Hit {
        const NgCommandEntry *entry;
        int tier, rank, recency;
    };
    std::vector<Hit> found;
    for (const NgCommandEntry &entry : entries_) {
        int rank = 0;
        if (!text.isEmpty()) {
            const int shown = name_score(entry.name_folded, entry.keywords, text);
            const int other = entry.original_folded != entry.name_folded ? name_score(entry.original_folded, entry.keywords, text) : -1;
            rank = shown < 0 ? other : (other < 0 ? shown : std::min(shown, other));
            if (rank < 0) {   // each word of the text somewhere, in any order
                const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                bool all = words.size() > 1;
                for (const QString &word : words) {
                    all = all && entry.haystack.contains(word);
                }
                rank = all ? 6 : -1;
            }
            if (rank < 0) {
                continue;
            }
        }
        const int place = static_cast<int>(recent.indexOf(entry.id));
        found.push_back({&entry, entry.action->isEnabled() || by_fit_only ? 0 : 1, rank, place < 0 ? INT_MAX : place});
    }
    // The commands that can run first, the better fit first, of equal fit the ones run last, then by name.
    std::stable_sort(found.begin(), found.end(), [](const Hit &a, const Hit &b) {
        return std::tie(a.tier, a.rank, a.recency, a.entry->name) < std::tie(b.tier, b.rank, b.recency, b.entry->name);
    });
    std::vector<const NgCommandEntry *> out;
    for (const Hit &hit : found) {
        if (limit >= 0 && static_cast<int>(out.size()) >= limit) {
            break;
        }
        out.push_back(hit.entry);
    }
    return out;
}

QJsonObject ng_find_commands(QMainWindow *window, const QString &query, int limit) {
    const NgCommandIndex index(window);
    const std::vector<const NgCommandEntry *> all = index.find(query, -1);
    QJsonArray matches;
    for (const NgCommandEntry *entry : all) {
        if (limit >= 0 && matches.size() >= limit) {
            break;
        }
        matches.append(QJsonObject{{"id", entry->id},
                                   {"name", entry->name},
                                   {"description", entry->tip},
                                   {"bar", entry->bar},
                                   {"shortcut", entry->action->shortcut().toString(QKeySequence::PortableText)},
                                   {"runs", runs_text(entry->kind)},
                                   {"enabled", entry->action->isEnabled()}});
    }
    return QJsonObject{{"matches", matches}, {"total", static_cast<int>(all.size())}};
}

QString ng_run_command(QMainWindow *window, const QString &id, const std::function<bool(const char *)> &allowed, bool *started) {
    if (started != nullptr) {
        *started = false;
    }
    const NgCommandIndex index(window);
    const NgCommandEntry *entry = index.by_id(id);
    if (entry == nullptr) {
        QString text = QStringLiteral("There is no command with the id '%1'. Call find_commands for the ids.").arg(id);
        QString words = id;
        words.replace(QLatin1Char('/'), QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' '));
        QStringList near;
        for (const NgCommandEntry *candidate : index.find(words, 5)) {
            near.append(QStringLiteral("%1 (%2)").arg(candidate->id, candidate->name));
        }
        if (!near.isEmpty()) {
            text += QStringLiteral(" Nearest: ") + near.join(QStringLiteral(", ")) + QLatin1Char('.');
        }
        return text;
    }
    if (entry->kind == QLatin1String("dialog")) {
        return QStringLiteral("Refused: '%1' asks the user in a window of the system, so only the user can do it. Tell them to use it.").arg(entry->name);
    }
    if ((entry->kind == QLatin1String("edit") || entry->kind == QLatin1String("form")) && !allowed("edit")) {
        return QStringLiteral("Refused: the user has not allowed the assistant to change the model. They can allow it in Options > AI. Do not retry.");
    }
    if (entry->kind == QLatin1String("save") && !allowed("save")) {
        return QStringLiteral("Refused: the user has not allowed the assistant to save files. They can allow it in Options > AI. Do not retry.");
    }
    if (!entry->action->isEnabled()) {
        return QStringLiteral("'%1' cannot run now: its button is greyed out (it needs, for example, a picked element or an open sketch).").arg(entry->name);
    }
    QAction *action = entry->action;
    NgCommandIndex::remember(entry->id);
    QTimer::singleShot(0, action, [action] {   // after the answer is on its way: the command may open a window
        if (action->isEnabled()) {
            action->trigger();
        }
    });
    if (started != nullptr) {
        *started = true;
    }
    return QStringLiteral("Started: %1. %2").arg(entry->name, entry->kind == QLatin1String("form") ? QStringLiteral("Its form or tool is now open in front of the user, who picks the elements and confirms. You cannot fill it in.")
                                                                                                  : QStringLiteral("It runs at once; read the design again to see what it did."));
}

} // namespace cadcat
