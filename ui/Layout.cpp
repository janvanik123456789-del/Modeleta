// SPDX-License-Identifier: MIT
#include "Layout.hpp"

#include <QCoreApplication>

namespace modeleta {

namespace {

// The bar's order on its side times 100 plus the icon's order in the bar.
Placement at(const char *bar, Qt::ToolBarArea area, int order) {
    return Placement{QString::fromLatin1(bar), area, order};
}

std::vector<Layout> make_layouts() {
    std::vector<Layout> all;
    Layout classic;
    classic.id = QStringLiteral("classic");
    classic.name = QCoreApplication::translate("ui", "Classic");
    classic.note = QCoreApplication::translate("ui", "Icons in their classic places: Standard, View and Measure at the bottom");
    classic.places = {
        {QStringLiteral("open"), at("standard", Qt::BottomToolBarArea, 100)},
        {QStringLiteral("fit_all"), at("view", Qt::BottomToolBarArea, 200)},
        {QStringLiteral("views"), at("view", Qt::BottomToolBarArea, 201)},
        {QStringLiteral("hide_show"), at("view", Qt::BottomToolBarArea, 202)},
        {QStringLiteral("swap_space"), at("view", Qt::BottomToolBarArea, 203)},
        {QStringLiteral("section"), at("view", Qt::BottomToolBarArea, 204)},
        {QStringLiteral("transparency"), at("view", Qt::BottomToolBarArea, 205)},
        {QStringLiteral("measure"), at("measure", Qt::BottomToolBarArea, 300)},
    };
    all.push_back(classic);

    // A ribbon: the first sketch of it, to be worked on (the groups and tabs are the user's to arrange later).
    const auto tr = [](const char *text) { return QCoreApplication::translate("ui", text); };
    Layout ribbon;
    ribbon.id = QStringLiteral("ribbon");
    ribbon.name = tr("Ribbon");
    ribbon.note = tr("Tabs with groups of commands under a caption, as in Microsoft Office");
    ribbon.ribbon = {
        {tr("Home"),
         {{tr("File"), {QStringLiteral("open")}},
          {tr("View"), {QStringLiteral("fit_all"), QStringLiteral("views")}},
          {tr("Visibility"), {QStringLiteral("hide_show"), QStringLiteral("show_all"), QStringLiteral("swap_space")}}}},
        {tr("Tools"),
         {{tr("Analysis"), {QStringLiteral("measure"), QStringLiteral("section"), QStringLiteral("transparency")}}}},
    };
    all.push_back(ribbon);
    return all;
}

} // namespace

const std::vector<Layout> &layouts() {
    static const std::vector<Layout> all = make_layouts();
    return all;
}

const Layout &layout(const QString &id) {
    for (const Layout &each : layouts()) {
        if (each.id == id) {
            return each;
        }
    }
    return layouts().front();
}

QString bar_title(const QString &bar) {
    if (bar == QLatin1String("standard")) {
        return QCoreApplication::translate("ui", "Standard");
    }
    if (bar == QLatin1String("view")) {
        return QCoreApplication::translate("ui", "View");
    }
    if (bar == QLatin1String("measure")) {
        return QCoreApplication::translate("ui", "Measure");
    }
    return bar;
}

} // namespace modeleta
