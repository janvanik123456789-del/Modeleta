// SPDX-License-Identifier: MIT

#include "NgOptionsDialog.hpp"

#include "NgAiPanel.hpp"
#include "NgChords.hpp"
#include "NgCommands.hpp"
#include "NgIconLibrary.hpp"
#include "NgIcons.hpp"
#include "NgDimensionStyles.hpp"
#include "NgGraphicsSettings.hpp"
#include "NgGeneralSettings.hpp"
#include "NgMeasureSettings.hpp"
#include "NgPartSettings.hpp"
#include "NgSelectionSettings.hpp"
#include "NgSketcherSettings.hpp"
#include "NgTreeSettings.hpp"
#include "NgUnitsSettings.hpp"

#include <algorithm>
#include <functional>

#include <QCoreApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QInputDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QFileDialog>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QKeySequenceEdit>
#include <QAction>
#include <QListWidget>
#include <optional>
#include <QTreeWidget>
#include <QMainWindow>
#include <QHeaderView>
#include <QSet>
#include <QSettings>
#include <QTableWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace cadcat {

// One page of the dialog: builds its controls from QSettings, writes them back on save(), returns to the defaults on
// restore_defaults(). `keywords` are what the search box also looks for.
class NgOptionsPage : public QWidget {
public:
    explicit NgOptionsPage(const QString &title, const QString &keywords = QString())
        : title_(title), keywords_(keywords) {}
    const QString &title() const { return title_; }
    bool matches(const QString &text) const {
        return title_.contains(text, Qt::CaseInsensitive) || keywords_.contains(text, Qt::CaseInsensitive);
    }
    // Empty when the values can be used, else what is wrong (the dialog stays open and says so).
    virtual QString problem() const { return QString(); }
    virtual void save() = 0;
    virtual void restore_defaults() = 0;

private:
    QString title_;
    QString keywords_;
};

namespace {

// A square in which the chosen scheme can be tried: it says what the mouse does as it is dragged.
class MouseTestPad : public QFrame {
public:
    MouseTestPad() {
        setFrameShape(QFrame::StyledPanel);
        setMinimumHeight(90);
        setMouseTracking(true);
    }
    void set_scheme(const NgMouseScheme &scheme) {
        tracker_.set_scheme(scheme);
        text_.clear();
        update();
    }

protected:
    void mousePressEvent(QMouseEvent *event) override {
        tracker_.press(event->buttons(), event->button());
        refresh(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (event->buttons() != Qt::NoButton) {
            tracker_.moved();
            refresh(event);
        }
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        tracker_.release(event->buttons(), event->button());
        refresh(event);
        if (event->buttons() == Qt::NoButton) {
            text_.clear();
            update();
        }
    }
    void wheelEvent(QWheelEvent *event) override {
        const bool in = (event->angleDelta().y() > 0) != tracker_.scheme().reverse_wheel;
        text_ = in ? QCoreApplication::translate("cadcat", "Wheel: comes closer") : QCoreApplication::translate("cadcat", "Wheel: steps back");
        update();
        event->accept();
    }
    void paintEvent(QPaintEvent *event) override {
        QFrame::paintEvent(event);
        QPainter painter(this);
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap,
                         text_.isEmpty() ? QCoreApplication::translate("cadcat", "Try the mouse here: drag with the buttons and keys of the scheme") : text_);
    }

private:
    void refresh(QMouseEvent *event) {
        switch (tracker_.action(event->buttons(), event->modifiers())) {
        case NgNavAction::Orbit: text_ = QCoreApplication::translate("cadcat", "Orbit"); break;
        case NgNavAction::Pan: text_ = QCoreApplication::translate("cadcat", "Pan"); break;
        case NgNavAction::Zoom: text_ = QCoreApplication::translate("cadcat", "Zoom (drag up comes closer)"); break;
        case NgNavAction::None: text_ = event->buttons() == Qt::NoButton ? QString() : QCoreApplication::translate("cadcat", "Nothing"); break;
        }
        update();
    }

    NgChordTracker tracker_;
    QString text_;
};

// The buttons of a gesture and the keys held with them, as two combo boxes.
class GestureRow {
public:
    GestureRow(QFormLayout *form, const QString &label) {
        modifier_ = new QComboBox;
        modifier_->addItem(QCoreApplication::translate("cadcat", "no key"), 0);
        modifier_->addItem(QStringLiteral("Ctrl"), static_cast<int>(Qt::ControlModifier));
        modifier_->addItem(QStringLiteral("Shift"), static_cast<int>(Qt::ShiftModifier));
        modifier_->addItem(QStringLiteral("Alt"), static_cast<int>(Qt::AltModifier));
        modifier_->addItem(QStringLiteral("Ctrl + Shift"), static_cast<int>(Qt::ControlModifier | Qt::ShiftModifier));
        buttons_ = new QComboBox;
        buttons_->addItem(QCoreApplication::translate("cadcat", "not used"), 0);
        buttons_->addItem(QCoreApplication::translate("cadcat", "middle button"), static_cast<int>(Qt::MiddleButton));
        buttons_->addItem(QCoreApplication::translate("cadcat", "right button"), static_cast<int>(Qt::RightButton));
        buttons_->addItem(QCoreApplication::translate("cadcat", "left button"), static_cast<int>(Qt::LeftButton));
        buttons_->addItem(QCoreApplication::translate("cadcat", "middle + left"), static_cast<int>(Qt::MiddleButton | Qt::LeftButton));
        buttons_->addItem(QCoreApplication::translate("cadcat", "middle + right"), static_cast<int>(Qt::MiddleButton | Qt::RightButton));
        buttons_->addItem(QCoreApplication::translate("cadcat", "left + right"), static_cast<int>(Qt::LeftButton | Qt::RightButton));
        auto *row = new QHBoxLayout;
        row->addWidget(modifier_);
        row->addWidget(new QLabel(QStringLiteral("+")));
        row->addWidget(buttons_);
        row->addStretch();
        container_ = new QWidget;
        container_->setLayout(row);
        row->setContentsMargins(0, 0, 0, 0);
        form->addRow(label, container_);
    }
    void set(const NgGesture &gesture) {
        modifier_->setCurrentIndex(std::max(0, modifier_->findData(static_cast<int>(gesture.mods))));
        buttons_->setCurrentIndex(std::max(0, buttons_->findData(static_cast<int>(gesture.buttons))));
    }
    NgGesture get() const {
        NgGesture gesture;
        gesture.mods = Qt::KeyboardModifiers(modifier_->currentData().toInt());
        gesture.buttons = Qt::MouseButtons(buttons_->currentData().toInt());
        return gesture;
    }
    void set_enabled(bool on) { container_->setEnabled(on); }
    void on_change(const std::function<void()> &fn) {
        QObject::connect(modifier_, &QComboBox::currentIndexChanged, container_, [fn] { fn(); });
        QObject::connect(buttons_, &QComboBox::currentIndexChanged, container_, [fn] { fn(); });
    }

private:
    QComboBox *modifier_ = nullptr;
    QComboBox *buttons_ = nullptr;
    QWidget *container_ = nullptr;
};

QSlider *speed_slider(QFormLayout *form, const QString &label, QLabel **value_label) {
    auto *slider = new QSlider(Qt::Horizontal);
    slider->setRange(25, 300);   // per cent
    slider->setSingleStep(5);
    slider->setPageStep(25);
    auto *value = new QLabel;
    value->setMinimumWidth(48);
    QObject::connect(slider, &QSlider::valueChanged, value, [value](int v) { value->setText(QStringLiteral("%1 %").arg(v)); });
    auto *row = new QHBoxLayout;
    row->addWidget(slider, 1);
    row->addWidget(value);
    auto *box = new QWidget;
    box->setLayout(row);
    row->setContentsMargins(0, 0, 0, 0);
    form->addRow(label, box);
    if (value_label != nullptr) {
        *value_label = value;
    }
    return slider;
}

// Tools > Options > Mouse and Navigation.
class MousePage : public NgOptionsPage {
public:
    MousePage() : NgOptionsPage(QCoreApplication::translate("cadcat", "Mouse and Navigation"), QCoreApplication::translate("cadcat", "mouse orbit pan zoom wheel scheme buttons speed")) {
        auto *top = new QVBoxLayout(this);
        auto *scheme_form = new QFormLayout;
        scheme_ = new QComboBox;
        for (const QString &id : NgMouseScheme::preset_ids()) {
            scheme_->addItem(NgMouseScheme::preset_title(id), id);
        }
        scheme_form->addRow(QCoreApplication::translate("cadcat", "Mouse scheme:"), scheme_);
        top->addLayout(scheme_form);

        custom_box_ = new QGroupBox(QCoreApplication::translate("cadcat", "Custom scheme: the drag that does each view change"));
        auto *custom_form = new QFormLayout(custom_box_);
        orbit_ = new GestureRow(custom_form, QCoreApplication::translate("cadcat", "Orbit:"));
        pan_ = new GestureRow(custom_form, QCoreApplication::translate("cadcat", "Pan:"));
        zoom_ = new GestureRow(custom_form, QCoreApplication::translate("cadcat", "Zoom:"));
        note_ = new QLabel;
        note_->setWordWrap(true);
        custom_form->addRow(note_);
        top->addWidget(custom_box_);

        auto *speed_box = new QGroupBox(QCoreApplication::translate("cadcat", "Speed and direction"));
        auto *speed_form = new QFormLayout(speed_box);
        orbit_speed_ = speed_slider(speed_form, QCoreApplication::translate("cadcat", "Orbit speed:"), nullptr);
        pan_speed_ = speed_slider(speed_form, QCoreApplication::translate("cadcat", "Pan speed:"), nullptr);
        zoom_speed_ = speed_slider(speed_form, QCoreApplication::translate("cadcat", "Zoom speed (drag and wheel):"), nullptr);
        reverse_wheel_ = new QCheckBox(QCoreApplication::translate("cadcat", "Reverse the wheel (turn forward to step back)"));
        speed_form->addRow(reverse_wheel_);
        top->addWidget(speed_box);

        pad_ = new MouseTestPad;
        top->addWidget(pad_);
        top->addWidget(new QLabel(QCoreApplication::translate("cadcat", "The left button alone selects and the right button alone opens the menu: neither can be a view change.\n"
            "In the classic scheme the wheel scrolls the tree (Ctrl + wheel zooms); in the others it zooms about the cursor.")));
        top->addStretch();

        const auto changed = [this] { refresh(); };
        connect_changes(changed);
        load(NgMouseScheme::load());
    }

    QString problem() const override {
        const NgMouseScheme s = current();
        if (s.classic()) {
            return QString();
        }
        return custom_problem(s);
    }
    void save() override { current().save(); }
    void restore_defaults() override { load(NgMouseScheme()); }

private:
    // What the three gestures must not be: a click action's own button, or two of them equal.
    static QString custom_problem(const NgMouseScheme &s) {
        const auto bad = [](const NgGesture &g) {
            return g.valid() && g.mods == Qt::NoModifier && (g.buttons == Qt::LeftButton || g.buttons == Qt::RightButton);
        };
        if (bad(s.orbit) || bad(s.pan) || bad(s.zoom)) {
            return QCoreApplication::translate("cadcat", "The left or the right button alone cannot orbit, pan or zoom: they select and open the menu. Add a key.");
        }
        const auto same = [](const NgGesture &a, const NgGesture &b) { return a.valid() && b.valid() && a == b; };
        if (same(s.orbit, s.pan) || same(s.orbit, s.zoom) || same(s.pan, s.zoom)) {
            return QCoreApplication::translate("cadcat", "Two view changes have the same buttons and keys.");
        }
        return QString();
    }

    void connect_changes(const std::function<void()> &fn) {
        QObject::connect(scheme_, &QComboBox::currentIndexChanged, this, [fn] { fn(); });
        orbit_->on_change(fn);
        pan_->on_change(fn);
        zoom_->on_change(fn);
        QObject::connect(reverse_wheel_, &QCheckBox::toggled, this, [fn] { fn(); });
        for (QSlider *slider : {orbit_speed_, pan_speed_, zoom_speed_}) {
            QObject::connect(slider, &QSlider::valueChanged, this, [fn] { fn(); });
        }
    }

    void load(const NgMouseScheme &s) {
        loading_ = true;
        scheme_->setCurrentIndex(std::max(0, scheme_->findData(s.id)));
        const NgMouseScheme shown = s.id == QLatin1String("custom") ? s : NgMouseScheme::preset(s.id);
        orbit_->set(shown.orbit);
        pan_->set(shown.pan);
        zoom_->set(shown.zoom);
        reverse_wheel_->setChecked(s.reverse_wheel);
        orbit_speed_->setValue(qRound(s.orbit_speed * 100));
        pan_speed_->setValue(qRound(s.pan_speed * 100));
        zoom_speed_->setValue(qRound(s.zoom_speed * 100));
        loading_ = false;
        refresh();
    }

    NgMouseScheme current() const {
        NgMouseScheme s = NgMouseScheme::preset(scheme_->currentData().toString());
        if (s.id == QLatin1String("custom")) {
            s.orbit = orbit_->get();
            s.pan = pan_->get();
            s.zoom = zoom_->get();
        }
        s.reverse_wheel = reverse_wheel_->isChecked();
        s.orbit_speed = orbit_speed_->value() / 100.0;
        s.pan_speed = pan_speed_->value() / 100.0;
        s.zoom_speed = zoom_speed_->value() / 100.0;
        return s;
    }

    void refresh() {
        if (loading_) {
            return;
        }
        const bool custom = scheme_->currentData().toString() == QLatin1String("custom");
        custom_box_->setEnabled(custom);
        if (!custom) {
            // The boxes show what the chosen scheme does; they can be edited only in the custom one.
            loading_ = true;
            const NgMouseScheme shown = NgMouseScheme::preset(scheme_->currentData().toString());
            orbit_->set(shown.orbit);
            pan_->set(shown.pan);
            zoom_->set(shown.zoom);
            loading_ = false;
        }
        note_->setText(problem());
        note_->setStyleSheet(QStringLiteral("color: #b00020;"));
        pad_->set_scheme(current());
    }

    QComboBox *scheme_ = nullptr;
    QGroupBox *custom_box_ = nullptr;
    GestureRow *orbit_ = nullptr;
    GestureRow *pan_ = nullptr;
    GestureRow *zoom_ = nullptr;
    QLabel *note_ = nullptr;
    QSlider *orbit_speed_ = nullptr;
    QSlider *pan_speed_ = nullptr;
    QSlider *zoom_speed_ = nullptr;
    QCheckBox *reverse_wheel_ = nullptr;
    MouseTestPad *pad_ = nullptr;
    bool loading_ = false;
};

// A button that shows a colour and asks for another when pressed.
class ColorButton : public QPushButton {
public:
    explicit ColorButton(const QString &title) : title_(title) {
        setMinimumWidth(110);
        connect(this, &QPushButton::clicked, this, [this] {
            const QColor chosen = QColorDialog::getColor(color_, this, title_);
            if (chosen.isValid()) {
                set_color(chosen);
            }
        });
    }
    void set_color(const QColor &color) {
        color_ = color;
        const QColor text = color.lightness() < 128 ? Qt::white : Qt::black;
        setStyleSheet(QStringLiteral("background-color: %1; color: %2;").arg(color.name(), text.name()));
        setText(color.name());
    }
    const QColor &color() const { return color_; }

private:
    QString title_;
    QColor color_;
};

// Tools > Options > Graphics (docs/NASTAVENI.md, first part: colours, background, light, anti-aliasing).
// It is three pages under Look: the colours; the edges and the view mode; the light, the quality and the accuracy.
// Each page holds the controls of its part only and writes only its own settings.
class GraphicsPage : public NgOptionsPage {
public:
    enum class Part { Colours, Edges, Light };

    explicit GraphicsPage(Part part)
        : NgOptionsPage(part == Part::Colours ? QCoreApplication::translate("cadcat", "Colours of the view")
                        : part == Part::Edges ? QCoreApplication::translate("cadcat", "Edges and view mode")
                                              : QCoreApplication::translate("cadcat", "Light and quality"),
                        part == Part::Colours ? QCoreApplication::translate("cadcat", "background colour color gradient selection preselection body")
                        : part == Part::Edges ? QCoreApplication::translate("cadcat", "edge line width smooth vertices triangles view mode z-buffer depth isolines")
                                              : QCoreApplication::translate("cadcat", "light shading ambient anti-aliasing msaa accuracy sag mesh tessellation")),
          part_(part) {
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto *inner = new QWidget;
        scroll->setWidget(inner);
        outer->addWidget(scroll);
        auto *top = new QVBoxLayout(inner);

        if (part_ == Part::Colours) {
        auto *background = new QGroupBox(QCoreApplication::translate("cadcat", "Background"));
        auto *background_form = new QFormLayout(background);
        gradient_ = new QCheckBox(QCoreApplication::translate("cadcat", "Graduated colour background"));
        background_form->addRow(gradient_);
        top_color_ = new ColorButton(QCoreApplication::translate("cadcat", "Background, top"));
        bottom_color_ = new ColorButton(QCoreApplication::translate("cadcat", "Background, bottom"));
        background_form->addRow(QCoreApplication::translate("cadcat", "Top (the only colour when not graduated):"), top_color_);
        background_form->addRow(QCoreApplication::translate("cadcat", "Bottom:", "background"), bottom_color_);
        top->addWidget(background);

        auto *colors = new QGroupBox(QCoreApplication::translate("cadcat", "Colours of the view"));
        auto *colors_form = new QFormLayout(colors);
        selected_ = new ColorButton(QCoreApplication::translate("cadcat", "Selected elements"));
        preselected_ = new ColorButton(QCoreApplication::translate("cadcat", "Preselected elements"));
        body_ = new ColorButton(QCoreApplication::translate("cadcat", "Body without a colour of its own"));
        colors_form->addRow(QCoreApplication::translate("cadcat", "Selected elements:"), selected_);
        colors_form->addRow(QCoreApplication::translate("cadcat", "Preselected elements (under the cursor):"), preselected_);
        colors_form->addRow(QCoreApplication::translate("cadcat", "Body without a colour of its own:"), body_);
        top->addWidget(colors);
        }

        if (part_ == Part::Edges) {
        auto *edges = new QGroupBox(QCoreApplication::translate("cadcat", "Edges of bodies"));
        auto *edges_form = new QFormLayout(edges);
        edges_shown_ = new QCheckBox(QCoreApplication::translate("cadcat", "Draw the edges"));
        edges_form->addRow(edges_shown_);
        edge_ = new ColorButton(QCoreApplication::translate("cadcat", "Edges"));
        edges_form->addRow(QCoreApplication::translate("cadcat", "Colour:"), edge_);
        edge_width_ = new QDoubleSpinBox;
        edge_width_->setRange(0.5, 5.0);
        edge_width_->setSingleStep(0.5);
        edge_width_->setSuffix(QStringLiteral(" px"));
        edges_form->addRow(QCoreApplication::translate("cadcat", "Width:"), edge_width_);
        top->addWidget(edges);
        }

        if (part_ == Part::Light) {
        auto *quality = new QGroupBox(QCoreApplication::translate("cadcat", "Light and quality"));
        auto *quality_form = new QFormLayout(quality);
        light_ = new QComboBox;
        light_->addItem(QCoreApplication::translate("cadcat", "A light from the upper left (faces of a part differ in brightness)"), QStringLiteral("key"));
        light_->addItem(QCoreApplication::translate("cadcat", "A lamp at the eye (even)"), QStringLiteral("head"));
        quality_form->addRow(QCoreApplication::translate("cadcat", "Light:"), light_);
        ambient_ = new QSlider(Qt::Horizontal);
        ambient_->setRange(0, 100);
        ambient_label_ = new QLabel;
        auto *ambient_row = new QHBoxLayout;
        ambient_row->addWidget(ambient_, 1);
        ambient_row->addWidget(ambient_label_);
        auto *ambient_box = new QWidget;
        ambient_box->setLayout(ambient_row);
        ambient_row->setContentsMargins(0, 0, 0, 0);
        quality_form->addRow(QCoreApplication::translate("cadcat", "Ambient light:"), ambient_box);
        connect(ambient_, &QSlider::valueChanged, ambient_label_, [this](int v) { ambient_label_->setText(QStringLiteral("%1 %").arg(v)); });
        msaa_ = new QComboBox;
        msaa_->addItem(QStringLiteral("off"), 0);
        msaa_->addItem(QStringLiteral("2x"), 2);
        msaa_->addItem(QStringLiteral("4x"), 4);
        msaa_->addItem(QStringLiteral("8x"), 8);
        quality_form->addRow(QCoreApplication::translate("cadcat", "Anti-aliasing (smooth edges):"), msaa_);
        top->addWidget(quality);

        auto *accuracy = new QGroupBox(QCoreApplication::translate("cadcat", "Accuracy of the shapes (3D accuracy)"));
        auto *accuracy_form = new QFormLayout(accuracy);
        sag_mode_ = new QComboBox;
        sag_mode_->addItem(QCoreApplication::translate("cadcat", "Proportional to the size of the body"), false);
        sag_mode_->addItem(QCoreApplication::translate("cadcat", "Fixed, the same on every body"), true);
        accuracy_form->addRow(QCoreApplication::translate("cadcat", "Sag:"), sag_mode_);
        sag_coefficient_ = new QDoubleSpinBox;
        sag_coefficient_->setRange(0.1, 1.0);
        sag_coefficient_->setSingleStep(0.05);
        sag_coefficient_->setDecimals(2);
        accuracy_form->addRow(QCoreApplication::translate("cadcat", "Proportional: coefficient (0.1 to 1):"), sag_coefficient_);
        sag_value_ = new QDoubleSpinBox;
        sag_value_->setRange(0.01, 10.0);
        sag_value_->setSingleStep(0.05);
        sag_value_->setDecimals(2);
        sag_value_->setSuffix(QStringLiteral(" mm"));
        accuracy_form->addRow(QCoreApplication::translate("cadcat", "Fixed: sag (0.01 to 10 mm):"), sag_value_);
        accuracy_form->addRow(new QLabel(QCoreApplication::translate("cadcat", "A low value gives a fine mesh and a slow redraw; a high one a coarse mesh and a quick redraw. The edges and the\n"
            "faces share it. It applies to what is shown from the next display on.")));
        connect(sag_mode_, &QComboBox::currentIndexChanged, this, [this] {
            const bool fixed = sag_mode_->currentData().toBool();
            sag_value_->setEnabled(fixed);
            sag_coefficient_->setEnabled(!fixed);
        });
        top->addWidget(accuracy);
        }

        if (part_ == Part::Edges) {
        auto *mode = new QGroupBox(QCoreApplication::translate("cadcat", "View mode"));
        auto *mode_form = new QFormLayout(mode);
        edges_mode_ = new QComboBox;
        edges_mode_->addItem(QCoreApplication::translate("cadcat", "All edges"), QStringLiteral("all"));
        edges_mode_->addItem(QCoreApplication::translate("cadcat", "Half visible smooth edges"), QStringLiteral("half"));
        edges_mode_->addItem(QCoreApplication::translate("cadcat", "No smooth edges (and no seams of round faces)"), QStringLiteral("sharp"));
        mode_form->addRow(QCoreApplication::translate("cadcat", "Edges:"), edges_mode_);
        vertices_ = new QCheckBox(QCoreApplication::translate("cadcat", "Show the vertices of the edges"));
        mode_form->addRow(vertices_);
        triangles_ = new QCheckBox(QCoreApplication::translate("cadcat", "Show the triangles of the mesh on the faces"));
        mode_form->addRow(triangles_);
        isolines_ = new QSpinBox;
        isolines_->setRange(0, 10);
        mode_form->addRow(QCoreApplication::translate("cadcat", "Isoparametric lines on each face, in U and in V:"), isolines_);
        z_buffer_ = new QCheckBox(QCoreApplication::translate("cadcat", "Display all elements using Z-buffer depth (planes, lines and points hide behind bodies)"));
        mode_form->addRow(z_buffer_);
        top->addWidget(mode);
        }
        top->addStretch();
        load(NgGraphicsSettings::load());
    }

    void save() override {
        NgGraphicsSettings s = NgGraphicsSettings::load();   // the other pages' settings stay as they are
        take(s);
        s.save();
    }
    void restore_defaults() override { load(NgGraphicsSettings()); }

private:
    // The controls of this page only (the others do not exist on it).
    void load(const NgGraphicsSettings &s) {
        if (part_ == Part::Colours) {
            gradient_->setChecked(s.background_gradient);
            top_color_->set_color(s.background_top);
            bottom_color_->set_color(s.background_bottom);
            selected_->set_color(s.selected);
            preselected_->set_color(s.preselected);
            body_->set_color(s.body);
        } else if (part_ == Part::Edges) {
            edges_shown_->setChecked(s.edges_shown);
            edge_->set_color(s.edge);
            edge_width_->setValue(s.edge_width);
            edges_mode_->setCurrentIndex(std::max(0, edges_mode_->findData(s.edges_mode)));
            vertices_->setChecked(s.vertices_shown);
            triangles_->setChecked(s.triangles_shown);
            z_buffer_->setChecked(s.z_buffer);
            isolines_->setValue(s.isolines);
        } else {
            light_->setCurrentIndex(std::max(0, light_->findData(s.light)));
            ambient_->setValue(qRound(s.ambient * 100));
            ambient_label_->setText(QStringLiteral("%1 %").arg(ambient_->value()));
            msaa_->setCurrentIndex(std::max(0, msaa_->findData(s.msaa)));
            sag_mode_->setCurrentIndex(s.sag_fixed ? 1 : 0);
            sag_coefficient_->setValue(s.sag_coefficient);
            sag_value_->setValue(s.sag_value);
            sag_value_->setEnabled(s.sag_fixed);
            sag_coefficient_->setEnabled(!s.sag_fixed);
        }
    }
    void take(NgGraphicsSettings &s) const {
        if (part_ == Part::Colours) {
            s.background_gradient = gradient_->isChecked();
            s.background_top = top_color_->color();
            s.background_bottom = bottom_color_->color();
            s.selected = selected_->color();
            s.preselected = preselected_->color();
            s.body = body_->color();
        } else if (part_ == Part::Edges) {
            s.edges_shown = edges_shown_->isChecked();
            s.edge = edge_->color();
            s.edge_width = edge_width_->value();
            s.edges_mode = edges_mode_->currentData().toString();
            s.vertices_shown = vertices_->isChecked();
            s.triangles_shown = triangles_->isChecked();
            s.z_buffer = z_buffer_->isChecked();
            s.isolines = isolines_->value();
        } else {
            s.light = light_->currentData().toString();
            s.ambient = ambient_->value() / 100.0;
            s.msaa = msaa_->currentData().toInt();
            s.sag_fixed = sag_mode_->currentData().toBool();
            s.sag_coefficient = sag_coefficient_->value();
            s.sag_value = sag_value_->value();
        }
    }

    Part part_;

    QCheckBox *gradient_ = nullptr;
    ColorButton *top_color_ = nullptr;
    ColorButton *bottom_color_ = nullptr;
    ColorButton *selected_ = nullptr;
    ColorButton *preselected_ = nullptr;
    ColorButton *body_ = nullptr;
    QCheckBox *edges_shown_ = nullptr;
    ColorButton *edge_ = nullptr;
    QDoubleSpinBox *edge_width_ = nullptr;
    QComboBox *light_ = nullptr;
    QSlider *ambient_ = nullptr;
    QLabel *ambient_label_ = nullptr;
    QComboBox *msaa_ = nullptr;
    QComboBox *sag_mode_ = nullptr;
    QDoubleSpinBox *sag_coefficient_ = nullptr;
    QDoubleSpinBox *sag_value_ = nullptr;
    QComboBox *edges_mode_ = nullptr;
    QCheckBox *vertices_ = nullptr;
    QCheckBox *triangles_ = nullptr;
    QCheckBox *z_buffer_ = nullptr;
    QSpinBox *isolines_ = nullptr;
};

// Tools > Options > Selection (the classic Selection options: preselection, hit tolerance).
class SelectionPage : public NgOptionsPage {
public:
    SelectionPage()
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Selection"),
                        QCoreApplication::translate("cadcat", "selection preselect preselection highlight hover tolerance pixel pick click")) {
        auto *top = new QVBoxLayout(this);
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "Picking"));
        auto *form = new QFormLayout(box);
        preselect_ = new QCheckBox(QCoreApplication::translate("cadcat", "Light up the element under the cursor before the click"));
        form->addRow(preselect_);
        tolerance_ = new QSpinBox;
        tolerance_->setRange(1, 20);
        tolerance_->setSuffix(QStringLiteral(" px"));
        form->addRow(QCoreApplication::translate("cadcat", "Hit tolerance (how near an edge or vertex is found):"), tolerance_);
        top->addWidget(box);
        top->addStretch();
        load(NgSelectionSettings::load());
    }

    void save() override { current().save(); }
    void restore_defaults() override { load(NgSelectionSettings()); }

private:
    void load(const NgSelectionSettings &s) {
        preselect_->setChecked(s.preselect);
        tolerance_->setValue(s.pixel_tolerance);
    }
    NgSelectionSettings current() const {
        NgSelectionSettings s;
        s.preselect = preselect_->isChecked();
        s.pixel_tolerance = tolerance_->value();
        return s;
    }
    QCheckBox *preselect_ = nullptr;
    QSpinBox *tolerance_ = nullptr;
};

// Tools > Options > Part (the classic Part Infrastructure: Delete).
class PartPage : public NgOptionsPage {
public:
    PartPage()
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Part"), QCoreApplication::translate("cadcat", "part delete confirm ask dialog body feature")) {
        auto *top = new QVBoxLayout(this);
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "Delete", "group"));
        auto *form = new QFormLayout(box);
        confirm_ = new QCheckBox(QCoreApplication::translate("cadcat", "Ask before deleting a body or several selected elements"));
        form->addRow(confirm_);
        top->addWidget(box);
        top->addStretch();
        confirm_->setChecked(NgPartSettings::load().confirm_delete);
    }

    void save() override {
        NgPartSettings s;
        s.confirm_delete = confirm_->isChecked();
        s.save();
    }
    void restore_defaults() override { confirm_->setChecked(NgPartSettings().confirm_delete); }

private:
    QCheckBox *confirm_ = nullptr;
};

// Tools > Options > Tree: what the specification tree does by itself.
class TreePage : public NgOptionsPage {
public:
    TreePage() : NgOptionsPage(QCoreApplication::translate("cadcat", "Tree"), QCoreApplication::translate("cadcat", "tree specification expand product automatic collapse")) {
        auto *top = new QVBoxLayout(this);
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "Expansion"));
        auto *form = new QFormLayout(box);
        expand_ = new QCheckBox(QCoreApplication::translate("cadcat", "Open a product's tree fully whenever it is rebuilt"));
        form->addRow(expand_);
        top->addWidget(box);
        top->addStretch();
        expand_->setChecked(NgTreeSettings::load().expand_product);
    }

    void save() override {
        NgTreeSettings s;
        s.expand_product = expand_->isChecked();
        s.save();
    }
    void restore_defaults() override { expand_->setChecked(NgTreeSettings().expand_product); }

private:
    QCheckBox *expand_ = nullptr;
};

// Look > Save and load: the whole look - layout, names, icons and shortcuts of the commands, place of the tree and the
// graphics - as one file the person keeps, hands on or brings back (the keys of QSettings under look/ and graphics/).
class LookFilePage : public NgOptionsPage {
public:
    explicit LookFilePage(std::function<void()> loaded)
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Save and load"),
                        QCoreApplication::translate("cadcat", "look save load export import file share theme")),
          loaded_(std::move(loaded)) {
        auto *top = new QVBoxLayout(this);
        auto *note = new QLabel(QCoreApplication::translate("cadcat", "The look is the layout, the names, descriptions, icons and shortcuts of the commands, the place of the tree and the graphics. "
                                                                      "It is kept in a file that can be saved, handed on to somebody and loaded back."));
        note->setWordWrap(true);
        top->addWidget(note);
        auto *save = new QPushButton(QCoreApplication::translate("cadcat", "Save the look to a file..."));
        auto *load = new QPushButton(QCoreApplication::translate("cadcat", "Load a look from a file..."));
        top->addWidget(save);
        top->addWidget(load);
        top->addStretch();
        connect(save, &QPushButton::clicked, this, [this] { save_file(); });
        connect(load, &QPushButton::clicked, this, [this] { load_file(); });
    }
    void save() override {}   // the buttons act at once
    void restore_defaults() override {}

private:
    static bool in_look(const QString &key) { return key.startsWith(QLatin1String("look/")) || key.startsWith(QLatin1String("graphics/")); }

    void save_file() {
        const QString path = QFileDialog::getSaveFileName(this, QCoreApplication::translate("cadcat", "Save the look"), QStringLiteral("modeleta.mlook"),
                                                          QCoreApplication::translate("cadcat", "Look (*.mlook)"));
        if (path.isEmpty()) {
            return;
        }
        QSettings settings;
        QJsonObject values;
        for (const QString &key : settings.allKeys()) {
            if (in_look(key)) {
                values.insert(key, QJsonValue::fromVariant(settings.value(key)));
            }
        }
        QJsonObject root;
        root.insert(QStringLiteral("modeleta_look"), 1);
        root.insert(QStringLiteral("values"), values);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) < 0) {
            QMessageBox::warning(this, windowTitle(), QCoreApplication::translate("cadcat", "The file could not be written."));
        }
    }

    void load_file() {
        const QString path = QFileDialog::getOpenFileName(this, QCoreApplication::translate("cadcat", "Load a look"), QString(),
                                                          QCoreApplication::translate("cadcat", "Look (*.mlook)"));
        if (path.isEmpty()) {
            return;
        }
        QFile file(path);
        const QJsonObject root = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        if (root.value(QStringLiteral("modeleta_look")).toInt() != 1 || !root.value(QStringLiteral("values")).isObject()) {
            QMessageBox::warning(this, windowTitle(), QCoreApplication::translate("cadcat", "This is not a file of a look."));
            return;
        }
        if (QMessageBox::question(this, windowTitle(), QCoreApplication::translate("cadcat", "The look of the program is replaced by the one in the file. Continue?")) != QMessageBox::Yes) {
            return;
        }
        QSettings settings;
        settings.remove(QStringLiteral("look"));
        settings.remove(QStringLiteral("graphics"));
        const QJsonObject values = root.value(QStringLiteral("values")).toObject();
        for (auto it = values.begin(); it != values.end(); ++it) {
            if (in_look(it.key()) && !it.value().isObject() && !it.value().isArray()) {   // nothing else is taken from a file
                settings.setValue(it.key(), it.value().toVariant());
            }
        }
        ng_migrate_command_ids();   // a look saved by an earlier version names its commands by the old ids
        loaded_();
    }

    std::function<void()> loaded_;
};

// Look > Place of the tree: over the 3D view as the classic, as a panel at an edge, or as a window of its own.
class TreePlacePage : public NgOptionsPage {
public:
    TreePlacePage()
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Place of the tree"),
                        QCoreApplication::translate("cadcat", "tree place position panel window left right over view")) {
        auto *top = new QVBoxLayout(this);
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "The specification tree"));
        auto *form = new QFormLayout(box);
        placement_ = new QComboBox;
        placement_->addItem(QCoreApplication::translate("cadcat", "Over the 3D view (only the rows, the model shows through)"), QStringLiteral("view"));
        placement_->addItem(QCoreApplication::translate("cadcat", "A panel along the edge of the view"), QStringLiteral("panel"));
        placement_->addItem(QCoreApplication::translate("cadcat", "A window of its own (move it and size it as you like)"), QStringLiteral("window"));
        form->addRow(QCoreApplication::translate("cadcat", "Stands as:"), placement_);
        side_ = new QComboBox;
        side_->addItem(QCoreApplication::translate("cadcat", "Left"), QStringLiteral("left"));
        side_->addItem(QCoreApplication::translate("cadcat", "Right"), QStringLiteral("right"));
        form->addRow(QCoreApplication::translate("cadcat", "Edge of the view:"), side_);
        top->addWidget(box);
        auto *note = new QLabel(QCoreApplication::translate("cadcat", "The panel covers the strip of the view it stands on. The window keeps the place the person gives it while the program runs."));
        note->setWordWrap(true);
        top->addWidget(note);
        top->addStretch();
        const QSettings settings;
        placement_->setCurrentIndex(std::max(0, placement_->findData(settings.value(QStringLiteral("look/tree/placement"), QStringLiteral("view")).toString())));
        side_->setCurrentIndex(std::max(0, side_->findData(settings.value(QStringLiteral("look/tree/side"), QStringLiteral("left")).toString())));
        connect(placement_, &QComboBox::currentIndexChanged, this, [this] { side_->setEnabled(placement_->currentData().toString() != QLatin1String("window")); });
        side_->setEnabled(placement_->currentData().toString() != QLatin1String("window"));
    }
    void save() override {
        QSettings settings;
        settings.setValue(QStringLiteral("look/tree/placement"), placement_->currentData().toString());
        settings.setValue(QStringLiteral("look/tree/side"), side_->currentData().toString());
    }
    void restore_defaults() override {
        placement_->setCurrentIndex(0);
        side_->setCurrentIndex(0);
    }

private:
    QComboBox *placement_ = nullptr;
    QComboBox *side_ = nullptr;
};

// Tools > Options > Import / Export: what File > Export starts with. The Export window remembers its last choices
// under the same keys, so the two agree.
class ExportPage : public NgOptionsPage {
public:
    ExportPage()
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Import / Export"),
                        QCoreApplication::translate("cadcat", "export import step iges ap214 ap242 unit inch wireframe points format")) {
        auto *top = new QVBoxLayout(this);
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "Export starts with"));
        auto *form = new QFormLayout(box);
        format_ = new QComboBox;
        format_->addItem(QStringLiteral("STEP"), QStringLiteral("step"));
        format_->addItem(QStringLiteral("IGES"), QStringLiteral("iges"));
        form->addRow(QCoreApplication::translate("cadcat", "Format:"), format_);
        version_ = new QComboBox;
        version_->addItem(QStringLiteral("AP214"), QStringLiteral("ap214"));
        version_->addItem(QCoreApplication::translate("cadcat", "AP242 (with product manufacturing information)"), QStringLiteral("ap242"));
        form->addRow(QCoreApplication::translate("cadcat", "STEP version:"), version_);
        unit_ = new QComboBox;
        for (const char *name : {"mm", "cm", "m", "in", "ft"}) {
            unit_->addItem(QString::fromLatin1(name), QString::fromLatin1(name));
        }
        form->addRow(QCoreApplication::translate("cadcat", "Length unit:"), unit_);
        wireframe_ = new QCheckBox(QCoreApplication::translate("cadcat", "Include points, lines, planes and axis systems"));
        form->addRow(wireframe_);
        top->addWidget(box);
        top->addStretch();
        load(QStringLiteral("step"), QStringLiteral("ap214"), QStringLiteral("mm"), true, true);
    }

    void save() override {
        QSettings q;
        q.setValue(QStringLiteral("export/format"), format_->currentData().toString());
        q.setValue(QStringLiteral("export/stepSchema"), version_->currentData().toString());
        q.setValue(QStringLiteral("export/stepUnit"), unit_->currentData().toString());
        q.setValue(QStringLiteral("export/wireframe"), wireframe_->isChecked());
    }
    void restore_defaults() override { load(QStringLiteral("step"), QStringLiteral("ap214"), QStringLiteral("mm"), true, false); }

private:
    void load(const QString &format, const QString &version, const QString &unit, bool wireframe, bool from_settings) {
        QSettings q;
        const auto pick = [&](QComboBox *box, const QString &key, const QString &fallback) {
            const QString value = from_settings ? q.value(key, fallback).toString() : fallback;
            box->setCurrentIndex(std::max(0, box->findData(value)));
        };
        pick(format_, QStringLiteral("export/format"), format);
        pick(version_, QStringLiteral("export/stepSchema"), version);
        pick(unit_, QStringLiteral("export/stepUnit"), unit);
        wireframe_->setChecked(from_settings ? q.value(QStringLiteral("export/wireframe"), wireframe).toBool() : wireframe);
    }
    QComboBox *format_ = nullptr;
    QComboBox *version_ = nullptr;
    QComboBox *unit_ = nullptr;
    QCheckBox *wireframe_ = nullptr;
};

// Tools > Options > Constraints and Measure: how the lines of Measure Between are drawn.
class MeasurePage : public NgOptionsPage {
public:
    MeasurePage()
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Constraints and Measure"),
                        QCoreApplication::translate("cadcat", "measure line colour color width text height size dimension")) {
        auto *top = new QVBoxLayout(this);
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "Measure lines"));
        auto *form = new QFormLayout(box);
        line_ = new ColorButton(QCoreApplication::translate("cadcat", "Measure line"));
        form->addRow(QCoreApplication::translate("cadcat", "Line colour:"), line_);
        text_ = new ColorButton(QCoreApplication::translate("cadcat", "Measure text"));
        form->addRow(QCoreApplication::translate("cadcat", "Text colour:"), text_);
        width_ = new QDoubleSpinBox;
        width_->setRange(1.0, 10.0);
        width_->setSingleStep(0.5);
        width_->setDecimals(1);
        width_->setSuffix(QStringLiteral(" px"));
        form->addRow(QCoreApplication::translate("cadcat", "Line width:"), width_);
        height_ = new QDoubleSpinBox;
        height_->setRange(6.0, 60.0);
        height_->setDecimals(0);
        form->addRow(QCoreApplication::translate("cadcat", "Text height:"), height_);
        form->addRow(new QLabel(QCoreApplication::translate("cadcat", "The measure picked in the tree stays heavier and red.")));
        top->addWidget(box);
        top->addStretch();
        load(NgMeasureSettings::load());
    }

    void save() override { current().save(); }
    void restore_defaults() override { load(NgMeasureSettings()); }

private:
    void load(const NgMeasureSettings &s) {
        line_->set_color(s.line);
        text_->set_color(s.text);
        width_->setValue(s.line_width);
        height_->setValue(s.text_height);
    }
    NgMeasureSettings current() const {
        NgMeasureSettings s;
        s.line = line_->color();
        s.text = text_->color();
        s.line_width = width_->value();
        s.text_height = height_->value();
        return s;
    }
    ColorButton *line_ = nullptr;
    ColorButton *text_ = nullptr;
    QDoubleSpinBox *width_ = nullptr;
    QDoubleSpinBox *height_ = nullptr;
};

// Tools > Options > Drawing: what a new drawing starts with (docs/VYKRESY.md, phase 5). The keys are read by NgShell::new_drawing.
class DrawingPage : public NgOptionsPage {
public:
    DrawingPage() : NgOptionsPage(QCoreApplication::translate("cadcat", "Drawing"), QCoreApplication::translate("cadcat", "drawing sheet format size a3 a4 orientation projection standard iso asme author")) {
        auto *top = new QVBoxLayout(this);
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "A new drawing"));
        auto *form = new QFormLayout(box);
        size_ = new QComboBox;
        for (const char *key : {"A4", "A3", "A2", "A1", "A0", "ANSI_A", "ANSI_B", "ANSI_C", "ANSI_D", "ANSI_E"}) {
            size_->addItem(QString::fromLatin1(key).replace(QLatin1Char('_'), QLatin1Char(' ')), QString::fromLatin1(key));
        }
        form->addRow(QCoreApplication::translate("cadcat", "Format:"), size_);
        orientation_ = new QComboBox;
        orientation_->addItem(QCoreApplication::translate("cadcat", "Landscape"), QStringLiteral("landscape"));
        orientation_->addItem(QCoreApplication::translate("cadcat", "Portrait"), QStringLiteral("portrait"));
        form->addRow(QCoreApplication::translate("cadcat", "Orientation:"), orientation_);
        // A chosen format brings its usual way up: A4 upright, the others lying.
        connect(size_, &QComboBox::activated, this, [this] {
            orientation_->setCurrentIndex(orientation_->findData(size_->currentData().toString() == QLatin1String("A4") ? QStringLiteral("portrait")
                                                                                                                      : QStringLiteral("landscape")));
        });
        projection_ = new QComboBox;
        projection_->addItem(QCoreApplication::translate("cadcat", "Third angle (ASME)"), QStringLiteral("third_angle"));
        projection_->addItem(QCoreApplication::translate("cadcat", "First angle (ISO)"), QStringLiteral("first_angle"));
        form->addRow(QCoreApplication::translate("cadcat", "Projection:"), projection_);
        template_ = new QComboBox;
        template_->addItem(QCoreApplication::translate("cadcat", "ISO frame and title block"), QStringLiteral("iso"));
        template_->addItem(QCoreApplication::translate("cadcat", "ISO frame and Czech title block"), QStringLiteral("iso-cs"));
        template_->addItem(QCoreApplication::translate("cadcat", "ANSI frame and title block"), QStringLiteral("ansi"));
        template_->addItem(QCoreApplication::translate("cadcat", "Blank (no title block)"), QStringLiteral("blank"));
        template_->addItem(QCoreApplication::translate("cadcat", "Simple title block"), QStringLiteral("simple"));
        form->addRow(QCoreApplication::translate("cadcat", "Sheet template:"), template_);
        author_ = new QLineEdit;
        form->addRow(QCoreApplication::translate("cadcat", "Author in the title block:"), author_);
        scan_ = new QDoubleSpinBox;
        scan_->setRange(0.0, 10.0);
        scan_->setDecimals(2);
        scan_->setSingleStep(0.1);
        scan_->setSuffix(QStringLiteral(" %"));
        scan_->setToolTip(QCoreApplication::translate("cadcat", "Calibrating a picture: the two axes agreeing within this are scaled alike, a larger difference is an affinity"));
        form->addRow(QCoreApplication::translate("cadcat", "Calibrated picture, the axes alike within:"), scan_);
        top->addWidget(box);
        top->addWidget(build_dimension_styles());
        top->addStretch();
        load();
    }
    void save() override {
        store_dimension_styles(styles_, styles_box_->currentText());
        QSettings q;
        q.setValue(QStringLiteral("drawing/size"), size_->currentData().toString());
        q.setValue(QStringLiteral("drawing/orientation"), orientation_->currentData().toString());
        q.setValue(QStringLiteral("drawing/projection"), projection_->currentData().toString());
        q.setValue(QStringLiteral("drawing/template"), template_->currentData().toString());
        q.setValue(QStringLiteral("drawing/author"), author_->text().trimmed());
        q.setValue(QStringLiteral("drawing/calibration_tolerance"), scan_->value());
    }
    void restore_defaults() override {
        QSettings q;
        // The user's own dimension styles stay; the built-in ones are as they were anyway.
        const QVariant own_styles = q.value(QStringLiteral("drawing/dimension_styles"));
        q.remove(QStringLiteral("drawing"));
        if (own_styles.isValid()) {
            q.setValue(QStringLiteral("drawing/dimension_styles"), own_styles);
        }
        load();
    }

private:
    static void pick(QComboBox *box, const QString &data) {
        const int at = box->findData(data);
        box->setCurrentIndex(at < 0 ? 0 : at);
    }
    // The dimension styles: a list of them and the values of the chosen one. A built-in style's values changed here
    // become a style of the user's, so the built-in ones stay what their names say.
    QWidget *build_dimension_styles() {
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "Dimension style"));
        auto *column = new QVBoxLayout(box);
        auto *row = new QHBoxLayout;
        styles_box_ = new QComboBox;
        row->addWidget(styles_box_, 1);
        auto *save_as = new QPushButton(QCoreApplication::translate("cadcat", "Save as..."));
        remove_ = new QPushButton(QCoreApplication::translate("cadcat", "Delete"));
        row->addWidget(save_as);
        row->addWidget(remove_);
        column->addLayout(row);
        auto *grid = new QHBoxLayout;
        auto *left = new QFormLayout;
        auto *right = new QFormLayout;
        grid->addLayout(left);
        grid->addSpacing(18);
        grid->addLayout(right);
        column->addLayout(grid);
        const auto length = [this](QFormLayout *into, const QString &label, const char *key, double least) {
            auto *spin = new QDoubleSpinBox;
            spin->setRange(least, 50.0);
            spin->setDecimals(1);
            spin->setSingleStep(0.5);
            spin->setSuffix(QStringLiteral(" mm"));
            into->addRow(label, spin);
            lengths_.append({QString::fromLatin1(key), spin});
            connect(spin, &QDoubleSpinBox::valueChanged, this, [this] { edited(); });
        };
        length(left, QCoreApplication::translate("cadcat", "Text height:"), "text_height", 1.0);
        terminator_ = new QComboBox;
        terminator_->addItem(QCoreApplication::translate("cadcat", "Filled arrow"), QStringLiteral("filled"));
        terminator_->addItem(QCoreApplication::translate("cadcat", "Open arrow"), QStringLiteral("open"));
        terminator_->addItem(QCoreApplication::translate("cadcat", "Oblique stroke"), QStringLiteral("tick"));
        terminator_->addItem(QCoreApplication::translate("cadcat", "Dot"), QStringLiteral("dot"));
        terminator_->addItem(QCoreApplication::translate("cadcat", "None"), QStringLiteral("none"));
        left->addRow(QCoreApplication::translate("cadcat", "Line ends:"), terminator_);
        length(left, QCoreApplication::translate("cadcat", "Size of the end:"), "terminator_size", 0.5);
        decimals_ = new QSpinBox;
        decimals_->setRange(0, 6);
        left->addRow(QCoreApplication::translate("cadcat", "Decimals at most:"), decimals_);
        separator_ = new QComboBox;
        separator_->addItem(QCoreApplication::translate("cadcat", "Comma (12,5)"), true);
        separator_->addItem(QCoreApplication::translate("cadcat", "Point (12.5)"), false);
        left->addRow(QCoreApplication::translate("cadcat", "Decimal separator:"), separator_);
        length(right, QCoreApplication::translate("cadcat", "Extension past the line:"), "extension_beyond", 0.0);
        length(right, QCoreApplication::translate("cadcat", "Gap from the part:"), "extension_gap", 0.0);
        length(right, QCoreApplication::translate("cadcat", "Gap between text and line:"), "text_gap", 0.0);
        text_place_ = new QComboBox;
        text_place_->addItem(QCoreApplication::translate("cadcat", "Along the line (ISO)"), QStringLiteral("iso"));
        text_place_->addItem(QCoreApplication::translate("cadcat", "Horizontal (ASME)"), QStringLiteral("asme"));
        right->addRow(QCoreApplication::translate("cadcat", "Text:"), text_place_);
        auto *note = new QLabel(QCoreApplication::translate("cadcat", "New drawings get this style. An open drawing takes another one from the Dimension style button in its toolbar."));
        note->setWordWrap(true);
        column->addWidget(note);
        connect(terminator_, &QComboBox::currentIndexChanged, this, [this] { edited(); });
        connect(separator_, &QComboBox::currentIndexChanged, this, [this] { edited(); });
        connect(text_place_, &QComboBox::currentIndexChanged, this, [this] { edited(); });
        connect(decimals_, &QSpinBox::valueChanged, this, [this] { edited(); });
        connect(styles_box_, &QComboBox::currentIndexChanged, this, [this] { show_style(); });
        connect(save_as, &QPushButton::clicked, this, [this] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, QCoreApplication::translate("cadcat", "Save the dimension style"), QCoreApplication::translate("cadcat", "Name:"), QLineEdit::Normal, QString(), &ok).trimmed();
            if (ok && !name.isEmpty()) {
                keep_as(name);
            }
        });
        connect(remove_, &QPushButton::clicked, this, [this] {
            const int at = styles_box_->currentIndex();
            if (at >= 0 && at < styles_.size() && !styles_[at].built_in) {
                styles_.removeAt(at);
                list_styles(styles_.first().name);
            }
        });
        return box;
    }
    QJsonObject shown_values() const {
        QJsonObject values;
        for (const auto &[key, spin] : lengths_) {
            values.insert(key, spin->value());
        }
        values.insert(QStringLiteral("terminator"), terminator_->currentData().toString());
        values.insert(QStringLiteral("decimals"), decimals_->value());
        values.insert(QStringLiteral("decimal_comma"), separator_->currentData().toBool());
        values.insert(QStringLiteral("standard"), text_place_->currentData().toString());
        return values;
    }
    void list_styles(const QString &current) {
        loading_ = true;
        styles_box_->clear();
        for (const NgDimensionStyle &style : styles_) {
            styles_box_->addItem(style.name);
        }
        styles_box_->setCurrentIndex(std::max(0, styles_box_->findText(current)));
        loading_ = false;
        show_style();
    }
    void show_style() {
        const int at = styles_box_->currentIndex();
        if (loading_ || at < 0 || at >= styles_.size()) {
            return;
        }
        loading_ = true;
        const QJsonObject &values = styles_[at].values;
        for (const auto &[key, spin] : lengths_) {
            spin->setValue(values.value(key).toDouble());
        }
        pick(terminator_, values.value(QStringLiteral("terminator")).toString());
        decimals_->setValue(values.value(QStringLiteral("decimals")).toInt());
        separator_->setCurrentIndex(values.value(QStringLiteral("decimal_comma")).toBool() ? 0 : 1);
        pick(text_place_, values.value(QStringLiteral("standard")).toString());
        remove_->setEnabled(!styles_[at].built_in);
        loading_ = false;
    }
    void keep_as(const QString &name) {
        const QJsonObject values = shown_values();
        for (NgDimensionStyle &style : styles_) {
            if (style.name == name) {
                if (!style.built_in) {
                    style.values = values;
                }
                list_styles(name);
                return;
            }
        }
        styles_.append({name, values, false});
        list_styles(name);
    }
    void edited() {
        const int at = styles_box_->currentIndex();
        if (loading_ || at < 0 || at >= styles_.size()) {
            return;
        }
        if (!styles_[at].built_in) {
            styles_[at].values = shown_values();
            return;
        }
        const QString name = QCoreApplication::translate("cadcat", "%1 (adjusted)").arg(styles_[at].name);
        const QJsonObject values = shown_values();
        int own = -1;
        for (int i = 0; i < styles_.size(); ++i) {
            if (styles_[i].name == name) {
                own = i;
            }
        }
        if (own < 0) {
            styles_.append({name, values, false});
            own = static_cast<int>(styles_.size()) - 1;
            const QSignalBlocker block(styles_box_);
            styles_box_->addItem(name);
        }
        styles_[own].values = values;
        const QSignalBlocker block(styles_box_);
        styles_box_->setCurrentIndex(own);
        remove_->setEnabled(true);
    }
    void load() {
        styles_ = dimension_styles();
        list_styles(current_dimension_style_name());
        const QSettings q;
        pick(size_, q.value(QStringLiteral("drawing/size"), QStringLiteral("A3")).toString());
        pick(orientation_, q.value(QStringLiteral("drawing/orientation"), QStringLiteral("landscape")).toString());
        pick(projection_, q.value(QStringLiteral("drawing/projection"), QStringLiteral("first_angle")).toString());
        pick(template_, q.value(QStringLiteral("drawing/template"), QStringLiteral("iso")).toString());
        author_->setText(q.value(QStringLiteral("drawing/author")).toString());
        scan_->setValue(q.value(QStringLiteral("drawing/calibration_tolerance"), 0.3).toDouble());
    }
    QComboBox *size_ = nullptr;
    QComboBox *orientation_ = nullptr;
    QComboBox *projection_ = nullptr;
    QComboBox *template_ = nullptr;
    QList<NgDimensionStyle> styles_;
    QComboBox *styles_box_ = nullptr;
    QPushButton *remove_ = nullptr;
    QComboBox *terminator_ = nullptr;
    QComboBox *separator_ = nullptr;
    QComboBox *text_place_ = nullptr;
    QSpinBox *decimals_ = nullptr;
    QList<QPair<QString, QDoubleSpinBox *>> lengths_;
    bool loading_ = false;
    QLineEdit *author_ = nullptr;
    QDoubleSpinBox *scan_ = nullptr;
};
// Tools > Options > General: what the program remembers.
class GeneralPage : public NgOptionsPage {
public:
    GeneralPage() : NgOptionsPage(QCoreApplication::translate("cadcat", "General"), QCoreApplication::translate("cadcat", "general recent files list start page history")) {
        auto *top = new QVBoxLayout(this);
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "Recent files"));
        auto *form = new QFormLayout(box);
        recent_ = new QSpinBox;
        recent_->setRange(0, NgGeneralSettings::kRecentMax);
        form->addRow(QCoreApplication::translate("cadcat", "Files listed in File and on the start page (0 keeps none):"), recent_);
        language_ = new QComboBox;
        language_->addItem(QCoreApplication::translate("cadcat", "English"), QString());
        language_->addItem(QStringLiteral("Čeština"), QStringLiteral("cs"));
        form->addRow(QCoreApplication::translate("cadcat", "Language of menus and toolbars (after a restart):"), language_);
        top->addWidget(box);
        top->addStretch();
        recent_->setValue(NgGeneralSettings::load().recent_count);
        language_->setCurrentIndex(std::max(0, language_->findData(NgGeneralSettings::load().language)));
    }

    void save() override {
        NgGeneralSettings s;
        s.recent_count = recent_->value();
        s.language = language_->currentData().toString();
        s.save();
    }
    void restore_defaults() override {
        recent_->setValue(NgGeneralSettings().recent_count);
        language_->setCurrentIndex(0);
    }

private:
    QSpinBox *recent_ = nullptr;
    QComboBox *language_ = nullptr;
};

// Tools > Options > Units: decimal places of the measured values.
class UnitsPage : public NgOptionsPage {
public:
    UnitsPage()
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Units"),
                        QCoreApplication::translate("cadcat", "units decimal places digits measure display round length angle area volume millimeter")) {
        auto *top = new QVBoxLayout(this);
        auto *box = new QGroupBox(QCoreApplication::translate("cadcat", "Units of measured values"));
        auto *form = new QFormLayout(box);
        length_ = fill(form, QCoreApplication::translate("cadcat", "Length:"), kLengthUnits, {QT_TRANSLATE_NOOP("cadcat", "Millimeter (mm)"), QT_TRANSLATE_NOOP("cadcat", "Centimeter (cm)"), QT_TRANSLATE_NOOP("cadcat", "Meter (m)")});
        area_ = fill(form, QCoreApplication::translate("cadcat", "Area:"), kAreaUnits, {QT_TRANSLATE_NOOP("cadcat", "Square millimeter (mm2)"), QT_TRANSLATE_NOOP("cadcat", "Square centimeter (cm2)"), QT_TRANSLATE_NOOP("cadcat", "Square meter (m2)")});
        volume_ = fill(form, QCoreApplication::translate("cadcat", "Volume:"), kVolumeUnits,
                       {QT_TRANSLATE_NOOP("cadcat", "Cubic millimeter (mm3)"), QT_TRANSLATE_NOOP("cadcat", "Cubic centimeter (cm3)"), QT_TRANSLATE_NOOP("cadcat", "Cubic meter (m3)"), QT_TRANSLATE_NOOP("cadcat", "Liter (L)")});
        angle_ = fill(form, QCoreApplication::translate("cadcat", "Angle:"), kAngleUnits, {QT_TRANSLATE_NOOP("cadcat", "Degree (deg)"), QT_TRANSLATE_NOOP("cadcat", "Radian (rad)")});
        decimals_ = new QSpinBox;
        decimals_->setRange(0, 8);
        form->addRow(QCoreApplication::translate("cadcat", "Decimal places:"), decimals_);
        form->addRow(new QLabel(QCoreApplication::translate("cadcat", "They apply to what Measure says. The model itself stays in millimetres and degrees.")));
        top->addWidget(box);
        top->addStretch();
        load(NgUnitsSettings::load());
    }

    void save() override {
        NgUnitsSettings s;
        s.decimals = decimals_->value();
        s.length = length_->currentData().toString();
        s.area = area_->currentData().toString();
        s.volume = volume_->currentData().toString();
        s.angle = angle_->currentData().toString();
        s.save();
    }
    void restore_defaults() override { load(NgUnitsSettings()); }

private:
    template <std::size_t N>
    static QComboBox *fill(QFormLayout *form, const QString &label, const NgUnit (&units)[N], std::initializer_list<const char *> names) {
        auto *box = new QComboBox;
        std::size_t i = 0;
        for (const char *name : names) {
            box->addItem(QCoreApplication::translate("cadcat", name), QString::fromLatin1(units[i++].id));
        }
        form->addRow(label, box);
        return box;
    }
    static void choose(QComboBox *box, const QString &id) { box->setCurrentIndex(std::max(0, box->findData(id))); }
    void load(const NgUnitsSettings &s) {
        choose(length_, s.length);
        choose(area_, s.area);
        choose(volume_, s.volume);
        choose(angle_, s.angle);
        decimals_->setValue(s.decimals);
    }

    QComboBox *length_ = nullptr;
    QComboBox *area_ = nullptr;
    QComboBox *volume_ = nullptr;
    QComboBox *angle_ = nullptr;
    QSpinBox *decimals_ = nullptr;
};

// Tools > Options > Sketcher (the classic Sketcher options: grid, construction, auto constraint, view).
class SketcherPage : public NgOptionsPage {
public:
    SketcherPage()
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Sketcher"),
                        QCoreApplication::translate("cadcat", "sketch grid snap construction constraint horizontal vertical auto smartpick plane screen")) {
        auto *top = new QVBoxLayout(this);

        auto *grid = new QGroupBox(QCoreApplication::translate("cadcat", "Grid"));
        auto *grid_form = new QFormLayout(grid);
        snap_ = new QCheckBox(QCoreApplication::translate("cadcat", "Show the grid and snap to it when a sketch starts"));
        grid_form->addRow(snap_);
        grid_mode_ = new QComboBox;
        grid_mode_->addItem(QCoreApplication::translate("cadcat", "Automatic: a round step that follows the zoom"), true);
        grid_mode_->addItem(QCoreApplication::translate("cadcat", "Fixed step"), false);
        grid_form->addRow(QCoreApplication::translate("cadcat", "Step:"), grid_mode_);
        grid_step_ = new QDoubleSpinBox;
        grid_step_->setRange(0.001, 1000.0);
        grid_step_->setDecimals(3);
        grid_step_->setSuffix(QStringLiteral(" mm"));
        grid_form->addRow(QCoreApplication::translate("cadcat", "Fixed step:"), grid_step_);
        connect(grid_mode_, &QComboBox::currentIndexChanged, this, [this] { grid_step_->setEnabled(!grid_mode_->currentData().toBool()); });
        top->addWidget(grid);

        auto *geometry = new QGroupBox(QCoreApplication::translate("cadcat", "Geometry"));
        auto *geometry_form = new QFormLayout(geometry);
        construction_ = new QCheckBox(QCoreApplication::translate("cadcat", "New curves are construction elements (dashed, not part of a profile)"));
        geometry_form->addRow(construction_);
        top->addWidget(geometry);

        auto *constraints = new QGroupBox(QCoreApplication::translate("cadcat", "Constraints made while drawing"));
        auto *constraints_form = new QFormLayout(constraints);
        auto_hv_ = new QCheckBox(QCoreApplication::translate("cadcat", "A line drawn near horizontal or vertical is made so"));
        constraints_form->addRow(auto_hv_);
        angle_ = new QDoubleSpinBox;
        angle_->setRange(0.5, 15.0);
        angle_->setSingleStep(0.5);
        angle_->setDecimals(1);
        angle_->setSuffix(QStringLiteral(" deg"));
        constraints_form->addRow(QCoreApplication::translate("cadcat", "Near means within:"), angle_);
        connect(auto_hv_, &QCheckBox::toggled, angle_, &QWidget::setEnabled);
        top->addWidget(constraints);

        auto *view = new QGroupBox(QCoreApplication::translate("cadcat", "View"));
        auto *view_form = new QFormLayout(view);
        parallel_ = new QCheckBox(QCoreApplication::translate("cadcat", "Turn the view square to the sketch plane when a sketch starts"));
        view_form->addRow(parallel_);
        top->addWidget(view);
        top->addStretch();
        load(NgSketcherSettings::load());
    }

    void save() override { current().save(); }
    void restore_defaults() override { load(NgSketcherSettings()); }

private:
    void load(const NgSketcherSettings &s) {
        snap_->setChecked(s.snap_to_grid);
        grid_mode_->setCurrentIndex(s.grid_automatic ? 0 : 1);
        grid_step_->setValue(s.grid_step);
        grid_step_->setEnabled(!s.grid_automatic);
        construction_->setChecked(s.construction);
        auto_hv_->setChecked(s.auto_horizontal_vertical);
        angle_->setValue(s.axis_angle);
        angle_->setEnabled(s.auto_horizontal_vertical);
        parallel_->setChecked(s.parallel_to_screen);
    }
    NgSketcherSettings current() const {
        NgSketcherSettings s;
        s.snap_to_grid = snap_->isChecked();
        s.grid_automatic = grid_mode_->currentData().toBool();
        s.grid_step = grid_step_->value();
        s.construction = construction_->isChecked();
        s.auto_horizontal_vertical = auto_hv_->isChecked();
        s.axis_angle = angle_->value();
        s.parallel_to_screen = parallel_->isChecked();
        return s;
    }

    QCheckBox *snap_ = nullptr;
    QComboBox *grid_mode_ = nullptr;
    QDoubleSpinBox *grid_step_ = nullptr;
    QCheckBox *construction_ = nullptr;
    QCheckBox *auto_hv_ = nullptr;
    QDoubleSpinBox *angle_ = nullptr;
    QCheckBox *parallel_ = nullptr;
};

} // namespace

namespace {

// Look: how the commands are shown (a ribbon or the toolbars) and what each is called and says about itself.
class LayoutPage : public NgOptionsPage {
public:
    LayoutPage()
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Layout"),
                        QCoreApplication::translate("cadcat", "look layout ribbon toolbars")) {
        auto *top = new QVBoxLayout(this);
        auto *form = new QFormLayout;
        layout_ = new QComboBox;
        layout_->addItem(QCoreApplication::translate("cadcat", "Toolbars"), QStringLiteral("bars"));
        layout_->addItem(QCoreApplication::translate("cadcat", "Ribbon (tabs with big buttons)"), QStringLiteral("ribbon"));
        layout_->setCurrentIndex(std::max(0, layout_->findData(QSettings().value(QStringLiteral("look/layout"), QStringLiteral("bars")).toString())));
        form->addRow(QCoreApplication::translate("cadcat", "Commands are shown as:"), layout_);
        top->addLayout(form);
        top->addStretch();
    }
    void save() override { QSettings().setValue(QStringLiteral("look/layout"), layout_->currentData().toString()); }
    void restore_defaults() override { layout_->setCurrentIndex(0); }

private:
    QComboBox *layout_ = nullptr;
};

// The window that picks an icon: one of the program's own, one of the libraries by theme, or a picture from a file.
// Returns "key:<name>", "lib:<source>/<name>", "file:<path>", an empty text for the program's own icon of the command,
// nothing when the person gives up.
std::optional<QString> pick_icon(QWidget *parent, const QString &default_key) {
    QDialog dialog(parent);
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Choose an icon"));
    dialog.resize(760, 500);
    auto *outer = new QVBoxLayout(&dialog);
    auto *search = new QLineEdit;
    search->setPlaceholderText(QCoreApplication::translate("cadcat", "Search icons"));
    search->setClearButtonEnabled(true);
    outer->addWidget(search);
    auto *middle = new QHBoxLayout;
    auto *themes = new QTreeWidget;
    themes->setHeaderHidden(true);
    themes->setMaximumWidth(210);
    themes->setMinimumWidth(170);
    auto *own = new QTreeWidgetItem(themes, QStringList{QCoreApplication::translate("cadcat", "Icons of the program")});
    own->setData(0, Qt::UserRole, QStringLiteral("own"));
    for (const auto &source : ng_icon_sources()) {
        auto *top = new QTreeWidgetItem(themes, QStringList{source.second});
        top->setData(0, Qt::UserRole, QString());
        QFont bold = top->font(0);
        bold.setBold(true);
        top->setFont(0, bold);
        for (const NgIconGroup &group : ng_icon_groups(source.first)) {
            auto *item = new QTreeWidgetItem(top, QStringList{group.title});
            item->setData(0, Qt::UserRole, QStringLiteral("lib:%1/%2").arg(group.source, group.id));
        }
        top->setExpanded(true);
    }
    middle->addWidget(themes);
    auto *grid = new QListWidget;
    grid->setViewMode(QListView::IconMode);
    grid->setIconSize(QSize(32, 32));
    grid->setGridSize(QSize(96, 64));
    grid->setResizeMode(QListView::Adjust);
    grid->setMovement(QListView::Static);
    grid->setWordWrap(true);
    middle->addWidget(grid, 1);
    outer->addLayout(middle, 1);
    // Where more icons can be had. They are not part of the program: each set has its own licence, and a picture the person
    // downloads is chosen with "From a file...".
    const auto link = [](const char *address, const QString &text) { return QStringLiteral("<a href=\"%1\">%2</a>").arg(QLatin1String(address), text); };
    auto *more = new QLabel(QCoreApplication::translate("cadcat",
        "More icons: %1 (its own licence), %2 and %3 (MIT). Download a picture and choose it with the button \"From a file...\".")
        .arg(link("https://icons8.com/icons/set/3d-cad", QStringLiteral("Icons8, 3D CAD")), link("https://tabler.io/icons", QStringLiteral("Tabler")),
             link("https://lucide.dev/icons/", QStringLiteral("Lucide"))));
    more->setOpenExternalLinks(true);
    more->setWordWrap(true);
    more->setTextFormat(Qt::RichText);
    outer->addWidget(more);

    const auto add = [grid](const QString &choice, const QString &name, const QIcon &icon) {
        auto *item = new QListWidgetItem(icon, name);
        item->setData(Qt::UserRole, choice);
        item->setToolTip(choice);
        grid->addItem(item);
    };
    // What the grid shows: the icons of the chosen theme, or - while something is typed - every icon whose name has it.
    const auto fill = [=] {
        grid->clear();
        const QString text = search->text().trimmed();
        const auto matches = [&text](const QString &name) { return text.isEmpty() || name.contains(text, Qt::CaseInsensitive); };
        const QString node = themes->currentItem() != nullptr ? themes->currentItem()->data(0, Qt::UserRole).toString() : QStringLiteral("own");
        if (node == QLatin1String("own") || !text.isEmpty()) {
            for (const QString &key : toolbar_icon_keys()) {
                if (matches(key)) {
                    add(QStringLiteral("key:") + key, key, toolbar_icon(key));
                }
            }
        }
        for (const auto &source : ng_icon_sources()) {
            for (const NgIconGroup &group : ng_icon_groups(source.first)) {
                const QString mine = QStringLiteral("lib:%1/%2").arg(group.source, group.id);
                if (node != mine && text.isEmpty()) {
                    continue;
                }
                for (const QString &name : ng_icon_names(group.source, group.id)) {
                    if (matches(name)) {
                        const QString choice = QStringLiteral("lib:%1/%2").arg(group.source, name);
                        add(choice, name, ng_library_icon(group.source + QLatin1Char('/') + name));
                    }
                }
            }
        }
    };
    QObject::connect(themes, &QTreeWidget::currentItemChanged, grid, [fill] { fill(); });
    QObject::connect(search, &QLineEdit::textChanged, grid, [fill] { fill(); });
    themes->setCurrentItem(own);
    fill();

    auto *buttons = new QDialogButtonBox;
    QPushButton *file = buttons->addButton(QCoreApplication::translate("cadcat", "From a file..."), QDialogButtonBox::ActionRole);
    QPushButton *program = buttons->addButton(QCoreApplication::translate("cadcat", "The program's own"), QDialogButtonBox::ResetRole);
    buttons->addButton(QDialogButtonBox::Ok);
    buttons->addButton(QDialogButtonBox::Cancel);
    outer->addWidget(buttons);
    std::optional<QString> answer;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (grid->currentItem() != nullptr) {
            answer = grid->currentItem()->data(Qt::UserRole).toString();
            dialog.accept();
        }
    });
    QObject::connect(grid, &QListWidget::itemDoubleClicked, &dialog, [&](QListWidgetItem *item) {
        answer = item->data(Qt::UserRole).toString();
        dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(program, &QPushButton::clicked, &dialog, [&] {
        answer = QString();
        dialog.accept();
    });
    QObject::connect(file, &QPushButton::clicked, &dialog, [&] {
        const QString path = QFileDialog::getOpenFileName(&dialog, QCoreApplication::translate("cadcat", "Choose a picture"), QString(),
                                                          QCoreApplication::translate("cadcat", "Pictures (*.png *.svg *.ico *.jpg *.bmp)"));
        if (!path.isEmpty() && !QIcon(path).isNull()) {
            answer = QStringLiteral("file:") + path;
            dialog.accept();
        }
    });
    if (!default_key.isEmpty()) {
        const auto found = grid->findItems(default_key, Qt::MatchExactly);
        if (!found.isEmpty()) {
            grid->setCurrentItem(found.first());
        }
    }
    dialog.exec();
    return answer;
}

// Look > Commands: what each command is called and says about itself.
class CommandsPage : public NgOptionsPage {
public:
    explicit CommandsPage(QMainWindow *window)
        : NgOptionsPage(QCoreApplication::translate("cadcat", "Commands"),
                        QCoreApplication::translate("cadcat", "commands names descriptions icons rename tips")) {
        auto *top = new QVBoxLayout(this);
        auto *note = new QLabel(QCoreApplication::translate("cadcat", "Commands: change a name, the short description that the tip shows, or the icon (double-click it), or the shortcut. An empty field is the program's own text."));
        note->setWordWrap(true);
        top->addWidget(note);
        problem_ = new QLabel;
        problem_->setWordWrap(true);
        problem_->setStyleSheet(QStringLiteral("color: #c0392b;"));
        problem_->hide();
        top->addWidget(problem_);
        // A whole set at once: the commands marked (two or more), else every command the set has an icon for.
        auto *set_row = new QHBoxLayout;
        set_row->addWidget(new QLabel(QCoreApplication::translate("cadcat", "Icon set:")));
        auto *sets = new QComboBox;
        sets->setObjectName(QStringLiteral("icon_set"));
        sets->addItem(QCoreApplication::translate("cadcat", "The program's own"), QString());
        for (const auto &source : ng_icon_sources()) {
            sets->addItem(source.second, source.first);
        }
        set_row->addWidget(sets);
        auto *assign = new QPushButton(QCoreApplication::translate("cadcat", "Assign"));
        assign->setObjectName(QStringLiteral("icon_set_apply"));
        assign->setAutoDefault(false);
        set_row->addWidget(assign);
        auto *assigned = new QLabel;
        assigned->setObjectName(QStringLiteral("icon_set_told"));
        set_row->addWidget(assigned, 1);
        top->addLayout(set_row);
        connect(assign, &QPushButton::clicked, this, [this, sets, assigned] { assigned->setText(assign_set(sets->currentData().toString())); });
        table_ = new QTableWidget(0, 5);
        table_->setHorizontalHeaderLabels({QCoreApplication::translate("cadcat", "Toolbar"), QCoreApplication::translate("cadcat", "Icon"),
                                           QCoreApplication::translate("cadcat", "Name"), QCoreApplication::translate("cadcat", "Description"),
                                           QCoreApplication::translate("cadcat", "Shortcut")});
        table_->horizontalHeader()->setStretchLastSection(false);
        table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
        table_->verticalHeader()->hide();
        table_->setIconSize(QSize(24, 24));
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        top->addWidget(table_, 1);
        commands_ = ng_commands(window);
        // The keys the program's other actions answer to (menus), so a key taken twice is noticed there too.
        if (window != nullptr) {
            QSet<const QAction *> mine;
            for (const NgCommand &command : commands_) {
                mine.insert(command.action);
            }
            for (const QAction *action : window->findChildren<QAction *>()) {
                if (!mine.contains(action) && !action->shortcut().isEmpty() && !action->isSeparator() && !action->text().isEmpty()) {
                    others_.push_back({action->shortcut(), action->text().remove(QLatin1Char('&')).section(QLatin1Char('\t'), 0, 0)});
                }
            }
        }
        table_->setRowCount(int(commands_.size()));
        for (int row = 0; row < int(commands_.size()); ++row) {
            const NgCommand &command = commands_[row];
            auto *bar = new QTableWidgetItem(command.bar_title);
            bar->setFlags(bar->flags() & ~Qt::ItemIsEditable);
            auto *icon = new QTableWidgetItem;
            icon->setIcon(command.action->icon());
            icon->setFlags(icon->flags() & ~Qt::ItemIsEditable);
            const QString name = ng_command_name_choice(command.id);
            const QString tip = ng_command_tip_choice(command.id);
            auto *name_item = new QTableWidgetItem(name.isEmpty() ? command.default_name : name);
            auto *tip_item = new QTableWidgetItem(tip.isEmpty() ? command.default_tip : tip);
            table_->setItem(row, 0, bar);
            table_->setItem(row, 1, icon);
            table_->setItem(row, 2, name_item);
            table_->setItem(row, 3, tip_item);
            icon_choice_.push_back(ng_command_icon_choice(command.id));
            const QString key = ng_command_shortcut_choice(command.id);
            auto *edit = new QKeySequenceEdit(key.isEmpty() ? command.default_shortcut : key == QLatin1String("-") ? QKeySequence() : QKeySequence(key, QKeySequence::PortableText));
            edit->setMaximumSequenceLength(1);
            edit->setClearButtonEnabled(true);
            table_->setCellWidget(row, 4, edit);
            connect(edit, &QKeySequenceEdit::editingFinished, this, [this] { check_keys(); });
            connect(edit, &QKeySequenceEdit::keySequenceChanged, this, [this] { check_keys(); });
        }
        check_keys();
        connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
            if (column != 1) {
                return;
            }
            const std::optional<QString> picked = pick_icon(this, commands_[row].default_icon_key);
            if (!picked) {
                return;
            }
            icon_choice_[row] = *picked;
            const QIcon shown = picked->isEmpty() ? commands_[row].action->property("ng_default_icon").value<QIcon>() : ng_icon_of_choice(*picked);
            table_->item(row, 1)->setIcon(shown);
        });
        table_->setToolTip(QCoreApplication::translate("cadcat", "Double-click an icon to change it"));
        table_->resizeColumnsToContents();
        table_->setColumnWidth(2, std::max(table_->columnWidth(2), 180));
        table_->setColumnWidth(4, std::max(table_->columnWidth(4), 130));
    }
    // A key taken by two commands answers neither (Qt calls it ambiguous): the dialog stays open and says which.
    QString problem() const override { return const_cast<CommandsPage *>(this)->check_keys(); }
    void save() override {
        for (int row = 0; row < int(commands_.size()); ++row) {
            const NgCommand &command = commands_[row];
            const QString name = table_->item(row, 2)->text().trimmed();
            const QString tip = table_->item(row, 3)->text().trimmed();
            // What the program says itself is not kept: it follows the language.
            ng_command_choose(command.id, name == command.default_name.trimmed() ? QString() : name,
                              tip == command.default_tip.trimmed() ? QString() : tip, icon_choice_[row], shortcut_choice(row));
        }
    }
    void restore_defaults() override {
        for (int row = 0; row < int(commands_.size()); ++row) {
            table_->item(row, 2)->setText(commands_[row].default_name);
            table_->item(row, 3)->setText(commands_[row].default_tip);
            static_cast<QKeySequenceEdit *>(table_->cellWidget(row, 4))->setKeySequence(commands_[row].default_shortcut);
            icon_choice_[row].clear();
            table_->item(row, 1)->setIcon(commands_[row].action->property("ng_default_icon").value<QIcon>());
        }
    }

private:
    QString assign_set(const QString &source) {
        QList<int> rows;
        for (const QModelIndex &index : table_->selectionModel()->selectedRows()) {
            rows << index.row();
        }
        if (rows.size() < 2) {
            rows.clear();
            for (int row = 0; row < int(commands_.size()); ++row) {
                rows << row;
            }
        }
        int done = 0;
        for (const int row : rows) {
            QString choice;
            if (!source.isEmpty()) {
                const QString name = ng_icon_counterpart(source, commands_[row].default_icon_key);
                if (name.isEmpty() || ng_library_icon(name).isNull()) {
                    continue;   // the set has nothing for this one: it stays as it was
                }
                choice = QStringLiteral("lib:") + name;
            }
            icon_choice_[row] = choice;
            table_->item(row, 1)->setIcon(choice.isEmpty() ? commands_[row].action->property("ng_default_icon").value<QIcon>() : ng_icon_of_choice(choice));
            ++done;
        }
        return QCoreApplication::translate("cadcat", "%1 of %2 commands changed").arg(done).arg(rows.size());
    }
    QKeySequence shortcut_of(int row) const { return static_cast<QKeySequenceEdit *>(table_->cellWidget(row, 4))->keySequence(); }
    // What is kept for the row: nothing when it is the program's key, "-" when the key was taken away.
    QString shortcut_choice(int row) const {
        const QKeySequence now = shortcut_of(row);
        if (now == commands_[row].default_shortcut) {
            return QString();
        }
        return now.isEmpty() ? QStringLiteral("-") : now.toString(QKeySequence::PortableText);
    }
    static bool clash(const QKeySequence &a, const QKeySequence &b) {
        return !a.isEmpty() && !b.isEmpty() && (a.matches(b) != QKeySequence::NoMatch || b.matches(a) != QKeySequence::NoMatch);
    }
    // Marks the rows whose key is taken twice and says so above the table; returns what it says (empty: all is well).
    QString check_keys() {
        QStringList told;
        for (int a = 0; a < int(commands_.size()); ++a) {
            QString with;
            const QKeySequence key = shortcut_of(a);
            for (int b = 0; b < int(commands_.size()) && with.isEmpty(); ++b) {
                if (b != a && clash(key, shortcut_of(b))) {
                    with = table_->item(b, 2)->text();
                }
            }
            for (size_t o = 0; o < others_.size() && with.isEmpty(); ++o) {
                if (clash(key, others_[o].first)) {
                    with = others_[o].second;
                }
            }
            table_->cellWidget(a, 4)->setStyleSheet(with.isEmpty() ? QString() : QStringLiteral("background: #f5b7b1;"));
            if (!with.isEmpty()) {
                told << QCoreApplication::translate("cadcat", "%1 is taken by %2 as well").arg(key.toString(QKeySequence::NativeText), with);
            }
        }
        told.removeDuplicates();
        const QString text = told.isEmpty() ? QString() : QCoreApplication::translate("cadcat", "A key must belong to one command: ") + told.join(QStringLiteral("; "));
        problem_->setText(text);
        problem_->setVisible(!text.isEmpty());
        return text;
    }

    QLabel *problem_ = nullptr;
    std::vector<std::pair<QKeySequence, QString>> others_;   // the keys of the actions that are not toolbar buttons, and what they are
    QTableWidget *table_ = nullptr;
    std::vector<QString> icon_choice_;   // by row: "key:...", "file:..." or empty
    std::vector<NgCommand> commands_;
};

} // namespace

namespace {

class AiPage : public NgOptionsPage {
public:
    AiPage() : NgOptionsPage(QCoreApplication::translate("cadcat", "AI"), QCoreApplication::translate("cadcat", "ai model assistant llm mcp connection key permissions")) {
        auto *top = new QVBoxLayout(this);
        top->setContentsMargins(0, 0, 0, 0);
        auto *scroll = new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        panel_ = new NgAiPanel;
        scroll->setWidget(panel_);
        top->addWidget(scroll);
    }
    QString problem() const override { return panel_->problem(); }
    void save() override { panel_->save(); }
    void restore_defaults() override { panel_->restore_defaults(); }

private:
    NgAiPanel *panel_ = nullptr;
};

} // namespace

NgOptionsDialog::NgOptionsDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle(QCoreApplication::translate("cadcat", "Options", "window"));
    resize(820, 620);
    auto *outer = new QVBoxLayout(this);
    auto *body = new QHBoxLayout;
    auto *left = new QVBoxLayout;
    search_ = new QLineEdit;
    search_->setPlaceholderText(QCoreApplication::translate("cadcat", "Search settings"));
    search_->setClearButtonEnabled(true);
    list_ = new QTreeWidget;
    list_->setHeaderHidden(true);
    list_->setIndentation(14);
    list_->setMaximumWidth(230);
    left->addWidget(search_);
    left->addWidget(list_, 1);
    body->addLayout(left);
    stack_ = new QStackedWidget;
    body->addWidget(stack_, 1);
    outer->addLayout(body, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
    outer->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &NgOptionsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    buttons->button(QDialogButtonBox::RestoreDefaults)->setText(QCoreApplication::translate("cadcat", "Restore Defaults"));
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, [this] {
        if (auto *page = dynamic_cast<NgOptionsPage *>(stack_->currentWidget())) {
            page->restore_defaults();
        }
    });

    // Look holds how the program shows itself: the layout, the commands, and what the view looks like.
    QTreeWidgetItem *look = add_group(QCoreApplication::translate("cadcat", "Look"));
    add_page(new LayoutPage, true, look);
    add_page(new CommandsPage(parent != nullptr ? qobject_cast<QMainWindow *>(parent->window()) : nullptr), true, look);
    add_page(new TreePlacePage, true, look);
    add_page(new LookFilePage([this] {
        skip_save_ = true;   // the pages still show the old look: they must not write it back over the file's
        QDialog::accept();
    }), true, look);
    add_page(new GraphicsPage(GraphicsPage::Part::Colours), true, look);
    add_page(new GraphicsPage(GraphicsPage::Part::Edges), true, look);
    add_page(new GraphicsPage(GraphicsPage::Part::Light), true, look);
    look->setExpanded(true);
    add_page(new MousePage);
    add_page(new SelectionPage);
    // Version 0.1: only viewing, measuring, drawings and the program itself; sketching, parts and export are greyed
    // until they are turned on one by one.
    add_page(new SketcherPage, false);
    add_page(new PartPage, false);
    add_page(new TreePage);
    add_page(new MeasurePage);
    add_page(new DrawingPage);
    add_page(new AiPage);
    add_page(new GeneralPage);
    add_page(new UnitsPage);
    add_page(new ExportPage, false);

    connect(list_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        if (item == nullptr) {
            return;
        }
        if (item->data(0, Qt::UserRole).toInt() < 0) {   // a heading: its first page that can be shown
            for (int i = 0; i < item->childCount(); ++i) {
                if (!item->child(i)->isHidden() && (item->child(i)->flags() & Qt::ItemIsSelectable)) {
                    list_->setCurrentItem(item->child(i));
                    return;
                }
            }
            return;
        }
        stack_->setCurrentIndex(item->data(0, Qt::UserRole).toInt());
    });
    connect(search_, &QLineEdit::textChanged, this, &NgOptionsDialog::filter);
    if (!page_items_.empty()) {
        list_->setCurrentItem(page_items_.front());
    }
}

QTreeWidgetItem *NgOptionsDialog::add_group(const QString &title) {
    auto *item = new QTreeWidgetItem(list_, QStringList{title});
    item->setData(0, Qt::UserRole, -1);
    QFont font = item->font(0);
    font.setBold(true);
    item->setFont(0, font);
    return item;
}

void NgOptionsDialog::add_page(NgOptionsPage *page, bool live, QTreeWidgetItem *group) {
    const int index = stack_->addWidget(page);
    auto *item = group != nullptr ? new QTreeWidgetItem(group, QStringList{page->title()}) : new QTreeWidgetItem(list_, QStringList{page->title()});
    item->setData(0, Qt::UserRole, index);
    if (!live) {
        item->setFlags(item->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable));
        page->setEnabled(false);
    }
    page_items_.push_back(item);   // by the index in the stack
}

void NgOptionsDialog::filter(const QString &text) {
    QTreeWidgetItem *first = nullptr;
    for (int i = 0; i < int(page_items_.size()); ++i) {
        QTreeWidgetItem *item = page_items_[i];
        auto *page = dynamic_cast<NgOptionsPage *>(stack_->widget(item->data(0, Qt::UserRole).toInt()));
        const bool shown = text.trimmed().isEmpty() || (page != nullptr && page->matches(text.trimmed()));
        item->setHidden(!shown);
        if (shown && first == nullptr && (item->flags() & Qt::ItemIsSelectable)) {
            first = item;
        }
    }
    // A heading shows while one of its pages does.
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *heading = list_->topLevelItem(i);
        if (heading->data(0, Qt::UserRole).toInt() >= 0) {
            continue;
        }
        bool any = false;
        for (int c = 0; c < heading->childCount(); ++c) {
            any = any || !heading->child(c)->isHidden();
        }
        heading->setHidden(!any);
        if (any && !text.trimmed().isEmpty()) {
            heading->setExpanded(true);
        }
    }
    if (first != nullptr && (list_->currentItem() == nullptr || list_->currentItem()->isHidden())) {
        list_->setCurrentItem(first);
    }
}

void NgOptionsDialog::accept() {
    if (skip_save_) {
        QDialog::accept();
        return;
    }
    for (int i = 0; i < stack_->count(); ++i) {
        if (auto *page = dynamic_cast<NgOptionsPage *>(stack_->widget(i))) {
            const QString problem = page->problem();
            if (!problem.isEmpty()) {
                list_->setCurrentItem(page_items_[i]);
                return;   // the page shows what is wrong
            }
        }
    }
    for (int i = 0; i < stack_->count(); ++i) {
        if (auto *page = dynamic_cast<NgOptionsPage *>(stack_->widget(i))) {
            page->save();
        }
    }
    QDialog::accept();
}

} // namespace cadcat
