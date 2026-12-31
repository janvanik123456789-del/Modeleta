#pragma once

// SPDX-License-Identifier: MIT
//
// The shell window: CADCAT's frame, multi-window like classic CAD. The
// program opens on a start page - Mechanical Design (Part Design,
// Assembly Design) over the numbered list of recent files and Exit. An
// open document takes the MDI area: one subwindow with one 3D view per
// document, so two parts can stand side by side (the Window menu).
// NgDocument stays the kernel's only door, one instance per document.

#include <functional>
#include <array>
#include <map>
#include <optional>
#include <memory>
#include <vector>

#include <QList>
#include "NgPad.hpp"
#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgGraphics.hpp"
#include "Envelope.hpp"

class QTimer;
#include "NgViewer.hpp"
#include "Measure.hpp"   // ui/: Modeleta's Measure tool

#include <QCoreApplication>
#include <QMainWindow>
#include <QModelIndex>
#include <QPointer>
#include <QSet>
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <QStringList>

class QAction;
class QComboBox;
class QDockWidget;
class QCheckBox;
class QDoubleSpinBox;
class QToolButton;
class QLabel;
class QLineEdit;
class QListWidget;
class QMdiArea;
class QMdiSubWindow;
class QMenu;
class QStackedWidget;
class QStandardItemModel;
class QToolBar;

namespace modeleta {
class MeasurePanel;
}

namespace cadcat {

class NgAppearancePanel;
class NgMovePanel;
class NgExtrudePanel;
class NgHolePanel;
class NgDressPanel;
struct NgDressSession;
struct NgHoleSession;
struct NgPadChoices;

// A shown text (a window's title, a button's label) against its English source, in any language: the debug hooks find
// windows and buttons by these, so they work with the program in Czech too.
inline bool shown_as(const QString &shown, const QString &source) {
    return shown == source || shown == QCoreApplication::translate("cadcat", source.toUtf8().constData());
}

struct FilePoint;
struct FileCurve;
struct FilePlane;

class NgDocument;
class NgDrawingStage;
class NgSketcher;
class NgViewSketch;
struct NgTreeNode;
class NgTreeOverlay;
class NgViewer;
class NgMeasureDialog;
class NgInertiaDialog;

class NgRibbon;

class NgShell : public QMainWindow {
    Q_OBJECT
    friend struct NgDressSession;   // the Fillet and Chamfer panel's state (NgShellDress.cpp)
    friend struct NgHoleSession;   // the Hole panel's state (NgShellHole.cpp)

public:
    explicit NgShell(QWidget *parent = nullptr);
    ~NgShell() override;

    // Opens `path` in a new subwindow. False with the error shown when
    // the kernel refuses the file.
    bool openPath(const QString &path);
    // Makes the toolbars that stand only while they are used (the Drawing one, the Sketcher one) so that the list of the
    // commands is whole: for --dump-commands and --check-commands, never in a window the person works in.
    void prepare_command_listing();
    // Starts a sketch on a plane ("xy") of the part in focus, as picking the plane does; for the window tests.
    bool sketch_on(const QString &plane);
    // A hole on a face of the part in focus, as clicking the face does; for the window tests.
    bool hole_at(const QString &body, const QString &face, const std::array<double, 3> &point,
                 const std::vector<std::pair<QString, QString>> &edges = {});
    void hole_edit(const QString &uid);   // as a double click on the hole in the tree does
    // For the window tests: an edge or a face picked for the open Fillet or Chamfer panel, and a double click on one.
    void dress_pick(const QString &body, const QString &name, bool edge);
    void dress_edit(const QString &uid);
    // A new drawing with one empty view; its sketcher not yet opened. Null when it cannot be. For the window tests.
    NgViewSketch *view_sketch_trial();

    // Takes a document the caller already made (main's --demo) and
    // shows it in a new subwindow.
    void set_document(std::unique_ptr<NgDocument> document, const QString &hint);

    // Writes the focused view's image to `path` (main's --shot).
    bool dump_view(const QString &path);
    // Writes the focused document's specification tree, painted by its own widget (not a
    // screen capture: nothing else on the screen can get into it), to `path` (main's --tree-shot).
    bool dump_tree(const QString &path);
    // `--drawing-shot`: File > Drawing > New Drawing on the document in focus, three views put on it, the window to an image.
    void chat_trial(const QString &message, const QString &picture);   // a check: asks the chat and pictures its panel
    bool dump_drawing(const QString &path);
    // `--dialog-shots <folder>`: every Insert and Analyze command is started on the document in focus, the dialog it opens
    // is written to `folder/<command>.png` and closed. Pictures for the manual; returns how many were written.
    int dump_dialogs(const QString &folder);

    // Automated runs (main's CADCAT_SAVE_INTO): Save Management without the dialog, every row to `folder`.
    void save_into(const QString &folder) { save_management(folder); }
    void debug_insert(const QString &file);   // a check of Insert Part with real clicks
    void debug_section(const QString &file);   // a check of Section Analysis: pictures of the cut
    void debug_drawing_file(const QString &file);   // a check of a drawing file: opened, saved, merged into its model

private:
    // One open document: the kernel's side and the window showing it -
    // the 3D view filling the workspace with the specification tree
    // floating over it, a card on the view's own ground the way
    // mitcad's Browser floats on its viewport and the classic tree stands
    // on the viewport's gradient (P1).
    struct Doc {
        bool swapped = false;   // Swap visible space: the hidden space is shown instead of the visible one
        QSet<QString> hidden_grounds;   // fixed components whose mark is hidden (this window only, not saved)
        std::unique_ptr<NgDocument> document;
        NgViewer *viewer = nullptr;
        QMdiSubWindow *window = nullptr;
        NgTreeOverlay *tree = nullptr;      // the tree layer painted on the view
        QStandardItemModel *tree_model = nullptr;
        QString base_name;                  // the name the window shows, without the "modified" star
        NgSketcher *sketcher = nullptr;     // the Sketcher of a part window (made with the window)
        QStringList empty_bodies;           // Insert > Body made them: tokens of bodies a Pad will be born in
        int empty_counter = 0;              // the next token's number
        QHash<QString, QString> feature_body;   // a feature's uid -> the body it was made in (the Pads made here)
        // A copy pasted With Link from a part in another file (the classic external reference): where it came from, and what the
        // reference looked like when the copy was last brought up to date. Kept in part_state.
        struct ExtLink {
            QString uid;     // the copy's feature in this part
            QString path;    // the source part's file
            QString ref;     // the source's body (kind "body") or element (kind "datum")
            QString kind;
            QString stamp;   // reference_stamp when the copy was made or synchronized
            QString component;   // a part copied out of a product: its component there, so that the copy lies where the product has it
            bool automatic = false;   // synchronized by itself when the source changes (else by hand: Synchronize, Update)
        };
        QVector<ExtLink> ext_links;
        // A part edited in the context of its product (classic CAD: a double-click on the part in the assembly): the product's
        // window it was opened from and the component it stands for there. The part's window then draws the product's other
        // bodies around it and shows the product's tree above its own.
        // The parts of the assembly that were opened in this window and are not the one shown now: their work (a part that is not
        // saved yet) stays in the session until the window closes.
        struct PartSession {
            std::unique_ptr<NgDocument> document;
            NgSketcher *sketcher = nullptr;
            QStringList names;   // the names of its own bodies (to tell them from the assembly's in the context)
        };
        std::map<QString, PartSession> parts;
        // While a part is edited in the assembly's window, `document` is the part and `context` holds the assembly (a Doc that is
        // not in the session list: only its kernel document and its name). Nil while the assembly itself is shown.
        Doc *context = nullptr;
        QString context_component;
        QStringList context_names;    // the names of the part's own bodies when it entered the product (the product may keep only merged bodies)
        QString context_occurrence;   // the placement's uid in the product (to tell the part's own bodies from the others')
        QJsonObject point_meta;             // a point on a curve: the curve it was made on and how (by uid), so that the dialog opens on it again (part_state)
        QJsonObject line_meta;              // a line's dialog by its uid (part_state); an axis of a length also has the points its drawn range follows
        QJsonObject fillet_meta;            // a variable fillet's own points and variation by the feature's uid (part_state)
        QString selected_measure;           // the kept measure picked in the tree: its marks are drawn strong
        QJsonArray measures;                // the measures Keep measure kept (docs/MERENI.md), in part_state
        QJsonObject drawing_hidden;         // the hidden space of each drawing by its uid ({"views": [...], "notes": [...]}), in part_state
        NgGraphics graphics;                // Graphic Properties of the bodies, faces and wireframe elements (kept in part_state)
        QStringList linked_elements;        // pasted With Link (they follow their source): kept in part_state too
        QStringList dead_elements;          // planes, axes and points pasted as a result (fixed in place, no parameters): kept in part_state
        int sketch_base = -1;               // the Undo depth before the open sketch was entered: its steps become one when it is left
        int sketch_floor = -1;              // the depth inside it, below which Undo does not go while it is open
        QString selected_plane;             // the origin plane selected now ("xy", "yz", "xz"), "" when none
        std::function<void(const QString &)> sketch_listener;   // a dialog waiting for a sketch (the Extruded Surface's profile): told which one the tree clicked
        std::function<void(const QString &)> construction_listener;   // a dialog waiting for a point, axis or plane of the part (the Line's): told which one is clicked
        std::function<void(const QString &)> sketch_item_listener;   // a dialog waiting for a point of a sketch: told "sketch uid/point id" of a row picked in the tree
        std::function<void(const QString &)> feature_listener;   // a dialog waiting for features (the Pattern's objects): told the uid of a feature row picked in the tree
        std::function<void(const QString &)> plane_listener;   // a dialog waiting for a plane (the Draft's neutral element): told when one is clicked
        bool awaiting_plane = false;        // Insert > Sketch was chosen before a plane: the next plane starts it
        QString sel_kind, sel_uid, sel_label, sel_component, sel_component_name;   // the tree row selected now (for F2)
        QString state_written;              // the part_state text the file holds (read or written), to write only changes
        QString work_body;                  // the work object (Define In Work Object): a body's uid or an empty body's token
        std::vector<NgViewer::ConstructionItem> shown_axes;   // the axes of the round faces (holes, cylinders, cones) a constraint window holds, drawn in the assembly
        bool constraint_lit = false;        // a constraint's elements are lit in the view (a row of the tree picked): another row takes them off
    };

    void add_edit_actions();
    void closeEvent(QCloseEvent *event) override;
    void add_view_actions();
    void add_window_actions();
    QWidget *build_start_page();
    void rebuild_start_page();
    void rebuild_recent_menus();

    Doc *active_doc() const;
    NgViewer *active_viewer() const;
    void show_start_page(bool on);
    void on_activation(QMdiSubWindow *window);

    // The tree floats on the view's face: it is placed by hand and
    // follows every resize of the window it sits on.
    void place_tree(Doc &doc);
    bool eventFilter(QObject *watched, QEvent *event) override;

    // The workbench of the focused window (P1): its menu between Edit
    // and View, the tree's View-menu switches, the state of Undo and
    // Redo - everything that speaks of one window follows it here.
    void activate_workbench(Doc *doc);
    void set_workbench_menu(const QString &id);

    // The document's window after a kernel command: the view's bodies
    // and the specification tree, both read back from the kernel.
    void refresh_document(Doc &doc, bool fit);
    void rebuild_tree(Doc &doc);
    void show_sketches(Doc &doc);            // the part's visible sketches in the picture
    void apply_tree(Doc &doc, const NgTreeNode &tree);  // NgTreeModel's result into the overlay's items
    void exec_tree_menu(QMenu &menu, const QPoint &global_pos);
    // Appearance in the right-click menu (the tree and the view): one level of what can be coloured.
    struct LookLevel {
        QString title;       // "Feature: Fillet.3"
        QString kind;        // face, feature, body, part, point, plane or axis
        QStringList keys;    // of NgGraphics
        QString reset;       // "As the body"
    };
    QVector<LookLevel> look_levels(Doc &doc, const QModelIndex &at, bool from_view);
    void add_appearance_menu(QMenu &menu, Doc &doc, const QModelIndex &at, bool from_view);
    void fill_look_menu(QMenu &menu, QMenu &root, Doc &doc, const LookLevel &level);
    void appearance_apply(Doc &doc, const std::function<void(NgGraphics &)> &edit);   // one change, one Undo step
    Doc *menu_doc_ = nullptr;        // whose element the open right-click menu is of
    QPersistentModelIndex menu_at_;
    bool menu_from_view_ = false;    // the menu came from the 3D view
    NgGraphic look_clip_;            // Copy appearance
    void add_uncut_entry(QMenu &menu, Doc &doc, const QModelIndex &at);   // "Do not cut in sections" of a part
    void delete_pressed();
    bool delete_by_key_ = false;
    void on_tree_menu(Doc &doc, const QModelIndex &index,
                      const QPoint &global_pos);   // the tree layer's right-click menu
    void on_tree_double_click(Doc &doc, const QModelIndex &index);  // the classic activate
    void undo_redo(bool redo);
    // While the view is drawn again after an Undo or Redo nothing writes to the design: a write would be a new step, which
    // throws the Redo away. The step restored is complete as it was.
    bool replaying_ = false;
    bool undo_state_due_ = false;   // the Undo buttons are to be read again (once, after the commands of an action)
    void update_undo_state(Doc *doc);
    void insert_box();                       // Part Design's first command
    void begin_sketch();                     // Insert > Sketcher > Sketch: on the selected plane, else on the next one picked
    void start_sketch(Doc &doc, QString plane, QString existing = QString());   // on a plane, or an existing sketch again
    void plane_selected(Doc &doc, const QString &plane);   // a plane was picked in the tree or the view ("" : something else)
    void leave_sketch(Doc &doc);
    void insert_pad();
    void insert_hole();                 // docs/DIRY.md: a hole placed by a sketch point held by distances from picked edges
    QMetaObject::Connection hole_pick_;
    QShortcut *hole_escape_ = nullptr;      // Esc while the Hole command waits for its face
    void cancel_hole();
    void light_feature_faces(Doc &doc, const QString &uid);   // the faces a feature (a hole) made, lit in the view
    bool make_hole(Doc &doc, const QString &face_body, const QString &face_name, const std::array<double, 3> &click,
                   const std::vector<std::pair<QString, QString>> &edges, bool with_dialog = false);
    // The Hole panel on the right: a new hole's (token: the checkpoint it was made inside, depth: the Undo steps before it)
    // or an existing one's (no token).
    void open_hole_panel(Doc &doc, const QString &uid, QString token = QString(), int depth = -1);
    void hole_apply();
    bool hole_accept();                 // false: what stands in the way is written in the panel
    void hole_marks();
    void end_hole_panel();
    void close_hole();                  // cancels the panel or the waiting command
    Doc *hole_doc() const;              // what the panel works on, else null
    void end_checkpoint(Doc &doc, const QString &token, bool restore);
    void merge_steps(Doc &doc, int depth, const QString &label);
    void open_options();                     // Tools > Options
    void insert_pocket();                    // Insert > Sketch-Based Features > Pocket
    void build_part_bar();                   // the vertical Part Design toolbar
    void build_tools_bar();                  // the Tools toolbar
    void build_common_bar();                 // transformations, Split and patterns: for solids, surfaces and curves alike
    void debug_measure();
    void open_measure_between(bool item = false);             // the Measure toolbar's first button
    void open_measure_inertia();
    void honor_toolbar_choices();       // a toolbar the person switched off in View > Toolbars stays off when the window changes
    void update_all(Doc &doc);          // Edit > Update: copies pasted with a link, then the kept measures
    // Hide or Show elements - wireframe, sketches by their light bulb, surfaces by their bodies - as one step of Undo.
    void set_elements_visible(Doc &doc, const QStringList &uids, bool visible);
    bool any_element_shown(Doc &doc, const QStringList &uids);
    // Hide or show every row selected in the tree, as one Undo step. False when fewer than two rows are selected, or
    // `at` (the row a menu was opened on) is not one of them: the caller then acts on its one row.
    bool set_selection_visible(Doc &doc, const QModelIndex &at, bool visible);
    // The features of a many-row selection that `at` belongs to (empty otherwise: act on the one row).
    QStringList selected_features(Doc &doc, const QModelIndex &at) const;
    QStringList selected_elements(Doc &doc, const QModelIndex &at, bool with_sets, int *left_out);
    bool copy_selection(Doc &doc, const QModelIndex &at);   // false: not a many-row selection of elements
    void move_to_set(Doc &doc, const QStringList &uids, const QString &target);
    void change_features(Doc &doc, QStringList features, const QString &command, const QJsonObject &extra, const QString &label);
    void hide_selected(Doc &doc);       // View > Hide/Show > Hide: the bodies picked
    void show_selected(Doc &doc);       // the same for the hidden space (Swap visible space): what is picked there comes back
    void show_all(Doc &doc);            // View > Hide/Show > Show All
    void keep_measure(const QJsonObject &record);
    void refresh_measure_marks(Doc &doc);
    void highlight_measure(Doc &doc);
    // The bodies of the assembly that a linked file stands for (a part inside a sub-assembly too), hidden or not.
    QStringList bodies_of_file(NgDocument &assembly, const QString &file, int depth = 0);
    void update_measure(Doc &doc, const QString &id);
    void inertia_feed();
    void create_points_at(const std::vector<std::array<double, 3>> &places, const QString &what);
    // the free points and the planes of an imported file, as Point and Plane features
    void import_points(Doc &doc, const QVector<FilePoint> &points, const QVector<FilePlane> &planes, const QVector<FileCurve> &curves);
    void measure_feed();                     // what was picked now goes to the open measure window
    void measure_rebind();                   // the measure window follows the active document
    // Modeleta (2026-12-13): the bars of icons taken over from CADCAT's classic CAD pattern are retired: they keep their actions
    // (the menus and the code still reach them) but take no room and never show; icons come back one by one on Modeleta's
    // own bars. The Drafting environment's bars stay (taken from Mitcad).
    void retire_bar(QToolBar *bar);
    // Version 0.1: what a drop-down menu offers beyond files, measuring, viewing and drawings is greyed, to be turned on
    // one by one later. Applied when a menu opens and whenever the environment's menus are built.
    void apply_version_limits();
    bool limit_menu(QMenu *menu);   // true: something in it can be used
    // Modeleta's own bars at the bottom: the View bar (docs/POHLEDY-ANALYZA.md) and the Axis System bar.
    void add_modeleta_view_bar();
    void add_modeleta_axis_bar();
    void view_square_to_pick();
    // An assembly shown again takes what its parts' windows hold now: session parts are written into the session folder
    // (nothing of it counts as saved), and the assembly reads them and its parts' elements again.
    void refresh_from_part_windows(Doc &assembly);
    // The session (the classic way with an imported assembly, Modeleta 2026-12-13): a STEP assembly's parts become documents
    // of their own at once - files in a session folder in the temp folder, linked by the assembly saved there too - so the
    // tree is the one a saved assembly shows and each part opens in a window of its own. Nothing of it counts as saved:
    // Save puts the assembly where the user says and its parts beside it; closing the program removes the folder.
    QString session_root() const;
    bool in_session(const QString &path) const;
    void split_into_session(Doc &doc, const QString &stem, const std::function<bool(NgDocument &, const QString &)> &fill = {});
    bool save_out_of_session(Doc &doc, const QString &path);
    // Only the imported assembly itself (the root) leaves the session when saved; a part or a sub-assembly of it is kept
    // in the session, and the root then counts as having work to lose: closing asks to save it.
    bool is_session_root(const QString &path) const;
    void mark_session_edited(const QString &path);
    void keep_session(Doc &doc);      // a changed part or sub-assembly of the session goes to its file, the ones above take it
    void refresh_session_files();     // the session's sub-assembly files take their parts' files again
    bool session_unsaved(const Doc &doc) const;   // the window's assembly stands in the session with work kept there
    QSet<QString> session_roots_, session_edited_;
    void update_part_bar();                  // greys what nothing could take now                       // Insert > Sketch-Based Features > Pad
    void show_properties(Doc &doc, const QString &kind, const QString &uid, const QString &label);   // the Properties window
    bool rename_in_kernel(Doc &doc, const QString &command, const QString &element, const QString &name);
    QString suggested_file_name(Doc &doc);  // the Part Number as the file name the save offers ("" when none)
    QString part_number(Doc &doc);          // the Part Number the root of the tree is named by ("" when none)
    int body_transparency(Doc &doc, const QString &uid);   // the level a body was made transparent by (60 when none was given)
    void rename_selected();                 // F2: the selected row of the tree gets a new name
    void warn_open_profile(Doc &doc, const QString &sketch, const QString &edit_uid, bool pocket);   // marks the free ends; offers a wall
    // The Pad Definition: a new Pad, or the Pad of that uid edited. wall_sketch: that sketch as a thin wall (an open profile).
    void pad_dialog(Doc &doc, const QString &edit_uid, bool pocket = false, const QString &wall_sketch = QString(),
                    const NgPadSettings *from_panel = nullptr, bool preview = false);
    // The Extrude panel on the right: it shows the feature as typed and pad_dialog() makes it.
    void open_extrude_panel(Doc &doc, const QString &edit_uid, bool pocket, const NgPadChoices &choices, const NgPadSettings &start);
    void extrude_preview();
    void extrude_commit();
    void close_extrude(bool restore_picture = true);
    void close_revolve(bool restore_picture = true);
    void dock_form(QDialog *form);   // a command's window shown in the panel on the right
    QDialog *previewing_form(const Doc &doc) const;   // the docked form whose preview stands in `doc` (Mirror, patterns)
    void close_form();               // cancels it
    void revolve_dialog(Doc &doc, const QString &edit_uid, bool groove);   // the Shaft / Groove Definition
    void insert_fillet(int kind = 0);   // 0 Edge Fillet, 1 Variable Radius Fillet, 2 Chordal Fillet
    // The Fillet and Chamfer panel on the right (NgShellDress.cpp); `kind` of NgDressSettings for a new one.
    void open_dress_panel(Doc &doc, const QString &edit_uid, int kind);
    void dress_take_picks();
    void dress_apply();
    void dress_marks();
    bool dress_accept();               // false: what stands in the way is written in the panel
    void end_dress_panel();
    void close_dress();                // cancels the panel
    Doc *dress_doc() const;            // what the panel works on, else null
    void insert_chamfer();
    void insert_draft();
    void draft_dialog(Doc &doc, const QString &edit_uid);
    void insert_shell();
    void insert_thickness();
    void insert_move_face();
    void insert_axis();
    void debug_axis();
    void debug_workobj();
    void debug_wall();
    void debug_regions();
    void reorder_dialog(Doc &doc, const QString &uid);   // the classic Reorder: a feature moved to another place of the timeline
    void debug_asm_axis();
    void debug_open_part();
    void axis_dialog(Doc &doc, const QString &edit_uid);   // the classic Axis: the revolution axis of a hole, a cylinder or a cone
    void insert_remove_face();
    void boolean_dialog(Doc &doc, const QString &edit_uid, const QString &operation = QStringLiteral("join"));   // the classic Add / Remove / Intersect between bodies
    void debug_boolean();
    void debug_assembly();
    void insert_constraint(const QString &mode);   // Assembly Design: "coincidence", "contact", "offset" or "angle"
    void constraint_dialog(Doc &doc, const QString &mode, const QString &edit_set = QString(), int edit_row = 1);
    void edit_constraint(Doc &doc, const QString &set_uid, int row, const QString &label);
    void close_constraint();
    void fix_component();
    QStringList chosen_constraints(Doc &doc) const;   // the selected rows of Constraints, by their item ids
    void delete_constraints(Doc &doc, const QStringList &ids);
    QStringList chosen_components(Doc &doc) const;   // of an assembly: rows of the tree, else picks
    void fix_together();
    // A constraint row of the product's tree: its elements lit in the view, and the window that says what is held against what.
    void light_constraint(Doc &doc, const QString &set_uid, int row);
    void show_assembly_wireframe(Doc &doc);
    void show_constraint_marks(Doc &doc);
    void open_clash();    // Interference Check of the assembly: a panel on the right
    void close_clash();
    void open_section(const QString &analysis = QString());   // Section Analysis: the panel; with a name, that analysis edited
    void sync_section(Doc &doc);   // the view cut as the document's shown analysis says
    void commit_section();         // the panel's cut kept in the document
    void analysis_menu(Doc &doc, const QString &name, const QPoint &at);
    Doc *section_doc() const;
    void close_section(bool keep);
    void apply_section();
    void section_pick();
    bool section_take(const TopoDS_Shape &shape);
    void section_along(const gp_Ax1 &axis);
    double snap_to_hole(double offset) const;
    void section_figures();
    void show_section_state();
    void drag_section(double delta);
    void start_section_drag();
    void start_section_turn();
    void turn_section(double degrees);
    void open_dof();    // constraint check: what can still move, and its handles
    void close_dof();
    // Hide/Show of constraint rows (item ids of the tree): their marks in the view. {} = every constraint and fixed component.
    void toggle_constraints(Doc &doc, QStringList ids);   // the planes, axes and points of the parts, and the axes of the round faces a constraint is made with
    void light_fixed(Doc &doc, const QString &occurrence_uid);   // a Fix row: the component it holds in place
    void constraint_info(Doc &doc, const QString &set_uid, int row, const QString &label);
    void remove_face_dialog(Doc &doc, const QString &edit_uid);   // the classic Remove Face: faces deleted, neighbours extended
    void debug_thickness();
    void thickness_dialog(Doc &doc, const QString &edit_uid);   // the classic Thickness: material added to / taken from faces
    void move_face_dialog(Doc &doc, const QString &edit_uid);
    void face_change_dialog(Doc &doc, const QString &edit_uid, bool moving);   // the panel of the two above
    void shell_dialog(Doc &doc, const QString &edit_uid);
    void follow_point_frames(Doc &doc);   // the points made by coordinates in an axis system (or from a reference point) follow it when it moves
    void insert_surface_extrude();
    void surface_extrude_dialog(Doc &doc, const QString &edit_uid = QString());   // a new surface, or the surface of that uid edited
    void export_step();   // File > Export STEP...: the version, the unit, the file
    static QString export_file(Doc &doc, const QString &path, const QString &format, const QString &schema, const QString &unit, bool wireframe);   // "step" or "iges"
    static QJsonArray wireframe_items(Doc &doc);   // the points, lines, planes and axis systems of the part as the export writes them
    static QString export_step_file(Doc &doc, const QString &path, const QString &schema, const QString &unit);
    void insert_axis_system();
    void axis_system_dialog(Doc &doc, const QString &edit_uid = QString());   // a new axis system, or the one of that uid edited
    void insert_line();
    void corner_dialog(Doc &doc, const QString &edit_uid);   // the classic Corner Definition
    void connect_curve_dialog(Doc &doc, const QString &edit_uid);   // the classic Connect Curve Definition
    // The classic Translate, Symmetry and Rotate (each its own window, one behaviour): solids moved, surfaces and curves copied.
    enum TransformKind { TRANSFORM_TRANSLATE = 0, TRANSFORM_SYMMETRY, TRANSFORM_ROTATE, TRANSFORM_SCALING, TRANSFORM_AFFINITY };
    void translate_dialog(Doc &doc, const QString &edit_uid, int kind = TRANSFORM_TRANSLATE);
    void pattern_dialog(Doc &doc, const QString &edit_uid, bool circular = false);   // the classic Rectangular Pattern: solids and surfaces
    void mirror_dialog(Doc &doc, const QString &edit_uid);
    void user_pattern_dialog(Doc &doc, const QString &edit_uid);
    void curve_pattern_dialog(Doc &doc, const QString &edit_uid);   // copies along a curve (kernel path_pattern), turned with it or not   // the classic User Pattern: copies at the points of a sketch   // the classic Mirror: a solid or features about a plane
    void thick_dialog(Doc &doc, const QString &edit_uid);   // the classic ThickSurface: a surface made a solid
    void close_surface_dialog(Doc &doc, const QString &edit_uid);   // Solid from Surfaces: a surface made a solid
    void debug_close();                                            // CADCAT_DEBUG_CLOSE: runs it through its window
    void debug_thick();                                     // CADCAT_DEBUG_THICK: runs it through its window
    void debug_pattern();                                     // CADCAT_DEBUG_PATTERN: runs it through its window
    void debug_user_pattern();                                // CADCAT_DEBUG_USERPATTERN: runs it through its window
    void debug_curve_pattern();                               // CADCAT_DEBUG_CURVEPATTERN: runs it through its window
    void debug_assembly_update();                             // CADCAT_DEBUG_ASMUPDATE: Update in the opened assembly
    void debug_mirror();                                      // CADCAT_DEBUG_MIRROR: runs it through its window
    void revolve_surface_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Revolution Surface Definition
    void extract_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Extract Definition
    void offset_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Offset Surface Definition
    void intersect_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Intersection Definition
    void project_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Projection Definition
    void loft_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Multi-Sections Surface Definition
    void sweep_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Swept Surface Definition
    void circle_dialog(Doc &doc, const QString &edit_uid);   // the classic Circle Definition
    void rib_dialog(Doc &doc, const QString &edit_uid, bool slot);   // the classic Rib / Slot Definition
    void helix_dialog(Doc &doc, const QString &edit_uid);    // the classic Helix Curve Definition
    void spiral_dialog(Doc &doc, const QString &edit_uid);   // the classic Spiral Curve Definition
    void split_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Split Definition
    void trim_dialog(Doc &doc, const QString &edit_uid = QString());   // two surfaces or curves cut by each other
    void join_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Join Definition
    bool tree_multi_ = false;    // the several selected elements were picked in the tree (not in the view)
    bool handing_over_ = false;   // while a form takes what was selected, before it is shown
    QStringList tree_features(const Doc &doc) const;   // the features of the selected rows of the tree
    // Select first, then the command: hands what was selected when it started to the open form, one element after the other.
    void replay_preselection(Doc &doc, const NgViewer::Preselection &held);
    void surfaces_into_set(Doc &doc);   // an imported file's surfaces: into a Geometrical Set
    void extrapolate_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Extrapolate Definition
    void check_dialog(Doc &doc);   // Check Geometry, a panel that only reads
    void heal_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Healing Definition
    void blend_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Blend Definition
    void boundary_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Boundary Definition
    void fill_dialog(Doc &doc, const QString &edit_uid = QString());   // the classic Fill Surface Definition
    void polyline_dialog(Doc &doc, const QString &edit_uid);   // the classic Polyline Definition
    void spline_dialog(Doc &doc, const QString &edit_uid);   // the classic Spline Definition
    void line_dialog(Doc &doc, const QString &edit_uid = QString());   // a new line, or the line of that uid edited
    void edit_construction(Doc &doc, const QString &uid);   // a point, plane or line of the part opens its definition again
    // The two ends of a line of the part (made with the Line command, or any construction axis): its own range, else the kernel's drawn segment.
    static std::optional<std::pair<std::array<double, 3>, std::array<double, 3>>> line_segment(Doc &doc, const QString &uid);
    static QString preselected_construction(Doc &doc);   // the wireframe element selected in the view or tree ("F5", "F5:end", "xy"), "" else
    // A body's vertex as a field or a list shows it: its number in the picture ("Vertex 42", as the status bar says it);
    // its place where the body is not shown, its short name where the vertex is not there now.
    static QString vertex_label(Doc &doc, const QString &body, const QString &vertex);
    static std::optional<std::array<double, 3>> point_of_reference(NgDocument &document, const QJsonValue &ref);   // where a point reference lies
    void insert_shaft();
    void insert_groove();
    void insert_body();                      // Insert > Body
    void copy_body(Doc &doc, const QString &uid);                              // Copy on a body of the tree
    NgDocument *source_for(const QString &path, std::unique_ptr<NgDocument> &holder);   // an open window's part, else the file read
    QString link_state(Doc &doc, const Doc::ExtLink &link);      // "extlink" (in step) or "extstale" (the source changed)
    QString link_status(Doc &doc, const Doc::ExtLink &link);     // the classic link status text: OK, Not synchronized, Document not found ...
    bool relink(Doc &doc, const QVector<int> &links, const QString &file, QString &error);   // points links at another file
    void show_desk();                                             // File > Desk..., Edit > Links...

    // Drawings (docs/VYKRESY.md): a drawing belongs to a part or product and opens in a window of its own, a sheet on the screen.
    // Its commands go to the document's kernel, so Undo, Redo and Save of the window in focus are those of the document it belongs to.
    struct DrawingWindow {
        QMdiSubWindow *window = nullptr;
        NgDrawingStage *content = nullptr;
        Doc *owner = nullptr;
        QString title;   // the document's name, the drawing's follows
        NgViewSketch *view_sketch = nullptr;   // the sketcher of a view (goes with the content)
    };
    std::vector<DrawingWindow> drawings_;
    QMenu *drawing_menu_ = nullptr;
    void add_drawing();                                           // Drawing: a new sheet, or one more drawing in a drawing file
    void add_part_drawings();   // of the assembly worked on: one drawing file with a sheet of every part (NgPartDrawings)
    void new_drawing();                                           // one more drawing of the document
    void new_drawing_in(Doc &doc);
    void update_drawing_from_model();   // the Update button: a drawing file reads a changed model again
    void new_sheet();   // a drawing of its own, not on the disk until saved; of the saved 3D file worked on, else empty
    int sheet_count_ = 0;
    // A drawing file stands apart from the 3D documents: no 3D window, view or tree, and it is not among docs_.
    std::vector<Doc *> drawing_docs_;
    bool open_drawing_file(const QString &path);
    bool save_drawing(Doc &doc, bool as);
    Doc *model_window(const QString &model);                      // the 3D window of a model, opened when needed
    bool give_drawing_a_model(Doc &drawing);                      // a drawing without one: an open 3D file, or a chosen one
    void open_drawing(Doc &doc, const QString &uid);              // a drawing's window (the one open comes forward)
    // Drawings in files of their own (*.mldrw): a new one of the model of `doc`, the drawings of `doc` moved into one,
    // and those of a drawing file added to its model. open_first_drawing shows what a drawing file was opened for.
    void merge_drawings_back();
    void open_first_drawing(Doc &doc);
    bool find_drawing_model(const QString &path);
    void rebuild_drawing_menu();
    DrawingWindow *active_drawing();                              // the drawing window in focus, or null
    Doc *working_doc();                                           // the document in focus, or the one a drawing in focus belongs to
    void refresh_drawings(const Doc *owner);                      // the sheets of that document's drawings are asked for again
    void close_drawings_of(const Doc *owner);
    // The Drafting environment: while a drawing window is in focus the other icon bars are put away and drawing_bar_ stands in their place.
    QToolBar *drawing_bar_ = nullptr;
    QAction *hide_action_ = nullptr;            // the View bar's Hide/Show and Swap visible space: off while a drawing is in focus
    QAction *swap_action_ = nullptr;
    void sync_drawing_bars();                  // the bars show the state of the active drawing window
    QToolBar *drawing_frame_bar_ = nullptr;    // frames and layers of a drawing, beside the graphic bar
    QAction *frames_action_ = nullptr;
    QAction *sheet_frame_action_ = nullptr;
    QHash<int, QAction *> draw_tool_actions_;  // the buttons of CADCAT's own drawing tools by NgDrawingStage::Tool
    void build_drawing_bar();
    void add_drawing_actions();
    void update_drawing_bar();
    // A first view takes its direction from what the user picks in the 3D window (a plane or a flat face), not from a name.
    struct OrientationWait {
        Doc *doc = nullptr;
        NgDrawingStage *content = nullptr;
        QMdiSubWindow *window = nullptr;
        QMetaObject::Connection connection;
        QMetaObject::Connection tree_connection;
        QJsonObject subject;       // what the view will show; empty: the whole design
        QString subject_label;
        std::function<void(const QPoint &)> menu;   // the right click in the 3D window while it waits
        bool active = false;
    };
    OrientationWait orientation_;
    void choose_view_subject(const QModelIndexList &rows, const QModelIndex &clicked, bool waiting);   // what of the tree the view shows
    void pick_view_orientation(DrawingWindow &drawing);
    void cancel_orientation();
    bool synchronize_link(Doc &doc, int at);                      // brings one external copy up to date
    void synchronize_all(Doc &doc);
    // The classic Graphic Properties toolbar: the colour, opacity, line thickness and type of what is selected, a point's symbol.
    void build_graphic_bar();
    struct GraphicTarget { QString key; QString kind; };       // kind: body, face, point, plane or axis
    QVector<GraphicTarget> graphic_targets(Doc &doc);          // what the selection stands for
    QString graphic_element_kind(Doc &doc, const QString &feature);   // point, plane, axis or ""
    void update_graphic_bar();                                 // the controls show what the selection has
    void apply_graphic(NgGraphicField field, const QVariant &value);   // one attribute to everything selected
    // Modeleta's Appearance panel (NgAppearancePanel.hpp): opacity and colour of faces, bodies and parts, on the right.
    void open_appearance();
    void close_appearance();
    void appearance_feed();   // the panel told what is selected and what was changed
    QSet<QString> appearance_bodies(Doc &doc);                                       // bodies the selection stands for
    QStringList appearance_keys(Doc &doc, const QSet<QString> &bodies, const QStringList &faces);   // by the panel's scope
    void appearance_set(Doc &doc, const QStringList &keys, NgGraphicField field, const QVariant &value);
    void appearance_wheel(Doc &doc, const QString &body, const QString &face, int steps);
    void appearance_save();
    // Move (NgShellMove.cpp, NgMovePanel.hpp).
    // Components of an assembly, at its top, taken out in one Undo step; the base passes to the next one.
    void delete_components(Doc &doc, const QStringList &occurrences);
    void open_move();
    void add_move_entry(QMenu &menu, Doc &doc, const QString &kind, const QString &uid);   // "Move..." of a tree row, grey when nothing is free
    void hide_show_pressed();               // Space: the selected rows of the tree are hidden or shown
    bool hide_picked_parts(Doc &doc);       // Space with a face picked in the view; false: nothing is picked
    void mark_assembly_rows(Doc &doc);      // each row of an assembly's tree learns its bodies, and is grey when they are hidden
    bool set_assembly_rows_visible(Doc &doc, const QModelIndex &at, bool visible);   // Hide / Show of such rows; false: not such a row
    bool visibility_by_key_ = false;        // the tree menu is being built for Space, not shown
    void hold_pictures();   // a panel on the right is about to come or go: the models stay put
    void close_move();
    void open_insert(const QString &given = QString());   // Insert Part (NgShellInsert.cpp); given: a check, no file window
    void place_part(double x, double y, double z);
    void close_insert();
    void move_retarget();
    void move_take_pick(Doc &doc);
    void move_preview();
    void move_drag(const gp_Trsf &delta, bool released);
    void move_commit();   // what was set, written into the document (a moment after the last change)
    void reset_graphic();
    void debug_sketch_projection();                                         // CADCAT_DEBUG_SKETCHPROJ: another sketch projected into a sketch
    void debug_spiral();                                          // CADCAT_DEBUG_SPIRAL: the Spiral window and a projected spiral
    void debug_rib();                                             // CADCAT_DEBUG_RIB: a Rib and a Slot along a helix
    void debug_helix();                                           // CADCAT_DEBUG_HELIX: drives the Helix Curve window
    void debug_revolve();                                         // CADCAT_DEBUG_REVOLVE: drives the Revolution Surface window
    void debug_extract();                                         // CADCAT_DEBUG_EXTRACT: extracts faces of the first body
    void debug_offset();                                          // CADCAT_DEBUG_OFFSET: offsets the first surface of the opened part
    void debug_intersect();                                       // CADCAT_DEBUG_INTERSECT: intersects the first two surfaces
    void debug_project();                                         // CADCAT_DEBUG_PROJECT: projects onto the first surface
    void debug_translate();                                       // CADCAT_DEBUG_TRANSLATE: runs Translate through its window
    void debug_connect();                                         // CADCAT_DEBUG_CONNECT: connects two curves by name
    void debug_loft();                                            // CADCAT_DEBUG_LOFT: lofts the classic loft_1.stp
    void debug_multi();                                           // CADCAT_DEBUG_MULTI: acts on a many-row selection
    void debug_graphics();                                        // CADCAT_DEBUG_GRAPHICS: gives the first body and a point a look, for a picture
    void debug_paste();                                           // CADCAT_DEBUG_PASTE: copies a part of the assembly into another and measures where it lands
    void debug_walk();                                            // CADCAT_DEBUG_WALK: double-clicks every linked part by itself, for finding crashes
    // The points, planes and axes of the parts an assembly holds, placed as the assembly places them, for the picture and for clicking.
    // `base` moves them (the frame of the part being edited in it, or nothing); `skip_file` is the part that is drawn from its own document.
    void append_assembly_wireframe(NgDocument &assembly, const std::array<double, 16> &base, const QString &skip_file,
                                   std::vector<NgViewer::ConstructionItem> &items, int depth = 0,
                                   const std::function<bool(const QString &)> *file_hidden = nullptr, bool hidden_space = false, bool inherited = false,
                                   const QString &skip_only = QString(), const QString &above = QString());   // of skip_file only this placement at the top
    // The placement at the top of the assembly the edited part was opened from; "" when it stands deeper (then its file is all there is to go by).
    QString clicked_instance(Doc &part);
    NgDocument *read_part(const QString &absolute_file);          // an open part, else the file read once (read again when it changed)
    void select_assembly_row_of(Doc &doc, const QString &file);   // the tree row of the part a clicked wireframe element belongs to
    void wire_sketcher(Doc *doc, NgSketcher *sketcher);           // the signals of a part's sketcher
    void build_sketcher_bar();               // the Sketcher toolbar, made once
    NgSketcher *focused_sketcher(bool start = false);   // of the drawing or of the part in focus; `start`: opened on a drawing
    void sync_view_sketch_bar();             // the toolbar over a drawing: shown while a view of it is sketched in
    QList<QAction *> sketch_part_only_;      // the toolbar's entries that need the 3D window
    QList<QAction *> sketch_view_only_;      // and those for a drawing view alone
    void enter_part(Doc &window, const QString &component, const QString &name, const QString &link, const QString &occurrence);
    void leave_part(Doc &window, bool refresh = true);            // back to the assembly: the part waits in the window's session
    Doc *window_doc_of(Doc &any);                                 // the document of the window a hosted Doc belongs to
    void clear_part_state(Doc &doc);
    NgDocument *open_document_at(const QString &absolute_file);   // an open part or product: shown, hosted or waiting in a window
    void edit_in_context(Doc &product, const QString &component, const QString &name, const QString &link,
                         const QString &occurrence = QString());   // double-click on a part in an assembly
    void refresh_context(Doc &part);
    NgPartRef context_ref(const Doc &part) const;
    // Links go one way: a part that points at another (a copy pasted With Link) is never pointed at by it, directly or through
    // others. `circle_through` names the first file of the way back when pointing `target` at `source` would close a circle.
    QStringList linked_files_of(const QString &absolute_file);    // the files a part's links point at
    QString circle_through(const QString &target, const QString &source);
    // Where parts stand in an assembly, found by their files (also inside sub-assemblies linked from files, where the assembly
    // keeps merged bodies): the part's placement, the flags that tell its bodies among the assembly's, and a part seen from another.
    bool part_world(NgDocument &assembly, const QString &file, const std::array<double, 16> &base, std::array<double, 16> &out, int depth = 0);
    std::vector<bool> part_flags(NgDocument &assembly, const QString &file, int depth = 0);
    // The graphic properties the parts give the bodies of an assembly (colours set in the part files), keyed by the assembly's bodies.
    NgGraphics assembly_graphics(NgDocument &assembly, int depth = 0);
    std::array<double, 16> frame_of(Doc &part);                   // the part edited in context, as the assembly places it
    std::array<double, 16> placement_between_files(Doc &part, const QString &source_file, const NgPartRef &fallback);
    // A plane, axis or point of another part of the assembly ("ctx:<file>|<uid>"), brought into the part edited in it as a
    // copy With Link (External References), where the assembly has it: its uid here, or "" with `why` said.
    QString link_context_element(Doc &doc, const QString &context_uid, QString &why);
    QString link_file(const Doc &product, const QString &link) const;   // a component's link as an absolute file path                 // the part edited in context as its product knows it                              // the product's other bodies around a part edited in context
    NgTreeNode context_tree(Doc &part, const NgTreeNode &part_tree);   // the product's tree with the part's own tree in its place
    void auto_synchronize(Doc &doc);                              // the links made automatic that are out of date                               // the classic Synchronize All
    void copy_component(Doc &product, const QString &component, const QString &name, const QString &link);   // a part of an assembly
    void paste_part_clip(Doc &doc, bool history, bool link);      // pastes it, placed as the assembly places it
    void copy_element(Doc &doc, const QString &uid);                           // Copy on a plane, axis, point ... of the tree
    void copy_set(Doc &doc, const QString &set_id);                            // Copy on a Geometrical Set: all its elements
    void paste_body(Doc &doc, const QString &target_kind, const QString &target_uid, bool special, int forced_choice = -1);   // Paste / Paste Special on a tree row
    // What the kernel's timeline does not say about a part - the empty bodies, the work object, the body each
    // Pad was made in - is kept in the design file as one property of the root component ("CADCAT" / "part_state").
    void load_part_state(Doc &doc);          // read when the file opens
    void save_part_state(Doc &doc, const QString &save_to = QString());   // written just before the file is saved (save_to: where it goes, for relative link paths)
    void run_command_line();   // the status bar's line: one JSON command
    void update_window_menu();
    void tile_side_by_side();
    void add_standard_bar();
    void open_component_in_new_window(Doc &doc, const QString &component, const QString &name,
                                      const QString &link);
    void new_component();                   // Insert > Component > New Component...
    void insert_existing_component();       // Insert > Component > Existing Component...
    void apply_icon_size();
    void uncheck_tools();

    void new_document(bool product);
    void open_document();
    void import_document();
    void show_import_report(const QString &file, const QJsonObject &report);
    bool save_document(bool as);
    bool save_doc(Doc &doc, bool as);       // Save / Save As of one document (a product also saves its changed parts)
    void save_all();                        // File > Save All
    // Everything changed in one window, parts before the assembly that links them (the assembly reads their files again
    // before it is saved, so it keeps what the parts hold now): the parts waiting in it, the one shown, then the assembly.
    bool save_window_session(Doc &doc);
    // The classic Update of a product: the copies With Link of all its parts follow their sources, its changed parts are saved
    // (the assembly shows its parts' files), and the assembly reads its parts again.
    void update_assembly(Doc &doc);
    void refresh_linking_products(const Doc *saved);   // a saved file changed: the products that link it read it again
    void save_management(const QString &automatic_folder = QString());   // File > Save Management...
    void update_titles();                   // the windows' titles carry a star while changed
    bool confirm_close(Doc &doc);           // Save / Discard / Cancel for a changed document
    bool closing_all_ = false;              // the program is closing: the windows ask no more
    Doc *add_document(std::unique_ptr<NgDocument> document, const QString &name,
                      const QString &hint);
    void remember_recent(const QString &path);
    void show_document_name();
    void report_error(const QString &what);

    QStackedWidget *central_ = nullptr;   // the start page <-> the MDI area
    QWidget *start_page_ = nullptr;
    QMdiArea *mdi_ = nullptr;
    QListWidget *recent_list_ = nullptr;  // the start page's numbered list

    // The specification tree has no place here: it belongs to each part
    // and assembly window (P1), the way the classic tree stands in the
    // document, not in the shell.

    int icon_level_ = 1;                  // 0 small, 1 medium (the default), 2 large
    QSet<QToolBar *> toolbar_choice_connected_;   // the bars whose View > Toolbars switch already stores the person's choice
    QToolBar *graphic_bar_ = nullptr;     // Graphic Properties, top left, the same for parts and assemblies
    QToolButton *graphic_color_ = nullptr;
    QComboBox *graphic_opacity_ = nullptr;
    QComboBox *graphic_width_ = nullptr;
    QComboBox *graphic_type_ = nullptr;
    QComboBox *graphic_symbol_ = nullptr;
    QToolButton *graphic_brush_ = nullptr;
    QVector<GraphicTarget> brush_targets_;   // what the brush took its look from
    NgGraphic brush_look_;
    bool graphic_busy_ = false;
    QToolBar *standard_bar_ = nullptr;    // the classic Standard toolbar
    QAction *new_action_ = nullptr;       // File > New > Part
    QAction *open_action_ = nullptr;
    QAction *save_action_ = nullptr;
    QToolBar *view_bar_ = nullptr;        // the view toolbar, the Toolbars switch
    QToolBar *part_bar_ = nullptr;        // Part Design's vertical toolbar, one bar
    NgMeasureDialog *measure_dialog_ = nullptr;
    // Modeleta's Measure tool (ui/Measure, ui/MeasurePanel), in a narrow panel on the right; it replaces the classic Measure
    // Between and Measure Item windows.
    modeleta::MeasurePanel *measure_panel_ = nullptr;
    QToolBar *view_modeleta_bar_ = nullptr, *axis_bar_ = nullptr;
    QAction *new_axis_action_ = nullptr, *frames_action_toggle_ = nullptr;
    QToolBar *measure_bar_ = nullptr;   // Modeleta's own bottom bar: the first icon that came back
    QDockWidget *measure_dock_ = nullptr;
    QDockWidget *move_dock_ = nullptr;
    QDockWidget *insert_dock_ = nullptr;
    QDockWidget *constraint_dock_ = nullptr;
    QPointer<class QDialog> constraint_panel_;
    QDockWidget *clash_dock_ = nullptr;
    QPointer<NgViewer> clash_viewer_;
    struct SectionState {
        QPointer<NgViewer> viewer;   // whose model is cut
        gp_Pnt middle, origin;
        gp_Dir normal{0, 0, 1};
        gp_Ax1 axis;
        bool has_axis = false, flipped = false;
        double offset = 0, angle = 0, drag_from = 0, turn_from = 0;
        std::vector<gp_Ax1> holes;   // while the arrow is dragged
        QString plane_name;
        QString editing;   // the analysis the panel edits, "" for a new one
        bool loose = false;   // cut kept in the view only, not in the document
    } section_;
    QDockWidget *section_dock_ = nullptr;
    QLabel *section_plane_label_ = nullptr, *section_axis_label_ = nullptr, *section_result_ = nullptr;
    QDoubleSpinBox *section_distance_ = nullptr, *section_angle_ = nullptr;
    QCheckBox *section_save_ = nullptr;
    QTimer *section_timer_ = nullptr;
    QMetaObject::Connection section_picked_;
    QDockWidget *dof_dock_ = nullptr;
    QPointer<NgViewer> dof_viewer_;
    QPointer<NgViewer> constraint_viewer_;
    QPointer<NgViewer> insert_viewer_;
    class QLabel *insert_count_ = nullptr;
    QString insert_path_, insert_folder_;
    double insert_middle_[3] = {0, 0, 0};
    bool insert_has_middle_ = false;
    int insert_placed_ = 0;
    NgMovePanel *move_panel_ = nullptr;
    NgExtrudePanel *extrude_panel_ = nullptr;
    QDockWidget *extrude_dock_ = nullptr;
    Doc *extrude_doc_ = nullptr;   // what the panel works on, while it is shown
    QString extrude_edit_;         // the feature edited, "" for a new one
    bool extrude_cut_ = false;
    QDockWidget *revolve_dock_ = nullptr;
    NgHolePanel *hole_panel_ = nullptr;
    QDockWidget *hole_dock_ = nullptr;
    NgDressPanel *dress_panel_ = nullptr;
    QDockWidget *dress_dock_ = nullptr;
    std::shared_ptr<NgDressSession> dress_;
    std::shared_ptr<NgHoleSession> hole_;   // what the Hole panel works on, while it is shown
    QDockWidget *form_dock_ = nullptr;
    Doc *form_doc_ = nullptr;
    QAction *bar_point_ = nullptr;
    QAction *bar_line_ = nullptr;
    QAction *bar_circle_ = nullptr;
    QAction *bar_spline_ = nullptr;
    QAction *bar_helix_ = nullptr;
    QAction *bar_projection_ = nullptr;
    QAction *bar_intersect_ = nullptr;
    QAction *bar_boundary_ = nullptr;
    QAction *bar_surface_extrude_ = nullptr;
    QAction *bar_surface_revolve_ = nullptr;
    QAction *bar_fill_ = nullptr;
    QAction *bar_solid_ = nullptr;   // Solid from Surfaces
    QAction *bar_plane_ = nullptr;
    QAction *bar_axis_ = nullptr;
    Doc *revolve_doc_ = nullptr;   // what the Revolve panel works on, while it is shown
    QPointer<NgViewer> move_viewer_;
    QStringList move_bodies_;       // what moves: bodies of a part ...
    QStringList move_tops_;         // ... or components of an assembly
    gp_Trsf move_total_;            // the move so far, and as it stood when the drag began
    gp_Trsf move_base_;
    bool move_constrained_ = false;
    bool move_refreshing_ = false;
    QDockWidget *appearance_dock_ = nullptr;
    NgAppearancePanel *appearance_panel_ = nullptr;
    QTimer *appearance_timer_ = nullptr;
    NgRibbon *ribbon_ = nullptr;   // the commands as tabs, when Options > Look says so; also holds the names the person chose
    QMdiSubWindow *appearance_dirty_ = nullptr;   // the window whose document awaits the write
    std::vector<modeleta::MeasureRow> measured_;
    std::vector<NgViewer::MeasureMark> measure_pins_;
    int measure_row_ = -1;
    void open_measure();
    // The chat with a model (NgShellChat.cpp).
    void open_chat();
    void close_chat();
    void place_chat(bool detached);   // beside the design, or in a window of its own (also outside the program's)
    QWidget *chat_window_ = nullptr;
    class NgChatPanel *chat_panel_ = nullptr;
    QDockWidget *chat_dock_ = nullptr;
    Doc *chat_doc_ = nullptr;   // the design the running message is about
    Doc *chat_assembly_ = nullptr;   // the assembly it last saw, so that it finds the other parts after one was opened
    void close_measure();
    void measure_show_marks();
    // The box: on after the Box button until something is picked in the view. It is around the parts chosen in the tree
    // (one row, or several with Ctrl; nothing or the top row: every body shown).
    bool measure_box_on_ = false;
    void measure_box_update();
    // Mass properties in the Measure panel (its first analysis): the bodies chosen in the tree, all when none.
    void measure_inertia_update();
    void measure_assign_material();   // the panel's material to those bodies (a part only)
    void open_inertia_analysis();
    // One piece of the design as a row of the tree can stand for it: the body of the document and the occurrence that
    // places it, and where it comes from (the names of the occurrences down to it, the file and body it is read from).
    struct Piece {
        QString uid, path, path_name;   // the document's body, its occurrence uids "O1/O2" and names "A:1/B:1"
        QStringList chain;              // occurrence names from the top, those inside linked files too
        QString file, name;             // the part's file and the body's name there
    };
    std::vector<Piece> pieces_of(NgDocument &document, int depth = 0);
    // The pieces the chosen tree rows stand for (the rows' names in `names`); empty: everything.
    std::vector<Piece> tree_pieces(Doc &doc, QStringList &names, bool *nothing = nullptr);
    // The axis systems of the active document Measure offers (names and frames), read again when the panel opens.
    std::vector<std::pair<QString, gp_Ax3>> measure_frames_;
    void measure_refresh_frames();
    void measure_analyse();   // the panel's analysis (draft, curvature) over the model, its figures among the results
    std::optional<gp_Ax3> measure_frame() const;
    std::vector<NgViewer::MeasureMark> measure_box_;   // the box's edges while it is shown
    modeleta::Envelope measure_envelope_;              // the envelope they draw
    void export_envelope();
    // Measuring to a plane through picked vertices (NgShellMeasurePlane.cpp).
    std::vector<gp_Pnt> plane_points_;                 // being collected, Ctrl held
    std::vector<modeleta::FittedPlane> planes_;        // made: one or two
    NgViewer *plane_viewer_ = nullptr;                 // whose they are
    QTimer *plane_timer_ = nullptr;                    // watches Ctrl let go
    bool plane_free_ = true;                           // the one being collected takes its own direction
    void measure_plane_point(const gp_Pnt &point);
    bool planned_plane(const gp_Vec &towards, modeleta::FittedPlane &plane) const;
    void finish_plane();
    void drop_planes();
    bool measure_plane_results(const std::vector<TopoDS_Shape> &picked);
    void measure_show_planes();
    QShortcut *measure_escape_ = nullptr;              // Esc while the Measure panel is open
    void escape_measure();
    NgInertiaDialog *inertia_dialog_ = nullptr;
    QToolBar *tools_bar_ = nullptr;        // the classic Tools toolbar (Update ...), under the Part Design window
    QAction *update_action_ = nullptr;     // Update: live while a copy pasted With Link is out of date
    QToolBar *geo_bar_ = nullptr;          // the Wireframe and Surface toolbar (points, planes ...)
    QToolBar *common_bar_ = nullptr;       // Transformations: the commands solids and surfaces share
    void build_geo_bar();
    // Geometrical Sets: folders of construction elements, kept in the file as a note of a user parameter.
    QJsonObject geo_sets(Doc &doc) const;
    void edit_parameters(Doc &doc);   // the user parameters as a table
    void write_geo_sets(Doc &doc, const QJsonObject &sets);
    void insert_geo_set();
    void follow_section_projections(Doc &doc);   // a section the source split into more pieces is projected again
    void ensure_geo_set(Doc &doc);   // the first wireframe element makes a Geometrical Set when there is none
    void add_to_active_set(Doc &doc);
    void leave_geometrical_set(Doc &doc);   // a solid feature makes its body the work object: no set is active then
    void harmonize_work_object(Doc &doc);   // a file with a set active and a body the later work object: the later one counts
    // What is written after a feature is made (its set, its place in the timeline) joins that step: one action, one undo.
    static int undo_depth_of(Doc &doc);
    void into_last_step(Doc &doc, const std::function<void()> &action);
    // A construction element that depends on no body (an offset of an origin plane, a point by coordinates) moves up the timeline
    // as far as what it refers to allows, so that any feature may use it, whatever the order it was made in.
    void hoist_construction(Doc &doc, const QString &uid, bool with_last_step = true);   // false: a step of its own
    void point_dialog(const QString &edit_uid = QString());   // a uid: that point is edited
    void plane_dialog(const QString &edit_uid = QString(), int initial_type = 0);   // a uid: that plane is edited
    QAction *bar_sketch_ = nullptr;
    QAction *bar_body_ = nullptr;
    QAction *bar_split_ = nullptr;
    QAction *bar_check_ = nullptr;
    QAction *bar_heal_ = nullptr;
    QAction *bar_join_ = nullptr;
    QAction *bar_trim_ = nullptr;
    QAction *bar_pad_ = nullptr;
    QAction *bar_hole_ = nullptr;
    QAction *bar_pocket_ = nullptr;
    QAction *bar_fillet_ = nullptr;
    QAction *bar_chamfer_ = nullptr;
    QAction *bar_mirror_ = nullptr;
    QAction *bar_pattern_ = nullptr;
    QAction *bar_draft_ = nullptr;
    QAction *bar_shell_ = nullptr;
    QAction *bar_thickness_ = nullptr;
    QAction *bar_move_face_ = nullptr;
    QAction *bar_remove_face_ = nullptr;
    QAction *bar_boolean_ = nullptr;
    QToolBar *assembly_bar_ = nullptr;   // the Constraints toolbar of an assembly window
    QAction *bar_shaft_ = nullptr;
    QAction *bar_groove_ = nullptr;
    QAction *bar_rib_ = nullptr;
    QAction *bar_slot_ = nullptr;
    QShortcut *rename_key_ = nullptr;     // F2
    QShortcut *sketch_delete_ = nullptr;  // Delete while a sketch is open
    QShortcut *sketch_escape_ = nullptr;  // Esc while a sketch is open (the keys may reach the tree layer, not the view)
    // Project 3D elements / Intersect 3D elements (dialog: the elements are picked in the view) and Project
    // silhouette (a click on a body): the sketcher's reference geometry from the bodies. 0, 1 and 2.
    void begin_projection(int mode);
    QAction *sketch_snap_action_ = nullptr;           // the Sketcher bar's Snap to grid switch
    QAction *sketch_construction_action_ = nullptr;   // the Sketcher bar's Construction switch
    QHash<int, QAction *> sketch_tool_actions_;   // the Sketcher's tools by NgSketcher::Tool (Esc gives Select back)
    QList<QAction *> sketch_constraint_actions_;   // the Constraints menu, its Shift+letter keys live while a sketch is open
    QToolBar *sketcher_bar_ = nullptr;    // the one Sketcher toolbar, shown while a sketch is open
    QLabel *hint_ = nullptr;              // the status bar's message line
    QLineEdit *command_line_ = nullptr;   // the status bar's command line

    QMenu *window_menu_ = nullptr;        // Window menu, its list rebuilt on open
    QList<QAction *> window_list_actions_;
    QMenu *view_menu_ = nullptr;          // View menu, the workbench's neighbour
    // The classic bar over an open document: File, Edit, View, Insert,
    // Tools, Analyze, Window, Help. Insert and Tools carry the work of
    // the focused window's workbench; Analyze belongs to Assembly
    // Design and shows only there.
    QMenu *insert_menu_ = nullptr;
    QMenu *tools_menu_ = nullptr;
    QMenu *app_tools_menu_ = nullptr;   // the menu bar's Tools
    QMenu *help_menu_ = nullptr;
    void add_help_menu();
    QMenu *analyze_menu_ = nullptr;
    QList<QAction *> assembly_edit_actions_;  // Edit's Move / Components,
                                              // assembly-only entries
    QAction *undo_action_ = nullptr;      // Edit > Undo, its label from the kernel
    QAction *redo_action_ = nullptr;
    QAction *copy_action_ = nullptr;      // Edit > Copy / Paste: live while a sketch is open
    QAction *paste_action_ = nullptr;
    QAction *paste_special_action_ = nullptr;
    std::map<QString, std::pair<qint64, std::shared_ptr<NgDocument>>> read_cache_;   // parts read for their wireframe: file -> (modified, document)
    QString body_clip_file_;                  // the file of the part the clipboard came from
    QStringList body_clip_names_;             // the names of the bodies of the part it came from (to find its placement)
    QString body_clip_path_;                  // a part copied out of an assembly: its file,
    QString body_clip_component_;             // its component in the product,
    Doc *body_clip_product_ = nullptr;        // and the product (its window), for the placement
    QString body_clip_kind_ = QStringLiteral("body");   // what the clipboard holds: "body", "element" or "set"
    NgBodySnapshot body_clip_;            // the body Copy took in the tree (the clipboard of the parts)
    const void *body_clip_source_ = nullptr;   // the document it came from (compared, never used)
    QAction *geometry_action_ = nullptr;  // View > Geometry, the focused view
    QAction *compass_action_ = nullptr;   // View > Compass, the focused view
    QAction *specs_action_ = nullptr;     // View > Specifications (F3), the tree
    QList<QAction *> tree_expansion_actions_;  // View > Tree Expansion: they follow the focused tree
    std::vector<QAction *> tool_actions_; // the View menu's left button tools
    std::vector<QAction *> recent_actions_;  // the File menu's numbered files

    QStringList recent_;                  // the files the settings remember
    int part_counter_ = 0;                // Part1, Part2... of File > New
    int product_counter_ = 0;
    int hidden_kinds_ = 0;                // View > Show / Hide (NgViewer::HiddenKind), for every window
    std::vector<Doc *> docs_;             // the open documents, one per view
};

} // namespace cadcat
