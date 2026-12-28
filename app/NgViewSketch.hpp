#pragma once

// SPDX-License-Identifier: MIT
//
// Drawing on a sheet is the part's sketcher (docs/VYKRESY-NACRT-NASTROJE.md): there is no mode to enter. A tool of
// the Sketcher toolbar draws into the active view's sketch layer, or without an active view onto the sheet (a layer
// of an empty view at the sheet's corner). Esc with Select, or a tool of the drawing, puts it away.

#include "NgSheetSurface.hpp"
#include "NgSketcher.hpp"

#include <QObject>
#include <QPointer>
#include <QWidget>

namespace cadcat {

class NgDocument;
class NgDrawingStage;

class NgViewSketch : public QObject {
    Q_OBJECT

public:
    // The object goes with the stage. `document` is the stage's.
    static NgViewSketch *attach(NgDrawingStage &stage, NgDocument &document);

    // The sketcher of the active view (`view` 0) or of the sheet; the one running is kept. False with the reason told.
    bool open(int view = 0);
    void close();
    // The graphic bar's pen changed, or the design was taken back: the sketcher follows.
    void pen_changed();
    // The colour, line width or type chosen goes to the picked curves too.
    enum class Pen { Color, Width, Pattern };
    void pen_to_selection(Pen what);
    void reload();
    NgSketcher *sketcher() const { return sketcher_; }
    NgSheetSurface *surface() const { return surface_; }
    NgDrawingStage *stage() const { return &stage_; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void opened();   // sketcher() is there
    void closed();

private:
    NgViewSketch(NgDrawingStage &stage, NgDocument &document);
    // The kernel told to work on the view's layer (or no more); where the layer lies on the sheet.
    bool point_kernel(bool on, double *x, double *y, double *scale);
    int sheet_view(bool make);   // the empty view that holds what is drawn on the sheet itself
    void redraw_sheet();
    void say(const QString &text);

    NgDrawingStage &stage_;
    NgDocument &document_;
    QPointer<NgSketcher> sketcher_;
    QPointer<NgSheetSurface> surface_;
    int view_ = 0;
    int made_view_ = 0;   // the sheet's view made for this run: taken away again if nothing is drawn
    bool closing_ = false;
};

}   // namespace cadcat
