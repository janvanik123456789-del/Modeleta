#pragma once

// SPDX-License-Identifier: MIT
//
// The classic CAD mouse navigation, as a pure state machine (a middle-button chord scheme):
//
//   middle click                         -> centre the display at the clicked point
//   middle held, dragged                 -> Pan
//   middle held + left or right held     -> Orbit (the rotation sphere), "still holding both buttons"
//   middle held, then a left or right
//   CLICK (pressed and let go, no drag)  -> Zoom, for as long as the middle button stays down;
//                                           drag up comes closer
//   left alone, right alone              -> None - navigation never
//
// The tracker reads the set of held buttons (QMouseEvent::buttons()) and learns three things the
// buttons alone do not tell: whether anything moved since a button went down, whether a side
// button joined, and whether the zoom was latched by a click. The wheel zooms on its own.

#include <QCoreApplication>
#include <Qt>
#include <QSettings>
#include <QString>
#include <QStringList>

namespace cadcat {

enum class NgNavAction { None, Pan, Orbit, Zoom };

// One mouse gesture: the buttons held and the modifier keys down while the mouse is dragged.
struct NgGesture {
    Qt::MouseButtons buttons = Qt::NoButton;
    Qt::KeyboardModifiers mods = Qt::NoModifier;

    bool valid() const { return buttons != Qt::NoButton; }
    bool operator==(const NgGesture &other) const { return buttons == other.buttons && mods == other.mods; }

    // "Shift+Middle", "Alt+Left+Right": modifiers first, then the buttons. Empty text is no gesture.
    QString text() const {
        QStringList parts;
        if (mods & Qt::ControlModifier) parts << QStringLiteral("Ctrl");
        if (mods & Qt::ShiftModifier) parts << QStringLiteral("Shift");
        if (mods & Qt::AltModifier) parts << QStringLiteral("Alt");
        if (buttons & Qt::LeftButton) parts << QStringLiteral("Left");
        if (buttons & Qt::MiddleButton) parts << QStringLiteral("Middle");
        if (buttons & Qt::RightButton) parts << QStringLiteral("Right");
        return valid() ? parts.join(QLatin1Char('+')) : QString();
    }
    static NgGesture parse(const QString &text) {
        NgGesture g;
        for (const QString &part : text.split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
            const QString p = part.trimmed();
            if (p == QLatin1String("Ctrl")) g.mods |= Qt::ControlModifier;
            else if (p == QLatin1String("Shift")) g.mods |= Qt::ShiftModifier;
            else if (p == QLatin1String("Alt")) g.mods |= Qt::AltModifier;
            else if (p == QLatin1String("Left")) g.buttons |= Qt::LeftButton;
            else if (p == QLatin1String("Middle")) g.buttons |= Qt::MiddleButton;
            else if (p == QLatin1String("Right")) g.buttons |= Qt::RightButton;
        }
        return g;
    }
};

// How the mouse navigates (Tools > Options > Mouse and Navigation). `classic` is the chord machine below;
// every other scheme is three drag gestures (orbit, pan, zoom). The wheel zooms in all but classic,
// where it scrolls the tree (Ctrl + wheel zooms).
struct NgMouseScheme {
    QString id = QStringLiteral("classic");
    NgGesture orbit, pan, zoom;
    bool reverse_wheel = false;
    double pan_speed = 1.0;    // multiplies the drag
    double zoom_speed = 1.0;   // the drag and the wheel
    double orbit_speed = 1.0;

    bool classic() const { return id == QLatin1String("classic"); }

    static QStringList preset_ids() {
        return {QStringLiteral("classic"), QStringLiteral("mitcad"), QStringLiteral("alt"),
                QStringLiteral("middle_orbit"), QStringLiteral("right_orbit"), QStringLiteral("custom")};
    }
    static QString preset_title(const QString &id) {
        if (id == QLatin1String("classic")) return QCoreApplication::translate("cadcat", "Classic CAD: middle button pans, middle + left or right orbits");
        if (id == QLatin1String("mitcad")) return QCoreApplication::translate("cadcat", "Mitcad: middle pans, Shift + middle orbits");
        if (id == QLatin1String("alt")) return QCoreApplication::translate("cadcat", "Alt + left orbits, Alt + middle pans, Alt + right zooms");
        if (id == QLatin1String("middle_orbit")) return QCoreApplication::translate("cadcat", "Middle orbits, Ctrl + middle pans, Shift + middle zooms");
        if (id == QLatin1String("right_orbit")) return QCoreApplication::translate("cadcat", "Right orbits, middle pans, Ctrl + right zooms");
        return QCoreApplication::translate("cadcat", "Custom (set below)");
    }
    static NgMouseScheme preset(const QString &id) {
        NgMouseScheme s;
        s.id = id;
        const auto g = [](const char *text) { return NgGesture::parse(QString::fromLatin1(text)); };
        if (id == QLatin1String("mitcad")) {
            s.pan = g("Middle"); s.orbit = g("Shift+Middle");
        } else if (id == QLatin1String("alt")) {
            s.orbit = g("Alt+Left"); s.pan = g("Alt+Middle"); s.zoom = g("Alt+Right");
        } else if (id == QLatin1String("middle_orbit")) {
            s.orbit = g("Middle"); s.pan = g("Ctrl+Middle"); s.zoom = g("Shift+Middle");
        } else if (id == QLatin1String("right_orbit")) {
            s.orbit = g("Right"); s.pan = g("Middle"); s.zoom = g("Ctrl+Right");
        } else if (id == QLatin1String("custom")) {
            s = preset(QStringLiteral("mitcad"));
            s.id = id;
        }
        return s;
    }

    static NgMouseScheme load() {
        QSettings q;
        // A name this version does not know (an older one stored another) is the classic scheme.
        const QString id = q.value(QStringLiteral("mouse/scheme"), QStringLiteral("classic")).toString();
        NgMouseScheme s = preset(preset_ids().contains(id) ? id : QStringLiteral("classic"));
        if (s.id == QLatin1String("custom")) {
            s.orbit = NgGesture::parse(q.value(QStringLiteral("mouse/orbit"), s.orbit.text()).toString());
            s.pan = NgGesture::parse(q.value(QStringLiteral("mouse/pan"), s.pan.text()).toString());
            s.zoom = NgGesture::parse(q.value(QStringLiteral("mouse/zoom"), s.zoom.text()).toString());
        }
        s.reverse_wheel = q.value(QStringLiteral("mouse/reverse_wheel"), false).toBool();
        s.pan_speed = q.value(QStringLiteral("mouse/pan_speed"), 1.0).toDouble();
        s.zoom_speed = q.value(QStringLiteral("mouse/zoom_speed"), 1.0).toDouble();
        s.orbit_speed = q.value(QStringLiteral("mouse/orbit_speed"), 1.0).toDouble();
        return s;
    }
    void save() const {
        QSettings q;
        q.setValue(QStringLiteral("mouse/scheme"), id);
        if (id == QLatin1String("custom")) {
            q.setValue(QStringLiteral("mouse/orbit"), orbit.text());
            q.setValue(QStringLiteral("mouse/pan"), pan.text());
            q.setValue(QStringLiteral("mouse/zoom"), zoom.text());
        }
        q.setValue(QStringLiteral("mouse/reverse_wheel"), reverse_wheel);
        q.setValue(QStringLiteral("mouse/pan_speed"), pan_speed);
        q.setValue(QStringLiteral("mouse/zoom_speed"), zoom_speed);
        q.setValue(QStringLiteral("mouse/orbit_speed"), orbit_speed);
    }
};

class NgChordTracker {
public:
    void set_scheme(const NgMouseScheme &scheme) { scheme_ = scheme; }
    const NgMouseScheme &scheme() const { return scheme_; }

    // A button went down; `held` is the set after it.
    void press(Qt::MouseButtons held, Qt::MouseButton button) {
        drag_moved_ = false;
        if (button == Qt::MiddleButton) {
            middle_moved_ = false;
            side_used_ = false;
            latched_ = false;
            side_moved_ = false;
        } else if (is_side(button) && (held & Qt::MiddleButton)) {
            side_used_ = true;
            side_moved_ = false;
        }
    }

    // The mouse moved with the buttons as they are.
    void moved() {
        drag_moved_ = true;
        middle_moved_ = true;
        side_moved_ = true;
    }

    // A button went up; `held` is the set after it. A side button let go without a drag latches
    // the zoom while the middle button is still down. Letting the middle button go ends everything.
    void release(Qt::MouseButtons held, Qt::MouseButton button) {
        if (is_side(button) && (held & Qt::MiddleButton) && !side_moved_) {
            latched_ = true;
        }
        if (button == Qt::MiddleButton) {
            centre_click_ = scheme_.classic() && !middle_moved_ && !side_used_;
            latched_ = false;
        }
    }

    // True once after the middle button went up without a drag and without a side button: the
    // click that centres the display.
    bool take_centre_click() {
        const bool value = centre_click_;
        centre_click_ = false;
        return value;
    }

    NgNavAction action(Qt::MouseButtons held, Qt::KeyboardModifiers mods = Qt::NoModifier) const {
        if (!scheme_.classic()) {
            // The other schemes are plain drag gestures. They start with the first move, so a click of the right
            // button (the context menu) or of the left one stays a click.
            if (!drag_moved_) {
                return NgNavAction::None;
            }
            const NgGesture now{held, mods & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier)};
            if (scheme_.orbit.valid() && now == scheme_.orbit) return NgNavAction::Orbit;
            if (scheme_.pan.valid() && now == scheme_.pan) return NgNavAction::Pan;
            if (scheme_.zoom.valid() && now == scheme_.zoom) return NgNavAction::Zoom;
            return NgNavAction::None;
        }
        if ((held & Qt::MiddleButton) == Qt::NoButton) {
            return NgNavAction::None;
        }
        if (is_side(held)) {
            return NgNavAction::Orbit;   // a side button held with the middle one
        }
        return latched_ ? NgNavAction::Zoom : NgNavAction::Pan;
    }

private:
    static bool is_side(Qt::MouseButton button) {
        return button == Qt::LeftButton || button == Qt::RightButton;
    }
    static bool is_side(Qt::MouseButtons held) {
        return (held & (Qt::LeftButton | Qt::RightButton)) != Qt::NoButton;
    }

    NgMouseScheme scheme_;
    bool drag_moved_ = false;
    bool middle_moved_ = false;
    bool side_used_ = false;
    bool side_moved_ = false;
    bool latched_ = false;
    bool centre_click_ = false;
};

} // namespace cadcat
