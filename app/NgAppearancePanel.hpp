// SPDX-License-Identifier: MIT

#pragma once

#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QSlider;
class QToolButton;
class QVBoxLayout;

namespace cadcat {

// Modeleta's Appearance panel, on the right like the Measure panel: how opaque and what colour a face, a body or a whole
// part is, the rest seen through, and a list of what was changed with each change taken back by itself. The panel only
// shows and reports; the shell knows the selection and the document.
class NgAppearancePanel : public QWidget {
    Q_OBJECT

public:
    enum class Scope { Face, Body, Part };

    struct Change {
        QString key;     // the graphic's key (NgGraphics.hpp)
        QString label;   // "Face · Plate"
        QString value;   // "35 %", a colour swatch beside it when it has one
        QColor color;
    };

    explicit NgAppearancePanel(QWidget *parent = nullptr);

    Scope scope() const { return scope_; }
    void set_scope(Scope scope);
    // What the selection is and how it looks now; faces says whether a face is among it.
    void show_selection(const QString &what, bool any, bool faces, int opacity, const QColor &color);
    void show_changes(const QVector<Change> &changes);
    void set_see_through(bool on);

signals:
    void scope_changed();
    void opacity_chosen(int percent);
    void color_chosen(const QColor &color);   // invalid: the colour it came with
    void see_through_toggled(bool on);
    void change_picked(const QString &key);
    void change_dropped(const QString &key);
    void all_dropped();
    void closed();

private:
    void pick_scope(Scope scope);

    Scope scope_ = Scope::Body;
    QLabel *what_ = nullptr;
    QToolButton *scopes_[3] = {};
    QLabel *percent_ = nullptr;
    QSlider *opacity_ = nullptr;
    QVector<QToolButton *> chips_;
    QPushButton *see_through_ = nullptr;
    QLabel *changed_title_ = nullptr;
    QVBoxLayout *changes_ = nullptr;
    QPushButton *drop_all_ = nullptr;
};

}  // namespace cadcat
