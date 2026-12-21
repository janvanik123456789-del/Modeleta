// SPDX-License-Identifier: MIT
#include "View3d.hpp"

#include "NgGraphicsSettings.hpp"

#include <mitcad/geometry/shape.hpp>

#include <AIS_ColoredDrawer.hxx>
#include <AIS_ColoredShape.hxx>
#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <AIS_TextLabel.hxx>
#include <Graphic3d_ClipPlane.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <SelectMgr_ViewerSelector.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <TopoDS.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRep_Builder.hxx>
#include <Graphic3d_ZLayerId.hxx>
#include <Prs3d_PointAspect.hxx>
#include <StdSelect_BRepOwner.hxx>
#include <TopoDS_Compound.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_Camera.hxx>
#include <Graphic3d_RenderingParams.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Quantity_Color.hxx>
#include <TopExp_Explorer.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <WNT_Window.hxx>
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>

#include <QKeyEvent>
#include <QMouseEvent>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <optional>

namespace modeleta {

namespace {

// The palette of Modeleta (resources/brand): bodies without a colour of their own in a quiet grey-violet, the
// picked one in the logo's lime.
const Quantity_Color kBody(0.74, 0.73, 0.80, Quantity_TOC_sRGB);
const Quantity_Color kEdges(0.16, 0.14, 0.24, Quantity_TOC_sRGB);
// What is picked and what lies under the pointer: CADCAT's colours, as its settings keep them (orange and cyan by
// default, Tools > Options > Graphics of the inherited GUI).
Quantity_Color picked_color() {
    const QColor c = cadcat::NgGraphicsSettings::load().selected;
    return Quantity_Color(c.redF(), c.greenF(), c.blueF(), Quantity_TOC_sRGB);
}
Quantity_Color hovered_color() {
    const QColor c = cadcat::NgGraphicsSettings::load().preselected;
    return Quantity_Color(c.redF(), c.greenF(), c.blueF(), Quantity_TOC_sRGB);
}
const Quantity_Color kBackground(0.965, 0.965, 0.975, Quantity_TOC_sRGB);
const Quantity_Color kResult(0.427, 0.157, 0.851, Quantity_TOC_sRGB);    // #6D28D9: a measured line and its value

// A left press that moves more than this (pixels) is no click.
constexpr int kClickSlack = 4;

std::optional<gp_Trsf> placement(const cadcat::NgBody &body) {
    static constexpr double kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; i < 16; ++i) {
        if (std::abs(body.transform[i] - kIdentity[i]) > 1e-12) {
            gp_Trsf trsf;
            trsf.SetValues(body.transform[0], body.transform[1], body.transform[2], body.transform[3],
                           body.transform[4], body.transform[5], body.transform[6], body.transform[7],
                           body.transform[8], body.transform[9], body.transform[10], body.transform[11]);
            return trsf;
        }
    }
    return std::nullopt;
}

Quantity_Color file_color(const std::array<double, 3> &rgb) {
    return Quantity_Color(rgb[0], rgb[1], rgb[2], Quantity_TOC_sRGB);
}

} // namespace

struct View3d::Occt {
    Handle(Aspect_DisplayConnection) connection;
    Handle(OpenGl_GraphicDriver) driver;
    Handle(V3d_Viewer) viewer;
    Handle(AIS_InteractiveContext) context;
    Handle(V3d_View) view;
    std::vector<Handle(AIS_ColoredShape)> shapes;   // one per body shown, in the order of bodies_
    // What measuring has picked, in order: a face, an edge, a vertex or a body (its owner), or a point snapped to.
    struct Pick {
        Handle(SelectMgr_EntityOwner) owner;
        std::optional<gp_Pnt> point;
        Handle(AIS_InteractiveObject) mark;   // a snapped point's ball
    };
    std::vector<Pick> picks;
    Handle(AIS_InteractiveObject) snap_mark;           // the point a click would snap to
    Handle(Graphic3d_ClipPlane) clip;                  // the section's plane, on every body
    Handle(AIS_Shape) section_lines;                   // the curves the section cuts out
    std::vector<Handle(AIS_InteractiveObject)> pinned;  // the pinned results' lines and values
    std::vector<Handle(AIS_Shape)> body_marks;          // the see-through copies over the picked bodies
    std::vector<int> selected;                          // the bodies picked, by index
    Handle(AIS_Shape) result_line;
    Handle(AIS_TextLabel) result_label;
    // The orbit: the point it turns about and the camera as it was when the drag began.
    gp_Pnt pivot;
    gp_Pnt center;
    gp_Dir up;
    gp_Dir direction;
};

View3d::View3d(QWidget *parent) : QWidget(parent), occt_(std::make_unique<Occt>()) {
    // OCCT draws this window with its own OpenGL context: Qt keeps its backing store and painter away from it.
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_NativeWindow);
    setAutoFillBackground(false);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(200, 150);
    chords_.set_scheme(cadcat::NgMouseScheme::load());
}

View3d::~View3d() = default;

QPaintEngine *View3d::paintEngine() const {
    return nullptr;
}

QPoint View3d::device(const QPoint &logical) const {
    const double k = devicePixelRatioF();
    return QPoint(int(std::lround(logical.x() * k)), int(std::lround(logical.y() * k)));
}

QPoint View3d::to_widget(const gp_Pnt &point) const {
    int x = 0, y = 0;
    occt_->view->Convert(point.X(), point.Y(), point.Z(), x, y);
    const double k = devicePixelRatioF();
    return QPoint(int(std::lround(x / k)), int(std::lround(y / k)));
}

gp_Pnt View3d::centre_of_body(int body) const {
    if (body < 0 || body >= int(occt_->shapes.size())) {
        return gp_Pnt();
    }
    Bnd_Box box;
    BRepBndLib::Add(occt_->shapes[body]->Shape(), box);
    gp_Pnt middle((box.CornerMin().XYZ() + box.CornerMax().XYZ()) / 2.0);
    return middle.Transformed(occt_->shapes[body]->LocalTransformation());
}

void View3d::set_mouse_scheme(const cadcat::NgMouseScheme &scheme) {
    chords_.set_scheme(scheme);
}

void View3d::init_occt() {
    occt_->connection = new Aspect_DisplayConnection;
    occt_->driver = new OpenGl_GraphicDriver(occt_->connection);
    occt_->viewer = new V3d_Viewer(occt_->driver);
    occt_->viewer->SetDefaultLights();
    occt_->viewer->SetLightOn();
    occt_->context = new AIS_InteractiveContext(occt_->viewer);
    occt_->view = occt_->viewer->CreateView();
    const Handle(WNT_Window) window = new WNT_Window(reinterpret_cast<Aspect_Handle>(winId()));
    occt_->view->SetWindow(window);
    if (!window->IsMapped()) {
        window->Map();
    }
    occt_->view->SetBackgroundColor(kBackground);
    occt_->view->ChangeRenderingParams().IsAntialiasingEnabled = true;
    occt_->view->ChangeRenderingParams().NbMsaaSamples = 4;
    occt_->view->TriedronDisplay(Aspect_TOTP_LEFT_LOWER, Quantity_NOC_GRAY40, 0.08, V3d_ZBUFFER);
    occt_->view->SetProj(V3d_XposYnegZpos);

    occt_->context->SetDisplayMode(AIS_Shaded, false);
    occt_->context->HighlightStyle(Prs3d_TypeOfHighlight_Selected)->SetColor(picked_color());
    occt_->context->HighlightStyle(Prs3d_TypeOfHighlight_LocalSelected)->SetColor(picked_color());
    occt_->context->HighlightStyle(Prs3d_TypeOfHighlight_Dynamic)->SetColor(hovered_color());
    occt_->context->HighlightStyle(Prs3d_TypeOfHighlight_LocalDynamic)->SetColor(hovered_color());
    // A picked or pointed face of a body shows filled, not only its edges.
    occt_->context->HighlightStyle(Prs3d_TypeOfHighlight_LocalSelected)->SetDisplayMode(AIS_Shaded);
    occt_->context->HighlightStyle(Prs3d_TypeOfHighlight_LocalDynamic)->SetDisplayMode(AIS_Shaded);
}

void View3d::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (initialized_) {
        return;
    }
    initialized_ = true;
    init_occt();
    display();
    // The first size may not be the last one: measured again when idle.
    QTimer::singleShot(0, this, [this] {
        occt_->view->MustBeResized();
        fit_all();
    });
}

void View3d::paintEvent(QPaintEvent *) {
    if (initialized_) {
        occt_->view->Redraw();
    }
}

void View3d::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (initialized_) {
        occt_->view->MustBeResized();
        update();
    }
}

void View3d::show_bodies(const std::vector<cadcat::NgBody> &bodies, bool fit) {
    bodies_ = bodies;
    if (initialized_) {
        display();
        if (fit) {
            fit_all();
        } else {
            occt_->view->Redraw();
        }
    }
}

void View3d::display() {
    for (const auto &pick : occt_->picks) {
        if (!pick.mark.IsNull()) {
            occt_->context->Remove(pick.mark, false);
        }
    }
    occt_->picks.clear();
    for (const Handle(AIS_Shape) &mark : occt_->body_marks) {
        occt_->context->Remove(mark, false);
    }
    occt_->body_marks.clear();
    occt_->selected.clear();
    for (const Handle(AIS_ColoredShape) &shape : occt_->shapes) {
        occt_->context->Remove(shape, false);
    }
    occt_->shapes.clear();
    for (const cadcat::NgBody &body : bodies_) {
        const TopoDS_Shape geometry = body.shape ? body.shape->occt() : TopoDS_Shape();
        Handle(AIS_ColoredShape) shape = new AIS_ColoredShape(geometry);
        if (const std::optional<gp_Trsf> trsf = placement(body)) {
            shape->SetLocalTransformation(*trsf);
        }
        // The colour the file came with (a STEP's), else Modeleta's own; then the faces that have one of their own.
        shape->SetColor(body.color ? file_color(*body.color) : kBody);
        if (!body.face_colors.empty() && body.shape) {
            for (TopExp_Explorer faces(geometry, TopAbs_FACE); faces.More(); faces.Next()) {
                for (const std::string &name : body.shape->names_of_face(faces.Current())) {
                    if (const auto own = body.face_colors.find(name); own != body.face_colors.end()) {
                        shape->SetCustomColor(faces.Current(), file_color(own->second));
                        // A face with its own look keeps the dark edges too (its drawer does not take the body's).
                        const Handle(AIS_ColoredDrawer) &look = shape->CustomAspects(faces.Current());
                        look->SetFaceBoundaryDraw(true);
                        look->SetFaceBoundaryAspect(new Prs3d_LineAspect(kEdges, Aspect_TOL_SOLID, 1.5));
                        break;
                    }
                }
            }
        }
        // The edges drawn on every body, dark and a little thick: the shapes read as solids, not as soap.
        shape->Attributes()->SetFaceBoundaryDraw(true);
        shape->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(kEdges, Aspect_TOL_SOLID, 1.5));
        if (body.transparent) {
            shape->SetTransparency(body.transparency);
        }
        occt_->context->Display(shape, AIS_Shaded, 0, false);
        occt_->shapes.push_back(shape);
    }
    transparent_.assign(occt_->shapes.size(), false);
    apply_section();
    activate_picking();
    occt_->context->UpdateCurrentViewer();
}

std::vector<TopoDS_Shape> View3d::world_shapes() const {
    std::vector<TopoDS_Shape> shapes;
    for (const Handle(AIS_ColoredShape) &shape : occt_->shapes) {
        TopoDS_Shape placed = shape->Shape();
        if (shape->HasTransformation()) {
            placed = placed.Moved(TopLoc_Location(shape->LocalTransformation()));
        }
        shapes.push_back(placed);
    }
    return shapes;
}

std::pair<double, double> View3d::reach(SectionPlane plane) const {
    return reach_along(world_shapes(), normal_of(plane));
}

void View3d::set_section(const std::optional<Section> &section) {
    section_ = section;
    if (initialized_) {
        apply_section();
        activate_picking();
        occt_->context->UpdateCurrentViewer();
    }
}

void View3d::apply_section() {
    for (const Handle(AIS_ColoredShape) &shape : occt_->shapes) {
        if (!occt_->clip.IsNull()) {
            shape->RemoveClipPlane(occt_->clip);
        }
    }
    for (const Handle(AIS_Shape) &mark : occt_->body_marks) {
        if (!occt_->clip.IsNull()) {
            mark->RemoveClipPlane(occt_->clip);
        }
    }
    if (!occt_->section_lines.IsNull()) {
        occt_->context->Remove(occt_->section_lines, false);
        occt_->section_lines.Nullify();
    }
    occt_->clip.Nullify();
    if (!section_) {
        return;
    }
    // The side kept is the one the isometric view looks into (the cut face toward the eye); flip keeps the other.
    gp_Pln plane = plane_of(*section_);
    occt_->clip = new Graphic3d_ClipPlane(plane);
    occt_->clip->SetCapping(true);
    occt_->clip->SetUseObjectMaterial(true);   // the cut face in the body's own colour
    if (section_->hatch) {
        occt_->clip->SetCappingHatch(Aspect_HS_DIAGONAL_45);
        occt_->clip->SetCappingHatchOn();
    } else {
        occt_->clip->SetCappingHatchOff();
    }
    for (const Handle(AIS_ColoredShape) &shape : occt_->shapes) {
        shape->AddClipPlane(occt_->clip);
    }
    for (const Handle(AIS_Shape) &mark : occt_->body_marks) {
        mark->AddClipPlane(occt_->clip);
    }
    // The curves of the cut: drawn over the cut faces and picked by the measuring like any edge.
    const TopoDS_Shape lines = section_edges(world_shapes(), plane);
    if (!lines.IsNull()) {
        occt_->section_lines = new AIS_Shape(lines);
        occt_->section_lines->SetColor(kResult);
        occt_->section_lines->SetWidth(2.0);
        occt_->context->Display(occt_->section_lines, AIS_WireFrame, -1, false);
        occt_->context->SetPolygonOffsets(occt_->section_lines, Aspect_POM_Line, -2.0, -2.0, false);
    }
}

void View3d::set_transparent(const std::vector<int> &bodies, bool on) {
    for (const int body : bodies) {
        if (body >= 0 && body < int(transparent_.size())) {
            transparent_[body] = on;
        }
    }
    apply_transparency();
}

void View3d::set_all_transparent(bool on) {
    std::fill(transparent_.begin(), transparent_.end(), on);
    apply_transparency();
}

bool View3d::any_transparent() const {
    return std::find(transparent_.begin(), transparent_.end(), true) != transparent_.end();
}

void View3d::apply_transparency() {
    if (!initialized_) {
        return;
    }
    for (int i = 0; i < int(occt_->shapes.size()) && i < int(transparent_.size()); ++i) {
        const double own = i < int(bodies_.size()) && bodies_[i].transparent ? bodies_[i].transparency : 0.0;
        occt_->context->SetTransparency(occt_->shapes[i], transparent_[i] ? 0.75 : own, false);
    }
    activate_picking();
    occt_->context->UpdateCurrentViewer();
}

void View3d::activate_picking() {
    // Measuring picks faces, edges and points (or bodies); else a click picks the body.
    for (int i = 0; i < int(occt_->shapes.size()); ++i) {
        const Handle(AIS_ColoredShape) &shape = occt_->shapes[i];
        occt_->context->Deactivate(shape);
        if (measuring_ && i < int(transparent_.size()) && transparent_[i]) {
            continue;   // a see-through body lets the click through to what is inside
        }
        if (!measuring_ || filter_ == PickFilter::Body) {
            occt_->context->Activate(shape, 0);
            continue;
        }
        if (filter_ == PickFilter::Auto || filter_ == PickFilter::Vertex) {
            occt_->context->Activate(shape, AIS_Shape::SelectionMode(TopAbs_VERTEX));
        }
        // (The Point filter looks at edges and faces too: a click takes the point on them.)
        if (filter_ == PickFilter::Auto || filter_ == PickFilter::Edge || filter_ == PickFilter::Vertex) {
            occt_->context->Activate(shape, AIS_Shape::SelectionMode(TopAbs_EDGE));
        }
        if (filter_ == PickFilter::Auto || filter_ == PickFilter::Face || filter_ == PickFilter::Vertex) {
            occt_->context->Activate(shape, AIS_Shape::SelectionMode(TopAbs_FACE));
        }
    }
    // The curves of a section are edges to measure, nothing else.
    if (!occt_->section_lines.IsNull()) {
        occt_->context->Deactivate(occt_->section_lines);
        if (measuring_ && filter_ != PickFilter::Body && filter_ != PickFilter::Face) {
            occt_->context->Activate(occt_->section_lines, AIS_Shape::SelectionMode(TopAbs_EDGE));
            occt_->context->Activate(occt_->section_lines, AIS_Shape::SelectionMode(TopAbs_VERTEX));
        }
    }
}

void View3d::set_measuring(bool on, PickFilter filter) {
    measuring_ = on;
    filter_ = filter;
    if (!initialized_) {
        return;
    }
    clear_picks();
    activate_picking();
    show_snap(std::nullopt);
    show_result_line(std::nullopt, std::nullopt, QString());
    if (!on) {
        set_pinned({});
    }
}

void View3d::clear_picks() {
    if (!initialized_) {
        return;
    }
    occt_->context->ClearSelected(false);
    for (const auto &pick : occt_->picks) {
        if (!pick.mark.IsNull()) {
            occt_->context->Remove(pick.mark, false);
        }
    }
    occt_->picks.clear();
    occt_->context->UpdateCurrentViewer();
    emit_picks();
}

void View3d::emit_picks() {
    // The picked shapes in the model's place: the body's placement moves the face, edge or point it holds; a snapped
    // point is a vertex of its own.
    std::vector<TopoDS_Shape> picked;
    for (const auto &pick : occt_->picks) {
        if (pick.point) {
            picked.push_back(BRepBuilderAPI_MakeVertex(*pick.point).Vertex());
            continue;
        }
        const Handle(StdSelect_BRepOwner) brep = Handle(StdSelect_BRepOwner)::DownCast(pick.owner);
        const Handle(AIS_InteractiveObject) object = Handle(AIS_InteractiveObject)::DownCast(pick.owner->Selectable());
        if (brep.IsNull() || !brep->HasShape() || object.IsNull()) {
            continue;
        }
        TopoDS_Shape shape = brep->Shape();
        if (object->HasTransformation()) {
            shape = shape.Moved(TopLoc_Location(object->LocalTransformation()));
        }
        picked.push_back(shape);
    }
    emit picks_changed(picked);
}

namespace {

// A ball over everything, for a point picked or one a click would take.
Handle(AIS_InteractiveObject) point_mark(const Handle(AIS_InteractiveContext) &context, const gp_Pnt &at, const Quantity_Color &color, double scale) {
    const Handle(AIS_Shape) mark = new AIS_Shape(BRepBuilderAPI_MakeVertex(at).Vertex());
    mark->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_RING1, color, scale));
    context->Display(mark, AIS_WireFrame, -1, false);
    context->Deactivate(mark);
    context->SetZLayer(mark, Graphic3d_ZLayerId_Topmost);
    return mark;
}

} // namespace

std::optional<gp_Pnt> View3d::snap_at(const QPoint &at) const {
    occt_->context->MoveTo(at.x(), at.y(), occt_->view, false);
    if (!occt_->context->HasDetected()) {
        return std::nullopt;
    }
    const Handle(StdSelect_BRepOwner) brep = Handle(StdSelect_BRepOwner)::DownCast(occt_->context->DetectedOwner());
    const Handle(AIS_InteractiveObject) object = occt_->context->DetectedInteractive();
    if (brep.IsNull() || !brep->HasShape()) {
        return std::nullopt;
    }
    TopoDS_Shape shape = brep->Shape();
    if (!object.IsNull() && object->HasTransformation()) {
        shape = shape.Moved(TopLoc_Location(object->LocalTransformation()));
    }
    // The points that stand out on what is under the pointer.
    std::vector<gp_Pnt> candidates;
    if (shape.ShapeType() == TopAbs_VERTEX) {
        candidates.push_back(BRep_Tool::Pnt(TopoDS::Vertex(shape)));
    } else if (shape.ShapeType() == TopAbs_EDGE) {
        // An edge clicked is the edge (its length is measured); its ends and middle are taken only by the Point filter.
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        if (filter_ == PickFilter::Vertex) {
            candidates.push_back(curve.Value(curve.FirstParameter()));
            candidates.push_back(curve.Value(curve.LastParameter()));
            candidates.push_back(curve.Value((curve.FirstParameter() + curve.LastParameter()) / 2));
        }
        if (curve.GetType() == GeomAbs_Circle) {
            candidates.push_back(curve.Circle().Location());
        }
    } else if (shape.ShapeType() == TopAbs_FACE) {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        if (surface.GetType() == GeomAbs_Sphere) {
            candidates.push_back(surface.Sphere().Location());
        }
        // The circles bounding the face: a hole's rim is where its centre is looked for.
        for (TopExp_Explorer edges(shape, TopAbs_EDGE); edges.More(); edges.Next()) {
            const BRepAdaptor_Curve curve(TopoDS::Edge(edges.Current()));
            if (curve.GetType() == GeomAbs_Circle) {
                candidates.push_back(curve.Circle().Location());
            }
        }
    }
    // The nearest of them on the screen, within reach of the pointer.
    const double reach = 12.0 * devicePixelRatioF();
    std::optional<gp_Pnt> best;
    double nearest = reach;
    for (const gp_Pnt &p : candidates) {
        int x = 0, y = 0;
        occt_->view->Convert(p.X(), p.Y(), p.Z(), x, y);
        const double d = std::hypot(double(x - at.x()), double(y - at.y()));
        if (d <= nearest) {
            nearest = d;
            best = p;
        }
    }
    // The Point filter takes any point: the one under the pointer when nothing stands out near it.
    if (!best && filter_ == PickFilter::Vertex && occt_->context->MainSelector()->NbPicked() > 0) {
        best = occt_->context->MainSelector()->PickedPoint(1);
    }
    return best;
}

void View3d::show_snap(const std::optional<gp_Pnt> &point) {
    if (!occt_->snap_mark.IsNull()) {
        occt_->context->Remove(occt_->snap_mark, false);
        occt_->snap_mark.Nullify();
    }
    if (point) {
        occt_->snap_mark = point_mark(occt_->context, *point, hovered_color(), 3.0);
    }
    occt_->context->UpdateCurrentViewer();
}

void View3d::pick_for_measure(const QPoint &at, bool snapping) {
    const std::optional<gp_Pnt> point = snapping ? snap_at(at) : std::nullopt;
    occt_->context->MoveTo(at.x(), at.y(), occt_->view, false);
    const Handle(SelectMgr_EntityOwner) owner = !point && occt_->context->HasDetected() ? occt_->context->DetectedOwner()
                                                                                          : Handle(SelectMgr_EntityOwner)();
    if (!point && (owner.IsNull() || filter_ == PickFilter::Vertex)) {   // the Point filter takes points only
        clear_picks();   // a click on nothing
        return;
    }
    // Picked again: let go.
    const auto same = std::find_if(occt_->picks.begin(), occt_->picks.end(), [&](const auto &pick) {
        return point ? pick.point && pick.point->Distance(*point) < 1e-9 : pick.owner == owner;
    });
    if (same != occt_->picks.end()) {
        if (!same->mark.IsNull()) {
            occt_->context->Remove(same->mark, false);
        }
        occt_->picks.erase(same);
    } else {
        // Two at most, three when every one is a point; one more starts over.
        const bool all_points = point && std::all_of(occt_->picks.begin(), occt_->picks.end(), [](const auto &pick) { return pick.point.has_value(); });
        if (occt_->picks.size() >= (all_points ? 3u : 2u)) {
            for (const auto &pick : occt_->picks) {
                if (!pick.mark.IsNull()) {
                    occt_->context->Remove(pick.mark, false);
                }
            }
            occt_->picks.clear();
        }
        Occt::Pick pick;
        pick.owner = owner;
        pick.point = point;
        if (point) {
            pick.mark = point_mark(occt_->context, *point, picked_color(), 3.5);
        }
        occt_->picks.push_back(pick);
    }
    occt_->context->ClearSelected(false);
    for (const auto &held : occt_->picks) {
        if (!held.owner.IsNull()) {
            occt_->context->AddOrRemoveSelected(held.owner, false);
        }
    }
    occt_->context->UpdateCurrentViewer();
    emit_picks();
}

namespace {

// A result's dashed line with its two ends and its value, over everything.
std::vector<Handle(AIS_InteractiveObject)> result_objects(const Handle(AIS_InteractiveContext) &context, const gp_Pnt &from,
                                                          const gp_Pnt &to, const QString &label, const Quantity_Color &color) {
    std::vector<Handle(AIS_InteractiveObject)> made;
    TopoDS_Compound drawn;
    BRep_Builder builder;
    builder.MakeCompound(drawn);
    if (from.Distance(to) > 1e-9) {
        builder.Add(drawn, BRepBuilderAPI_MakeEdge(from, to).Edge());
    }
    builder.Add(drawn, BRepBuilderAPI_MakeVertex(from).Vertex());
    builder.Add(drawn, BRepBuilderAPI_MakeVertex(to).Vertex());
    const Handle(AIS_Shape) line = new AIS_Shape(drawn);
    line->SetColor(color);
    line->SetWidth(2.0);
    line->Attributes()->WireAspect()->SetTypeOfLine(Aspect_TOL_DASH);
    line->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_BALL, color, 2.5));
    context->Display(line, AIS_WireFrame, -1, false);
    context->Deactivate(line);
    context->SetZLayer(line, Graphic3d_ZLayerId_Topmost);
    made.push_back(line);
    if (!label.isEmpty()) {
        const Handle(AIS_TextLabel) text = new AIS_TextLabel();
        text->SetText(TCollection_ExtendedString(label.toUtf8().constData(), true));
        text->SetPosition(gp_Pnt((from.XYZ() + to.XYZ()) / 2.0));
        text->SetColor(Quantity_NOC_WHITE);
        text->SetDisplayType(Aspect_TODT_SUBTITLE);
        text->SetColorSubTitle(color);
        text->SetHeight(16);
        text->SetFont("Segoe UI");
        context->Display(text, 0, -1, false);
        context->Deactivate(text);
        context->SetZLayer(text, Graphic3d_ZLayerId_Topmost);
        made.push_back(text);
    }
    return made;
}

} // namespace

void View3d::show_result_line(const std::optional<gp_Pnt> &from, const std::optional<gp_Pnt> &to, const QString &label) {
    if (!initialized_) {
        return;
    }
    for (Handle(AIS_InteractiveObject) old : {Handle(AIS_InteractiveObject)(occt_->result_line), Handle(AIS_InteractiveObject)(occt_->result_label)}) {
        if (!old.IsNull()) {
            occt_->context->Remove(old, false);
        }
    }
    occt_->result_line.Nullify();
    occt_->result_label.Nullify();
    if (from && to) {
        const std::vector<Handle(AIS_InteractiveObject)> made = result_objects(occt_->context, *from, *to, label, kResult);
        occt_->result_line = Handle(AIS_Shape)::DownCast(made[0]);
        if (made.size() > 1) {
            occt_->result_label = Handle(AIS_TextLabel)::DownCast(made[1]);
        }
    }
    occt_->context->UpdateCurrentViewer();
}

void View3d::set_pinned(const std::vector<Pinned> &pinned) {
    if (!initialized_) {
        return;
    }
    for (const Handle(AIS_InteractiveObject) &old : occt_->pinned) {
        occt_->context->Remove(old, false);
    }
    occt_->pinned.clear();
    // A pinned result in a darker violet than the one chosen now.
    const Quantity_Color kept(0.30, 0.11, 0.58, Quantity_TOC_sRGB);
    for (const Pinned &each : pinned) {
        for (const Handle(AIS_InteractiveObject) &object : result_objects(occt_->context, each.from, each.to, each.label, kept)) {
            occt_->pinned.push_back(object);
        }
    }
    occt_->context->UpdateCurrentViewer();
}

void View3d::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape && measuring_) {
        clear_picks();   // Esc lets the picks go; the panel stays
        return;
    }
    QWidget::keyPressEvent(event);
}

void View3d::fit_all() {
    if (!initialized_) {
        return;
    }
    occt_->view->FitAll(0.08, false);
    occt_->view->ZFitAll();
    occt_->view->Redraw();
}

void View3d::set_standard(Standard standard) {
    if (!initialized_) {
        return;
    }
    // Z up, as the kernel models it: Front looks along +Y.
    switch (standard) {
    case Standard::Iso: occt_->view->SetProj(V3d_XposYnegZpos); break;
    case Standard::Front: occt_->view->SetProj(V3d_Yneg); break;
    case Standard::Back: occt_->view->SetProj(V3d_Ypos); break;
    case Standard::Top: occt_->view->SetProj(V3d_Zpos); break;
    case Standard::Bottom: occt_->view->SetProj(V3d_Zneg); break;
    case Standard::Left: occt_->view->SetProj(V3d_Xneg); break;
    case Standard::Right: occt_->view->SetProj(V3d_Xpos); break;
    }
    fit_all();
}

void View3d::select_body(int body) {
    select_bodies(body >= 0 ? std::vector<int>{body} : std::vector<int>{});
}

void View3d::select_bodies(const std::vector<int> &bodies) {
    occt_->selected = bodies;
    if (!initialized_) {
        return;
    }
    // CADCAT's mark of a picked body: a see-through copy in the selection's colour over it (the body keeps its own).
    for (const Handle(AIS_Shape) &mark : occt_->body_marks) {
        occt_->context->Remove(mark, false);
    }
    occt_->body_marks.clear();
    for (const int body : bodies) {
        if (body < 0 || body >= int(occt_->shapes.size())) {
            continue;
        }
        const Handle(AIS_Shape) mark = new AIS_Shape(occt_->shapes[body]->Shape());
        mark->SetLocalTransformation(occt_->shapes[body]->LocalTransformation());
        mark->SetDisplayMode(AIS_Shaded);
        mark->SetColor(picked_color());
        mark->SetTransparency(0.45);
        occt_->context->Display(mark, false);
        occt_->context->Deactivate(mark);
        occt_->context->SetPolygonOffsets(mark, Aspect_POM_Fill, -2.0, -2.0, false);
        if (!occt_->clip.IsNull()) {
            mark->AddClipPlane(occt_->clip);
        }
        occt_->body_marks.push_back(mark);
    }
    occt_->context->UpdateCurrentViewer();
}

void View3d::fit_bodies(const std::vector<int> &bodies) {
    if (!initialized_) {
        return;
    }
    Bnd_Box box;
    for (const int body : bodies) {
        if (body >= 0 && body < int(occt_->shapes.size())) {
            Bnd_Box own;
            BRepBndLib::Add(occt_->shapes[body]->Shape(), own);
            if (!own.IsVoid()) {
                box.Add(own.Transformed(occt_->shapes[body]->LocalTransformation()));
            }
        }
    }
    if (box.IsVoid()) {
        return;
    }
    occt_->view->FitAll(box, 0.1);
    occt_->view->ZFitAll();
    occt_->view->Redraw();
}

void View3d::set_hidden_space(bool on) {
    if (!initialized_) {
        return;
    }
    if (on) {
        occt_->view->SetBgGradientColors(Quantity_Color(0.80, 0.90, 0.98, Quantity_TOC_sRGB), Quantity_Color(0.90, 0.95, 1.0, Quantity_TOC_sRGB), Aspect_GFM_VER);
    } else {
        occt_->view->SetBgGradientColors(kBackground, kBackground, Aspect_GFM_NONE);
        occt_->view->SetBackgroundColor(kBackground);
    }
    occt_->view->Redraw();
}

void View3d::begin_orbit(const QPoint &at) {
    orbit_start_ = at;
    // About the middle of the box the bodies fill (the origin when there is nothing).
    Bnd_Box box;
    for (const Handle(AIS_ColoredShape) &shape : occt_->shapes) {
        Bnd_Box own;
        BRepBndLib::Add(shape->Shape(), own);
        if (!own.IsVoid()) {
            box.Add(own.Transformed(shape->LocalTransformation()));
        }
    }
    occt_->pivot = box.IsVoid() ? gp_Pnt(0, 0, 0) : gp_Pnt((box.CornerMin().XYZ() + box.CornerMax().XYZ()) / 2.0);
    const Handle(Graphic3d_Camera) &camera = occt_->view->Camera();
    occt_->center = camera->Center();
    occt_->up = camera->Up();
    occt_->direction = camera->Direction();
}

void View3d::orbit_to(const QPoint &to) {
    // A drag to the right turns the part to the right, a drag down tips its top towards the viewer: about the screen's
    // up axis first, then about its right axis (as the inherited view turns).
    const double radians_per_pixel = 0.008 * chords_.scheme().orbit_speed;
    const QPoint moved = to - orbit_start_;
    const gp_Vec right_vector = gp_Vec(occt_->direction).Crossed(gp_Vec(occt_->up));
    if (right_vector.Magnitude() < 1e-9) {
        begin_orbit(to);
        return;
    }
    gp_Trsf turn;
    turn.SetRotation(gp_Ax1(occt_->pivot, occt_->up), -moved.x() * radians_per_pixel);
    gp_Trsf tip;
    tip.SetRotation(gp_Ax1(occt_->pivot, gp_Dir(right_vector).Transformed(turn)), -moved.y() * radians_per_pixel);
    const gp_Trsf both = tip * turn;
    const Handle(Graphic3d_Camera) &camera = occt_->view->Camera();
    camera->SetCenter(occt_->center.Transformed(both));
    camera->SetDirection(occt_->direction.Transformed(both));
    camera->SetUp(occt_->up.Transformed(both));
    occt_->view->Redraw();
}

void View3d::mousePressEvent(QMouseEvent *event) {
    setFocus();
    if (!initialized_) {
        return;
    }
    last_ = pressed_at_ = event->pos();
    chords_.press(event->buttons(), event->button());
    click_candidate_ = event->buttons() == Qt::LeftButton;
    nav_ = chords_.action(event->buttons(), event->modifiers());
    if (nav_ == cadcat::NgNavAction::Orbit) {
        begin_orbit(event->pos());
    }
}

void View3d::mouseMoveEvent(QMouseEvent *event) {
    if (!initialized_) {
        return;
    }
    const QPoint pos = event->pos();
    const QPoint delta = pos - last_;
    if (event->buttons() == Qt::NoButton) {
        const QPoint at = device(pos);
        if (measuring_) {
            // The point a click would snap to, marked (Shift: none).
            show_snap(event->modifiers().testFlag(Qt::ShiftModifier) ? std::nullopt : snap_at(at));
        }
        occt_->context->MoveTo(at.x(), at.y(), occt_->view, true);   // what a click would pick, lit
        last_ = pos;
        return;
    }
    if (delta != QPoint()) {
        chords_.moved();
    }
    if (click_candidate_ && (pos - pressed_at_).manhattanLength() > kClickSlack) {
        click_candidate_ = false;
    }
    // The chord reads the held buttons: a button joining or leaving mid-drag switches the action here.
    const cadcat::NgNavAction action = chords_.action(event->buttons(), event->modifiers());
    if (action != nav_) {
        nav_ = action;
        if (nav_ == cadcat::NgNavAction::Orbit) {
            begin_orbit(pos);
        }
        setCursor(nav_ == cadcat::NgNavAction::Pan ? Qt::SizeAllCursor : Qt::ArrowCursor);
    }
    const double k = devicePixelRatioF();
    switch (nav_) {
    case cadcat::NgNavAction::Pan:
        occt_->view->Pan(int(std::lround(delta.x() * k * chords_.scheme().pan_speed)), -int(std::lround(delta.y() * k * chords_.scheme().pan_speed)));
        break;
    case cadcat::NgNavAction::Orbit:
        orbit_to(pos);
        break;
    case cadcat::NgNavAction::Zoom: {
        // Drag up comes closer, about the middle of the view (the classic way).
        const int cx = int(std::lround(width() * k / 2)), cy = int(std::lround(height() * k / 2));
        occt_->view->StartZoomAtPoint(cx, cy);
        occt_->view->ZoomAtPoint(cx, cy, cx, cy - int(std::lround(delta.y() * k * chords_.scheme().zoom_speed)));
        break;
    }
    case cadcat::NgNavAction::None:
        break;
    }
    last_ = pos;
}

void View3d::mouseReleaseEvent(QMouseEvent *event) {
    if (!initialized_) {
        return;
    }
    chords_.release(event->buttons(), event->button());
    if (chords_.take_centre_click()) {
        // The classic middle click: the clicked point comes to the middle of the view.
        const QPoint at = device(event->pos());
        occt_->view->SetCenter(at.x(), at.y());
    }
    nav_ = chords_.action(event->buttons(), event->modifiers());
    if (nav_ != cadcat::NgNavAction::Pan) {
        unsetCursor();
    }
    if (event->button() != Qt::LeftButton || !click_candidate_) {
        return;
    }
    click_candidate_ = false;
    const QPoint at = device(event->pos());
    if (measuring_) {
        pick_for_measure(at, !event->modifiers().testFlag(Qt::ShiftModifier));
        show_snap(std::nullopt);
        return;
    }
    occt_->context->MoveTo(at.x(), at.y(), occt_->view, false);
    int picked = -1;
    if (occt_->context->HasDetected()) {
        const Handle(AIS_InteractiveObject) hit = occt_->context->DetectedInteractive();
        for (int i = 0; i < int(occt_->shapes.size()); ++i) {
            if (occt_->shapes[i] == hit) {
                picked = i;
            }
        }
    }
    select_body(picked);
    emit body_picked(picked);
}

void View3d::wheelEvent(QWheelEvent *event) {
    if (!initialized_) {
        return;
    }
    // About the pointer: the point under it stays put.
    const QPoint at = device(event->position().toPoint());
    const int steps = int(std::lround(event->angleDelta().y() / 8 * 2 * chords_.scheme().zoom_speed
                                      * (chords_.scheme().reverse_wheel ? -1.0 : 1.0)));
    occt_->view->StartZoomAtPoint(at.x(), at.y());
    occt_->view->ZoomAtPoint(at.x(), at.y(), at.x(), at.y() - steps);
    event->accept();
}

} // namespace modeleta
