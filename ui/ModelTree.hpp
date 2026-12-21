// SPDX-License-Identifier: MIT
#pragma once

// The tree of an open file: CADCAT's specification tree, whole (docs/PROHLIZEC.md, "Strom"). Its rows and rules come
// from NgTreeModel (build_part_tree / build_product_tree over the kernel's answers, NgTreeAnswers); this file turns them
// into the item model a tree look paints (the classic look: NgTreeOverlay over the view), with the roles the menu reads
// and the colours of the states as CADCAT shows them.

#include "NgTreeModel.hpp"

#include <QString>
#include <QVector>
#include <qnamespace.h>

class QStandardItem;
class QStandardItemModel;

namespace modeleta {

// What a row carries for the menu and for the picks in the view.
enum TreeRole {
    kKindRole = Qt::UserRole,        // kind_name(): "feature", "body", "part_body", "occurrence", "component" ...
    kUidRole = Qt::UserRole + 1,     // the kernel's uid of a feature, body or occurrence
    kPlaneRole = Qt::UserRole + 2,   // a datum's plane ("xy" ...)
    kComponentRole = Qt::UserRole + 3,
    kLinkRole = Qt::UserRole + 4,    // a component's linked file
    kHiddenRole = Qt::UserRole + 5,  // shown greyed: hidden (Hide/Show puts it back)
    kSuppressedRole = Qt::UserRole + 6,
};

// Fills the model with the tree (what was in it goes). The rows the tree opens closed are given back.
void fill_tree(QStandardItemModel &model, const cadcat::NgTreeNode &tree, QVector<QStandardItem *> &closed);

} // namespace modeleta
