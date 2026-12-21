// SPDX-License-Identifier: MIT

#include "NgInertia.hpp"

#include "NgDocument.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace cadcat {

namespace {

QJsonObject ask(NgDocument &document, const QJsonObject &query) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString()))).object();
}

QJsonArray ask_array(NgDocument &document, const QJsonObject &query) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString()))).array();
}

void command(NgDocument &document, const QJsonObject &cmd) {
    document.command(QJsonDocument(cmd).toJson(QJsonDocument::Compact).toStdString());
}

QStringList all_body_uids(NgDocument &document) {
    QStringList uids;
    const QJsonDocument answer = QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"bodies"})")));
    const QJsonArray rows = answer.isArray() ? answer.array() : answer.object().value(QStringLiteral("bodies")).toArray();
    for (const QJsonValue &value : rows) {
        uids << value.toObject().value(QStringLiteral("uid")).toString();
    }
    return uids;
}

// The eigenvalues of a symmetric 3 x 3 matrix, the smallest first.
std::array<double, 3> eigenvalues(const double a[3][3]) {
    const double p1 = a[0][1] * a[0][1] + a[0][2] * a[0][2] + a[1][2] * a[1][2];
    std::array<double, 3> out;
    if (p1 < 1e-18) {
        out = {a[0][0], a[1][1], a[2][2]};
    } else {
        const double q = (a[0][0] + a[1][1] + a[2][2]) / 3.0;
        const double p2 = (a[0][0] - q) * (a[0][0] - q) + (a[1][1] - q) * (a[1][1] - q) + (a[2][2] - q) * (a[2][2] - q) + 2.0 * p1;
        const double p = std::sqrt(p2 / 6.0);
        double b[3][3];
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                b[i][j] = (a[i][j] - (i == j ? q : 0.0)) / p;
            }
        }
        const double det = b[0][0] * (b[1][1] * b[2][2] - b[1][2] * b[2][1]) - b[0][1] * (b[1][0] * b[2][2] - b[1][2] * b[2][0])
                           + b[0][2] * (b[1][0] * b[2][1] - b[1][1] * b[2][0]);
        const double phi = std::acos(std::max(-1.0, std::min(1.0, det / 2.0))) / 3.0;
        const double e1 = q + 2.0 * p * std::cos(phi);
        const double e3 = q + 2.0 * p * std::cos(phi + 2.0 * M_PI / 3.0);
        out = {e1, 3.0 * q - e1 - e3, e3};
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

NgInertiaDialog::NgInertiaDialog(QWidget *parent) : QDialog(parent, Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint) {
    setWindowTitle(QCoreApplication::translate("cadcat", "Measure Inertia"));
    setModal(false);
    auto *layout = new QVBoxLayout(this);

    auto *definition = new QGroupBox(QCoreApplication::translate("cadcat", "Definition"));
    auto *definition_layout = new QFormLayout(definition);
    selection_ = new QLabel;
    selection_->setWordWrap(true);
    definition_layout->addRow(QCoreApplication::translate("cadcat", "Selection:"), selection_);
    layout->addWidget(definition);

    auto *material_box = new QGroupBox(QCoreApplication::translate("cadcat", "Material"));
    auto *material_layout = new QHBoxLayout(material_box);
    material_ = new QComboBox;
    material_->setMinimumWidth(180);
    material_layout->addWidget(material_, 1);
    database_ = new QPushButton(QCoreApplication::translate("cadcat", "Database..."));
    database_->setToolTip(QCoreApplication::translate("cadcat", "Search the dataset of materials and use one of them"));
    material_layout->addWidget(database_);
    layout->addWidget(material_box);
    connect(material_, &QComboBox::activated, this, [this](int index) {
        if (!filling_) {
            use_material(material_->itemData(index).toString());
        }
    });
    connect(database_, &QPushButton::clicked, this, [this] { browse_database(); });

    auto *results = new QGroupBox(QCoreApplication::translate("cadcat", "Result"));
    auto *form = new QFormLayout(results);
    volume_ = new QLabel;
    area_ = new QLabel;
    mass_ = new QLabel;
    centre_ = new QLabel;
    moments_ = new QLabel;
    for (QLabel *label : {volume_, area_, mass_, centre_, moments_}) {
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    }
    density_ = new QDoubleSpinBox;
    density_->setRange(0.0001, 30.0);
    density_->setDecimals(4);
    density_->setSingleStep(0.1);
    density_->setSuffix(QStringLiteral(" g/cm³"));
    density_->setToolTip(QCoreApplication::translate("cadcat", "The density the figures are worked out with. A value typed here is not kept in the design; choose a material to keep one."));
    form->addRow(QCoreApplication::translate("cadcat", "Density:"), density_);
    form->addRow(QCoreApplication::translate("cadcat", "Volume:"), volume_);
    form->addRow(QCoreApplication::translate("cadcat", "Area:"), area_);
    form->addRow(QCoreApplication::translate("cadcat", "Mass:"), mass_);
    form->addRow(QCoreApplication::translate("cadcat", "Center of gravity G:"), centre_);
    form->addRow(QCoreApplication::translate("cadcat", "Principal moments:"), moments_);
    layout->addWidget(results);
    connect(density_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (!filling_) {
            override_density_ = value;
            refresh();
        }
    });

    status_ = new QLabel;
    status_->setWordWrap(true);
    status_->setStyleSheet(QStringLiteral("color: #555;"));
    layout->addWidget(status_);
    keep_ = new QCheckBox(QCoreApplication::translate("cadcat", "Keep measure"));
    keep_->setToolTip(QCoreApplication::translate("cadcat", "Every measure made while this is on is kept in the tree under Measures"));
    layout->addWidget(keep_);
    create_ = new QPushButton(QCoreApplication::translate("cadcat", "Create geometry"));
    create_->setToolTip(QCoreApplication::translate("cadcat", "A point at the center of gravity, in a Geometrical Set of the part"));
    create_->setEnabled(false);
    layout->addWidget(create_);
    connect(create_, &QPushButton::clicked, this, [this] {
        if (create_point && have_centre_) {
            create_point(centre_point_[0], centre_point_[1], centre_point_[2]);
        }
    });
    auto *box = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::close);
    layout->addWidget(box);
}

void NgInertiaDialog::bind(NgDocument *document, NgViewer *viewer) {
    document_ = document;
    viewer_ = viewer;
    override_density_ = -1;
    bodies_.clear();
    label_.clear();
}

void NgInertiaDialog::closeEvent(QCloseEvent *event) {
    QDialog::closeEvent(event);
    emit closed();
}

void NgInertiaDialog::select(const QStringList &bodies, const QString &label, NgDocument *document) {
    document_ = document;
    if (bodies == bodies_ && label == label_ && isVisible()) {
        return;   // the same again
    }
    bodies_ = bodies;
    label_ = label;
    override_density_ = -1;   // another selection: its materials' densities again
    refresh();
}

void NgInertiaDialog::fill_materials() {
    filling_ = true;
    material_->clear();
    material_->addItem(QCoreApplication::translate("cadcat", "(no material)"), QString());
    try {
        for (const QJsonValue &value : ask_array(*document_, {{QStringLiteral("query"), QStringLiteral("materials")}})) {
            const QJsonObject material = value.toObject();
            material_->addItem(QCoreApplication::translate("cadcat", "%1  (%2 g/cm³)").arg(material.value(QStringLiteral("name")).toString()).arg(material.value(QStringLiteral("density")).toDouble()),
                               material.value(QStringLiteral("id")).toString());
        }
    } catch (const std::exception &) {
    }
    filling_ = false;
}

void NgInertiaDialog::refresh() {
    if (document_ == nullptr) {
        return;
    }
    // A product keeps no materials of its own: its bodies belong to the parts, and the material is set in the part.
    const bool product = document_->is_product();
    material_->setEnabled(!product);
    database_->setEnabled(!product);
    material_->setToolTip(product ? QCoreApplication::translate("cadcat", "The material belongs to the part: set it in the part's own window") : QString());
    fill_materials();
    try {
        QStringList uids = bodies_.isEmpty() ? all_body_uids(*document_) : bodies_;
        QJsonObject query{{QStringLiteral("query"), QStringLiteral("properties")}, {QStringLiteral("bodies"), QJsonArray::fromStringList(uids)}};
        if (override_density_ > 0) {
            QJsonObject densities;
            for (const QString &uid : uids) {
                densities.insert(uid, override_density_);
            }
            query.insert(QStringLiteral("densities"), densities);
        } else {
            query.insert(QStringLiteral("density"), 1.0);   // what a body without a material is given (classic CAD: 1000 kg/m3)
        }
        const QJsonObject answer = ask(*document_, query);
        const QJsonObject total = answer.value(QStringLiteral("total")).toObject();
        selection_->setText(label_.isEmpty() ? QCoreApplication::translate("cadcat", "The whole design (%1 bodies)").arg(uids.size()) : label_);

        // The materials and densities of what is measured: one, or "not uniform".
        QSet<QString> materials;
        QSet<double> densities;
        for (const QJsonValue &value : answer.value(QStringLiteral("bodies")).toArray()) {
            const QJsonObject body = value.toObject();
            materials.insert(body.value(QStringLiteral("material")).toString());
            densities.insert(body.value(QStringLiteral("density")).toDouble());
        }
        filling_ = true;
        if (densities.size() == 1) {
            density_->setValue(*densities.begin());
            density_->setSpecialValueText(QString());
        } else {
            density_->setSpecialValueText(QStringLiteral("not uniform"));
            density_->setValue(density_->minimum());
        }
        if (materials.size() == 1) {
            const int at = material_->findData(*materials.begin());
            material_->setCurrentIndex(at >= 0 ? at : 0);
        } else {
            material_->setCurrentIndex(-1);
        }
        filling_ = false;

        const double volume = total.value(QStringLiteral("volume")).toDouble();
        volume_->setText(QCoreApplication::translate("cadcat", "%1 cm³   (%2 mm³)").arg(volume / 1000.0, 0, 'f', 3).arg(volume, 0, 'f', 1));
        area_->setText(QCoreApplication::translate("cadcat", "%1 mm²").arg(total.value(QStringLiteral("area")).toDouble(), 0, 'f', 3));
        if (total.contains(QStringLiteral("mass"))) {
            mass_->setText(QCoreApplication::translate("cadcat", "%1 kg").arg(total.value(QStringLiteral("mass")).toDouble(), 0, 'f', 4));
        } else {
            mass_->setText(QStringLiteral("-"));
        }
        const QJsonArray centre = total.value(QStringLiteral("center_of_mass")).toArray();
        have_centre_ = centre.size() == 3;
        for (int i = 0; i < 3 && have_centre_; ++i) {
            centre_point_[i] = centre.at(i).toDouble();
        }
        create_->setEnabled(have_centre_ && !document_->is_product());
        centre_->setText(centre.size() == 3 ? QCoreApplication::translate("cadcat", "(%1 ; %2 ; %3) mm").arg(centre.at(0).toDouble(), 0, 'f', 3).arg(centre.at(1).toDouble(), 0, 'f', 3).arg(centre.at(2).toDouble(), 0, 'f', 3)
                                            : QStringLiteral("-"));
        const QJsonArray inertia = total.value(QStringLiteral("inertia")).toArray();
        if (inertia.size() == 3) {
            double a[3][3];
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    a[i][j] = inertia.at(i).toArray().at(j).toDouble();
                }
            }
            const std::array<double, 3> m = eigenvalues(a);
            moments_->setText(QCoreApplication::translate("cadcat", "%1 ; %2 ; %3  kg·mm²").arg(m[0], 0, 'g', 5).arg(m[1], 0, 'g', 5).arg(m[2], 0, 'g', 5));
        } else {
            moments_->setText(QStringLiteral("-"));
        }
        if (keep_->isChecked() && keep_record) {
            QStringList lines{QCoreApplication::translate("cadcat", "Selection: %1").arg(selection_->text()), QCoreApplication::translate("cadcat", "Density: %1 g/cm³").arg(density_->value(), 0, 'f', 4),
                              QCoreApplication::translate("cadcat", "Volume: %1").arg(volume_->text()), QCoreApplication::translate("cadcat", "Area: %1").arg(area_->text()),
                              QCoreApplication::translate("cadcat", "Mass: %1").arg(mass_->text()), QCoreApplication::translate("cadcat", "Center of gravity: %1").arg(centre_->text())};
            QJsonArray marks;
            if (have_centre_) {
                const QJsonArray at{centre_point_[0], centre_point_[1], centre_point_[2]};
                marks.append(QJsonObject{{QStringLiteral("a"), at}, {QStringLiteral("b"), at}, {QStringLiteral("text"), mass_->text()}});
            }
            keep_record(QJsonObject{{QStringLiteral("type"), QStringLiteral("inertia")}, {QStringLiteral("a"), QJsonObject{{QStringLiteral("label"), selection_->text()}}},
                                    {QStringLiteral("lines"), QJsonArray::fromStringList(lines)}, {QStringLiteral("marks"), marks},
                                    {QStringLiteral("visible"), true}});
        }
        status_->setText(override_density_ > 0 ? QCoreApplication::translate("cadcat", "Worked out with the density typed here; it is not kept in the design")
                                               : (densities.size() == 1 && materials.contains(QString()) ? QCoreApplication::translate("cadcat", "No material: 1 g/cm³ is taken; choose a material or type a density") : QString()));
    } catch (const std::exception &error) {
        status_->setText(QString::fromUtf8(error.what()));
    }
}

void NgInertiaDialog::use_material(const QString &id) {
    if (document_ == nullptr || document_->is_product()) {
        return;
    }
    try {
        QStringList uids = bodies_.isEmpty() ? all_body_uids(*document_) : bodies_;
        for (const QString &uid : uids) {
            command(*document_, {{QStringLiteral("cmd"), QStringLiteral("set_body_material")}, {QStringLiteral("uid"), uid},
                                 {QStringLiteral("material"), id.isEmpty() ? QJsonValue() : QJsonValue(id)}});
        }
        override_density_ = -1;
        if (changed) {
            changed();   // the look of the bodies follows the material
        }
    } catch (const std::exception &error) {
        status_->setText(QString::fromUtf8(error.what()));
        return;
    }
    refresh();
}

void NgInertiaDialog::browse_database() {
    if (document_ == nullptr) {
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Materials database"));
    dialog.resize(560, 420);
    auto *layout = new QVBoxLayout(&dialog);
    auto *search = new QLineEdit;
    search->setPlaceholderText(QCoreApplication::translate("cadcat", "Search: steel, aluminium, 6061, ..."));
    layout->addWidget(search);
    auto *list = new QListWidget;
    layout->addWidget(list, 1);
    auto *note = new QLabel;
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #555;"));
    layout->addWidget(note);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(list, &QListWidget::itemDoubleClicked, &dialog, [&dialog] { dialog.accept(); });
    const auto fill = [&] {
        list->clear();
        try {
            const QJsonObject answer = ask(*document_, {{QStringLiteral("query"), QStringLiteral("material_dataset")}, {QStringLiteral("search"), search->text()}});
            note->setText(answer.value(QStringLiteral("caution")).toString() + QStringLiteral("  (") + answer.value(QStringLiteral("license")).toString() + QLatin1Char(')'));
            int shown = 0;
            for (const QJsonValue &value : answer.value(QStringLiteral("materials")).toArray()) {
                const QJsonObject material = value.toObject();
                auto *item = new QListWidgetItem(QCoreApplication::translate("cadcat", "%1   -   %2 g/cm³  (%3)").arg(material.value(QStringLiteral("name")).toString())
                                                     .arg(material.value(QStringLiteral("density")).toDouble(), 0, 'f', 3)
                                                     .arg(material.value(QStringLiteral("class")).toString()), list);
                item->setData(Qt::UserRole, QJsonDocument(material).toJson(QJsonDocument::Compact));
                if (++shown >= 300) {
                    break;
                }
            }
        } catch (const std::exception &error) {
            note->setText(QString::fromUtf8(error.what()));
        }
    };
    connect(search, &QLineEdit::textChanged, &dialog, fill);
    fill();
    if (dialog.exec() != QDialog::Accepted || list->currentItem() == nullptr) {
        return;
    }
    const QJsonObject material = QJsonDocument::fromJson(list->currentItem()->data(Qt::UserRole).toByteArray()).object();
    QString id = material.value(QStringLiteral("id")).toString();
    id.replace(QLatin1Char('/'), QLatin1Char('_'));
    try {
        bool known = false;
        for (const QJsonValue &value : ask_array(*document_, {{QStringLiteral("query"), QStringLiteral("materials")}})) {
            known = known || value.toObject().value(QStringLiteral("id")).toString() == id;
        }
        if (!known) {
            QJsonObject create{{QStringLiteral("cmd"), QStringLiteral("create_material")}, {QStringLiteral("id"), id},
                               {QStringLiteral("name"), material.value(QStringLiteral("name")).toString()},
                               {QStringLiteral("density"), material.value(QStringLiteral("density")).toDouble()},
                               {QStringLiteral("class"), material.value(QStringLiteral("class")).toString()}};
            if (material.contains(QStringLiteral("properties"))) {
                create.insert(QStringLiteral("properties"), material.value(QStringLiteral("properties")));
            }
            if (material.contains(QStringLiteral("reference"))) {
                create.insert(QStringLiteral("reference"), material.value(QStringLiteral("reference")));
            }
            command(*document_, create);
        }
    } catch (const std::exception &error) {
        status_->setText(QString::fromUtf8(error.what()));
        return;
    }
    use_material(id);
}

} // namespace cadcat
