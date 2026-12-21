// SPDX-License-Identifier: MIT
#include "SettingsDialog.hpp"

#include "Layout.hpp"
#include "NgChords.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <functional>

namespace modeleta {

namespace {

QString tr_ui(const char *text) {
    return QCoreApplication::translate("ui", text);
}

} // namespace

// One page: reads its values from QSettings, writes them on save(), returns to the defaults on restore_defaults().
class SettingsPage : public QWidget {
public:
    explicit SettingsPage(const QString &title) : title_(title) {}
    const QString &title() const { return title_; }
    virtual QString problem() const { return QString(); }   // empty when the values can be used
    virtual void save() = 0;
    virtual void restore_defaults() = 0;

private:
    QString title_;
};

namespace {

// ---- General ------------------------------------------------------------------------------------------------------

class GeneralPage : public SettingsPage {
public:
    GeneralPage() : SettingsPage(tr_ui("General")) {
        auto *form = new QFormLayout(this);
        language_ = new QComboBox;
        language_->addItem(QStringLiteral("Čeština"), QStringLiteral("cs"));
        language_->addItem(QStringLiteral("English"), QString());
        form->addRow(tr_ui("Language:"), language_);
        auto *note = new QLabel(tr_ui("The language changes at the next start of the program."));
        note->setWordWrap(true);
        form->addRow(note);
        const QString now = QSettings().value(QStringLiteral("general/language")).toString();
        language_->setCurrentIndex(std::max(0, language_->findData(now)));
    }
    void save() override { QSettings().setValue(QStringLiteral("general/language"), language_->currentData().toString()); }
    void restore_defaults() override { language_->setCurrentIndex(0); }

private:
    QComboBox *language_ = nullptr;
};

// ---- Mouse and Navigation (CADCAT's page) ---------------------------------------------------------------------------

// A square in which the chosen scheme can be tried: it says what the mouse does as it is dragged.
class MouseTestPad : public QFrame {
public:
    MouseTestPad() {
        setFrameShape(QFrame::StyledPanel);
        setMinimumHeight(90);
        setMouseTracking(true);
    }
    void set_scheme(const cadcat::NgMouseScheme &scheme) {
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
        text_ = in ? tr_ui("Wheel: comes closer") : tr_ui("Wheel: steps back");
        update();
        event->accept();
    }
    void paintEvent(QPaintEvent *event) override {
        QFrame::paintEvent(event);
        QPainter painter(this);
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap,
                         text_.isEmpty() ? tr_ui("Try the mouse here: drag with the buttons and keys of the scheme") : text_);
    }

private:
    void refresh(QMouseEvent *event) {
        switch (tracker_.action(event->buttons(), event->modifiers())) {
        case cadcat::NgNavAction::Orbit: text_ = tr_ui("Orbit"); break;
        case cadcat::NgNavAction::Pan: text_ = tr_ui("Pan"); break;
        case cadcat::NgNavAction::Zoom: text_ = tr_ui("Zoom (drag up comes closer)"); break;
        case cadcat::NgNavAction::None: text_ = event->buttons() == Qt::NoButton ? QString() : tr_ui("Nothing"); break;
        }
        update();
    }

    cadcat::NgChordTracker tracker_;
    QString text_;
};

// The buttons of a gesture and the keys held with them, as two combo boxes.
class GestureRow {
public:
    GestureRow(QFormLayout *form, const QString &label) {
        modifier_ = new QComboBox;
        modifier_->addItem(tr_ui("no key"), 0);
        modifier_->addItem(QStringLiteral("Ctrl"), static_cast<int>(Qt::ControlModifier));
        modifier_->addItem(QStringLiteral("Shift"), static_cast<int>(Qt::ShiftModifier));
        modifier_->addItem(QStringLiteral("Alt"), static_cast<int>(Qt::AltModifier));
        modifier_->addItem(QStringLiteral("Ctrl + Shift"), static_cast<int>(Qt::ControlModifier | Qt::ShiftModifier));
        buttons_ = new QComboBox;
        buttons_->addItem(tr_ui("not used"), 0);
        buttons_->addItem(tr_ui("middle button"), static_cast<int>(Qt::MiddleButton));
        buttons_->addItem(tr_ui("right button"), static_cast<int>(Qt::RightButton));
        buttons_->addItem(tr_ui("left button"), static_cast<int>(Qt::LeftButton));
        buttons_->addItem(tr_ui("middle + left"), static_cast<int>(Qt::MiddleButton | Qt::LeftButton));
        buttons_->addItem(tr_ui("middle + right"), static_cast<int>(Qt::MiddleButton | Qt::RightButton));
        buttons_->addItem(tr_ui("left + right"), static_cast<int>(Qt::LeftButton | Qt::RightButton));
        auto *row = new QHBoxLayout;
        row->addWidget(modifier_);
        row->addWidget(new QLabel(QStringLiteral("+")));
        row->addWidget(buttons_);
        row->addStretch();
        row->setContentsMargins(0, 0, 0, 0);
        container_ = new QWidget;
        container_->setLayout(row);
        form->addRow(label, container_);
    }
    void set(const cadcat::NgGesture &gesture) {
        modifier_->setCurrentIndex(std::max(0, modifier_->findData(static_cast<int>(gesture.mods))));
        buttons_->setCurrentIndex(std::max(0, buttons_->findData(static_cast<int>(gesture.buttons))));
    }
    cadcat::NgGesture get() const {
        cadcat::NgGesture gesture;
        gesture.mods = Qt::KeyboardModifiers(modifier_->currentData().toInt());
        gesture.buttons = Qt::MouseButtons(buttons_->currentData().toInt());
        return gesture;
    }
    void on_change(const std::function<void()> &fn) {
        QObject::connect(modifier_, &QComboBox::currentIndexChanged, container_, [fn] { fn(); });
        QObject::connect(buttons_, &QComboBox::currentIndexChanged, container_, [fn] { fn(); });
    }

private:
    QComboBox *modifier_ = nullptr;
    QComboBox *buttons_ = nullptr;
    QWidget *container_ = nullptr;
};

QSlider *speed_slider(QFormLayout *form, const QString &label) {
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
    row->setContentsMargins(0, 0, 0, 0);
    auto *box = new QWidget;
    box->setLayout(row);
    form->addRow(label, box);
    return slider;
}

// The scheme's title as the settings list it.
QString scheme_title(const QString &id) {
    if (id == QLatin1String("classic")) return tr_ui("Classic CAD: middle button pans, middle + left or right orbits");
    if (id == QLatin1String("mitcad")) return tr_ui("Mitcad: middle pans, Shift + middle orbits");
    if (id == QLatin1String("alt")) return tr_ui("Alt + left orbits, Alt + middle pans, Alt + right zooms");
    if (id == QLatin1String("middle_orbit")) return tr_ui("Middle orbits, Ctrl + middle pans, Shift + middle zooms");
    if (id == QLatin1String("right_orbit")) return tr_ui("Right orbits, middle pans, Ctrl + right zooms");
    return tr_ui("Custom (set below)");
}

class MousePage : public SettingsPage {
public:
    MousePage() : SettingsPage(tr_ui("Mouse and Navigation")) {
        auto *top = new QVBoxLayout(this);
        auto *scheme_form = new QFormLayout;
        scheme_ = new QComboBox;
        for (const QString &id : cadcat::NgMouseScheme::preset_ids()) {
            scheme_->addItem(scheme_title(id), id);
        }
        scheme_form->addRow(tr_ui("Mouse scheme:"), scheme_);
        top->addLayout(scheme_form);

        custom_box_ = new QGroupBox(tr_ui("Custom scheme: the drag that does each view change"));
        auto *custom_form = new QFormLayout(custom_box_);
        orbit_ = new GestureRow(custom_form, tr_ui("Orbit:"));
        pan_ = new GestureRow(custom_form, tr_ui("Pan:"));
        zoom_ = new GestureRow(custom_form, tr_ui("Zoom:"));
        note_ = new QLabel;
        note_->setWordWrap(true);
        note_->setStyleSheet(QStringLiteral("color: #b00020;"));
        custom_form->addRow(note_);
        top->addWidget(custom_box_);

        auto *speed_box = new QGroupBox(tr_ui("Speed and direction"));
        auto *speed_form = new QFormLayout(speed_box);
        orbit_speed_ = speed_slider(speed_form, tr_ui("Orbit speed:"));
        pan_speed_ = speed_slider(speed_form, tr_ui("Pan speed:"));
        zoom_speed_ = speed_slider(speed_form, tr_ui("Zoom speed (drag and wheel):"));
        reverse_wheel_ = new QCheckBox(tr_ui("Reverse the wheel (turn forward to step back)"));
        speed_form->addRow(reverse_wheel_);
        top->addWidget(speed_box);

        pad_ = new MouseTestPad;
        top->addWidget(pad_);
        auto *hint = new QLabel(tr_ui("The left button alone selects and the right button alone opens the menu: neither can be a view change. "
                                      "The wheel always zooms about the cursor."));
        hint->setWordWrap(true);
        top->addWidget(hint);
        top->addStretch();

        const auto changed = [this] { refresh(); };
        QObject::connect(scheme_, &QComboBox::currentIndexChanged, this, changed);
        orbit_->on_change(changed);
        pan_->on_change(changed);
        zoom_->on_change(changed);
        QObject::connect(reverse_wheel_, &QCheckBox::toggled, this, changed);
        for (QSlider *slider : {orbit_speed_, pan_speed_, zoom_speed_}) {
            QObject::connect(slider, &QSlider::valueChanged, this, changed);
        }
        load(cadcat::NgMouseScheme::load());
    }

    QString problem() const override {
        const cadcat::NgMouseScheme s = current();
        if (s.classic()) {
            return QString();
        }
        const auto bad = [](const cadcat::NgGesture &g) {
            return g.valid() && g.mods == Qt::NoModifier && (g.buttons == Qt::LeftButton || g.buttons == Qt::RightButton);
        };
        if (bad(s.orbit) || bad(s.pan) || bad(s.zoom)) {
            return tr_ui("The left or the right button alone cannot orbit, pan or zoom: they select and open the menu. Add a key.");
        }
        const auto same = [](const cadcat::NgGesture &a, const cadcat::NgGesture &b) { return a.valid() && b.valid() && a == b; };
        if (same(s.orbit, s.pan) || same(s.orbit, s.zoom) || same(s.pan, s.zoom)) {
            return tr_ui("Two view changes have the same buttons and keys.");
        }
        return QString();
    }
    void save() override { current().save(); }
    void restore_defaults() override { load(cadcat::NgMouseScheme()); }

private:
    void load(const cadcat::NgMouseScheme &s) {
        loading_ = true;
        scheme_->setCurrentIndex(std::max(0, scheme_->findData(s.id)));
        const cadcat::NgMouseScheme shown = s.id == QLatin1String("custom") ? s : cadcat::NgMouseScheme::preset(s.id);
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

    cadcat::NgMouseScheme current() const {
        cadcat::NgMouseScheme s = cadcat::NgMouseScheme::preset(scheme_->currentData().toString());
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
            // The boxes show what the chosen scheme does; only the custom one is edited in them.
            loading_ = true;
            const cadcat::NgMouseScheme shown = cadcat::NgMouseScheme::preset(scheme_->currentData().toString());
            orbit_->set(shown.orbit);
            pan_->set(shown.pan);
            zoom_->set(shown.zoom);
            loading_ = false;
        }
        note_->setText(problem());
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

// ---- Look ---------------------------------------------------------------------------------------------------------

class LookPage : public SettingsPage {
public:
    LookPage() : SettingsPage(tr_ui("Look")) {
        auto *form = new QFormLayout(this);
        tree_ = new QComboBox;
        tree_->addItem(tr_ui("Classic: as the Windows Explorer"), QStringLiteral("classic"));
        form->addRow(tr_ui("Tree look:"), tree_);
        layout_ = new QComboBox;
        for (const Layout &each : layouts()) {
            layout_->addItem(each.name, each.id);
            layout_->setItemData(layout_->count() - 1, each.note, Qt::ToolTipRole);
        }
        form->addRow(tr_ui("Layout of the bars:"), layout_);
        auto *note = new QLabel(tr_ui("More looks of the tree (a modern one after Mitcad's) and layouts of the bars come in later steps."));
        note->setWordWrap(true);
        form->addRow(note);
        QSettings q;
        tree_->setCurrentIndex(std::max(0, tree_->findData(q.value(QStringLiteral("ui/tree_look")).toString())));
        layout_->setCurrentIndex(std::max(0, layout_->findData(q.value(QStringLiteral("ui/layout")).toString())));
    }
    void save() override {
        QSettings q;
        q.setValue(QStringLiteral("ui/tree_look"), tree_->currentData().toString());
        q.setValue(QStringLiteral("ui/layout"), layout_->currentData().toString());
    }
    void restore_defaults() override {
        tree_->setCurrentIndex(0);
        layout_->setCurrentIndex(0);
    }

private:
    QComboBox *tree_ = nullptr;
    QComboBox *layout_ = nullptr;
};

} // namespace

SettingsDialog::SettingsDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr_ui("Settings"));
    resize(760, 560);
    list_ = new QListWidget;
    list_->setFixedWidth(180);
    pages_ = new QStackedWidget;
    all_ = {new GeneralPage, new MousePage, new LookPage};
    for (SettingsPage *page : all_) {
        list_->addItem(page->title());
        pages_->addWidget(page);
    }
    connect(list_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    list_->setCurrentRow(QSettings().value(QStringLiteral("ui/settings_page"), 1).toInt());   // the mouse first

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, [this] {
        all_[pages_->currentIndex()]->restore_defaults();
    });
    auto *row = new QHBoxLayout;
    row->addWidget(list_);
    row->addWidget(pages_, 1);
    auto *top = new QVBoxLayout(this);
    top->addLayout(row, 1);
    top->addWidget(buttons);
}

void SettingsDialog::accept() {
    for (int i = 0; i < int(all_.size()); ++i) {
        const QString problem = all_[i]->problem();
        if (!problem.isEmpty()) {
            list_->setCurrentRow(i);
            QMessageBox::warning(this, tr_ui("Settings"), problem);
            return;
        }
    }
    for (SettingsPage *page : all_) {
        page->save();
    }
    QSettings().setValue(QStringLiteral("ui/settings_page"), list_->currentRow());
    QDialog::accept();
}

} // namespace modeleta
