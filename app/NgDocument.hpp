#pragma once

// SPDX-License-Identifier: MIT
//
// The document: CADCAT's one and only door to the model kernel.
//
// Every kernel call of the GUI goes through this class (docs/
// kernel-contract.md): new and open through the generated bridge's
// document factories, everything else through the JSON command and
// query strings documented in the kernel's commands.md. Replacing the
// kernel means editing this file and its .cpp, never the shell, the
// workbenches or the dialogs.

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QFileInfo>
#include <QString>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace mitcad::geometry {
class Shape;
}

namespace cadcat {

// File name extensions (Modeleta, 2026-12-13): a new part is saved as .mlpart, a new assembly as .mlasm. CADCAT's
// .mitpart / .mitproduct and the kernel's plain .mitcad still open, and a file keeps its name when it is saved again
// (an assembly's links name its parts' files); Save As offers the new extension.
inline QString part_suffix() { return QStringLiteral("mlpart"); }
inline QString assembly_suffix() { return QStringLiteral("mlasm"); }
inline QString design_suffix(bool assembly) { return assembly ? assembly_suffix() : part_suffix(); }
inline bool is_assembly_file(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("mlasm") || suffix == QLatin1String("mitproduct");
}
// A drawing kept in a file of its own, which names the part or assembly it shows.
inline bool is_drawing_file(const QString &path) {
    return QFileInfo(path).suffix().compare(QLatin1String("mldrw"), Qt::CaseInsensitive) == 0;
}
inline bool is_design_file(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("mlpart") || suffix == QLatin1String("mitpart") || suffix == QLatin1String("mitcad") || is_assembly_file(path) || is_drawing_file(path);
}
// A design of another CAD system that the kernel replays with its history (File > Import): Fusion 360 (.f3d, .f3z),
// Inventor (.ipt, .iam), FreeCAD (.FCStd), SolidCraft (.solidcraft, .solvecraft, and .sc, which other programs use too: the
// kernel refuses one that is not SolidCraft's).
inline bool is_cad_import_file(const QString &path) {
    static const QStringList suffixes{QStringLiteral("f3d"), QStringLiteral("f3z"), QStringLiteral("ipt"), QStringLiteral("iam"),
                                      QStringLiteral("fcstd"), QStringLiteral("solidcraft"), QStringLiteral("solvecraft"), QStringLiteral("sc")};
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}
// A file name with the extension Modeleta saves its kind under: an old .mitpart / .mitproduct gets the new one.
inline QString with_new_suffix(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("mitpart") || suffix == QLatin1String("mitproduct")) {
        return path.left(path.size() - suffix.size()) + design_suffix(suffix == QLatin1String("mitproduct"));
    }
    return path;
}

// A plane, axis, point or line of the part: the features that are no part of a solid.
// The features that are a curve and no datum: drawn and measured from the kernel's `feature_curves`.
inline bool is_feature_curve(const QString &type) {
    return type == QLatin1String("spline") || type == QLatin1String("corner") || type == QLatin1String("connect_curve") || type == QLatin1String("curve_move") || type == QLatin1String("polyline")
           || type == QLatin1String("circle") || type == QLatin1String("helix_curve") || type == QLatin1String("spiral_curve")
           || type == QLatin1String("curve_copy")
           || type == QLatin1String("split_curve") || type == QLatin1String("trim_curve")
           || type == QLatin1String("join_curve")
           || type == QLatin1String("boundary")
           || type == QLatin1String("intersect") || type == QLatin1String("project_curve");
}

inline bool is_wire_element(const QString &type) {
    return type.startsWith(QLatin1String("construction_")) || type == QLatin1String("line") || is_feature_curve(type);
}

// A kernel error (a failed command, a bridge error) as a C++ exception;
// the bridge reports them as Rust errors, which arrive as this type.
struct KernelError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// A body as the view shows it: the kernel's own shape (the viewer
// exception, docs/kernel-contract.md) placed by the instances query's
// transform, a row-major 4x4 (the identity when the kernel gives none).
struct NgBody {
    std::string uid;
    std::string name;
    std::shared_ptr<mitcad::geometry::Shape> shape;
    std::array<double, 16> transform;
    // Which placement of an assembly this is (a part may stand in it many times): the names from the root
    // ("PODSESTAVA:1/Valec:1") and the occurrence uids ("O3/O4"). Empty where nothing places the body.
    std::string occurrence;
    std::string path;
    bool transparent = false;   // Properties > Graphic > Transparency
    double transparency = 0.6;  // how much: 0 to 1
    // The colours the file came with (a STEP's), sRGB 0 to 1: of the body, and of faces by their names.
    std::optional<std::array<double, 3>> color;
    std::map<std::string, std::array<double, 3>> face_colors;
};

// A part as a product knows it: by its component, by the placement's uid, and - for a part inside a sub-product that was linked
// from a file, where the product keeps only merged bodies - by the names of the part's bodies. Any of them finds the part's
// placement.
struct NgPartRef {
    std::string component;
    std::string occurrence;
    std::vector<std::string> body_names;
};

class NgDocument {
public:
    // A new empty part: the design document (Root and an empty
    // component) of mitcad::new_design_document.
    static std::unique_ptr<NgDocument> new_part();

    // A new empty product: the plain document of mitcad::new_document.
    static std::unique_ptr<NgDocument> new_product();

    // Opens a design file (.mlpart, .mlasm; CADCAT's .mitpart, .mitproduct; .mitcad).
    static std::unique_ptr<NgDocument> open(const std::string &path);

    // A design made from a neutral file (STEP, IGES, BREP ...): an assembly (several components)
    // becomes a product, a single part a part. The kernel's import_file does the reading;
    // `structure: components` keeps a STEP assembly's structure.
    static std::unique_ptr<NgDocument> import_file(const std::string &path);

    // A design of another CAD system (is_cad_import_file) built again with its history: an assembly (.iam) becomes a
    // product, the rest a part. `report` (when given) gets what the kernel says of it: `items`, `counts` (how many
    // features came in parametric, partial, unmapped, failed) and `notices` (level, message). Throws KernelError.
    static std::unique_ptr<NgDocument> import_cad(const std::string &path, QJsonObject *report = nullptr);

    ~NgDocument();

    NgDocument(const NgDocument &) = delete;
    NgDocument &operator=(const NgDocument &) = delete;

    // Runs a JSON command (or an array of them) and returns its JSON
    // result. Throws KernelError when the kernel refuses the command.
    std::string command(const std::string &json);

    // Set by the application: told after every command, done or refused, so that what shows the design's history
    // (Undo, Redo) follows whichever dialog or tool sent it.
    static std::function<void()> after_command;
    // Told every command before it runs.
    static std::function<void(const std::string &)> before_command;

    // Set by the application: told of every command sent to the kernel and what it refused, and of files read and written.
    static std::function<void(const QString &)> trace;

    // Classic CAD names a feature once, when it is made. Set by the application: the names to give now (uid -> name) to the
    // features the kernel still calls by its own names. A command that makes or changes features gives them in the same
    // undo step.
    static std::function<QHash<QString, QString>(const NgDocument &)> names_to_give;

private:
    std::string named_command(const std::string &json);   // a command with the names it gives
    std::string run_command(const std::string &json);   // a command, without the naming
    std::string send_command(const std::string &json);
    // An edit may name an element made after the feature it edits (a tangent line drawn after the spline). The timeline then
    // makes room: the element, and what it is built on, moves before the feature when nothing stands against it - wireframe
    // and sketches only, solids keep their places. One undo step with the edit. An element built on the feature itself is
    // refused in words (a KernelError).
    std::string edit_with_room(const std::string &json, const QString &uid, const QJsonObject &def);

public:

    // Answers a JSON query.
    std::string query(const std::string &json) const;
    // Of a round edge (a circle or an arc between a plane and a cylinder, a cone or a sphere): what a path along it keeps so
    // that it survives the edge, {"start", "sweep", "flip"} (the kernel's `round` of a path of edges); empty for any other edge.
    QJsonObject round_hint(const QString &body, const QString &edge) const;
    // A reference to a body's edge as the kernel takes it ({"body", "edge"}) with what it keeps of the edge for when the edge is
    // gone: a straight edge's end vertices (`ends`, from the view's pick) or a round edge's hint.
    QJsonObject edge_reference(const QString &body, const QString &edge, const QStringList &ends) const;
    // What a command would do, without doing it (the kernel's preview): its report, e.g. where a pattern's elements go.
    std::string preview(const std::string &json);

    // The bodies the 3D view shows: the instances query's visible
    // bodies, each once, with the kernel's shape for it (the bridge's
    // body_shape). NgViewer is the only caller (the viewer exception,
    // docs/kernel-contract.md).
    // `hidden_only`: the hidden space instead of the visible one (Swap visible space).
    std::vector<NgBody> shown_bodies(bool hidden_only = false) const;

    // What stands around a part that is edited in the context of this product: every visible body of the product that is
    // not the component's own, placed as the product places it but seen from the component's own frame (the part's
    // window draws its own bodies at the origin, so the sketcher and the picks keep their coordinates). Read-only copies;
    // the shapes are the kernel's, one entry for each placement.
    std::vector<NgBody> bodies_around(const NgPartRef &edited) const;

    // The same, when the product cannot tell the part's bodies by component (a part inside a sub-assembly linked from a file has
    // merged bodies): `skip[i]` says that the i-th visible instance belongs to the part; `frame` is where the part stands.
    std::vector<NgBody> bodies_around_flags(const std::vector<bool> &skip, const std::array<double, 16> &frame) const;

    // Where a component stands in this product (the first of its placements): a row-major 4x4, the identity when it has none.
    std::array<double, 16> placement_of(const NgPartRef &part) const;
    // `source` seen from the frame of `edited`: inverse(placement(edited)) * placement(source). A copy of the source that
    // goes into the edited part is moved by it, so that it lies where the product has it - the assembly's placement wins
    // over the part's own coordinates (the classic way).
    std::array<double, 16> placement_between(const NgPartRef &edited, const NgPartRef &source) const;

    // Saves the design to `path` ("auto" version: a single-file design;
    // the kernel picks the kind from the extension). Returns the text
    // the kernel wrote (its save report).
    std::string save_as(const std::string &path);

    // A drawing in a file of its own (*.mldrw): the model it was opened on, "" for any other document. Saving such a
    // document writes the drawings only; the model's file is left as it is.
    // A drawing without a model has an empty model_path(): drawing_file() tells the two apart.
    const std::string &model_path() const { return model_; }
    // A drawing file without a model takes one: its drawings stay, the file is written with the link.
    bool attach_model(const QString &model, QString *error);
    // A drawing file reads its model when it opens. Whether the model's files were written since, and reading them again
    // (the drawings stay as they are now; the undo history starts anew).
    bool model_stale() const;
    bool reload_model(QString *error);
    bool drawing_file() const { return is_drawing_file(QString::fromStdString(file_)); }
    bool model_changed() const;
    // The drawings of this document as a JSON array, and drawings of such a text added to this document's own.
    std::string drawings_json() const;
    int merge_drawings(const std::string &json);
    // Writes a drawing file: `drawings` (a JSON array) of the model at `model`; false with `error` set when it cannot.
    static bool write_drawing_file(const QString &path, const QString &model, const std::string &drawings, QString *error);
    // What a drawing file holds; false with `error` set when it is none. `model` comes back absolute.
    static bool read_drawing_file(const QString &path, QString *model, std::string *drawings, QString *error);

    // The file the document was last read from or saved to, "" before.
    // Gives the bodies of an imported STEP product the names the file gives its solids (NgStepNames.hpp).
    void apply_step_names(const QString &path);
    const std::string &path() const { return file_; }

    // The workbench this document belongs to - its identity in the
    // shell's registry (NgWorkbench): a new part is `part.solid`, a
    // new product `product.assembly`; an opened file takes it from its
    // extension until the kernel carries document metadata, when the
    // id will come from the file's header instead. Only this class
    // reads it, so the change touches the kernel's door alone (the
    // kernel-swap contract, docs/kernel-contract.md).
    // For a product the answer follows the active component: the root or a sub-assembly keeps
    // Assembly Design, a part (no placements below it) takes Part Design - as in classic CAD, where a
    // double-click on a part opens its workbench in the same window.
    QString workbench_id() const;

    // Changed since it was last saved or opened (the kernel's `modified`).
    bool modified() const;

    // A product document, whatever workbench its active component calls for: its tree stays the
    // product's tree (the active part's own tree opens under its component row).
    // The base of an assembly is its first component: it is fixed, the others are placed against it. These fix the first
    // one when nothing on that level is fixed yet; `nested`: in each sub-assembly too. Returns the name fixed, or "".
    QString fix_base(bool nested = false);
    QStringList top_occurrences(QString *fixed = nullptr) const;   // the uids at the top, and the first fixed one

    bool is_product() const { return workbench_ == QStringLiteral("product.assembly"); }

private:
    struct Impl;
    explicit NgDocument(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;
    std::string file_;
    std::string model_;
    QHash<QString, QDateTime> model_stamps_;   // the model's file and its parts' files, as read
    bool dirty_ = false;                       // unsaved changes a reload would have forgotten
    void stamp_model();
    QString workbench_;
};

} // namespace cadcat
