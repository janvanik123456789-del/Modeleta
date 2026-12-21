// SPDX-License-Identifier: MIT
#include "NgPropertiesDialog.hpp"

#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QTabWidget>
#include <QVBoxLayout>

namespace cadcat {
namespace {

// A read-only field the way classic CAD shows a measured value.
QLineEdit *field(const QString &text) {
    auto *edit = new QLineEdit(text);
    edit->setReadOnly(true);
    return edit;
}

QComboBox *greyed(const QString &text) {
    auto *combo = new QComboBox;
    combo->addItem(text);
    combo->setEnabled(false);   // the kernel does not hold this property (docs/VLASTNOSTI.md)
    return combo;
}

// A swatch for a colour in a list.
QIcon swatch(const QColor &color) {
    QPixmap pixmap(28, 14);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setPen(QColor(90, 90, 100));
    painter.setBrush(color);
    painter.drawRect(QRect(0, 0, 27, 13));
    return QIcon(pixmap);
}

// The classic colours of the Graphic tab, the first one meaning "the look the view gives by itself".
QComboBox *color_list(const QString &automatic) {
    auto *combo = new QComboBox;
    combo->addItem(automatic, QColor());
    const struct { const char *name; QColor color; } colors[] = {
        {QT_TRANSLATE_NOOP("cadcat", "Black"), QColor(0, 0, 0)}, {QT_TRANSLATE_NOOP("cadcat", "White"), QColor(255, 255, 255)}, {QT_TRANSLATE_NOOP("cadcat", "Grey"), QColor(150, 150, 156)}, {QT_TRANSLATE_NOOP("cadcat", "Red"), QColor(220, 40, 40)},
        {QT_TRANSLATE_NOOP("cadcat", "Orange"), QColor(240, 140, 40)}, {QT_TRANSLATE_NOOP("cadcat", "Yellow"), QColor(245, 215, 70)}, {QT_TRANSLATE_NOOP("cadcat", "Green"), QColor(60, 170, 80)}, {QT_TRANSLATE_NOOP("cadcat", "Cyan"), QColor(60, 190, 200)},
        {QT_TRANSLATE_NOOP("cadcat", "Blue"), QColor(60, 100, 220)}, {QT_TRANSLATE_NOOP("cadcat", "Purple"), QColor(150, 90, 200)}, {QT_TRANSLATE_NOOP("cadcat", "Pink"), QColor(240, 130, 180)}, {QT_TRANSLATE_NOOP("cadcat", "Brown"), QColor(140, 100, 60)}};
    for (const auto &entry : colors) {
        combo->addItem(swatch(entry.color), QCoreApplication::translate("cadcat", entry.name), entry.color);
    }
    return combo;
}

QComboBox *line_type_list() {
    auto *combo = new QComboBox;
    combo->addItem(QCoreApplication::translate("cadcat", "Auto"), 0);
    for (int type = 1; type <= 7; ++type) {
        combo->addItem(QString::number(type), type);
    }
    return combo;
}

// The classic thicknesses in millimetres.
QComboBox *thickness_list() {
    auto *combo = new QComboBox;
    combo->addItem(QCoreApplication::translate("cadcat", "Auto"), 0);
    const char *millimetres[] = {"0,13", "0,35", "0,5", "0,7", "1", "1,4", "2", "5"};
    for (int width = 1; width <= 8; ++width) {
        combo->addItem(QCoreApplication::translate("cadcat", "%1: %2 mm").arg(width).arg(QString::fromLatin1(millimetres[width - 1])), width);
    }
    return combo;
}

QComboBox *symbol_list() {
    auto *combo = new QComboBox;
    combo->addItem(QCoreApplication::translate("cadcat", "Auto"), 0);
    const char *names[] = {".", "x", "+", "o", "square", "*"};
    for (int symbol = 1; symbol <= 6; ++symbol) {
        combo->addItem(QString::fromLatin1(names[symbol - 1]), symbol);
    }
    return combo;
}

void choose(QComboBox *combo, const QVariant &data) {
    const int at = combo->findData(data);
    combo->setCurrentIndex(at >= 0 ? at : 0);
}

QColor color_of(const QComboBox *combo) {
    return combo->currentData().value<QColor>();
}

class PropertiesDialog : public QDialog {
public:
    PropertiesDialog(QWidget *parent, const NgPropertiesView &view, const NgPropertiesActions &actions)
        : QDialog(parent), view_(view), actions_(actions) {
        setWindowTitle(QCoreApplication::translate("cadcat", "Properties"));
        auto *layout = new QVBoxLayout(this);

        auto *selection_row = new QHBoxLayout;
        selection_row->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Current selection :")));
        auto *selection = new QComboBox;
        selection->addItem(view.selection);
        selection->setEnabled(false);
        selection_row->addWidget(selection, 1);
        layout->addLayout(selection_row);

        pages_ = new QTabWidget;
        for (const NgPropertyTab &tab : view.tabs) {
            pages_->addTab(plain_page(tab), tab.title);
        }
        if (view.has_mass) {
            pages_->addTab(mass_page(), QCoreApplication::translate("cadcat", "Mass"));
        }
        if (false) {   // Modeleta: the appearance is in the right-click menu, Properties has no Graphic tab
            pages_->addTab(graphic_page(), QCoreApplication::translate("cadcat", "Graphic"));
        }
        layout->addWidget(pages_, 1);

        auto *ok = new QPushButton(QCoreApplication::translate("cadcat", "OK"));
        auto *apply = new QPushButton(QCoreApplication::translate("cadcat", "Apply"));
        auto *close = new QPushButton(QCoreApplication::translate("cadcat", "Close"));
        ok->setDefault(true);
        const bool editable = name_edit_ != nullptr;
        ok->setEnabled(editable);
        apply->setEnabled(editable);
        auto *buttons = new QHBoxLayout;
        buttons->addStretch();
        buttons->addWidget(ok);
        buttons->addWidget(apply);
        buttons->addWidget(close);
        layout->addLayout(buttons);

        connect(ok, &QPushButton::clicked, this, [this] {
            if (apply_now()) {
                accept();
            }
        });
        connect(apply, &QPushButton::clicked, this, [this] { apply_now(); });
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        setMinimumWidth(460);
    }

    void select_tab(int index) {
        pages_->setCurrentIndex(index);
    }

private:
    QWidget *plain_page(const NgPropertyTab &tab) {
        auto *page = new QWidget;
        auto *form = new QFormLayout(page);
        form->setLabelAlignment(Qt::AlignLeft);
        for (int i = 0; i < tab.rows.size(); ++i) {
            const NgPropertyRow &row = tab.rows.at(i);
            if (tab.editable_name && i == 0) {
                name_edit_ = new QLineEdit(row.value);
                name_start_ = row.value;
                form->addRow(row.label + QLatin1Char(':'), name_edit_);
                continue;
            }
            auto *value = new QLabel(row.value);
            value->setTextInteractionFlags(Qt::TextSelectableByMouse);
            form->addRow(row.label.isEmpty() ? QString() : row.label + QLatin1Char(':'), value);
        }
        return page;
    }

    // The classic Mass tab: General, Center of Gravity, Inertia Matrix, Only main body.
    QWidget *mass_page() {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);

        auto *general = new QGroupBox(QCoreApplication::translate("cadcat", "General"));
        auto *general_form = new QFormLayout(general);
        density_ = field(QString());
        volume_ = field(QString());
        mass_ = field(QString());
        surface_ = field(QString());
        general_form->addRow(QCoreApplication::translate("cadcat", "Density:"), density_);
        general_form->addRow(QCoreApplication::translate("cadcat", "Volume:"), volume_);
        general_form->addRow(QCoreApplication::translate("cadcat", "Mass:"), mass_);
        general_form->addRow(QCoreApplication::translate("cadcat", "Surface:"), surface_);

        auto *center = new QGroupBox(QCoreApplication::translate("cadcat", "Center of Gravity"));
        auto *center_form = new QFormLayout(center);
        const char *axes[3] = {"x=", "y=", "z="};
        for (int i = 0; i < 3; ++i) {
            center_[i] = field(QString());
            center_form->addRow(QString::fromLatin1(axes[i]), center_[i]);
        }
        auto *top = new QHBoxLayout;
        top->addWidget(general);
        top->addWidget(center);
        layout->addLayout(top);

        auto *inertia = new QGroupBox(QCoreApplication::translate("cadcat", "Inertia Matrix"));
        auto *grid = new QGridLayout(inertia);
        const char *names[3] = {"x", "y", "z"};
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                inertia_[r][c] = field(QString());
                grid->addWidget(new QLabel(QStringLiteral("I%1%2=").arg(QString::fromLatin1(names[r]), QString::fromLatin1(names[c]))),
                                r, c * 2);
                grid->addWidget(inertia_[r][c], r, c * 2 + 1);
            }
        }
        layout->addWidget(inertia);

        main_body_ = new QCheckBox(QCoreApplication::translate("cadcat", "Only main body"));
        main_body_->setChecked(true);
        main_body_->setVisible(view_.main_body_choice);
        connect(main_body_, &QCheckBox::toggled, this, [this] { fill_mass(); });
        layout->addWidget(main_body_);
        layout->addStretch();
        fill_mass();
        return page;
    }

    void fill_mass() {
        const NgMassData &data = (view_.main_body_choice && !main_body_->isChecked()) ? view_.mass_all : view_.mass;
        density_->setText(quantity_text(data.density, "kg_m3"));
        volume_->setText(quantity_text(data.volume, "cm3"));
        mass_->setText(quantity_text(data.mass, "kg"));
        surface_->setText(quantity_text(data.surface, "mm2"));
        for (int i = 0; i < 3; ++i) {
            center_[i]->setText(quantity_text(data.center[i], "mm"));
            for (int c = 0; c < 3; ++c) {
                inertia_[i][c]->setText(quantity_text(data.inertia[i][c], "kgxm2"));
            }
        }
    }

    // The classic Graphic tab: Fill, Edges, Lines and Curves, Points, Global Properties. What the element does not have stands greyed.
    QWidget *graphic_page() {
        const QString kind = view_.graphic.kind;
        const bool body = kind == QLatin1String("body");
        const bool face = kind == QLatin1String("face");
        const bool plane = kind == QLatin1String("plane");
        const bool axis = kind == QLatin1String("axis");
        const bool point = kind == QLatin1String("point");
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);

        auto *fill = new QGroupBox(QCoreApplication::translate("cadcat", "Fill"));
        auto *fill_grid = new QGridLayout(fill);
        fill_grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Color")), 0, 0);
        fill_grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Transparency")), 0, 1);
        fill_color_ = color_list(QCoreApplication::translate("cadcat", "(body colour)"));
        choose(fill_color_, view_.graphic.fill);
        fill_color_->setEnabled(body || face || plane);
        fill_grid->addWidget(fill_color_, 1, 0);
        auto *level_row = new QHBoxLayout;
        slider_ = new QSlider(Qt::Horizontal);
        slider_->setRange(0, 100);
        slider_->setValue(view_.graphic.transparency);
        slider_->setEnabled(body || plane);
        level_text_ = new QLabel(QString::number(view_.graphic.transparency));
        connect(slider_, &QSlider::valueChanged, this, [this](int value) { level_text_->setText(QString::number(value)); });
        level_row->addWidget(level_text_);
        level_row->addWidget(slider_, 1);
        fill_grid->addLayout(level_row, 1, 1);
        layout->addWidget(fill);

        // Edges: the lines that draw a body (and the border of a plane); Lines and Curves: an axis.
        const auto line_group = [&layout, this](const QString &title, bool color_enabled, bool lines_enabled, QComboBox *&color,
                                                QComboBox *&type, QComboBox *&width, const QColor &chosen) {
            auto *group = new QGroupBox(title);
            auto *grid = new QGridLayout(group);
            grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Color")), 0, 0);
            grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Linetype")), 0, 1);
            grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Thickness")), 0, 2);
            color = color_list(QCoreApplication::translate("cadcat", "Automatic"));
            choose(color, chosen);
            color->setEnabled(color_enabled);
            type = line_type_list();
            choose(type, view_.graphic.line_type);
            type->setEnabled(lines_enabled);
            width = thickness_list();
            choose(width, view_.graphic.width);
            width->setEnabled(lines_enabled);
            grid->addWidget(color, 1, 0);
            grid->addWidget(type, 1, 1);
            grid->addWidget(width, 1, 2);
            layout->addWidget(group);
        };
        line_group(QCoreApplication::translate("cadcat", "Edges"), body, body || plane, edge_color_, edge_type_, edge_width_, view_.graphic.edge_color);
        QComboBox *axis_color = nullptr, *axis_type = nullptr, *axis_width = nullptr;
        line_group(QCoreApplication::translate("cadcat", "Lines and Curves"), axis, axis, axis_color, axis_type, axis_width, view_.graphic.fill);
        axis_color_ = axis_color;
        axis_type_ = axis_type;
        axis_width_ = axis_width;

        auto *points = new QGroupBox(QCoreApplication::translate("cadcat", "Points"));
        auto *points_grid = new QGridLayout(points);
        points_grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Color")), 0, 0);
        points_grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Symbol")), 0, 1);
        point_color_ = color_list(QCoreApplication::translate("cadcat", "Automatic"));
        choose(point_color_, view_.graphic.fill);
        point_color_->setEnabled(point);
        symbol_ = symbol_list();
        choose(symbol_, view_.graphic.symbol);
        symbol_->setEnabled(point);
        points_grid->addWidget(point_color_, 1, 0);
        points_grid->addWidget(symbol_, 1, 1);
        layout->addWidget(points);

        auto *global = new QGroupBox(QCoreApplication::translate("cadcat", "Global Properties"));
        auto *global_grid = new QGridLayout(global);
        auto *shown = new QCheckBox(QCoreApplication::translate("cadcat", "Shown"));
        shown->setChecked(true);
        shown->setEnabled(false);   // hidden and shown from the tree's menu
        auto *pickable = new QCheckBox(QCoreApplication::translate("cadcat", "Pickable"));
        pickable->setChecked(true);
        pickable->setEnabled(false);
        auto *low = new QCheckBox(QCoreApplication::translate("cadcat", "Low Intensity"));
        low->setEnabled(false);
        global_grid->addWidget(shown, 0, 0);
        global_grid->addWidget(pickable, 1, 0);
        global_grid->addWidget(low, 2, 0);
        global_grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Layers")), 0, 1);
        global_grid->addWidget(greyed(QCoreApplication::translate("cadcat", "None")), 1, 1);
        global_grid->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Rendering Style")), 0, 2);
        global_grid->addWidget(greyed(QCoreApplication::translate("cadcat", "No specific rendering")), 1, 2);
        layout->addWidget(global);
        layout->addStretch();
        return page;
    }

    // The tab as set, in one piece.
    NgGraphicData graphic_now() const {
        NgGraphicData data = view_.graphic;
        data.transparency = slider_->value();
        const QString kind = view_.graphic.kind;
        if (kind == QLatin1String("point")) {
            data.fill = color_of(point_color_);
            data.symbol = symbol_->currentData().toInt();
        } else if (kind == QLatin1String("axis")) {
            data.fill = color_of(axis_color_);
            data.line_type = axis_type_->currentData().toInt();
            data.width = axis_width_->currentData().toInt();
        } else {
            data.fill = color_of(fill_color_);
            data.edge_color = color_of(edge_color_);
            data.line_type = edge_type_->currentData().toInt();
            data.width = edge_width_->currentData().toInt();
        }
        return data;
    }

    bool apply_now() {
        if (name_edit_ != nullptr) {
            const QString name = name_edit_->text().trimmed();
            if (name != name_start_) {
                // Classic CAD warns about special characters in a name; the kernel refuses a name it cannot take.
                if (name.isEmpty() || !actions_.rename || !actions_.rename(name)) {
                    return false;
                }
                name_start_ = name;
            }
        }
        if (view_.graphic.available && slider_ != nullptr) {
            const NgGraphicData now = graphic_now();
            const bool changed = now.transparency != graphic_start_.transparency || now.fill != graphic_start_.fill
                                 || now.edge_color != graphic_start_.edge_color || now.line_type != graphic_start_.line_type
                                 || now.width != graphic_start_.width || now.symbol != graphic_start_.symbol;
            if (changed) {
                if (!actions_.graphic || !actions_.graphic(now)) {
                    return false;
                }
                graphic_start_ = now;
            }
        }
        return true;
    }

    NgPropertiesView view_;
    NgPropertiesActions actions_;
    NgGraphicData graphic_start_ = view_.graphic;
    QTabWidget *pages_ = nullptr;
    QLineEdit *name_edit_ = nullptr;
    QString name_start_;
    QLineEdit *density_ = nullptr;
    QLineEdit *volume_ = nullptr;
    QLineEdit *mass_ = nullptr;
    QLineEdit *surface_ = nullptr;
    QLineEdit *center_[3] = {nullptr, nullptr, nullptr};
    QLineEdit *inertia_[3][3] = {{nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}};
    QCheckBox *main_body_ = nullptr;
    QSlider *slider_ = nullptr;
    QComboBox *fill_color_ = nullptr;
    QComboBox *edge_color_ = nullptr, *edge_type_ = nullptr, *edge_width_ = nullptr;
    QComboBox *axis_color_ = nullptr, *axis_type_ = nullptr, *axis_width_ = nullptr;
    QComboBox *point_color_ = nullptr, *symbol_ = nullptr;
    QLabel *level_text_ = nullptr;
};

} // namespace

void run_properties_dialog(QWidget *parent, const NgPropertiesView &view, const NgPropertiesActions &actions) {
    PropertiesDialog dialog(parent, view, actions);
    dialog.exec();
}

QPixmap render_properties_dialog(const NgPropertiesView &view, int tab) {
    PropertiesDialog dialog(nullptr, view, {});
    dialog.select_tab(tab);
    dialog.show();
    return dialog.grab();
}

} // namespace cadcat
