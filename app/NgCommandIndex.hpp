#pragma once

// SPDX-License-Identifier: MIT
//
// The commands of the main window as something to search and to run: the order of a search (Ctrl+K and the assistant's
// find_commands share it) and the one door through which an assistant starts a command (call_command). The order follows
// MitCad's command search (MIT): the whole name, its start, the start of a word, inside it, a keyword, the letters in
// order, then every word of the text somewhere; commands that can run first, the ones run last first among equals.

#include "NgCommands.hpp"

#include <QJsonObject>
#include <QString>

#include <functional>
#include <vector>

class QMainWindow;

namespace cadcat {

struct NgCommandEntry {
    QAction *action = nullptr;
    QString id, name, bar, tip, kind;
    QString haystack, name_folded, original_folded;   // folded for the search
    QStringList keywords;
};

class NgCommandIndex {
public:
    explicit NgCommandIndex(QMainWindow *window);

    const std::vector<NgCommandEntry> &entries() const { return entries_; }
    // The commands that fit `text`, the best first; an empty text gives all of them. At most `limit` (-1: no limit).
    // A command whose button is greyed out comes after those that can run, unless `by_fit_only` is set (the test uses that).
    std::vector<const NgCommandEntry *> find(const QString &text, int limit = -1, bool by_fit_only = false) const;
    const NgCommandEntry *by_id(const QString &id) const;
    // The command was run: it comes first among equal fits next time.
    static void remember(const QString &id);

private:
    std::vector<NgCommandEntry> entries_;
};

// For the assistant: the commands that fit `query` as JSON {matches: [{id, name, description, bar, shortcut, runs, enabled}], total}.
QJsonObject ng_find_commands(QMainWindow *window, const QString &query, int limit);

// Starts a command for the assistant. `allowed` answers what Options > AI permits ("edit", "save"). A command that asks the
// person something in a window of the system, or one the person has not allowed, is refused. The command runs after this
// returns (it may open a window), so the answer says it was started. `started` tells whether it was.
QString ng_run_command(QMainWindow *window, const QString &id, const std::function<bool(const char *)> &allowed, bool *started);

} // namespace cadcat
