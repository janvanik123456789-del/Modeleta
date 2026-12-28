// SPDX-License-Identifier: MIT
#pragma once

// The kernel's answers the specification tree is built from (NgTreeModel.hpp), gathered from a document without a
// window: what NgShell::rebuild_tree asks, and the part's remembered state read from the file itself (the "CADCAT"
// property set, "part_state": the work object, empty bodies, dead and linked elements, kept measures, the body of
// each feature). Modeleta's new GUI builds its tree from it (ui/ModelTree); the inherited shell keeps its own copy,
// which also knows what only an open window knows (the state of copies With Link against their open sources).

#include "NgDocument.hpp"
#include "NgTreeModel.hpp"

#include <QHash>
#include <QJsonArray>
#include <QString>
#include <QStringList>

namespace cadcat {

// What the shell remembers of a part in its file (load_part_state), as far as the tree needs it.
struct NgPartState {
    QString work_body;
    QStringList empty_bodies;
    QStringList dead_elements;
    QStringList linked_elements;
    QStringList external_links;   // the uids of copies pasted With Link from another file
    QJsonArray measures;
    QHash<QString, QString> feature_body;
};

NgPartState read_part_state(const NgDocument &document);

// Every answer the tree is built from. `file` is the document's file (its linked files are read beside it).
// A linked part's own rows: what its window would show, gathered from the opened file.
void fill_linked_part(NgLinkedAnswers &linked, const NgDocument &document, const QString &file);

NgTreeAnswers gather_tree_answers(const NgDocument &document, const NgPartState &state, const QString &file);

// The tree of the document: a product's or a part's, titled `title`.
NgTreeNode document_tree(const NgDocument &document, const QString &title, const QString &file);

} // namespace cadcat
