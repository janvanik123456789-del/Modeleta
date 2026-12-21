// SPDX-License-Identifier: MIT
#pragma once

// Tools > Settings of the new GUI. The values are the ones the inherited GUI keeps (QSettings of "Modeleta"), so
// both programs follow one choice:
//   General             the language                           general/language
//   Mouse and Navigation the mouse scheme, its gestures, speeds mouse/* (NgChords.hpp: NgMouseScheme)
//   Look                the tree's look, the bars' layout      ui/tree_look, ui/layout (docs/PROHLIZEC.md)
// The mouse page is CADCAT's (Options > Mouse and Navigation), with the pad to try the scheme in.

#include <QDialog>

#include <vector>

class QListWidget;
class QStackedWidget;

namespace modeleta {

class SettingsPage;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    void accept() override;   // saves every page; stays open while a page says what is wrong

private:
    QListWidget *list_ = nullptr;
    QStackedWidget *pages_ = nullptr;
    std::vector<SettingsPage *> all_;
};

} // namespace modeleta
