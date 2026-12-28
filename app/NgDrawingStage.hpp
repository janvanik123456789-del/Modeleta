#pragma once

// SPDX-License-Identifier: MIT
//
// The drawing environment taken from Mitcad (app/mitcad) over one of CADCAT's documents.

#include "browser/DocumentHost.hpp"
#include "NgChords.hpp"
#include "NgDrawing.hpp"

#include <QColor>
#include <QHash>
#include <QSet>
#include <QVector>
#include <QString>
#include <QWidget>

#include <functional>
#include <optional>

class QPainter;
class QPrinter;
class QTreeWidget;

namespace mitcad {
class OcctViewer;
namespace drawings {
class DrawingSheetView;
class DrawingWorkspace;
}
} // namespace mitcad

namespace cadcat {

class NgDocument;

class NgDrawingStage : public QWidget, public mitcad::DocumentHost {
public:
    // `document` outlives the stage.
    NgDrawingStage(NgDocument *document, const QString &title, QWidget *parent = nullptr);
    void set_title(const QString &title) { title_ = title; }   // the file got its name
    ~NgDrawingStage() override;

    bool open(const QString &drawing);
    mitcad::drawings::DrawingWorkspace &workspace() { return *workspace_; }
    QString drawing() const;
    QString name() const;
    // The sheet asked for again: after an undo, or when the window comes forward.
    void refresh();
    // The toolbar's commands: a tool of the environment ("drawing.dimension"), with options of its panel chosen.
    void start_tool(const QString &id, const QHash<QString, QString> &options = {});
    // A first view along a direction picked in the 3D window; `subject` empty: the whole design.
    void begin_base_view(const QJsonObject &direction, const QJsonObject &subject = {});
    void remove_selected();
    void fit();
    // The drawing's tree: its sheets, views and annotations.
    QTreeWidget *tree() const { return tree_; }

    // CADCAT's own commands (NgDrawingStageExtras.cpp). The tools that take clicks on the sheet themselves:
    // The drawing tools are the sketcher's: a click takes a point of what is drawn or of a view near it, a line near horizontal or
    // vertical is made so (Shift: as clicked), and lines go on from each other.
    enum class Tool { None, EmptyView, Picture, Calibrate, Line, Rectangle, RectangleOriented, RectangleCentered, Slot, Hexagon,
                      Circle, Circle3, Arc, ArcCenter };
    void begin_tool(Tool tool);
    Tool tool() const { return tool_; }
    // While a line waits for its end the right button offers how it goes on, as in the sketcher. After an arc: a line again.
    enum class ChainArc { None, Tangent, ThreePoint };
    ChainArc chain_arc() const { return chain_arc_; }
    bool chain_in_flight() const { return tool_ == Tool::Line && !points_.isEmpty(); }
    bool tangent_possible() const { return chain_in_flight() && tangent_at(points_.first()).has_value(); }
    void continue_chain(ChainArc kind);
    // A DXF file as a new view of its own lines; a picture, then a click for its corner. Empty path: asked for.
    bool insert_dxf(const QString &path = {}, const QString &unit = {});
    bool insert_picture(const QString &path = {}, double width = 0);
    // The picture's width, and its scale by two known distances; 0: the selected picture.
    void picture_size(int id = 0);
    void begin_calibrate(int id = 0);
    // The graphic bar: the pen of what is drawn from now on, and of the selected line, arc or text.
    void set_pen(const QString &width, const QString &pattern);
    void set_color(const QColor &color);
    QString pen_width() const { return pen_width_; }
    QString pen_pattern() const { return pen_pattern_; }
    QColor pen_color() const { return pen_color_; }
    bool sketch_selected() const;
    // The hidden space, kept with the part ({"views": [...], "notes": [...]}).
    void hide_selected();
    void set_swapped(bool on);
    bool swapped() const { return swapped_; }
    QJsonObject hidden_state() const;
    void set_hidden_state(const QJsonObject &state);
    // What the screen (and the print) shows; the choice is kept.
    void set_frames_shown(bool on);
    void set_sheet_frame_shown(bool on);
    void set_layers(bool model, bool drawn, bool hidden);
    bool frames_shown() const { return frames_; }
    bool sheet_frame_shown() const { return sheet_frame_; }
    bool model_layer() const { return layer_model_; }
    bool drawn_layer() const { return layer_drawn_; }
    bool hidden_layer() const { return layer_hidden_; }
    // While the sketcher is open in a view it shows its own signs: the sheet's marks of constraints are left out.
    void set_marks_hidden(bool hidden) { marks_hidden_ = hidden; }
    void print_sheet();
    bool print_to(QPrinter &printer);
    // For tests: the real distance of the calibration, instead of the question.
    void answer_distance(std::function<double()> distance) { distance_ = std::move(distance); }

    // Told when what the shell's buttons show may have changed, and when the hidden space has.
    std::function<void()> state_changed;
    std::function<void()> hidden_changed;
    // Told the messages the environment would put in a status line.
    std::function<void(const QString &)> status;

    const mitcad::CommandContext &model() const override { return model_; }
    bool runModelCommand(const QJsonObject &command, QJsonObject *result = nullptr) override;
    bool runModelCommands(const QJsonArray &commands, const QString &label) override;
    QString lastError() const override { return error_; }
    void showStatus(const QString &message, mitcad::NoticeLevel level) override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void setup_extras();
    void setup_tree();
    void rebuild_tree();
    void tree_follows();   // what is selected on the sheet, selected in the tree
    mitcad::drawings::DrawingSheetView *sheet_view() const;
    // The classic middle-button chords of the 3D view, on the sheet: true when the event was one of them.
    bool sheet_navigation(mitcad::drawings::DrawingSheetView &sheet, QEvent &event);
    cadcat::NgChordTracker chords_;
    QPoint chord_pos_;
    QJsonObject shown_sheet(const QJsonObject &sheet);
    QJsonObject annotation(int id) const;
    int selected_annotation(const QString &type = {}) const;
    int undo_depth() const;
    void merge_steps(int depth, const QString &label);
    bool add_view_clear_of_title_block(const QJsonObject &command, int *made = nullptr);
    void click(const QPointF &sheet, bool freely);
    void end_tool();
    // Where a click at `raw` goes: a point near it, level with or above the point before it, or `raw` itself.
    enum class Snap { None, Point, Horizontal, Vertical };
    QPointF snapped(const QPointF &raw, bool freely, Snap *kind) const;
    // The lines and arcs the drawing tool makes with `at` as its last click ({type, points}); none while clicks are missing.
    QJsonArray figure(const QPointF &at) const;
    int sketch_layer_command(const QJsonArray &figure);
    int clicks_needed() const;
    void chain_menu(const QPoint &global);
    // The direction in which the line or arc drawn last to `at` leaves it: what a tangent arc goes on in.
    std::optional<QPointF> tangent_at(const QPointF &at) const;
    void paint_over(QPainter &painter);
    void paint_constraint_marks(QPainter &painter, const mitcad::drawings::DrawingSheetView *sheet);
    void finish_calibration(const std::optional<NgScalePair> &vertical);
    void changed();
    void say(const QString &text);

    Tool tool_ = Tool::None;
    QVector<QPointF> points_;   // the clicks of the tool so far (sheet mm)
    QPointF pointer_;
    Snap snap_kind_ = Snap::None;
    ChainArc chain_arc_ = ChainArc::None;
    std::optional<QPointF> arc_through_;   // the middle click of a three point arc
    QPointF chain_start_;   // where the line's chain began: a click there closes it
    int figure_view_ = 0;
    QString picture_base64_;
    QSizeF picture_size_;
    int calibrate_id_ = 0;
    std::optional<NgScalePair> calibrate_h_;
    std::function<double()> distance_;
    QString pen_width_ = QStringLiteral("thin");
    QString pen_pattern_ = QStringLiteral("continuous");
    QColor pen_color_;
    QSet<int> hidden_views_;
    QSet<int> hidden_notes_;
    bool swapped_ = false;
    bool frames_ = false;
    bool sheet_frame_ = true;
    bool layer_model_ = true;
    bool layer_drawn_ = true;
    bool layer_hidden_ = true;
    bool marks_hidden_ = false;
    QJsonObject full_sheet_;   // the sheet shown, before anything was left out
    QWidget *overlay_ = nullptr;
    QTreeWidget *tree_ = nullptr;
    bool tree_busy_ = false;      // the tree is being filled or follows the sheet
    bool tree_waiting_ = false;   // a rebuild is on its way

    NgDocument *document_;
    mitcad::CommandContext model_;
    QString title_;
    QString error_;
    mitcad::OcctViewer *viewer_ = nullptr;
    mitcad::drawings::DrawingWorkspace *workspace_ = nullptr;
    QJsonObject direction_;   // the plane picked for Base View's "Current View"
};

} // namespace cadcat
