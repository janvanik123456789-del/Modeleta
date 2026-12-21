// SPDX-License-Identifier: MIT
//
// The unit test of the navigation chords (app/NgChords.hpp): the classic CAD mouse navigation (middle-button chords). Runs as ctest `viewer.chords`.

#include "NgChords.hpp"

#include <cstdio>

namespace {

int failures = 0;

using cadcat::NgChordTracker;
using cadcat::NgNavAction;

void expect(NgNavAction got, NgNavAction wanted, const char *what) {
    if (got != wanted) {
        std::printf("FAIL %s: action %d, wanted %d\n", what, static_cast<int>(got),
                    static_cast<int>(wanted));
        ++failures;
    }
}

void expect_true(bool value, const char *what) {
    if (!value) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

constexpr Qt::MouseButtons kNone;
constexpr Qt::MouseButton kM = Qt::MiddleButton, kL = Qt::LeftButton, kR = Qt::RightButton;

} // namespace

int main() {
    // The single buttons never navigate.
    {
        NgChordTracker t;
        expect(t.action(kNone), NgNavAction::None, "no button");
        expect(t.action(kL), NgNavAction::None, "left alone");
        expect(t.action(kR), NgNavAction::None, "right alone");
        expect(t.action(kL | kR), NgNavAction::None, "left and right without the middle");
    }
    // Middle held: pan.
    {
        NgChordTracker t;
        t.press(kM, kM);
        expect(t.action(kM), NgNavAction::Pan, "middle: pan");
    }
    // Middle, then left OR right held and dragged: rotate.
    for (const Qt::MouseButton side : {kL, kR}) {
        NgChordTracker t;
        t.press(kM, kM);
        t.press(kM | side, side);
        expect(t.action(kM | side), NgNavAction::Orbit, "middle + a side button held: orbit");
        t.moved();
        t.release(kM, side);
        expect(t.action(kM), NgNavAction::Pan, "a dragged side button let go: back to the pan");
    }
    // Middle, then a left or right CLICK: zoom until the middle button goes up.
    for (const Qt::MouseButton side : {kL, kR}) {
        NgChordTracker t;
        t.press(kM, kM);
        t.press(kM | side, side);
        t.release(kM, side);
        expect(t.action(kM), NgNavAction::Zoom, "middle, then a click: zoom");
        t.moved();
        expect(t.action(kM), NgNavAction::Zoom, "the zoom holds while dragging");
        t.release(kNone, kM);
        expect(t.action(kNone), NgNavAction::None, "the middle button up ends it");
        expect_true(!t.take_centre_click(), "a zoom is not a centring click");
        t.press(kM, kM);
        expect(t.action(kM), NgNavAction::Pan, "the next press starts with the pan again");
    }
    // A plain middle click centres the display; a drag or a side button does not.
    {
        NgChordTracker t;
        t.press(kM, kM);
        t.release(kNone, kM);
        expect_true(t.take_centre_click(), "middle click centres");
        expect_true(!t.take_centre_click(), "the click is taken once");
    }
    {
        NgChordTracker t;
        t.press(kM, kM);
        t.moved();
        t.release(kNone, kM);
        expect_true(!t.take_centre_click(), "a pan is not a centring click");
    }
    // All three held: the orbit.
    {
        NgChordTracker t;
        t.press(kM, kM);
        expect(t.action(kM | kL | kR), NgNavAction::Orbit, "middle + left + right: orbit");
    }
    // A stray extra button does not disturb the chord.
    {
        NgChordTracker t;
        t.press(kM, kM);
        expect(t.action(kM | kR | Qt::BackButton), NgNavAction::Orbit, "chord with a stray button");
    }

    // The other schemes are drag gestures with keys; a click is no navigation.
    {
        using cadcat::NgMouseScheme;
        NgChordTracker t;
        t.set_scheme(NgMouseScheme::preset(QStringLiteral("mitcad")));
        t.press(kM, kM);
        expect(t.action(kM, Qt::NoModifier), NgNavAction::None, "mitcad: a click does nothing");
        t.moved();
        expect(t.action(kM, Qt::NoModifier), NgNavAction::Pan, "mitcad: middle drag pans");
        expect(t.action(kM, Qt::ShiftModifier), NgNavAction::Orbit, "mitcad: shift + middle orbits");
        expect(t.action(kM, Qt::ControlModifier), NgNavAction::None, "mitcad: ctrl + middle is nothing");
        t.release(kNone, kM);
        expect_true(!t.take_centre_click(), "mitcad: no centring click");
        t.set_scheme(NgMouseScheme::preset(QStringLiteral("right_orbit")));
        t.press(kR, kR);
        expect(t.action(kR, Qt::NoModifier), NgNavAction::None, "right orbit: a right click stays a click");
        t.moved();
        expect(t.action(kR, Qt::NoModifier), NgNavAction::Orbit, "right orbit: right drag orbits");
        expect(t.action(kR, Qt::ControlModifier), NgNavAction::Zoom, "right orbit: ctrl + right zooms");
        t.set_scheme(NgMouseScheme::preset(QStringLiteral("alt")));
        t.press(kL, kL);
        t.moved();
        expect(t.action(kL, Qt::AltModifier), NgNavAction::Orbit, "alt: alt + left orbits");
        expect(t.action(kL, Qt::NoModifier), NgNavAction::None, "alt: left alone never navigates");
        expect_true(cadcat::NgGesture::parse(QStringLiteral("Shift+Middle")).text() == QStringLiteral("Shift+Middle"), "gesture text");
        expect_true(cadcat::NgGesture::parse(QStringLiteral("Ctrl+Alt+Left+Right")).text() == QStringLiteral("Ctrl+Alt+Left+Right"), "gesture text two buttons");
    }

    if (failures == 0) {
        std::printf("viewer.chords: ok\n");
        return 0;
    }
    return 1;
}
