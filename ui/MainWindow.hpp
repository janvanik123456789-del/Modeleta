// SPDX-License-Identifier: MIT
#pragma once

// The window of Modeleta's new GUI (docs/PROHLIZEC.md): no workbenches; the 3D view fills it, the tree stands over
// the view in the classic look, the icons stand on bars as the chosen layout puts them (Layout.hpp). Step 1: open a
// file, see its tree, turn and zoom, the standard views.

#include "Measure.hpp"
#include "NgDocument.hpp"

#include <TopoDS_Shape.hxx>

#include <QHash>
#include <QModelIndexList>
#include <QMainWindow>

#include <memory>
#include <vector>

class QAction;
class QDockWidget;
class QLabel;
class QStandardItemModel;
class QToolBar;

namespace cadcat {
class NgTreeOverlay;
}

namespace modeleta {

struct Layout;

class MeasurePanel;
class SectionPanel;
class View3d;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    // Opens a Modeleta design (.mlpart, .mlasm, the old .mitpart, .mitproduct, .mitcad) or reads a STEP, IGES or BREP
    // file; false (and a message) when it cannot.
    bool open_path(const QString &path);
    // For checks: measuring on, real clicks on the middles of the bodies listed ("0,3").
    void probe_measure(const QString &bodies);
    // For checks: a real click on the middle of body `pick`, then Hide/Show on body `hide` (-1: none).
    void probe_tree(int pick, int hide);
    // For checks: the section on that plane ("XY", "YZ", "ZX"), and the whole model see-through when asked.
    void probe_section(const QString &plane, bool transparent);

private:
    void make_actions();
    void lay_out_bars(const QString &layout_id);
    void build_ribbon(const Layout &layout);
    void open_dialog();
    void show_document();
    void pick_body(int body);   // from the view: the tree selects its row
    void set_measuring(bool on);
    void set_sectioning(bool on);
    // Transparency: the bodies of the rows picked see-through or back; nothing picked: the whole model.
    void toggle_transparency();
    // The bodies and the tree read again from the document (after Hide/Show); the camera stays.
    void reload(bool fit);
    void rebuild_tree();
    // The bodies shown that a tree row stands for: a body's own, a feature's, all of a placement's.
    std::vector<int> bodies_of_row(const QModelIndex &row) const;
    std::vector<int> bodies_of_rows(const QModelIndexList &rows) const;
    // Hide/Show: the rows given (else the selected ones) the other way round; hidden ones shown, shown ones hidden.
    void hide_show(QModelIndexList rows = {});
    void set_rows_visible(const QModelIndexList &rows, bool visible);
    void show_all();
    void hide_others(const QModelIndex &row);
    void set_hidden_space(bool on);
    void tree_menu(const QModelIndex &row, const QPoint &at);

    std::unique_ptr<cadcat::NgDocument> document_;
    QString path_;
    std::vector<cadcat::NgBody> bodies_;
    View3d *view_ = nullptr;
    cadcat::NgTreeOverlay *tree_ = nullptr;
    QStandardItemModel *tree_model_ = nullptr;
    QLabel *status_ = nullptr;
    QDockWidget *measure_dock_ = nullptr;
    MeasurePanel *measure_ = nullptr;
    QDockWidget *section_dock_ = nullptr;
    SectionPanel *section_ = nullptr;
    std::vector<MeasureRow> measured_;
    std::vector<TopoDS_Shape> picked_;   // what the measuring has picked now
    int chosen_row_ = -1;
    struct Pin {
        gp_Pnt from;
        gp_Pnt to;
        QString text;    // "Minimum distance 52,202 mm"
        QString value;
    };
    std::vector<Pin> pins_;
    void remeasure();
    void show_pins();
    bool hidden_space_ = false;   // Swap visible space: the hidden bodies are shown instead
    QAction *hidden_space_action_ = nullptr;
    QHash<QString, QAction *> actions_;   // by the command's id, as the layouts name them
    std::vector<QToolBar *> bars_;
};

} // namespace modeleta
