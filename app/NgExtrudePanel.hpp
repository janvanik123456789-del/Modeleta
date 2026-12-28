// SPDX-License-Identifier: MIT
#pragma once

#include "NgPadDialog.hpp"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;

namespace cadcat {

// Modeleta's Extrude panel, on the right like the Move panel: what the Pad Definition window says (NgPadDialog),
// its groups one under another, each limit with its own taper. It only holds what is typed; the shell previews it
// and makes the feature.
class NgExtrudePanel : public QWidget {
    Q_OBJECT

public:
    explicit NgExtrudePanel(QWidget *parent = nullptr);

    void start(const NgPadChoices &choices, const NgPadSettings &settings, bool cutting);
    NgPadSettings settings() const;
    void show_note(const QString &text);   // why there is no preview; empty: all is well
    bool has_note() const { return has_note_; }

signals:
    void changed();
    void accepted();
    void rejected();

private:
    // The widgets of one limit.
    struct Limit {
        QComboBox *type = nullptr;
        QDoubleSpinBox *length = nullptr;
        QComboBox *object = nullptr;        // "No selection" and the planes or the faces
        QDoubleSpinBox *offset = nullptr;   // how far past the limit (+) or short of it (-)
        QCheckBox *tapered = nullptr;       // lets the taper be used
        QDoubleSpinBox *taper = nullptr;    // degrees, + narrows
        QJsonObject chosen;                 // the object picked
    };
    QGroupBox *build_limit(Limit &limit, const QString &title, const QString &suffix);
    void set_limit(Limit &limit, const NgPadLimit &from);
    NgPadLimit read_limit(const Limit &limit) const;
    void fill_objects(Limit &limit);
    void refresh();   // what is enabled, and the second limit following the first when mirrored
    void touched();   // something was changed by the person

    NgPadChoices choices_;
    QString next_body_;
    bool filling_ = false;
    bool has_note_ = false;

    QLabel *title_ = nullptr;
    Limit first_;
    Limit second_;
    QComboBox *profile_ = nullptr;
    QCheckBox *reverse_side_ = nullptr;
    QGroupBox *thin_group_ = nullptr;   // its own tick lets the thin wall be used
    QDoubleSpinBox *thickness1_ = nullptr;
    QDoubleSpinBox *thickness2_ = nullptr;
    QCheckBox *neutral_ = nullptr;
    QCheckBox *mirrored_ = nullptr;
    QCheckBox *reverse_ = nullptr;
    QLabel *note_ = nullptr;
};

}  // namespace cadcat
