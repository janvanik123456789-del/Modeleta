// SPDX-License-Identifier: MIT
//
// Selecting rows in the tree with the mouse: plain, Ctrl, Shift and the right button
// (ctest `tree.selection`). The overlay gets the same events a click gives it.

#include "NgTreeOverlay.hpp"

#include <QApplication>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QStandardItemModel>

#include <cstdio>

namespace {

int failures = 0;

void expect(const char *what, const QStringList &got, const QStringList &wanted) {
    if (got != wanted) {
        ++failures;
        std::printf("FAIL %s: got [%s], wanted [%s]\n", what, qPrintable(got.join(' ')), qPrintable(wanted.join(' ')));
    }
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    // Part > Set > A, B, C and then D, E beside the set.
    QStandardItemModel model;
    const auto make = [](const char *name) {
        auto *item = new QStandardItem(QString::fromLatin1(name));
        item->setData(QString::fromLatin1(name), Qt::UserRole);
        return item;
    };
    QStandardItem *part = make("Part");
    QStandardItem *set = make("Set");
    for (const char *name : {"A", "B", "C"}) {
        set->appendRow(make(name));
    }
    part->appendRow(set);
    part->appendRow(make("D"));
    part->appendRow(make("E"));
    model.appendRow(part);

    QWidget view;
    view.resize(600, 600);
    cadcat::NgTreeOverlay tree(&view);
    tree.set_model(&model);
    tree.expand_all();

    const int height = QFontMetrics(tree.font()).height() + 4;
    const QStringList names{"Part", "Set", "A", "B", "C", "D", "E"};
    const auto at = [&](const QString &name) {
        const int depth = name == "Part" ? 0 : name == "Set" || name == "D" || name == "E" ? 1 : 2;
        return QPoint(depth * 18 + 16, int(names.indexOf(name)) * height + height / 2);
    };
    const auto click = [&](const QString &name, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        QMouseEvent press(QEvent::MouseButtonPress, at(name), tree.mapToGlobal(at(name)), Qt::LeftButton, Qt::LeftButton, keys);
        QApplication::sendEvent(&tree, &press);
    };
    const auto right_click = [&](const QString &name) {
        QContextMenuEvent menu(QContextMenuEvent::Mouse, at(name), tree.mapToGlobal(at(name)));
        QApplication::sendEvent(&tree, &menu);
    };
    const auto selected = [&] { return tree.selected_values(Qt::UserRole); };

    click("A");
    expect("plain click", selected(), {"A"});
    click("D", Qt::ShiftModifier);
    expect("Shift downwards", selected(), {"A", "B", "C", "D"});
    click("B", Qt::ShiftModifier);
    expect("a second Shift keeps the first end", selected(), {"A", "B"});
    click("Set", Qt::ShiftModifier);
    expect("Shift to the other side of the first end", selected(), {"Set", "A"});
    click("E");
    click("B", Qt::ShiftModifier);
    expect("Shift upwards", selected(), {"B", "C", "D", "E"});
    right_click("C");
    expect("right click inside keeps the selection", selected(), {"B", "C", "D", "E"});
    right_click("A");
    expect("right click outside takes that row", selected(), {"A"});
    click("D", Qt::ControlModifier);
    expect("Ctrl adds", selected(), {"A", "D"});
    click("E", Qt::ShiftModifier);
    expect("Shift starts at the last Ctrl row", selected(), {"D", "E"});
    click("A");
    click("D", Qt::ControlModifier);
    click("E", Qt::ControlModifier | Qt::ShiftModifier);
    expect("Ctrl+Shift adds a run", selected(), {"A", "D", "E"});
    tree.select_by_data(Qt::UserRole, "B");
    click("C", Qt::ShiftModifier);
    expect("Shift after a pick from the view", selected(), {"B", "C"});

    // The first change of a document marks its root: the rows are the same rows.
    click("A");
    click("C", Qt::ShiftModifier);
    part->setText("Part *");
    tree.set_model(&model);
    expect("the not-saved mark keeps the selection", selected(), {"A", "B", "C"});

    std::printf(failures == 0 ? "tree selection: OK\n" : "tree selection: %d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
