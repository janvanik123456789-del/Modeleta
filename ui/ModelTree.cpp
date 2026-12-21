// SPDX-License-Identifier: MIT
#include "ModelTree.hpp"

#include "NgTreeOverlay.hpp"

#include <QColor>
#include <QFont>
#include <QStandardItemModel>

#include <algorithm>
#include <functional>

namespace modeleta {

namespace {

using cadcat::NgNodeKind;
using cadcat::NgNodeState;
using cadcat::NgTreeNode;

// The worst state under a node: 2 an error, 1 a warning, 0 none (a closed branch shows it).
int worst_below(const NgTreeNode &node) {
    int found = 0;
    for (const NgTreeNode &child : node.children) {
        found = std::max(found, child.state == NgNodeState::Error ? 2 : child.state == NgNodeState::Warning ? 1 : 0);
        found = std::max(found, worst_below(child));
    }
    return found;
}

bool has_current_feature(const NgTreeNode &node) {
    if (node.kind == NgNodeKind::Feature && node.current) {
        return true;
    }
    return std::any_of(node.children.begin(), node.children.end(), [](const NgTreeNode &child) { return has_current_feature(child); });
}

// One row as CADCAT's shell makes it (NgShell.cpp, make_item): its roles, the colour of its state, the mark of the
// current object.
QStandardItem *make_item(const NgTreeNode &node, QVector<QStandardItem *> &closed) {
    auto *item = new QStandardItem(node.label);
    item->setEditable(false);
    item->setData(QString::fromLatin1(cadcat::kind_name(node.kind)), kKindRole);
    if (!node.icon.isEmpty()) {
        item->setData(node.icon, Qt::DecorationRole);   // the key; the classic look asks NgIcons for it
    }
    if (!node.tooltip.isEmpty()) {
        item->setToolTip(node.tooltip);
    }
    if (!node.uid.isEmpty()) {
        item->setData(node.uid, kUidRole);
    }
    if (!node.plane.isEmpty()) {
        item->setData(node.plane, kPlaneRole);
    }
    if (node.kind == NgNodeKind::Occurrence || node.kind == NgNodeKind::Component) {
        item->setData(node.component, kComponentRole);
        item->setData(node.link, kLinkRole);
    }
    if (node.kind == NgNodeKind::Feature) {
        item->setData(node.suppressed, kSuppressedRole);
    }
    item->setData(node.state == NgNodeState::Hidden, kHiddenRole);

    switch (node.state) {
    case NgNodeState::Error:
        item->setForeground(QColor(220, 60, 60));
        break;
    case NgNodeState::Suppressed:
    case NgNodeState::Hidden:
        item->setForeground(QColor(150, 154, 165));
        item->setData(true, cadcat::NgTreeOverlay::DimRole);
        break;
    case NgNodeState::RolledBack:
        item->setForeground(QColor(120, 126, 150));
        item->setData(true, cadcat::NgTreeOverlay::DimRole);
        break;
    case NgNodeState::Warning:
        item->setForeground(QColor(220, 140, 30));
        break;
    case NgNodeState::Normal:
        if (node.kind == NgNodeKind::Datum) {
            item->setForeground(QColor(80, 110, 170));
        }
        break;
    }
    if (node.current) {
        // A body or a component is bold; the current feature (the work object) is underlined.
        QFont font = item->font();
        if (node.kind == NgNodeKind::Feature) {
            font.setUnderline(true);
        } else if (node.kind == NgNodeKind::PartBody || node.kind == NgNodeKind::Body) {
            font.setUnderline(!has_current_feature(node));
        } else {
            font.setBold(true);
        }
        item->setFont(font);
    }
    for (const NgTreeNode &child : node.children) {
        item->appendRow(make_item(child, closed));
    }
    if (node.state == NgNodeState::Normal) {
        const int below = worst_below(node);
        if (below > 0) {
            item->setData(below == 2 ? QColor(220, 60, 60) : QColor(220, 140, 30), cadcat::NgTreeOverlay::BelowRole);
        }
    }
    if (node.collapsed_by_default) {
        closed.append(item);
    }
    return item;
}

} // namespace

void fill_tree(QStandardItemModel &model, const cadcat::NgTreeNode &tree, QVector<QStandardItem *> &closed) {
    model.clear();
    model.appendRow(make_item(tree, closed));
}

} // namespace modeleta
