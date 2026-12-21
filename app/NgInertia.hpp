// SPDX-License-Identifier: MIT
//
// Measure Inertia (the classic Measure toolbar, docs/MERENI.md), simplified: the volume, the area and the mass of a body, of several or of
// the whole design, with the density a person fills in or takes from a material. The material belongs to the body (the kernel's
// `set_body_material`); the choice list is the kernel's built-in and the design's materials, and a search through its dataset of
// typical values brings more of them into the design. Nothing else is stored: the density typed here is only for the figures shown.
#pragma once

#include <QDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPointer>
#include <QCheckBox>
#include <QJsonObject>
#include <QStringList>

#include <functional>

class QComboBox;
class QPushButton;

namespace cadcat {

class NgDocument;
class NgViewer;

class NgInertiaDialog : public QDialog {
    Q_OBJECT

public:
    explicit NgInertiaDialog(QWidget *parent);

    // The document and the view; the density typed so far is forgotten.
    void bind(NgDocument *document, NgViewer *viewer);
    // What is measured now: these bodies (an empty list is the whole design), named `label`.
    void select(const QStringList &bodies, const QString &label, NgDocument *document);
    // Called when the design changed (a material was set): the shell draws it again.
    std::function<void()> changed;
    // Create geometry: a point at the center of gravity (the shell makes it in the part).
    std::function<void(double, double, double)> create_point;
    // Keep measure: the finished measure as a record for the tree.
    std::function<void(const QJsonObject &)> keep_record;

signals:
    void closed();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void refresh();
    void use_material(const QString &id);
    void browse_database();
    void fill_materials();

    NgDocument *document_ = nullptr;
    QPointer<NgViewer> viewer_;
    QStringList bodies_;
    QString label_;
    double override_density_ = -1;   // g/cm3 typed by the person; < 0: the materials' own
    bool filling_ = false;

    QLabel *selection_ = nullptr;
    QLabel *volume_ = nullptr;
    QLabel *area_ = nullptr;
    QLabel *mass_ = nullptr;
    QLabel *centre_ = nullptr;
    QLabel *moments_ = nullptr;
    QLabel *status_ = nullptr;
    QDoubleSpinBox *density_ = nullptr;
    QComboBox *material_ = nullptr;
    QPushButton *database_ = nullptr;
    QPushButton *create_ = nullptr;
    QCheckBox *keep_ = nullptr;
    bool have_centre_ = false;
    double centre_point_[3] = {0, 0, 0};
};

} // namespace cadcat
