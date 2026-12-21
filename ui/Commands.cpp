// SPDX-License-Identifier: MIT
#include "Commands.hpp"

#include <QCoreApplication>

namespace modeleta {

namespace {

QString tr_ui(const char *text) {
    return QCoreApplication::translate("ui", text);
}

std::vector<Command> make_commands() {
    const QKeySequence none;
    return {
        // File
        {QStringLiteral("open"), "Open...", "Opens a design, or a STEP, IGES or BREP file.",
         QStringLiteral("open"), QKeySequence(QKeySequence::Open), "File"},
        {QStringLiteral("exit"), "E&xit", "Closes Modeleta.", QString(), none, "File"},

        // View
        {QStringLiteral("fit_all"), "Fit All", "Zooms the view to show the whole model.", QStringLiteral("fit"), none, "View"},
        {QStringLiteral("views"), "Isometric View",
         "Turns the view to isometric; the arrow beside the icon offers the other standard views.", QStringLiteral("iso"), none,
         "View"},
        {QStringLiteral("view_iso"), "Isometric View", "Looks at the model from a corner, as a classic isometric drawing does.",
         QString(), none, "View"},
        {QStringLiteral("view_front"), "Front View", "Looks at the model from the front.", QString(), none, "View"},
        {QStringLiteral("view_back"), "Back View", "Looks at the model from behind.", QString(), none, "View"},
        {QStringLiteral("view_top"), "Top View", "Looks at the model from above.", QString(), none, "View"},
        {QStringLiteral("view_bottom"), "Bottom View", "Looks at the model from below.", QString(), none, "View"},
        {QStringLiteral("view_left"), "Left View", "Looks at the model from the left.", QString(), none, "View"},
        {QStringLiteral("view_right"), "Right View", "Looks at the model from the right.", QString(), none, "View"},
        {QStringLiteral("hide_show"), "Hide/Show", "Hides what is picked, or shows it again when it is hidden.",
         QStringLiteral("hide"), QKeySequence(Qt::Key_Space), "View"},
        {QStringLiteral("show_all"), "Show All", "Shows everything that is hidden.", QString(), none, "View"},
        {QStringLiteral("swap_space"), "Swap Visible Space", "Swaps the visible bodies with the hidden ones.",
         QStringLiteral("swap"), none, "View"},
        {QStringLiteral("section"), "Section", "Cuts the model with a plane (XY, YZ or ZX) that you can move.",
         QStringLiteral("drawing_section"), none, "View"},
        {QStringLiteral("transparency"), "Transparency",
         "Makes the picked bodies see-through (nothing picked: the whole model); measuring goes through them.",
         QStringLiteral("viewmode"), none, "View"},

        // Tools
        {QStringLiteral("measure"), "Measure", "Measures distances, angles and sizes of what is picked.",
         QStringLiteral("modeleta_measure"), QKeySequence(Qt::Key_M), "Tools"},
        {QStringLiteral("settings"), "&Settings...", "Opens the settings: language, mouse and look.", QString(), none, "Tools"},

        // The tree
        {QStringLiteral("reframe_on"), "Reframe On", "Zooms the view onto the picked bodies.", QString(), none, "Tree"},
        {QStringLiteral("hide_others"), "Hide Others", "Hides all bodies except the picked ones.", QString(), none, "Tree"},
        {QStringLiteral("copy_name"), "Copy Name", "Copies the name of the picked row to the clipboard.", QString(), none,
         "Tree"},
        {QStringLiteral("expand_all"), "Expand All", "Opens all branches of the tree.", QString(), none, "Tree"},
        {QStringLiteral("collapse_all"), "Collapse All", "Closes all branches of the tree.", QString(), none, "Tree"},
    };
}

} // namespace

const std::vector<Command> &commands() {
    static const std::vector<Command> all = make_commands();
    return all;
}

const Command *find_command(const QString &id) {
    for (const Command &each : commands()) {
        if (each.id == id) {
            return &each;
        }
    }
    return nullptr;
}

QString command_name(const Command &command) {
    return tr_ui(command.name);
}

QString command_plain_name(const Command &command) {
    QString name = command_name(command);
    name.remove(QLatin1Char('&'));
    return name;
}

QString command_description(const Command &command) {
    return tr_ui(command.description);
}

QString command_tip(const Command &command) {
    QString head = command_plain_name(command);
    if (!command.shortcut.isEmpty()) {
        head += QStringLiteral(" (%1)").arg(command.shortcut.toString(QKeySequence::NativeText));
    }
    return head + QLatin1Char('\n') + command_description(command);
}

} // namespace modeleta
