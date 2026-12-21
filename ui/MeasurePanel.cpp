// SPDX-License-Identifier: MIT
#include "MeasurePanel.hpp"
#include "Materials.hpp"

#include <gp.hxx>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>

namespace modeleta {

namespace {

QString tr_ui(const char *text) {
    return QCoreApplication::translate("ui", text);
}

} // namespace

MeasurePanel::MeasurePanel(QWidget *parent) : QWidget(parent) {
    auto *top = new QVBoxLayout(this);
    top->setContentsMargins(8, 8, 8, 8);

    auto *head = new QHBoxLayout;
    auto *title = new QLabel(tr_ui("Measure"));
    QFont bold = title->font();
    bold.setBold(true);
    bold.setPointSizeF(bold.pointSizeF() * 1.1);
    title->setFont(bold);
    head->addWidget(title);
    head->addStretch();
    auto *close = new QToolButton;
    close->setText(QStringLiteral("✕"));
    close->setAutoRaise(true);
    close->setToolTip(tr_ui("Close (the tool ends)"));
    connect(close, &QToolButton::clicked, this, &MeasurePanel::closed);
    head->addWidget(close);
    top->addLayout(head);

    filter_row_ = new QWidget;
    auto *filter_row = new QHBoxLayout(filter_row_);
    filter_row->setContentsMargins(0, 0, 0, 0);
    filter_row->addWidget(new QLabel(tr_ui("Pick:")));
    filter_ = new QComboBox;
    filter_->addItem(tr_ui("Automatic"), int(PickFilter::Auto));
    filter_->addItem(tr_ui("Face"), int(PickFilter::Face));
    filter_->addItem(tr_ui("Edge"), int(PickFilter::Edge));
    filter_->addItem(tr_ui("Point"), int(PickFilter::Vertex));
    filter_->addItem(tr_ui("Body"), int(PickFilter::Body));
    filter_->setToolTip(tr_ui("Automatic takes a point before an edge before a face"));
    connect(filter_, &QComboBox::currentIndexChanged, this, [this] { emit filter_changed(filter()); });
    filter_row->addWidget(filter_, 1);
    top->addWidget(filter_row_);

    // Measured to: the faces as they are, or the infinite plane, the axis, the centre they stand for.
    auto *ideal_row = new QHBoxLayout;
    ideal_row->addWidget(new QLabel(tr_ui("Measure to:")));
    ideal_ = new QComboBox;
    ideal_->addItem(tr_ui("faces and edges"), false);
    ideal_->addItem(tr_ui("planes, axes, centres"), true);
    ideal_->setToolTip(tr_ui("Planes, axes, centres: a flat face counts as its infinite plane, a hole or a cylinder as its "
                             "axis, a sphere and a circle as their centre"));
    connect(ideal_, &QComboBox::currentIndexChanged, this, &MeasurePanel::options_changed);
    ideal_row->addWidget(ideal_, 1);
    top->addLayout(ideal_row);

    // The axis system the coordinates, the differences, the projection and the box are given in.
    auto *frame_row = new QHBoxLayout;
    frame_row->addWidget(new QLabel(tr_ui("Axis system:")));
    frame_ = new QComboBox;
    frame_->addItem(tr_ui("absolute"), -1);
    connect(frame_, &QComboBox::currentIndexChanged, this, &MeasurePanel::options_changed);
    frame_row->addWidget(frame_, 1);
    top->addLayout(frame_row);

    picked_ = new QLabel;
    picked_->setWordWrap(true);
    picked_->setStyleSheet(QStringLiteral("QLabel { background: #ecf8d8; color: #27500a; border-radius: 4px; padding: 4px 6px; }"));
    top->addWidget(picked_);

    results_ = new QTreeWidget;
    results_->setColumnCount(2);
    results_->setHeaderHidden(true);
    results_->setRootIsDecorated(false);
    results_->setUniformRowHeights(false);   // a long value wraps to a second line
    results_->setTextElideMode(Qt::ElideNone);
    results_->setSelectionMode(QAbstractItemView::SingleSelection);
    results_->header()->setStretchLastSection(false);
    // The name as long as it is, the value takes the rest (right-aligned).
    results_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    results_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    results_->setWordWrap(true);
    connect(results_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        emit row_chosen(item != nullptr ? results_->indexOfTopLevelItem(item) : -1);
    });
    top->addWidget(results_, 1);

    // Projected On: the distance also in a plane and across it.
    auto *projection_row = new QHBoxLayout;
    projection_row->addWidget(new QLabel(tr_ui("Projected on:")));
    projection_ = new QComboBox;
    projection_->addItem(tr_ui("none"), 0);
    projection_->addItem(QStringLiteral("XY"), 3);
    projection_->addItem(QStringLiteral("YZ"), 1);
    projection_->addItem(QStringLiteral("ZX"), 2);
    projection_->setToolTip(tr_ui("With two elements picked: their distance seen square to the plane, and the rest across it"));
    connect(projection_, &QComboBox::currentIndexChanged, this, &MeasurePanel::projection_changed);
    projection_row->addWidget(projection_, 1);
    top->addLayout(projection_row);

    // Analyses: the draft of the faces to the axis system's Z, the curvature comb of the picked edges.
    auto *analysis_row = new QHBoxLayout;
    analysis_row->addWidget(new QLabel(tr_ui("Analysis:")));
    analysis_ = new QComboBox;
    analysis_->addItem(tr_ui("none"), int(Analysis::None));
    analysis_->addItem(tr_ui("mass properties"), int(Analysis::Inertia));
    analysis_->addItem(tr_ui("draft"), int(Analysis::Draft));
    analysis_->addItem(tr_ui("curvature of edges"), int(Analysis::Curvature));
    analysis_->addItem(tr_ui("zebra"), int(Analysis::Zebra));
    analysis_->addItem(tr_ui("curvature map"), int(Analysis::CurvatureMap));
    analysis_->addItem(tr_ui("isocurves"), int(Analysis::Isocurves));
    analysis_->addItem(tr_ui("minimum radius"), int(Analysis::MinRadius));
    analysis_->setToolTip(tr_ui("Draft: the faces coloured by their lean to Z of the axis system - green along it by the angle "
                                "or more, red against it, yellow less (not enough draft). Curvature: a comb on the picked edges"));
    analysis_row->addWidget(analysis_, 1);
    draft_ = new QDoubleSpinBox;
    draft_->setRange(0.0, 45.0);
    draft_->setDecimals(1);
    draft_->setSingleStep(0.5);
    draft_->setValue(1.0);
    draft_->setSuffix(QStringLiteral("°"));
    draft_->setToolTip(tr_ui("The draft asked"));
    draft_->setVisible(false);
    // Each analysis' own number: (minimum, maximum, step, decimals, default, suffix, tip).
    struct Number {
        double low, high, step;
        int decimals;
        double start;
        const char *suffix;
        const char *tip;
    };
    static const Number numbers[] = {
        {0, 0, 1, 0, 0, "", ""},                                                              // none
        {0.0, 45.0, 0.5, 1, 1.0, "°", "The draft asked"},                                     // draft
        {0, 0, 1, 0, 0, "", ""},                                                              // curvature of edges
        {2, 60, 1, 0, 12, "", "Stripes over the half turn"},                                  // zebra
        {0.0, 10.0, 0.001, 4, 0.0, " 1/mm", "The scale's end (0: the largest curvature found)"},   // curvature map
        {1, 40, 1, 0, 10, "", "Curves each way on every face"},                               // isocurves
        {0.0, 1000.0, 0.5, 2, 0.0, " mm", "Faces bending tighter are shown red (0: none)"},   // minimum radius
        {0.0, 30.0, 0.1, 3, 0.0, " g/cm³", "The density; 0: each body's own material, 1 g/cm³ without one"}};   // mass properties
    for (const Number &n : numbers) {
        values_.push_back(n.start);
    }
    analysis_row->addWidget(draft_);
    // The mass properties' material: a basic one (grouped) or each body's own.
    material_row_ = new QWidget;
    auto *material_layout = new QVBoxLayout(material_row_);
    material_layout->setContentsMargins(0, 0, 0, 0);
    auto *material_line = new QHBoxLayout;
    material_line->addWidget(new QLabel(tr_ui("Material:")));
    material_ = new QComboBox;
    material_->addItem(tr_ui("(of the part)"), QString());
    QString group;
    for (const BasicMaterial &m : basic_materials()) {
        if (group != QLatin1String(m.group)) {
            group = QLatin1String(m.group);
            material_->addItem(tr_ui(m.group));   // a heading, not to be chosen
            auto *model = qobject_cast<QStandardItemModel *>(material_->model());
            model->item(material_->count() - 1)->setEnabled(false);
        }
        material_->addItem(QStringLiteral("  %1  (%2)").arg(tr_ui(m.name)).arg(m.density, 0, 'f', 2), QStringLiteral("modeleta_") + QLatin1String(m.id));
    }
    material_line->addWidget(material_, 1);
    material_layout->addLayout(material_line);
    copies_ = new QCheckBox(tr_ui("All copies of the chosen parts"));
    copies_->setToolTip(tr_ui("A part used several times: the sum of every copy, not only the one chosen"));
    connect(copies_, &QCheckBox::toggled, this, &MeasurePanel::analysis_changed);
    material_layout->addWidget(copies_);
    assign_ = new QPushButton(tr_ui("Set as the part's material"));
    assign_->setToolTip(tr_ui("The chosen material stays with the bodies of the part"));
    material_layout->addWidget(assign_);
    material_row_->setVisible(false);
    connect(assign_, &QPushButton::clicked, this, &MeasurePanel::assign_requested);
    connect(material_, &QComboBox::activated, this, [this] {
        const double density = material_density();
        values_[std::size_t(Analysis::Inertia)] = density;
        const QSignalBlocker quiet(draft_);
        draft_->setValue(density);
        emit analysis_changed();
    });
    kind_ = new QComboBox;
    kind_->addItem(tr_ui("Gaussian"));
    kind_->addItem(tr_ui("mean"));
    kind_->addItem(tr_ui("largest"));
    kind_->addItem(tr_ui("smallest"));
    kind_->setCurrentIndex(1);
    kind_->setVisible(false);
    auto *kind_row = new QHBoxLayout;
    kind_row->addWidget(kind_);
    connect(kind_, &QComboBox::currentIndexChanged, this, &MeasurePanel::analysis_changed);
    const auto show_number = [this](int) {
        const int index = int(analysis());
        const Number &n = numbers[std::clamp(index, 0, int(std::size(numbers)) - 1)];
        const QSignalBlocker quiet(draft_);
        draft_->setVisible(n.high > n.low);
        draft_->setRange(n.low, n.high);
        draft_->setSingleStep(n.step);
        draft_->setDecimals(n.decimals);
        draft_->setSuffix(QString::fromUtf8(n.suffix));
        draft_->setToolTip(tr_ui(n.tip));
        draft_->setSpecialValueText(analysis() == Analysis::Inertia ? tr_ui("by part") : QString());
        draft_->setValue(values_[std::size_t(index)]);
        kind_->setVisible(analysis() == Analysis::CurvatureMap);
        material_row_->setVisible(analysis() == Analysis::Inertia);
    };
    connect(analysis_, &QComboBox::currentIndexChanged, this, [this, show_number](int index) {
        show_number(index);
        emit analysis_changed();
    });
    connect(draft_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        values_[std::size_t(analysis())] = value;
        if (analysis() == Analysis::Inertia && std::abs(value - material_density()) > 1e-9) {
            material_->setCurrentIndex(0);   // a density typed by hand is no material of the list
        }
        emit analysis_changed();
    });
    top->addLayout(analysis_row);
    top->addLayout(kind_row);
    top->addWidget(material_row_);

    auto *around_row = new QHBoxLayout;
    around_row->addWidget(new QLabel(tr_ui("Envelope:")));
    around_ = new QComboBox;
    around_->addItem(tr_ui("none"), int(Around::None));
    around_->addItem(tr_ui("smallest box"), int(Around::Best));
    around_->addItem(tr_ui("smallest cylinder"), int(Around::Cylinder));
    around_->addItem(tr_ui("cylinder by the arc"), int(Around::Arc));
    around_->addItem(tr_ui("box along the axes"), int(Around::Axes));
    around_->setToolTip(tr_ui("Around the bodies picked (all shown when none is), for a blank: the smallest box or cylinder however "
                              "the part lies, or the box along the axis system's axes"));
    connect(around_, &QComboBox::activated, this, [this] {
        export_->setEnabled(around() != Around::None);
        emit box_requested();
    });
    around_row->addWidget(around_, 1);
    top->addLayout(around_row);
    auto *look_row = new QHBoxLayout;
    look_row->addWidget(new QLabel(tr_ui("Shown as:")));
    look_ = new QComboBox;
    look_->addItem(tr_ui("wireframe"), false);
    look_->addItem(tr_ui("see-through body"), true);
    connect(look_, &QComboBox::activated, this, &MeasurePanel::look_changed);
    look_row->addWidget(look_, 1);
    export_ = new QPushButton(tr_ui("Export STL..."));
    export_->setToolTip(tr_ui("The envelope shown, written as an STL file"));
    export_->setEnabled(false);
    connect(export_, &QPushButton::clicked, this, &MeasurePanel::export_requested);
    look_row->addWidget(export_);
    top->addLayout(look_row);

    auto *buttons = new QHBoxLayout;
    auto *pin = new QPushButton(tr_ui("Pin"));
    pin->setToolTip(tr_ui("The chosen result stays in the view and in the list while measuring goes on"));
    connect(pin, &QPushButton::clicked, this, &MeasurePanel::pin_requested);
    buttons->addWidget(pin);
    auto *copy = new QPushButton(tr_ui("Copy"));
    copy->setToolTip(tr_ui("Copies every result: a row a line, the name and the value apart by a tab"));
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(text()); });
    buttons->addWidget(copy);
    top->addLayout(buttons);

    pinned_ = new QListWidget;
    pinned_->setToolTip(tr_ui("Pinned results; a double-click lets one go"));
    pinned_->setMaximumHeight(110);
    connect(pinned_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) { emit unpin_requested(pinned_->row(item)); });
    top->addWidget(pinned_);
    show_pinned({});

    hint_ = new QLabel;
    hint_->setWordWrap(true);
    hint_->setStyleSheet(QStringLiteral("color: palette(mid);"));
    top->addWidget(hint_);

    setMinimumWidth(240);
    show_results({}, {});
}

std::optional<gp_Dir> MeasurePanel::projection() const {
    switch (projection_->currentData().toInt()) {
    case 1: return gp::DX();
    case 2: return gp::DY();
    case 3: return gp::DZ();
    default: return std::nullopt;
    }
}

MeasurePanel::Analysis MeasurePanel::analysis() const {
    return Analysis(analysis_->currentData().toInt());
}

MeasurePanel::Around MeasurePanel::around() const {
    return Around(around_->currentData().toInt());
}

void MeasurePanel::set_around(Around around) {
    around_->setCurrentIndex(around_->findData(int(around)));
    export_->setEnabled(around != Around::None);
}

bool MeasurePanel::around_see_through() const {
    return look_->currentData().toBool();
}

void MeasurePanel::set_around_see_through(bool on) {
    look_->setCurrentIndex(look_->findData(on));
}

void MeasurePanel::set_analysis(Analysis analysis) {
    analysis_->setCurrentIndex(std::max(0, analysis_->findData(int(analysis))));
}

double MeasurePanel::draft_angle() const {
    return analysis() == Analysis::Draft ? draft_->value() : values_[std::size_t(Analysis::Draft)];
}

double MeasurePanel::analysis_value() const {
    return values_[std::size_t(analysis())];
}

QString MeasurePanel::material_id() const {
    return material_->currentData().toString();
}

QString MeasurePanel::material_name() const {
    return material_->currentIndex() > 0 ? material_->currentText().section(QStringLiteral("  ("), 0, 0).trimmed() : QString();
}

double MeasurePanel::material_density() const {
    const QString id = material_id();
    for (const BasicMaterial &m : basic_materials()) {
        if (id == QStringLiteral("modeleta_") + QLatin1String(m.id)) {
            return m.density;
        }
    }
    return 0;
}

void MeasurePanel::set_material(const QString &id) {
    const int at = material_->findData(id);
    if (at >= 0) {
        material_->setCurrentIndex(at);
        emit material_->activated(at);
    }
}

bool MeasurePanel::all_copies() const {
    return copies_->isChecked();
}

void MeasurePanel::set_all_copies(bool on) {
    copies_->setChecked(on);
}

void MeasurePanel::set_assign_enabled(bool on) {
    assign_->setEnabled(on && !material_id().isEmpty());
}

int MeasurePanel::curvature_kind() const {
    return kind_->currentIndex();
}

bool MeasurePanel::ideal() const {
    return ideal_->currentData().toBool();
}

void MeasurePanel::set_ideal(bool on) {
    ideal_->setCurrentIndex(on ? 1 : 0);
}

void MeasurePanel::set_frames(const QStringList &names) {
    const QString kept = frame_->currentIndex() > 0 ? frame_->currentText() : QString();
    const QSignalBlocker quiet(frame_);
    while (frame_->count() > 1) {
        frame_->removeItem(1);
    }
    for (int i = 0; i < names.size(); ++i) {
        frame_->addItem(names[i], i);
    }
    const int found = kept.isEmpty() ? -1 : frame_->findText(kept);
    frame_->setCurrentIndex(found > 0 ? found : 0);
    frame_->setEnabled(frame_->count() > 1);
    if (!kept.isEmpty() && found <= 0) {
        emit options_changed();   // the frame chosen is gone: back to the absolute one
    }
}

void MeasurePanel::set_frame(int index) {
    frame_->setCurrentIndex(std::max(0, frame_->findData(index)));
}

int MeasurePanel::frame() const {
    return frame_->currentData().toInt();
}

void MeasurePanel::show_pinned(const QStringList &pinned) {
    pinned_->clear();
    pinned_->addItems(pinned);
    pinned_->setVisible(!pinned.isEmpty());
}

void MeasurePanel::set_filter_shown(bool shown) {
    filter_row_->setVisible(shown);
}

void MeasurePanel::set_filter(PickFilter filter) {
    filter_->setCurrentIndex(std::max(0, filter_->findData(int(filter))));
}

void MeasurePanel::set_projection(const QString &plane) {
    const int found = projection_->findText(plane);
    projection_->setCurrentIndex(found >= 0 ? found : 0);
}

PickFilter MeasurePanel::filter() const {
    return PickFilter(filter_->currentData().toInt());
}

void MeasurePanel::show_results(const QStringList &picked, const std::vector<MeasureRow> &rows) {
    rows_ = rows;
    QStringList lines;
    for (int i = 0; i < picked.size(); ++i) {
        lines << QStringLiteral("%1 · %2").arg(i + 1).arg(picked[i]);
    }
    picked_->setText(lines.join(QLatin1Char('\n')));
    picked_->setVisible(!picked.isEmpty());
    projection_->setEnabled(picked.size() == 2);   // it splits the distance of two elements, nothing else
    hint_->setText(picked.isEmpty() ? tr_ui("Click a face, an edge or a point; a second one measures the two together. "
                                            "A ring marks the point a click takes; Shift: no snapping. Three points: their angle.")
                                    : tr_ui("A click on a picked one lets it go, Esc lets all go."));
    const QSignalBlocker quiet(results_);
    results_->clear();
    int chosen = -1, projected = -1;
    for (int i = 0; i < int(rows.size()); ++i) {
        if (rows[i].name == tr_ui("Projected distance")) {
            projected = i;
        }
        auto *item = new QTreeWidgetItem(results_, {rows[i].name, rows[i].value});
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setToolTip(1, rows[i].value);
        if (chosen < 0 && rows[i].from && rows[i].to) {
            chosen = i;
        }
    }
    if (projected >= 0) {
        chosen = projected;   // a plane was chosen: its distance is what is shown in the view
    }
    if (chosen >= 0) {
        results_->setCurrentItem(results_->topLevelItem(chosen));
    }
    emit row_chosen(chosen);
}

QString MeasurePanel::text() const {
    QStringList lines;
    for (const MeasureRow &row : rows_) {
        lines << row.name + QLatin1Char('\t') + row.value;
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace modeleta
