// SPDX-License-Identifier: MIT

#include "NgViewer.hpp"
#include "NgSectionHatch.hpp"

#include "NgDocument.hpp"
#include "NgDrawing.hpp"

#include <ElCLib.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <gp_Ax3.hxx>
#include <Graphic3d_SequenceOfHClipPlane.hxx>
#include <Graphic3d_ClipPlane.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <mitcad/geometry/shape.hpp>

#include <AIS_InteractiveContext.hxx>
#include <AIS_ColoredShape.hxx>
#include <AIS_Manipulator.hxx>
#include <NCollection_HSequence.hxx>
#include <set>
#include <Standard_Failure.hxx>
#include <OSD_Parallel.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <AIS_Shape.hxx>
#include <Graphic3d_MarkerImage.hxx>
#include <NCollection_HArray1.hxx>
#include <Prs3d_LineAspect.hxx>
#include <AIS_TextLabel.hxx>
#include <BRepGProp_Face.hxx>
#include <gp_Cylinder.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <cstring>
#include <Image_PixMap.hxx>
#include <Graphic3d_AspectMarker3d.hxx>
#include <TColStd_HArray1OfByte.hxx>
#include <TCollection_ExtendedString.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <gp_Circ.hxx>
#include <Geom_BSplineCurve.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TopoDS_Wire.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_Camera.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepLProp_SLProps.hxx>
#include <Aspect_TypeOfDeflection.hxx>
#include <Prs3d_IsoAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <Geom2d_Curve.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopoDS.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <gp_Lin.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <GProp_GProps.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <TopExp.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <map>
#include <tuple>
#include <AIS_Point.hxx>
#include <Aspect_TypeOfLine.hxx>
#include <Graphic3d_Vec2.hxx>
#include <TopLoc_Location.hxx>
#include <Aspect_TypeOfMarker.hxx>
#include <BRep_Tool.hxx>
#include <Geom_CartesianPoint.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_PointAspect.hxx>
#include <SelectMgr_EntityOwner.hxx>
#include <StdSelect_BRepOwner.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <Prs3d_TypeOfHighlight.hxx>
#include <Graphic3d_MaterialAspect.hxx>
#include <Graphic3d_ZLayerId.hxx>
#include <Graphic3d_ZLayerSettings.hxx>
#include <Graphic3d_TransformPers.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <QCoreApplication>
#include <Quantity_Color.hxx>
#include "NgGraphicsSettings.hpp"
#include "NgLog.hpp"
#include <AIS_Triangulation.hxx>
#include <AIS_InteractiveObject.hxx>
#include <Graphic3d_ArrayOfPolylines.hxx>
#include <Graphic3d_Group.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_Presentation.hxx>
#include <Select3D_SensitiveCurve.hxx>
#include <SelectMgr_Selection.hxx>
#include <NCollection_Array1.hxx>
#include <QElapsedTimer>
#include <QSet>
#include "NgMeasureSettings.hpp"
#include "NgSketcherSettings.hpp"
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_Light.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <WNT_Window.hxx>
#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <QDir>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include <QGuiApplication>
#include <QMap>
#include <QStringList>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QRubberBand>
#include <QResizeEvent>
#include <QShowEvent>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <optional>

namespace cadcat {

struct NgViewer::Occt {
    Handle(Aspect_DisplayConnection) connection;
    Handle(OpenGl_GraphicDriver) driver;
    Handle(V3d_Viewer) viewer;
    Graphic3d_ZLayerId wire_layer = Graphic3d_ZLayerId_Topmost;   // wireframe geometry: over everything, no depth test (seen in the solid and behind it)
    Handle(AIS_InteractiveContext) context;
    Handle(V3d_View) view;
    std::vector<Handle(V3d_Light)> lights;   // the lamps now in the viewer (Tools > Options > Graphics)
    std::vector<Handle(AIS_Shape)> shapes;    // what the view shows now
    std::vector<Handle(AIS_Shape)> context_shapes;   // the product's other bodies around a part edited in context
    std::vector<std::string> shape_uids;      // the kernel body uid of each of `shapes`
    std::vector<std::string> shape_paths;     // and the placement it stands at (NgBody::path)
    // The picked faces, edges and vertices (a Ctrl + click chain), each with its marker over the body.
    struct Pick {
        TopoDS_Shape shape;
        Handle(AIS_InteractiveObject) marker;
        QString text;
    };
    std::vector<Pick> picks;
    TopoDS_Shape hover_shape;                    // the element under the cursor
    std::vector<Handle(AIS_InteractiveObject)> held;   // what an open form holds
    Handle(AIS_InteractiveObject) hover_marker;
    Handle(AIS_InteractiveObject) hover_axis;    // the axis of the round face under the cursor (set_axis_hover)
    std::vector<Handle(AIS_InteractiveObject)> place_markers;   // the places of an error, red
    std::map<int, TopoDS_Shape> kept;   // the shapes a measure holds on to (last_pick, body_handle), by handle
    int next_handle = 1;
    std::vector<Handle(AIS_Shape)> body_markers;   // translucent orange copies over the selected bodies
    std::vector<std::string> datum_keys;      // "yz", "xz", "xy": the plane of each datum sheet/edge pair
    std::vector<Handle(AIS_Shape)> edge_sets; // the Hidden Lines overlays
    Handle(AIS_Manipulator) mover;                                        // Move or Copy
    Handle(Graphic3d_ClipPlane) section_clip;                             // Section Analysis: null while nothing is cut
    Handle(AIS_Shape) section_sheet, section_arrow;
    gp_Pnt section_origin, section_drag_origin;
    gp_Dir section_normal{0, 0, 1}, section_drag_normal{0, 0, 1};
    double section_length = 1;                                            // of the arrow
    bool section_handles = false;
    gp_Dir section_axis{1, 0, 0}, section_turn_axis{1, 0, 0};             // the turning axis, and as it was at the press
    Handle(AIS_InteractiveObject) section_ring, section_caps, section_lines;
    std::vector<gp_Pnt> section_ring_points;                              // along the ring, its ends first and last
    std::vector<Handle(AIS_Manipulator)> freedom_marks;                   // the constraint check, all at once
    std::vector<std::pair<Handle(AIS_InteractiveObject), QString>> moving;   // what moves, with its top component
    std::vector<std::size_t> line_owner;                                    // the body each of edge_lines belongs to
    std::vector<Handle(AIS_Shape)> edge_lines; // the edges, the smooth ones apart, and the vertices (View Mode)
    std::vector<Handle(AIS_Shape)> datums;    // the datum squares and their edges
    std::vector<Handle(AIS_InteractiveObject)> construction;   // the part's points, planes and axes
    std::vector<QString> construction_uid;                      // the feature of each of them
    struct ConstructionLook { bool endpoint = false; int symbol = 0; double transparency = 0.8; double width = 1.0; uint16_t pattern = 0xFFFF; };
    std::vector<ConstructionLook> construction_look;             // each one's own look (Graphic Properties), kept over the selection's
    std::vector<Quantity_Color> construction_color;             // the colour each of them is drawn in when not selected
    std::vector<QString> context_names;                         // the name of each body around a part edited in context (what a click names)
    std::map<const void *, QString> construction_top;           // the placed component each belongs to (ConstructionItem::top)
    std::vector<std::tuple<Handle(AIS_InteractiveObject), QString, gp_Pnt>> moving_marks;   // held by a move: with their anchors
    Handle(AIS_Shape) clash_object;                               // the common volume of an interference
    std::vector<Handle(AIS_InteractiveObject)> constraint_objects;   // the symbols of the constraints
    std::vector<int> construction_part;                         // what each is: 0 point, 1 plane sheet, 2 plane border, 3 axis
    std::vector<Handle(AIS_Shape)> sketch_shapes;   // the sketch's curves and the one being drawn
    std::vector<Handle(AIS_Shape)> sketch_grid;     // the grid of the sketch's plane
    double sketch_grid_step = 0.0;
    Handle(AIS_TextLabel) sketch_grid_key;          // the size of its squares, in a corner of the view
    QString sketch_grid_words;
    long long sketch_grid_at[2] = {0, 0};            // which block of a hundred squares it is drawn about
    std::vector<Handle(AIS_Shape)> shown_sketch_shapes;   // the sketches the part shows
    std::vector<Handle(AIS_Point)> shown_sketch_marks;    // their points that stand alone (an end or a centre of a curve is drawn by the curve)
    std::vector<Handle(AIS_Shape)> lit_sketch_shapes;     // their elements picked or pointed at (a projection)
    std::vector<Handle(AIS_TextLabel)> sketch_labels;     // the texts over the sketch being drawn
    std::vector<Handle(AIS_InteractiveObject)> measure_objects;    // the line of a measure, its end dots and its text
    std::vector<Handle(AIS_InteractiveObject)> analysis_objects;   // what set_analysis draws
    std::vector<Handle(AIS_InteractiveObject)> end_marks;         // the clickable ends of a command's curve
    // The orbit's start: the camera frame and the point it turns about.
    gp_Pnt orbit_pivot;
    gp_Pnt orbit_eye;
    gp_Pnt orbit_center;
    gp_Dir orbit_up;
    gp_Dir orbit_dir = gp_Dir(0, 0, -1);   // where the camera looks, as it was when the turn began
};

namespace {

// A wireframe curve as the kernel draws it: one polyline per run, drawn as one array and picked as one curve.
// (An AIS_Shape of a polygon wire made every segment an edge of its own: a spiral of tens of thousands of points
// took long to build, to draw and to make pickable.)
class NgPolylineObject : public AIS_InteractiveObject {
public:
    NgPolylineObject(std::vector<std::vector<gp_Pnt>> runs, const Quantity_Color &color, double width) : runs_(std::move(runs)) {
        myDrawer->SetWireAspect(new Prs3d_LineAspect(color, Aspect_TOL_SOLID, width));
        myDrawer->SetColor(color);
        hasOwnColor = true;
        myOwnWidth = static_cast<float>(width);
    }
    const std::vector<std::vector<gp_Pnt>> &runs() const { return runs_; }
    void SetColor(const Quantity_Color &color) override {
        hasOwnColor = true;
        myDrawer->SetColor(color);
        myDrawer->WireAspect()->SetColor(color);
        SynchronizeAspects();
    }
    void SetWidth(const double width) override {
        myOwnWidth = static_cast<float>(width);
        myDrawer->WireAspect()->SetWidth(width);
        SynchronizeAspects();
    }
    bool AcceptDisplayMode(const int mode) const override { return mode == 0; }
    // The centre of its length, as the centre of gravity of a wire is.
    gp_Pnt centre() const {
        gp_XYZ sum(0, 0, 0);
        double length = 0;
        for (const std::vector<gp_Pnt> &run : runs_) {
            for (size_t i = 1; i < run.size(); ++i) {
                const double l = run[i - 1].Distance(run[i]);
                sum += (run[i - 1].XYZ() + run[i].XYZ()) * (0.5 * l);
                length += l;
            }
        }
        if (length > 1e-12) {
            return gp_Pnt(sum / length);
        }
        return runs_.empty() || runs_.front().empty() ? gp_Pnt() : runs_.front().front();
    }

    DEFINE_STANDARD_RTTI_INLINE(NgPolylineObject, AIS_InteractiveObject)

protected:
    void Compute(const Handle(PrsMgr_PresentationManager) &, const Handle(Prs3d_Presentation) &presentation, const int mode) override {
        if (mode != 0) {
            return;
        }
        int vertices = 0, bounds = 0;
        for (const std::vector<gp_Pnt> &run : runs_) {
            if (run.size() >= 2) {
                vertices += static_cast<int>(run.size());
                ++bounds;
            }
        }
        if (bounds == 0) {
            return;
        }
        Handle(Graphic3d_ArrayOfPolylines) lines = new Graphic3d_ArrayOfPolylines(vertices, bounds);
        for (const std::vector<gp_Pnt> &run : runs_) {
            if (run.size() < 2) {
                continue;
            }
            lines->AddBound(static_cast<int>(run.size()));
            for (const gp_Pnt &at : run) {
                lines->AddVertex(at);
            }
        }
        const Handle(Graphic3d_Group) group = presentation->NewGroup();
        group->SetGroupPrimitivesAspect(myDrawer->WireAspect()->Aspect());
        group->AddPrimitiveArray(lines);
    }
    void ComputeSelection(const Handle(SelectMgr_Selection) &selection, const int mode) override {
        if (mode != 0) {
            return;
        }
        const Handle(SelectMgr_EntityOwner) owner = new SelectMgr_EntityOwner(this, 5);
        for (const std::vector<gp_Pnt> &run : runs_) {
            if (run.size() < 2) {
                continue;
            }
            NCollection_Array1<gp_Pnt> points(1, static_cast<int>(run.size()));
            for (size_t i = 0; i < run.size(); ++i) {
                points.SetValue(static_cast<int>(i) + 1, run[i]);
            }
            selection->Add(new Select3D_SensitiveCurve(owner, points));
        }
    }

private:
    std::vector<std::vector<gp_Pnt>> runs_;
};

// The centre of gravity of a shape as it is drawn (no material): of the volume of its solids, else of the area of its
// faces, else of the length of its edges; a vertex is its own.
gp_Pnt centre_of_gravity(const TopoDS_Shape &shape) {
    GProp_GProps properties;
    if (TopExp_Explorer(shape, TopAbs_SOLID).More()) {
        BRepGProp::VolumeProperties(shape, properties);
    } else if (TopExp_Explorer(shape, TopAbs_FACE).More()) {
        BRepGProp::SurfaceProperties(shape, properties);
    } else if (TopExp_Explorer(shape, TopAbs_EDGE).More()) {
        BRepGProp::LinearProperties(shape, properties);
    }
    if (std::abs(properties.Mass()) > 1e-12) {
        return properties.CentreOfMass();
    }
    Bnd_Box box;
    BRepBndLib::Add(shape, box);
    const gp_Pnt low = box.CornerMin();
    const gp_Pnt high = box.CornerMax();
    return gp_Pnt((low.X() + high.X()) / 2, (low.Y() + high.Y()) / 2, (low.Z() + high.Z()) / 2);
}

// The owner of the nearest picked element of one kind (face, edge or vertex) under the last MoveTo,
// or none. While a Ctrl chain runs, only its own kind may join: the first element picked decides.
Handle(StdSelect_BRepOwner) owner_of_kind(const Handle(AIS_InteractiveContext) &context, TopAbs_ShapeEnum type) {
    const Handle(StdSelect_ViewerSelector3d) &selector = context->MainSelector();
    for (int rank = 1; rank <= selector->NbPicked(); ++rank) {
        const Handle(StdSelect_BRepOwner) owner = Handle(StdSelect_BRepOwner)::DownCast(selector->Picked(rank));
        if (!owner.IsNull() && owner->HasShape() && owner->Shape().ShapeType() == type) {
            return owner;
        }
    }
    return Handle(StdSelect_BRepOwner)();
}

// While a chain takes elements of any kind (mixed picking), what is under the cursor is taken in this order: a vertex, then an edge,
// then a face - a point at the end of an edge is not lost to the face behind it.
Handle(StdSelect_BRepOwner) owner_by_priority(const Handle(AIS_InteractiveContext) &context) {
    for (const TopAbs_ShapeEnum type : {TopAbs_VERTEX, TopAbs_EDGE, TopAbs_FACE}) {
        if (const Handle(StdSelect_BRepOwner) owner = owner_of_kind(context, type); !owner.IsNull()) {
            return owner;
        }
    }
    return Handle(StdSelect_BRepOwner)();
}

// A vertex under the cursor, else an edge.
Handle(StdSelect_BRepOwner) owner_by_priority_below_face(const Handle(AIS_InteractiveContext) &context) {
    const Handle(StdSelect_BRepOwner) vertex = owner_of_kind(context, TopAbs_VERTEX);
    return vertex.IsNull() ? owner_of_kind(context, TopAbs_EDGE) : vertex;
}

// The first vertex of one of `bodies` under the cursor that no face lies in front of; null when there is none.
Handle(StdSelect_BRepOwner) vertex_in_front(const Handle(AIS_InteractiveContext) &context, const std::vector<Handle(AIS_Shape)> &bodies) {
    const Handle(StdSelect_ViewerSelector3d) &selector = context->MainSelector();
    for (int rank = 1; rank <= selector->NbPicked(); ++rank) {
        const Handle(StdSelect_BRepOwner) owner = Handle(StdSelect_BRepOwner)::DownCast(selector->Picked(rank));
        if (owner.IsNull() || !owner->HasShape()
            || std::none_of(bodies.begin(), bodies.end(), [&owner](const Handle(AIS_Shape) &shape) { return shape == owner->Selectable(); })) {
            continue;
        }
        if (owner->Shape().ShapeType() == TopAbs_FACE) {
            break;
        }
        if (owner->Shape().ShapeType() == TopAbs_VERTEX) {
            return owner;
        }
    }
    return Handle(StdSelect_BRepOwner)();
}

// The placement's 4x4 as an OCCT transform; none when the kernel's
// matrix is the identity (root bodies always are).
// The pattern of each type of line of the Graphic Properties (1 solid ... 7), as OpenGL's 16-bit stipple.
uint16_t line_pattern(int type) {
    switch (type) {
    case 2: return 0x0F0F;   // dashes
    case 3: return 0x00FF;   // long dashes
    case 4: return 0xFF18;   // a long dash and a short one
    case 5: return 0xFFE7;   // a long line and a short gap, then a short one
    case 6: return 0x5555;   // dots
    case 7: return 0xFFF1;   // a short gap, a long line
    default: return 0xFFFF;
    }
}

// The mark of a point (NgGraphic::symbol): 1 dot, 2 cross, 3 plus, 4 circle, 5 square, 6 star.
Handle(Prs3d_PointAspect) point_mark(int symbol, const Quantity_Color &color, double size) {
    if (symbol == 5) {
        // The classic small square: an outline in a 16 x 16 image
        occ::handle<NCollection_HArray1<uint8_t>> bits = new NCollection_HArray1<uint8_t>(0, 31);
        for (int row = 0; row < 16; ++row) {
            const bool edge = row == 0 || row == 15;
            bits->SetValue(row * 2, edge ? 0xFF : 0x80);
            bits->SetValue(row * 2 + 1, edge ? 0xFF : 0x01);
        }
        return new Prs3d_PointAspect(color, 16, 16, bits);
    }
    Aspect_TypeOfMarker type = Aspect_TOM_PLUS;
    switch (symbol) {
    case 1: type = Aspect_TOM_POINT; break;
    case 2: type = Aspect_TOM_X; break;
    case 3: type = Aspect_TOM_PLUS; break;
    case 4: type = Aspect_TOM_O; break;
    case 6: type = Aspect_TOM_STAR; break;
    default: break;
    }
    return new Prs3d_PointAspect(type, color, size);
}

// The mark at an end of a line: a small ring, a larger disc when it is lit.
// Our own bitmap: OCCT's built-in ball has a smallest size, about twice what is wanted.
Handle(Prs3d_PointAspect) end_dot(const Quantity_Color &color, bool lit) {
    const int size = lit ? 9 : 5;   // pixels across
    const int row_bytes = (size + 7) / 8;
    const Handle(TColStd_HArray1OfByte) bits = new TColStd_HArray1OfByte(0, row_bytes * size - 1);
    bits->Init(0);
    const double centre = (size - 1) / 2.0, outer = size / 2.0, inner = lit ? -1.0 : outer - 1.4;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const double r = std::hypot(x - centre, y - centre);
            if (r <= outer && r > inner) {
                const int at = y * row_bytes + x / 8;
                bits->SetValue(at, static_cast<Standard_Byte>(bits->Value(at) | (0x80 >> (x % 8))));
            }
        }
    }
    return new Prs3d_PointAspect(color, size, size, bits);
}

std::optional<gp_Trsf> placement(const NgBody &body) {
    static constexpr double kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; i < 16; ++i) {
        if (std::abs(body.transform[i] - kIdentity[i]) > 1e-12) {
            gp_Trsf trsf;
            trsf.SetValues(body.transform[0], body.transform[1], body.transform[2],
                           body.transform[3], body.transform[4], body.transform[5],
                           body.transform[6], body.transform[7], body.transform[8],
                           body.transform[9], body.transform[10], body.transform[11]);
            return trsf;
        }
    }
    return std::nullopt;
}

double sag_of(const NgGraphicsSettings &settings, const TopoDS_Shape &shape);

// The triangles of the bodies worked out side by side, with the accuracy each is then displayed with. A shape placed
// many times is meshed once (the placements share its faces), and different shapes are meshed at the same time.
void mesh_ahead(const std::vector<NgBody> &bodies, const NgGraphicsSettings &gfx) {
    std::vector<std::pair<TopoDS_Shape, double>> wanted;
    std::set<const void *> seen;
    for (const NgBody &body : bodies) {
        const TopoDS_Shape &shape = body.shape->occt();
        if (!shape.IsNull() && seen.insert(shape.TShape().get()).second) {
            // (the size where it stands, as the display will ask for it)
            const std::optional<gp_Trsf> trsf = placement(body);
            wanted.emplace_back(shape, sag_of(gfx, trsf ? shape.Moved(TopLoc_Location(*trsf)) : shape));
        }
    }
    OSD_Parallel::For(0, static_cast<int>(wanted.size()), [&wanted](int at) {
        try {
            BRepMesh_IncrementalMesh(wanted[at].first, wanted[at].second, false, 12.0 * 3.14159265358979323846 / 180.0, true);
        } catch (const Standard_Failure &) {
            // A shape that does not mesh here is left to the display, as before.
        }
    });
}

// The kernel's own face, edge or vertex behind one shown at the body's place; null when it is not of this body.
// Moving the shown one back by the inverse placement would not do: OCCT compares locations by identity, not by
// their numbers, so the kernel would not know it. It is the one of the same geometry standing at that place.
TopoDS_Shape kernel_shape(const NgBody &body, const TopoDS_Shape &shown) {
    const std::optional<gp_Trsf> trsf = placement(body);
    if (!trsf) {
        return shown;
    }
    const gp_Trsf at = shown.Location().Transformation();
    for (TopExp_Explorer it(body.shape->occt(), shown.ShapeType()); it.More(); it.Next()) {
        if (!it.Current().IsPartner(shown)) {
            continue;
        }
        const gp_Trsf expected = trsf->Multiplied(it.Current().Location().Transformation());
        bool same = true;
        for (int row = 1; row <= 3 && same; ++row) {
            for (int column = 1; column <= 4 && same; ++column) {
                same = std::abs(expected.Value(row, column) - at.Value(row, column)) < 1e-7;
            }
        }
        if (same) {
            return it.Current().Oriented(shown.Orientation());
        }
    }
    return TopoDS_Shape();
}

// Does the placement at `path` run through `within` (an occurrence uid, or a run of them)? Everything does through nothing.
bool runs_through(const std::string &path, const QString &within) {
    return within.isEmpty() || (QLatin1Char('/') + QString::fromStdString(path) + QLatin1Char('/')).contains(QLatin1Char('/') + within + QLatin1Char('/'));
}

// The datum squares hold their size on the screen: the classic datums are
// the same picture at any zoom - come closer and they come closer with
// the model, at the same width in pixels. The half-edge is therefore
// measured in pixels and turned into millimetres by the view's own
// projection, again whenever the zoom changes.
constexpr double kDatumHalfPixels = 27.5;   // half of what it was: the classic squares are small

V3d_TypeOfOrientation orientation(NgViewer::Direction direction) {
    switch (direction) {
    case NgViewer::Direction::Front:
        return V3d_Yneg;
    case NgViewer::Direction::Back:
        return V3d_Ypos;
    case NgViewer::Direction::Top:
        return V3d_Zpos;
    case NgViewer::Direction::Bottom:
        return V3d_Zneg;
    case NgViewer::Direction::Left:
        return V3d_Xneg;
    case NgViewer::Direction::Right:
        return V3d_Xpos;
    case NgViewer::Direction::Iso:
        break;
    }
    return V3d_XposYnegZpos;
}

} // namespace

NgViewer::NgViewer(QWidget *parent) : QWidget(parent), occt_(std::make_unique<Occt>()) {
    // OCCT draws this window with its own OpenGL context: Qt keeps its
    // backing store and its painter away from it.
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_NativeWindow);
    setMouseTracking(true);   // the chain's forbidden cursor follows the mouse without a button
    setAutoFillBackground(false);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(200, 150);
    gfx_ = NgGraphicsSettings::load();
    chords_.set_scheme(NgMouseScheme::load());
}

namespace {
// Whether the faces on the two sides of an edge meet without a crease: the normals agree along the edge. A seam, where
// one face meets itself, is smooth.
bool is_smooth_edge(const TopoDS_Edge &edge, const TopoDS_Face &f1, const TopoDS_Face &f2) {
    if (f1.IsSame(f2)) {
        return true;
    }
    double first = 0, last = 0, first2 = 0, last2 = 0;
    const Handle(Geom2d_Curve) c1 = BRep_Tool::CurveOnSurface(edge, f1, first, last);
    const Handle(Geom2d_Curve) c2 = BRep_Tool::CurveOnSurface(edge, f2, first2, last2);
    if (c1.IsNull() || c2.IsNull()) {
        return false;
    }
    const BRepAdaptor_Surface s1(f1), s2(f2);
    constexpr double kLimit = 2.0 * 3.14159265358979323846 / 180.0;
    for (const double t : {0.2, 0.5, 0.8}) {
        const gp_Pnt2d uv1 = c1->Value(first + (last - first) * t);
        const gp_Pnt2d uv2 = c2->Value(first2 + (last2 - first2) * t);
        BRepLProp_SLProps p1(s1, uv1.X(), uv1.Y(), 1, 1e-6);
        BRepLProp_SLProps p2(s2, uv2.X(), uv2.Y(), 1, 1e-6);
        if (!p1.IsNormalDefined() || !p2.IsNormalDefined()) {
            return false;
        }
        gp_Dir n1 = p1.Normal();
        gp_Dir n2 = p2.Normal();
        if (f1.Orientation() == TopAbs_REVERSED) n1.Reverse();
        if (f2.Orientation() == TopAbs_REVERSED) n2.Reverse();
        if (n1.Angle(n2) > kLimit) {
            return false;
        }
    }
    return true;
}

// The edges of a shape in two compounds: the creased ones and the smooth ones.
void split_edges(const TopoDS_Shape &shape, TopoDS_Compound &sharp, TopoDS_Compound &smooth) {
    BRep_Builder builder;
    builder.MakeCompound(sharp);
    builder.MakeCompound(smooth);
    TopTools_IndexedDataMapOfShapeListOfShape ancestors;
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, ancestors);
    for (int i = 1; i <= ancestors.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(ancestors.FindKey(i));
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        std::vector<TopoDS_Face> faces;
        for (const TopoDS_Shape &face : ancestors.FindFromIndex(i)) {
            faces.push_back(TopoDS::Face(face));
        }
        const bool smooth_here = faces.size() == 2 && is_smooth_edge(edge, faces[0], faces[1]);
        builder.Add(smooth_here ? smooth : sharp, edge);
    }
}

// The sag the settings ask for on a shape: fixed, or a share of the shape's size (OCCT's relative deviation, where
// the coefficient 0.2 of the settings is its 0.001 of the box).
double sag_of(const NgGraphicsSettings &settings, const TopoDS_Shape &shape) {
    if (settings.sag_fixed) {
        return settings.sag_value;
    }
    Bnd_Box box;
    BRepBndLib::Add(shape, box);
    if (box.IsVoid()) {
        return 0.1;
    }
    const gp_Pnt low = box.CornerMin();
    const gp_Pnt high = box.CornerMax();
    const double size = std::max({high.X() - low.X(), high.Y() - low.Y(), high.Z() - low.Z()});
    return std::max(1e-4, settings.sag_coefficient * 0.005 * size);
}

// The isoparametric lines OCCT draws across a face in the wire display: none, as the lines of the part are its edges
// (OCCT's default, a pale line along the middle of a round face, looked like a division of the face), or as many as
// the settings say (the classic Isoparametrics), in the colour of the edges.
void set_isolines(const Handle(AIS_Shape) &object, const NgGraphicsSettings &settings, const Quantity_Color &color) {
    const Handle(Prs3d_Drawer) &drawer = object->Attributes();
    drawer->SetUIsoAspect(new Prs3d_IsoAspect(color, Aspect_TOL_SOLID, 1.0, settings.isolines));
    drawer->SetVIsoAspect(new Prs3d_IsoAspect(color, Aspect_TOL_SOLID, 1.0, settings.isolines));
}

// A colour of the settings (sRGB) as OCCT's.
Quantity_Color occ_color(const QColor &c) {
    return Quantity_Color(c.redF(), c.greenF(), c.blueF(), Quantity_TOC_sRGB);
}
} // namespace

void NgViewer::set_hidden_space(bool on) {
    hidden_space_ = on;
    apply_graphics();
    update();
}

// The look the settings give the view: background, highlights, light, anti-aliasing. Bodies take their colours and
// edges when they are displayed (display_pending).
void NgViewer::apply_graphics() {
    occt_->view->SetBgGradientColors(occ_color(gfx_.background_top),
                                     occ_color(gfx_.background_gradient ? gfx_.background_bottom : gfx_.background_top),
                                     Aspect_GFM_VER);
    if (hidden_space_) {
        occt_->view->SetBgGradientColors(Quantity_Color(0.80, 0.90, 0.98, Quantity_TOC_sRGB), Quantity_Color(0.90, 0.95, 1.0, Quantity_TOC_sRGB), Aspect_GFM_VER);
    }
    occt_->context->HighlightStyle(Prs3d_TypeOfHighlight_Selected)->SetColor(occ_color(gfx_.selected));
    occt_->context->HighlightStyle(Prs3d_TypeOfHighlight_Dynamic)->SetColor(occ_color(gfx_.preselected));
    for (const Handle(V3d_Light) &old : occt_->lights) {
        occt_->viewer->DelLight(old);
    }
    occt_->lights.clear();
    const double a = gfx_.ambient;
    occt_->lights.push_back(new V3d_AmbientLight(Quantity_Color(a, a, a, Quantity_TOC_RGB)));
    if (gfx_.light == QLatin1String("head")) {
        occt_->lights.push_back(new V3d_DirectionalLight(gp_Dir(-1.0, -1.0, -1.0), Quantity_NOC_WHITE, true));
    } else {
        // Mitcad's key light from the upper left of the camera: the three faces of an isometric view differ.
        occt_->lights.push_back(new V3d_DirectionalLight(gp_Dir(0.3, -0.5, -1.0), Quantity_NOC_WHITE, true));
    }
    for (const Handle(V3d_Light) &lamp : occt_->lights) {
        occt_->viewer->AddLight(lamp);
    }
    occt_->view->SetLightOn();
    occt_->view->ChangeRenderingParams().NbMsaaSamples = gfx_.msaa;
    {
        // Display all elements using Z-buffer depth: the construction geometry hides behind bodies.
        Graphic3d_ZLayerSettings layer = occt_->viewer->ZLayerSettings(occt_->wire_layer);
        layer.SetEnableDepthTest(gfx_.z_buffer);
        occt_->viewer->SetZLayerSettings(occt_->wire_layer, layer);
    }
}

void NgViewer::reload_graphics_options() {
    gfx_ = NgGraphicsSettings::load();
    if (!initialized_) {
        return;
    }
    apply_graphics();
    pending_ = shown_;        // display_pending shows what is pending, and the shown ones were moved out of it
    display_pending(false);   // the bodies take the new colours and edges
    apply_selection_look();
    display_measure();   // the measure lines take the new colours
    occt_->view->Redraw();
}

void NgViewer::reload_mouse_options() {
    chords_.set_scheme(NgMouseScheme::load());
}

void NgViewer::reload_selection_options() {
    selection_ = NgSelectionSettings::load();
    if (!initialized_) {
        return;
    }
    occt_->context->SetPixelTolerance(selection_.pixel_tolerance);
    if (!selection_.preselect) {
        hover_element(nullptr);
    }
}

NgViewer::~NgViewer() = default;

void NgViewer::init_occt() {
    occt_->connection = new Aspect_DisplayConnection;
    occt_->driver = new OpenGl_GraphicDriver(occt_->connection);
    occt_->viewer = new V3d_Viewer(occt_->driver);
    occt_->context = new AIS_InteractiveContext(occt_->viewer);
    occt_->view = occt_->viewer->CreateView();
    {
        // The layer of the construction geometry (points, lines, planes of the part): drawn last and without the depth test, so that no body hides it
        // whatever the body's own layer or the order of the drawing.
        Graphic3d_ZLayerId layer = Graphic3d_ZLayerId_Topmost;
        if (occt_->viewer->AddZLayer(layer)) {
            Graphic3d_ZLayerSettings settings = occt_->viewer->ZLayerSettings(layer);
            settings.SetEnableDepthTest(false);
            settings.SetEnableDepthWrite(false);
            settings.SetClearDepth(false);
            occt_->viewer->SetZLayerSettings(layer, settings);
            occt_->wire_layer = layer;
        }
    }

    const Handle(WNT_Window) window = new WNT_Window(reinterpret_cast<Aspect_Handle>(winId()));
    occt_->view->SetWindow(window);
    if (!window->IsMapped()) {
        window->Map();
    }

    selection_ = NgSelectionSettings::load();
    occt_->context->SetPixelTolerance(selection_.pixel_tolerance);   // a vertex or an edge is a thin target
    apply_graphics();
    occt_->view->SetProj(V3d_XposYnegZpos, perspective_);
    occt_->context->SetDisplayMode(shaded() ? AIS_Shaded : AIS_WireFrame, false);
    set_compass(compass_);
}

void NgViewer::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (initialized_) {
        return;
    }
    initialized_ = true;
    init_occt();
    display_pending(true);
    if (qEnvironmentVariableIsSet("CADCAT_PICK_PROBE")) {
        QTimer::singleShot(9000, this, [this] {
            const QString path = qEnvironmentVariable("CADCAT_PICK_PROBE");
            probe_picks(path);
            // and again after the camera was turned, the way the middle + left drag does
            begin_orbit(QPoint(100, 100));
            orbit_to(QPoint(190, 160));
            probe_picks(path + QStringLiteral(".turned"));
        });
    }
    // The first size the window had at show time may not be its last: measure again when idle.
    QPointer<NgViewer> self(this);
    QTimer::singleShot(0, this, [self] {
        if (self && self->initialized_) {
            self->occt_->view->MustBeResized();
            self->update();
        }
    });
}

void NgViewer::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (initialized_) {
        occt_->view->MustBeResized();
        if (!hold_picture_.hasExpired() && event->oldSize().isValid()) {
            const double half = devicePixelRatioF() / 2;
            const int dx = qRound((event->size().width() - event->oldSize().width()) * half);
            const int dy = qRound((event->size().height() - event->oldSize().height()) * half);
            occt_->view->Pan(-dx, dy);   // Pan counts y upwards
        }
        sync_datum_planes();   // a resized picture is measured anew
        update();
        // The native window may reach its final size only after this event (an MDI window shown
        // or maximized); measure once more when the event loop is idle, or the picture keeps
        // the old size until the user drags the window edge.
        QPointer<NgViewer> self(this);
        QTimer::singleShot(0, this, [self] {
            if (self && self->initialized_) {
                self->occt_->view->MustBeResized();
                self->update();
            }
        });
    }
}

void NgViewer::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    if (initialized_) {
        QElapsedTimer clock;
        clock.start();
        sync_datum_planes();
        occt_->view->Redraw();
        if (nav_ != NgNavAction::None) {
            ++drag_stats_.paints;
            drag_stats_.paint_ms += clock.nsecsElapsed() / 1e6;
        }
    }
}

QPaintEngine *NgViewer::paintEngine() const {
    return nullptr;
}

void NgViewer::set_context(std::vector<NgBody> bodies) {
    context_ = std::move(bodies);
    if (initialized_) {
        display_context();
        occt_->view->Redraw();
    }
}

void NgViewer::display_context() {
    for (const Handle(AIS_Shape) &old : occt_->context_shapes) {
        occt_->context->Remove(old, false);
    }
    occt_->context_shapes.clear();
    occt_->context_names.clear();
    for (const NgBody &body : context_) {
        TopoDS_Shape geometry = body.shape->occt();
        if (const std::optional<gp_Trsf> trsf = placement(body)) {
            geometry = BRepBuilderAPI_Transform(geometry, *trsf, false);
        }
        const Handle(AIS_Shape) object = new AIS_Shape(geometry);
        object->SetColor(Quantity_Color(0.62, 0.65, 0.72, Quantity_TOC_RGB));
        object->SetTransparency(0.55);
        occt_->context->Display(object, false);
        occt_->context->Deactivate(object);
        occt_->context->Activate(object, 0);   // the whole body is picked (to be selected, not edited)
        if (hidden_by_kind(body)) {
            occt_->context->Erase(object, false);
        }
        occt_->context_shapes.push_back(object);
        occt_->context_names.push_back(QString::fromStdString(body.name));
    }
}

void NgViewer::show_bodies(std::vector<NgBody> bodies, bool fit) {
    pending_ = std::move(bodies);
    if (initialized_) {
        display_pending(fit);
    }
}

// The colours and opacity of one body and of its faces: the file's, the person's over them, the glassiness of seeing
// through over all.
void NgViewer::colour_body(const Handle(AIS_ColoredShape) &object, const NgBody &body, const TopoDS_Shape &geometry) {
    const QString uid = QString::fromStdString(body.uid);
    const QString path = QString::fromStdString(body.path);
    const NgGraphic look = body_look(graphics_, uid, path);
    const bool glassy = !kept_solid_.isEmpty() && !kept_solid_.contains(uid);
    const auto given_color = [](const QColor &c) { return Quantity_Color(c.redF(), c.greenF(), c.blueF(), Quantity_TOC_RGB); };
    const auto file_color = [](const std::array<double, 3> &rgb) { return Quantity_Color(rgb[0], rgb[1], rgb[2], Quantity_TOC_sRGB); };
    // Mitcad's body: the plain OCCT material in a light blue-grey, dark thin edges. Over it the colour the file came with, and
    // over that the one the person gave the body or the part.
    object->SetColor(occ_color(gfx_.body));
    if (body.color) {
        object->SetColor(file_color(*body.color));
    }
    if (body.transparent) {
        object->SetTransparency(body.transparency);
    }
    if (look.color.isValid()) {
        object->SetColor(given_color(look.color));
    }
    if (look.opacity >= 0) {
        object->SetTransparency(qBound(0.0, 1.0 - look.opacity / 100.0, 0.95));   // 100 % is opaque
    }
    if (glassy) {
        object->SetTransparency(0.85);
    }
    // A face of its own, or of a feature that has a look. The names are asked of the kernel's own face, found by its place
    // in the order: a placed face moved back is not one the kernel knows.
    bool faces_given = false;
    for (auto it = graphics_.cbegin(); it != graphics_.cend() && !faces_given; ++it) {
        QStringView key(it.key());
        if (key.startsWith(QLatin1Char('~'))) {
            key = key.mid(1);
        }
        faces_given = (key.startsWith(QLatin1String("f:")) || key.startsWith(QLatin1String("p:"))) && key.mid(2).startsWith(uid)
                      && key.mid(2 + uid.size()).startsWith(QLatin1Char('|'));
    }
    if (!faces_given && (body.face_colors.empty() || look.color.isValid())) {
        return;   // nothing of its own on any face: the names need not be asked
    }
    TopExp_Explorer kernel(body.shape->occt(), TopAbs_FACE);
    for (TopExp_Explorer faces(geometry, TopAbs_FACE); faces.More() && kernel.More(); faces.Next(), kernel.Next()) {
        const std::vector<std::string> names = body.shape->names_of_face(kernel.Current());
        QStringList all;
        for (const std::string &name : names) {
            all << QString::fromStdString(name);
        }
        const NgGraphic face = faces_given ? face_look(graphics_, uid, path, all) : look;
        if (face.color.isValid()) {
            if (face.color != look.color) {
                object->SetCustomColor(faces.Current(), given_color(face.color));
            }
        } else {
            for (const std::string &name : names) {
                if (const auto own = body.face_colors.find(name); own != body.face_colors.end()) {
                    object->SetCustomColor(faces.Current(), file_color(own->second));
                    break;
                }
            }
        }
        if (glassy) {
            object->SetCustomTransparency(faces.Current(), 0.85);
        } else if (face.opacity >= 0 && face.opacity != look.opacity) {
            object->SetCustomTransparency(faces.Current(), qBound(0.0, 1.0 - face.opacity / 100.0, 0.95));
        }
    }
}

void NgViewer::preview_look(const QStringList &keys) {
    if (!initialized_) {
        return;
    }
    std::vector<TopoDS_Shape> shapes;
    for (const NgBody &body : shown_) {
        if (keys.isEmpty()) {
            break;
        }
        const QString uid = QString::fromStdString(body.uid);
        const QString path = QString::fromStdString(body.path);
        NgGraphics probe;
        for (const QString &key : keys) {
            probe[key].symbol = 1;   // a mark: the cascade says which faces the key reaches
        }
        const mitcad::geometry::Shape &shape = *body.shape;
        for (TopExp_Explorer it(shape.occt(), TopAbs_FACE); it.More(); it.Next()) {
            QStringList names;
            for (const std::string &name : shape.names_of_face(it.Current())) {
                names << QString::fromStdString(name);
            }
            if (face_look(probe, uid, path, names).symbol == 1) {
                TopoDS_Shape face = it.Current();
                if (const std::optional<gp_Trsf> trsf = placement(body)) {
                    face.Move(TopLoc_Location(*trsf));
                }
                shapes.push_back(face);
            }
        }
    }
    show_held(shapes, QStringList());
    occt_->view->Redraw();
}

QStringList NgViewer::bodies_with_feature_faces(const QString &feature) const {
    QStringList bodies;
    for (const NgBody &body : shown_) {
        const QString uid = QString::fromStdString(body.uid);
        if (bodies.contains(uid)) {
            continue;
        }
        const mitcad::geometry::Shape &shape = *body.shape;
        for (TopExp_Explorer it(shape.occt(), TopAbs_FACE); it.More() && !bodies.contains(uid); it.Next()) {
            for (const std::string &name : shape.names_of_face(it.Current())) {
                if (features_of_face_name(QString::fromStdString(name)).contains(feature)) {
                    bodies << uid;
                    break;
                }
            }
        }
    }
    return bodies;
}

void NgViewer::relook(const QSet<QString> &bodies) {
    if (!initialized_) {
        return;
    }
    for (std::size_t i = 0; i < occt_->shapes.size() && i < shown_.size(); ++i) {
        if (!bodies.contains(QString::fromStdString(shown_[i].uid))) {
            continue;
        }
        const Handle(AIS_ColoredShape) object = Handle(AIS_ColoredShape)::DownCast(occt_->shapes[i]);
        if (object.IsNull()) {
            continue;
        }
        object->ClearCustomAspects();
        object->UnsetTransparency();
        colour_body(object, shown_[i], object->Shape());
        occt_->context->Redisplay(object, false);
    }
    apply_selection_look();
    occt_->view->Redraw();
}

void NgViewer::set_see_through(const QSet<QString> &kept) {
    if (kept == kept_solid_) {
        return;
    }
    kept_solid_ = kept;
    QSet<QString> all;
    for (const NgBody &body : shown_) {
        all.insert(QString::fromStdString(body.uid));
    }
    relook(all);
}

QString NgViewer::body_name(const QString &uid) const {
    for (const NgBody &body : shown_) {
        if (QString::fromStdString(body.uid) == uid) {
            return QString::fromStdString(body.name);
        }
    }
    return uid;
}

int NgViewer::body_places(const QString &uid) const {
    int places = 0;
    for (const NgBody &body : shown_) {
        places += QString::fromStdString(body.uid) == uid ? 1 : 0;
    }
    return places;
}

// A wireframe element under a move. A plane's sheet is sized in pixels about an anchor: the anchor moves and only the
// turn goes into the object's location.
static void place_mark(const Handle(AIS_InteractiveContext) &context, const Handle(AIS_InteractiveObject) &object,
                       const gp_Pnt &anchor, const gp_Trsf &motion) {
    if (object->TransformPersistence().IsNull()) {
        context->SetLocation(object, TopLoc_Location(motion));
        return;
    }
    object->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_ZoomPers, anchor.Transformed(motion)));
    gp_Trsf turn = motion;
    turn.SetTranslationPart(gp_Vec());
    context->SetLocation(object, TopLoc_Location(turn));
}

void NgViewer::move_begin(const QSet<QString> &bodies, const QSet<QString> &tops, const MoveLimit *limit) {
    move_end();
    if (!initialized_ || (bodies.isEmpty() && tops.isEmpty())) {
        return;
    }
    Bnd_Box box;
    const Handle(NCollection_HSequence<Handle(AIS_InteractiveObject)>) held = new NCollection_HSequence<Handle(AIS_InteractiveObject)>();
    for (std::size_t i = 0; i < occt_->shapes.size() && i < shown_.size(); ++i) {
        const QString top = QString::fromStdString(shown_[i].path).section(QLatin1Char('/'), 0, 0);
        const bool wanted = tops.isEmpty() ? bodies.contains(QString::fromStdString(shown_[i].uid)) : tops.contains(top);
        if (!wanted) {
            continue;
        }
        const auto take = [&](const Handle(AIS_InteractiveObject) &object) {
            if (!object.IsNull() && occt_->context->IsDisplayed(object)) {
                occt_->moving.emplace_back(object, top);
                held->Append(object);
            }
        };
        const Handle(AIS_Shape) shape = Handle(AIS_Shape)::DownCast(occt_->shapes[i]);
        if (!shape.IsNull()) {
            BRepBndLib::Add(shape->Shape(), box);
        }
        take(occt_->shapes[i]);
        if (i < occt_->edge_sets.size()) {
            take(occt_->edge_sets[i]);
        }
        for (std::size_t k = 0; k < occt_->edge_lines.size() && k < occt_->line_owner.size(); ++k) {
            if (occt_->line_owner[k] == i) {
                take(occt_->edge_lines[k]);
            }
        }
    }
    if (held->IsEmpty() || box.IsVoid()) {
        occt_->moving.clear();
        return;
    }
    // The component's planes, axes and points go with it (a part in a part's own window has none of its own).
    for (const Handle(AIS_InteractiveObject) &object : occt_->construction) {
        const auto found = occt_->construction_top.find(object.get());
        if (found != occt_->construction_top.end() && !found->second.isEmpty() && tops.contains(found->second)) {
            const gp_Pnt anchor = object->TransformPersistence().IsNull() ? gp_Pnt() : object->TransformPersistence()->AnchorPoint();
            occt_->moving_marks.emplace_back(object, found->second, anchor);
        }
    }
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    move_pivot_ = gp_Pnt((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2);
    move_reach_ = std::max(1.0, gp_Pnt(x0, y0, z0).Distance(gp_Pnt(x1, y1, z1)) / 2);
    occt_->mover = new AIS_Manipulator();
    occt_->mover->SetPart(AIS_MM_Scaling, false);
    occt_->mover->SetPart(AIS_MM_TranslationPlane, false);
    if (limit != nullptr) {
        for (int axis = 0; axis < 3; ++axis) {
            occt_->mover->SetPart(axis, AIS_MM_Translation, limit->arrows[size_t(axis)]);
            occt_->mover->SetPart(axis, AIS_MM_Rotation, limit->rings[size_t(axis)]);
        }
    }
    move_frame_ = limit != nullptr ? limit->frame : gp_Ax2(move_pivot_, gp_Dir(0, 0, 1), gp_Dir(1, 0, 0));
    move_pivot_ = move_frame_.Location();
    occt_->mover->SetModeActivationOnDetection(true);
    occt_->mover->SetZoomPersistence(true);
    occt_->mover->SetSize(static_cast<float>(45 * devicePixelRatioF()));
    occt_->mover->Attach(held, AIS_Manipulator::OptionsForAttach().SetAdjustPosition(false).SetAdjustSize(false).SetEnableModes(true));
    occt_->mover->SetPosition(move_frame_);
    occt_->context->SetZLayer(occt_->mover, Graphic3d_ZLayerId_Topmost);
    occt_->context->Redisplay(occt_->mover, false);
    occt_->context->ClearSelected(false);
    display_constraint_marks();   // they would stay behind while the component moves
    clear_picks();   // the marks of picked faces would stay behind at the old place
    apply_selection_look();
    occt_->view->Redraw();
}

void NgViewer::move_end() {
    move_dragging_handle_ = false;
    if (!initialized_) {
        return;
    }
    if (!occt_->mover.IsNull()) {
        occt_->mover->DeactivateCurrentMode();
        occt_->mover->Detach();
        occt_->context->Remove(occt_->mover, false);
        occt_->mover.Nullify();
    }
    for (const auto &[object, top] : occt_->moving) {
        occt_->context->SetLocation(object, TopLoc_Location());
    }
    if (!occt_->moving.empty()) {
        for (const auto &[object, top, anchor] : occt_->moving_marks) {
            place_mark(occt_->context, object, anchor, gp_Trsf());
        }
        occt_->moving_marks.clear();
        occt_->moving.clear();
        display_constraint_marks();
        apply_selection_look();
        occt_->view->Redraw();
    }
}

void NgViewer::clear_freedom_marks() {
    if (!initialized_ || occt_->freedom_marks.empty()) {
        return;
    }
    for (const Handle(AIS_Manipulator) &mark : occt_->freedom_marks) {
        occt_->context->Remove(mark, false);
    }
    occt_->freedom_marks.clear();
    occt_->view->Redraw();
}

void NgViewer::show_freedom_marks(const std::vector<MoveLimit> &limits) {
    clear_freedom_marks();
    if (!initialized_) {
        return;
    }
    for (const MoveLimit &limit : limits) {
        Handle(AIS_Manipulator) mark = new AIS_Manipulator();
        mark->SetPart(AIS_MM_Scaling, false);
        mark->SetPart(AIS_MM_TranslationPlane, false);
        for (int axis = 0; axis < 3; ++axis) {
            mark->SetPart(axis, AIS_MM_Translation, limit.arrows[size_t(axis)]);
            mark->SetPart(axis, AIS_MM_Rotation, limit.rings[size_t(axis)]);
        }
        mark->SetZoomPersistence(true);
        mark->SetSize(static_cast<float>(45 * devicePixelRatioF()));
        mark->SetPosition(limit.frame);
        occt_->context->Display(mark, AIS_Shaded, -1, false);   // it draws in no other mode
        occt_->context->SetZLayer(mark, Graphic3d_ZLayerId_Topmost);
        occt_->freedom_marks.push_back(mark);
    }
    occt_->view->Redraw();
}

void NgViewer::move_handles(bool shown) {
    if (!initialized_ || occt_->mover.IsNull()) {
        return;
    }
    if (shown) {
        occt_->context->Display(occt_->mover, false);
    } else {
        occt_->context->Erase(occt_->mover, false);
    }
    occt_->view->Redraw();
}

void NgViewer::move_place(const gp_Trsf &motion) {
    if (!initialized_ || occt_->mover.IsNull()) {
        return;
    }
    for (const auto &[object, top] : occt_->moving) {
        occt_->context->SetLocation(object, TopLoc_Location(motion));
    }
    for (const auto &[object, top, anchor] : occt_->moving_marks) {
        place_mark(occt_->context, object, anchor, motion);
    }
    occt_->mover->SetPosition(move_frame_.Transformed(motion));
    occt_->context->Redisplay(occt_->mover, false);
    occt_->view->Redraw();
}

void NgViewer::move_place_each(const QHash<QString, gp_Trsf> &by_top) {
    if (!initialized_) {
        return;
    }
    for (std::size_t i = 0; i < occt_->shapes.size() && i < shown_.size(); ++i) {
        const QString top = QString::fromStdString(shown_[i].path).section(QLatin1Char('/'), 0, 0);
        const TopLoc_Location at = by_top.contains(top) ? TopLoc_Location(by_top.value(top)) : TopLoc_Location();
        occt_->context->SetLocation(occt_->shapes[i], at);
        if (i < occt_->edge_sets.size()) {
            occt_->context->SetLocation(occt_->edge_sets[i], at);
        }
        for (std::size_t k = 0; k < occt_->edge_lines.size() && k < occt_->line_owner.size(); ++k) {
            if (occt_->line_owner[k] == i) {
                occt_->context->SetLocation(occt_->edge_lines[k], at);
            }
        }
    }
    for (const auto &[object, top, anchor] : occt_->moving_marks) {
        place_mark(occt_->context, object, anchor, by_top.value(top));
    }
    occt_->view->Redraw();
}

QPointF NgViewer::move_on_screen(const gp_Pnt &point) const {
    Standard_Integer x = 0, y = 0;
    if (initialized_) {
        occt_->view->Convert(point.X(), point.Y(), point.Z(), x, y);
    }
    return QPointF(x / devicePixelRatioF(), y / devicePixelRatioF());
}

QSet<QString> NgViewer::tops_of_body(const QString &uid) const {
    QSet<QString> tops;
    for (const NgBody &body : shown_) {
        if (QString::fromStdString(body.uid) == uid && !body.path.empty()) {
            tops.insert(QString::fromStdString(body.path).section(QLatin1Char('/'), 0, 0));
        }
    }
    return tops;
}

void NgViewer::display_pending(bool fit) {
    if (!occt_->mover.IsNull()) {
        move_end();   // what the handles stand on is about to go
        emit move_cancelled();
    }
    clear_freedom_marks();
    for (const Handle(AIS_Shape) & shape : occt_->shapes) {
        occt_->context->Remove(shape, false);
    }
    for (const auto &old : occt_->body_markers) {
        occt_->context->Remove(old, false);
    }
    occt_->body_markers.clear();
    clear_picks();
    hover_element(nullptr);
    occt_->shapes.clear();
    occt_->shape_uids.clear();
    occt_->shape_paths.clear();
    for (const Handle(AIS_Shape) & wire : occt_->edge_sets) {
        occt_->context->Remove(wire, false);
    }
    occt_->edge_sets.clear();
    for (const Handle(AIS_Shape) &lines : occt_->edge_lines) {
        occt_->context->Remove(lines, false);
    }
    occt_->edge_lines.clear();
    occt_->line_owner.clear();

    QElapsedTimer watch;   // what a large design spends its time on goes to the log
    watch.start();
    qint64 names_ms = 0, edges_ms = 0, show_ms = 0, place_ms = 0, pick_ms = 0;
    mesh_ahead(pending_, gfx_);   // on all processors; displaying then finds the triangles there
    const qint64 mesh_ms = watch.elapsed();
    for (const NgBody &body : pending_) {
        const qint64 place_from = watch.elapsed();
        TopoDS_Shape geometry = body.shape->occt();
        if (const std::optional<gp_Trsf> trsf = placement(body)) {
            geometry = BRepBuilderAPI_Transform(geometry, *trsf, false);
        }
        place_ms += watch.elapsed() - place_from;
        const double sag = sag_of(gfx_, geometry);
        const NgGraphic look = body_look(graphics_, QString::fromStdString(body.uid), QString::fromStdString(body.path));
        const Handle(AIS_ColoredShape) object = new AIS_ColoredShape(geometry);
        if (look.width > 0 || look.line_type > 0 || look.edge_color.isValid()) {
            // The lines that draw the edges of the body: their colour, thickness and type.
            const Quantity_Color edge = look.edge_color.isValid()
                                            ? Quantity_Color(look.edge_color.redF(), look.edge_color.greenF(), look.edge_color.blueF(), Quantity_TOC_RGB)
                                            : Quantity_Color(Quantity_NOC_BLACK);
            const Handle(Prs3d_LineAspect) lines = new Prs3d_LineAspect(edge, Aspect_TOL_SOLID, look.width > 0 ? look.width : 1.0);
            lines->Aspect()->SetLinePattern(line_pattern(look.line_type));
            object->Attributes()->SetFaceBoundaryDraw(true);
            object->Attributes()->SetFaceBoundaryAspect(lines);
        } else {
            object->Attributes()->SetFaceBoundaryDraw(gfx_.edges_shown);
            object->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(occ_color(gfx_.edge), Aspect_TOL_SOLID, gfx_.edge_width));
        }
        const qint64 names_from = watch.elapsed();
        colour_body(object, body, geometry);
        names_ms += watch.elapsed() - names_from;
        {
            // The accuracy of the mesh and, when asked for, its triangles.
            const Handle(Prs3d_Drawer) &drawer = object->Attributes();
            set_isolines(object, gfx_, occ_color(gfx_.edge));
            drawer->SetTypeOfDeflection(Aspect_TOD_ABSOLUTE);
            drawer->SetMaximalChordialDeviation(sag);
            drawer->SetDeviationAngle(12.0 * 3.14159265358979323846 / 180.0);
            // Meshed ahead: the display would mesh every face again. A body with many faces left without triangles keeps
            // that on; a few faces that would not mesh do not (they would not mesh the second time either).
            int faces = 0, bare = 0;
            for (TopExp_Explorer face(geometry, TopAbs_FACE); face.More(); face.Next(), ++faces) {
                TopLoc_Location at;
                bare += BRep_Tool::Triangulation(TopoDS::Face(face.Current()), at).IsNull() ? 1 : 0;
            }
            drawer->SetAutoTriangulation(bare * 20 > faces);
            // A mesh body (STL: triangles with no surface under them) is shaded flat, a triangle at a time: its corners
            // are shared, and normals averaged across them round every sharp edge off.
            TopExp_Explorer first(geometry, TopAbs_FACE);
            if (first.More() && BRep_Tool::Surface(TopoDS::Face(first.Current())).IsNull()) {
                drawer->SetupOwnShadingAspect();
                drawer->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_PhongFacet);
            }
            if (gfx_.triangles_shown) {
                drawer->ShadingAspect()->Aspect()->SetEdgeOn();
                drawer->ShadingAspect()->Aspect()->SetEdgeColor(Quantity_Color(0.45, 0.45, 0.45, Quantity_TOC_sRGB));
            }
        }
        if (gfx_.edges_shown && gfx_.edges_mode != QLatin1String("all")) {
            // The edges drawn by hand, so that the smooth ones can be left out or weaker. Their lines lie on the
            // faces, which stand a little back.
            object->Attributes()->SetFaceBoundaryDraw(false);
            occt_->context->SetPolygonOffsets(object, Aspect_POM_Fill, 1.0, 1.0, false);
            TopoDS_Compound sharp, smooth;
            const qint64 edges_from = watch.elapsed();
            split_edges(geometry, sharp, smooth);
            edges_ms += watch.elapsed() - edges_from;
            const QColor line_q = look.edge_color.isValid() ? look.edge_color : gfx_.edge;
            const double width = look.width > 0 ? look.width : gfx_.edge_width;
            const auto add_lines = [&](const TopoDS_Shape &edges, const QColor &color) {
                const Handle(AIS_Shape) lines = new AIS_Shape(edges);
                lines->SetDisplayMode(AIS_WireFrame);
                lines->SetColor(occ_color(color));
                lines->SetWidth(width);
                occt_->context->Display(lines, false);
                occt_->context->Deactivate(lines);   // lines are not picked, the body under them is
                occt_->edge_lines.push_back(lines);
                occt_->line_owner.push_back(occt_->shapes.size());
            };
            add_lines(sharp, line_q);
            if (gfx_.edges_mode == QLatin1String("half")) {
                // The classic half visible: half the edge colour, half the colour of the body.
                const QColor body_q = look.color.isValid() ? look.color
                                      : body.color ? QColor::fromRgbF((*body.color)[0], (*body.color)[1], (*body.color)[2])
                                                   : gfx_.body;
                add_lines(smooth, QColor::fromRgbF((line_q.redF() + body_q.redF()) / 2, (line_q.greenF() + body_q.greenF()) / 2,
                                                   (line_q.blueF() + body_q.blueF()) / 2));
            }
        }
        if (gfx_.vertices_shown) {
            TopoDS_Compound points;
            BRep_Builder builder;
            builder.MakeCompound(points);
            for (TopExp_Explorer it(geometry, TopAbs_VERTEX); it.More(); it.Next()) {
                builder.Add(points, it.Current());
            }
            const Handle(AIS_Shape) marks = new AIS_Shape(points);
            marks->SetDisplayMode(AIS_WireFrame);
            marks->SetColor(occ_color(gfx_.edge));
            marks->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_O_POINT, occ_color(gfx_.edge), 1.0));
            occt_->context->Display(marks, false);
            occt_->context->Deactivate(marks);
            occt_->edge_lines.push_back(marks);
            occt_->line_owner.push_back(occt_->shapes.size());
        }
        const qint64 show_from = watch.elapsed();
        occt_->context->Display(object, false);
        show_ms += watch.elapsed() - show_from;
        // Pick faces and edges, not the shape as a whole: the sketch and the features work on them.
        const qint64 pick_from = watch.elapsed();
        occt_->context->Deactivate(object);
        occt_->context->Activate(object, AIS_Shape::SelectionMode(TopAbs_FACE));
        occt_->context->Activate(object, AIS_Shape::SelectionMode(TopAbs_EDGE));
        occt_->context->Activate(object, AIS_Shape::SelectionMode(TopAbs_VERTEX));
        pick_ms += watch.elapsed() - pick_from;
        if (hidden_by_kind(body)) {
            occt_->context->Erase(object, false);   // kept in its place among the shown ones, neither drawn nor picked
            for (std::size_t k = 0; k < occt_->line_owner.size(); ++k) {
                if (occt_->line_owner[k] == occt_->shapes.size()) {
                    occt_->context->Erase(occt_->edge_lines[k], false);
                }
            }
        }
        occt_->shapes.push_back(object);
        occt_->shape_uids.push_back(body.uid);
        occt_->shape_paths.push_back(body.path);

        // The Hidden Lines overlay: the same shape as black lines over
        // the shading, on OCCT's top layer so it never sinks into it.
        const Handle(AIS_Shape) wire = new AIS_Shape(geometry);
        wire->SetDisplayMode(AIS_WireFrame);
        wire->SetColor(Quantity_Color(Quantity_NOC_BLACK));
        set_isolines(wire, gfx_, Quantity_Color(Quantity_NOC_BLACK));
        wire->SetZLayer(Graphic3d_ZLayerId_Top);
        {
            // The same accuracy as the shading, from the same triangles: left to itself it meshed every body once more
            // (a minute and a half on a mould of 500 bodies).
            const Handle(Prs3d_Drawer) &lines = wire->Attributes();
            lines->SetTypeOfDeflection(Aspect_TOD_ABSOLUTE);
            lines->SetMaximalChordialDeviation(sag);
            lines->SetDeviationAngle(12.0 * 3.14159265358979323846 / 180.0);
            lines->SetAutoTriangulation(object->Attributes()->IsAutoTriangulation());
        }
        occt_->edge_sets.push_back(wire);
        if (style_ == Style::HiddenLines && !hidden_by_kind(body)) {
            occt_->context->Display(wire, false);
            occt_->context->Deactivate(wire);   // lines are not picked, the body under them is
        }
    }
    shown_ = std::move(pending_);
    pending_.clear();
    const qint64 bodies_ms = watch.elapsed();

    if (!occt_->shapes.empty()) {
        if (fit) {
            occt_->view->FitAll();
        }
        occt_->view->ZFitAll();
    }
    display_context();        // the product's other bodies, when the part is edited in its context
    display_datum_planes();   // after the fit: the squares are sized by it
    apply_selection_look();   // the selection survives a redisplay
    occt_->view->Redraw();
    if (watch.elapsed() > 1000) {
        log_line(QStringLiteral("display: %1 bodies in %2 ms (mesh %3, face names %4, edge split %5, shading %6, placing %7, picking %8, after %9)")
                     .arg(shown_.size()).arg(watch.elapsed()).arg(mesh_ms).arg(names_ms).arg(edges_ms).arg(show_ms).arg(place_ms).arg(pick_ms)
                     .arg(watch.elapsed() - bodies_ms));
    }
    if (!occt_->section_clip.IsNull()) {
        draw_section();
        hatch_section();
    }
}

// Diagnostics (CADCAT_PICK_PROBE=<file>): picks over a grid of points and writes which face or edge each
// point hit, with a sample point, so a body's pickable faces can be counted without a mouse.
void NgViewer::probe_picks(const QString &path) {
    if (!initialized_) {
        return;
    }
    QMap<QString, QPoint> samples;
    QMap<QString, int> counts;
    const double k = devicePixelRatioF();
    for (int y = 4; y < height() * k; y += 12) {
        for (int x = 4; x < width() * k; x += 12) {
            occt_->context->MoveTo(x, y, occt_->view, false);
            QString key = QStringLiteral("none");
            if (occt_->context->HasDetected()) {
                key = QStringLiteral("other");
                const Handle(StdSelect_BRepOwner) owner =
                    Handle(StdSelect_BRepOwner)::DownCast(occt_->context->DetectedOwner());
                for (size_t i = 0; i < occt_->shapes.size(); ++i) {
                    if (occt_->context->DetectedInteractive() == occt_->shapes[i] && !owner.IsNull()
                        && owner->HasShape()) {
                        const bool is_face = owner->Shape().ShapeType() == TopAbs_FACE;
                        TopTools_IndexedMapOfShape all;
                        TopExp::MapShapes(occt_->shapes[i]->Shape(), is_face ? TopAbs_FACE : TopAbs_EDGE, all);
                        key = QStringLiteral("%1 %2").arg(is_face ? "face" : "edge").arg(all.FindIndex(owner->Shape()));
                    }
                }
            }
            counts[key] += 1;
            if (!samples.contains(key)) {
                samples.insert(key, QPoint(x, y));
            }
        }
    }
    occt_->context->ClearDetected(false);
    QFile log(path);
    if (log.open(QIODevice::WriteOnly | QIODevice::Text)) {
        for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
            log.write(QStringLiteral("%1: %2 points, e.g. %3,%4").arg(it.key()).arg(it.value())
                          .arg(samples[it.key()].x()).arg(samples[it.key()].y()).toUtf8() + '\n');
        }
    }
}

NgViewer::Preselection NgViewer::preselection() const {
    Preselection held;
    held.picks = picked_names(true);
    held.constructions = chosen_;
    if (held.constructions.isEmpty() && selected_uid_.startsWith(QLatin1String("datum:"))) {
        held.constructions << selected_uid_.mid(6);
    } else if (held.constructions.isEmpty() && selected_uid_.startsWith(QLatin1String("construct:"))
               && !selected_uid_.startsWith(QLatin1String("construct:ctx:"))) {
        held.constructions << selected_uid_.mid(10);
    }
    return held;
}

void NgViewer::light_many(const QStringList &bodies, const QStringList &constructions) {
    if (!bodies.isEmpty()) {
        select_bodies(bodies);
    }
    chosen_ = constructions;
    if (initialized_) {
        apply_selection_look();
        apply_construction_look();
        occt_->context->UpdateCurrentViewer();
    }
}

void NgViewer::clear_held() {
    held_wire_.clear();
    if (!initialized_) {
        return;
    }
    for (const auto &marker : occt_->held) {
        occt_->context->Remove(marker, false);
    }
    occt_->held.clear();
    apply_construction_look();
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::set_held(const QJsonValue &definition) {
    if (!initialized_) {
        return;
    }
    // the shapes are looked up now, before the command changes (and hides) anything
    std::vector<TopoDS_Shape> shapes;
    QStringList wire;
    const auto body_of = [this](const QString &uid) -> const NgBody * {
        for (const NgBody &body : shown_) {
            if (QString::fromStdString(body.uid) == uid) {
                return &body;
            }
        }
        return nullptr;
    };
    const auto placed = [this](const NgBody &body, TopoDS_Shape shape) {
        if (const std::optional<gp_Trsf> trsf = placement(body)) {
            shape.Move(TopLoc_Location(*trsf));
        }
        return shape;
    };
    const std::function<void(const QJsonValue &)> walk = [&](const QJsonValue &value) {
        if (value.isArray()) {
            for (const QJsonValue &item : value.toArray()) {
                walk(item);
            }
            return;
        }
        if (value.isString()) {
            static const QRegularExpression element(QStringLiteral("^F\\d+(:(start|end))?$"));
            if (element.match(value.toString()).hasMatch()) {
                wire << value.toString() << value.toString().section(QLatin1Char(':'), 0, 0);
            }
            return;
        }
        if (!value.isObject()) {
            return;
        }
        const QJsonObject object = value.toObject();
        if (const QString light = object.value(QStringLiteral("light")).toString(); !light.isEmpty()) {
            wire << light;
        }
        const NgBody *body = body_of(object.value(QStringLiteral("body")).toString());
        if (body != nullptr) {
            const mitcad::geometry::Shape &shape = *body->shape;
            bool part = false;
            const auto faces = [&](const QString &name) {
                part = true;
                for (const int i : shape.find_faces(name.toStdString())) {
                    shapes.push_back(placed(*body, shape.face(i)));
                }
            };
            const auto edges = [&](const QString &name) {
                part = true;
                for (const int i : shape.find_edges(name.toStdString())) {
                    shapes.push_back(placed(*body, shape.edge(i)));
                }
            };
            if (object.value(QStringLiteral("face")).isString()) {
                faces(object.value(QStringLiteral("face")).toString());
            }
            if (object.value(QStringLiteral("edge")).isString() && !object.value(QStringLiteral("edge")).toString().isEmpty()) {
                edges(object.value(QStringLiteral("edge")).toString());
            }
            for (const QJsonValue &name : object.value(QStringLiteral("faces")).toArray()) {
                faces(name.toString());
            }
            for (const QJsonValue &name : object.value(QStringLiteral("edges")).toArray()) {
                edges(name.toString());
            }
            const QJsonArray middle = object.value(QStringLiteral("near")).toArray();
            if (middle.size() == 3 && !object.value(QStringLiteral("edge")).isString()) {
                // an edge without a name: the one whose middle is there
                part = true;
                const gp_Pnt at(middle.at(0).toDouble(), middle.at(1).toDouble(), middle.at(2).toDouble());
                double best = 0.5;
                TopoDS_Shape found;
                for (TopExp_Explorer it(shape.occt(), TopAbs_EDGE); it.More(); it.Next()) {
                    if (BRep_Tool::Degenerated(TopoDS::Edge(it.Current()))) {
                        continue;
                    }
                    const BRepAdaptor_Curve curve(TopoDS::Edge(it.Current()));
                    const double apart = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())).Distance(at);
                    if (apart < best) {
                        best = apart;
                        found = it.Current();
                    }
                }
                if (!found.IsNull()) {
                    shapes.push_back(placed(*body, found));
                }
            }
            if (!part && !object.contains(QStringLiteral("vertex"))) {
                shapes.push_back(placed(*body, shape.occt()));   // the surface taken whole
            }
        }
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (it.key() != QLatin1String("body") && it.key() != QLatin1String("participants")) {
                walk(it.value());
            }
        }
    };
    walk(definition);
    show_held(shapes, wire);
}

void NgViewer::hold_finding(const QJsonObject &finding) {
    if (!initialized_) {
        return;
    }
    const auto corner = [&finding](const QString &key) {
        const QJsonArray a = finding.value(key).toArray();
        return gp_Pnt(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
    };
    Bnd_Box box;
    box.Add(corner(QStringLiteral("min")));
    box.Add(corner(QStringLiteral("max")));
    box.Enlarge(0.01);
    const QString uid = finding.value(QStringLiteral("body")).toString();
    const QString other = finding.value(QStringLiteral("other")).toObject().value(QStringLiteral("body")).toString();
    std::vector<TopoDS_Shape> shapes;
    for (const NgBody &body : shown_) {
        const QString mine = QString::fromStdString(body.uid);
        if (mine != uid && mine != other) {
            continue;
        }
        const mitcad::geometry::Shape &shape = *body.shape;
        std::vector<TopoDS_Shape> found;
        for (const QJsonValue &name : finding.value(QStringLiteral("faces")).toArray()) {
            for (const int i : shape.find_faces(name.toString().toStdString())) {
                found.push_back(shape.face(i));
            }
        }
        for (const QJsonValue &name : finding.value(QStringLiteral("edges")).toArray()) {
            for (const int i : shape.find_edges(name.toString().toStdString())) {
                found.push_back(shape.edge(i));
            }
        }
        if (found.empty()) {
            // free edges have no names: those that lie in the finding's box
            TopTools_IndexedDataMapOfShapeListOfShape faces_of;
            TopExp::MapShapesAndAncestors(shape.occt(), TopAbs_EDGE, TopAbs_FACE, faces_of);
            for (int i = 1; i <= faces_of.Extent(); ++i) {
                const TopoDS_Edge edge = TopoDS::Edge(faces_of.FindKey(i));
                if (faces_of(i).Size() != 1 || BRep_Tool::Degenerated(edge) || BRep_Tool::IsClosed(edge, TopoDS::Face(faces_of(i).First()))) {
                    continue;
                }
                const BRepAdaptor_Curve curve(edge);
                const gp_Pnt middle = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter()));
                if (!box.IsOut(middle)) {
                    found.push_back(edge);
                }
            }
        }
        for (TopoDS_Shape &one : found) {
            if (const std::optional<gp_Trsf> trsf = placement(body)) {
                one.Move(TopLoc_Location(*trsf));
            }
            shapes.push_back(one);
        }
    }
    show_held(shapes, QStringList());
}

QString NgViewer::feature_of_names(const QStringList &names) {
    static const QRegularExpression feature(QStringLiteral("^F([0-9]+):"));
    int best = -1;
    for (const QString &name : names) {
        const QRegularExpressionMatch match = feature.match(name);
        if (match.hasMatch()) {
            best = std::max(best, match.captured(1).toInt());
        }
    }
    return best < 0 ? QString() : QStringLiteral("F%1").arg(best);
}

bool NgViewer::feature_centre(const QString &uid, std::array<double, 3> &out) const {
    if (!initialized_ || uid.isEmpty()) {
        return false;
    }
    const std::string prefix = (uid + QLatin1Char(':')).toStdString();
    double total = 0.0;
    gp_XYZ sum(0, 0, 0);
    for (const NgBody &body : shown_) {
        const mitcad::geometry::Shape &shape = *body.shape;
        for (TopExp_Explorer it(shape.occt(), TopAbs_FACE); it.More(); it.Next()) {
            bool mine = false;
            for (const std::string &name : shape.names_of_face(it.Current())) {
                if (name.compare(0, prefix.size(), prefix) == 0) {
                    mine = true;
                    break;
                }
            }
            if (!mine) {
                continue;
            }
            GProp_GProps props;
            BRepGProp::SurfaceProperties(it.Current(), props);
            total += props.Mass();
            sum += props.CentreOfMass().XYZ() * props.Mass();
        }
    }
    if (total <= 0.0) {
        return false;
    }
    out = {sum.X() / total, sum.Y() / total, sum.Z() / total};
    return true;
}

bool NgViewer::hold_feature_faces(const QString &uid) {
    if (!initialized_ || uid.isEmpty()) {
        return false;
    }
    std::vector<TopoDS_Shape> shapes;
    const std::string prefix = (uid + QLatin1Char(':')).toStdString();
    for (const NgBody &body : shown_) {
        const mitcad::geometry::Shape &shape = *body.shape;
        for (TopExp_Explorer it(shape.occt(), TopAbs_FACE); it.More(); it.Next()) {
            bool mine = false;
            for (const std::string &name : shape.names_of_face(it.Current())) {
                if (name.compare(0, prefix.size(), prefix) == 0) {
                    mine = true;
                    break;
                }
            }
            if (mine) {
                TopoDS_Shape face = it.Current();
                if (const std::optional<gp_Trsf> trsf = placement(body)) {
                    face.Move(TopLoc_Location(*trsf));
                }
                shapes.push_back(face);
            }
        }
    }
    if (shapes.empty()) {
        return false;
    }
    show_held(shapes, QStringList());
    return true;
}

void NgViewer::show_held(const std::vector<TopoDS_Shape> &shapes, const QStringList &wire) {
    for (const auto &marker : occt_->held) {
        occt_->context->Remove(marker, false);
    }
    occt_->held.clear();
    held_wire_ = wire;
    const Quantity_Color red(0.90, 0.20, 0.10, Quantity_TOC_RGB);
    for (const TopoDS_Shape &shape : shapes) {
        const Handle(AIS_Shape) marker = new AIS_Shape(shape);
        marker->SetColor(red);
        const bool solid = shape.ShapeType() == TopAbs_EDGE;
        if (solid) {
            marker->SetDisplayMode(AIS_WireFrame);
            marker->SetWidth(4.0);
            marker->SetZLayer(Graphic3d_ZLayerId_Top);
        } else {
            marker->SetDisplayMode(AIS_Shaded);
            marker->SetTransparency(0.55);
        }
        occt_->context->Display(marker, false);
        occt_->context->Deactivate(marker);
        if (!solid) {
            occt_->context->SetPolygonOffsets(marker, Aspect_POM_Fill, -1.5, -1.5, false);
        }
        occt_->held.push_back(marker);
    }
    apply_construction_look();
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::replay(const PickedName &pick) {
    replayed_ = {pick};
    emit element_picked(pick.body, pick.kind == QLatin1String("free_edge") ? QStringLiteral("edge") : pick.kind, 0, QString());
    replayed_.clear();
}

void fill_round_axis(const TopoDS_Shape &shape, NgViewer::PickInfo &info);

void NgViewer::set_axis_hover(bool on) {
    axis_hover_ = on;
    if (!on && initialized_ && !occt_->hover_axis.IsNull()) {
        occt_->context->Remove(occt_->hover_axis, false);
        occt_->hover_axis.Nullify();
        occt_->context->UpdateCurrentViewer();
    }
}

int NgViewer::detected_datum() const {
    if (!occt_->context->HasDetected()) {
        return -1;
    }
    const Handle(SelectMgr_SelectableObject) hit = occt_->context->DetectedInteractive();
    for (size_t k = 0; k < occt_->datum_keys.size() && 2 * k < occt_->datums.size(); ++k) {
        if (occt_->datums[2 * k] == hit) {
            return static_cast<int>(k);
        }
    }
    return -1;
}

bool NgViewer::under_datum() const {
    // While a plane is awaited the plane wins: its square lies over the edges and corners of a body round the origin.
    return !plane_hover_ && detected_datum() >= 0
           && (!owner_of_kind(occt_->context, TopAbs_VERTEX).IsNull() || !owner_of_kind(occt_->context, TopAbs_EDGE).IsNull());
}

namespace {

// A mesh body (STL) is one face without a surface: it has triangles but no vertices to pick. The corner of the triangle
// under the cursor that lies nearest to where the ray meets it, as a vertex (with its node's number); false when `face`
// is no such face or the ray misses it. One vertex per node, so that the same node clicked again is the same element.
bool mesh_node_at(const TopoDS_Shape &face, const Handle(V3d_View) &view, int x, int y, TopoDS_Shape &vertex, int &number) {
    if (face.IsNull() || face.ShapeType() != TopAbs_FACE || !BRep_Tool::Surface(TopoDS::Face(face)).IsNull()) {
        return false;
    }
    TopLoc_Location location;
    const Handle(Poly_Triangulation) mesh = BRep_Tool::Triangulation(TopoDS::Face(face), location);
    if (mesh.IsNull()) {
        return false;
    }
    Standard_Real px = 0, py = 0, pz = 0, vx = 0, vy = 0, vz = 1;
    view->ConvertWithProj(x, y, px, py, pz, vx, vy, vz);
    const gp_Trsf trsf = location.Transformation();
    const gp_XYZ origin(px, py, pz), along(vx, vy, vz), forward = view->Camera()->Direction().XYZ();
    double nearest = 1e300;
    for (int t = 1; t <= mesh->NbTriangles(); ++t) {
        int n[3];
        mesh->Triangle(t).Get(n[0], n[1], n[2]);
        gp_XYZ c[3];
        for (int i = 0; i < 3; ++i) {
            c[i] = mesh->Node(n[i]).Transformed(trsf).XYZ();
        }
        // Moller-Trumbore: where the ray through the screen crosses the triangle.
        const gp_XYZ e1 = c[1] - c[0], e2 = c[2] - c[0], h = along.Crossed(e2);
        const double det = e1.Dot(h);
        if (std::abs(det) < 1e-12) {
            continue;
        }
        const gp_XYZ s = origin - c[0];
        const double u = s.Dot(h) / det;
        const gp_XYZ q = s.Crossed(e1);
        const double v = along.Dot(q) / det;
        if (u < -1e-9 || v < -1e-9 || u + v > 1.0 + 1e-9) {
            continue;
        }
        const gp_XYZ hit = origin + along * (e2.Dot(q) / det);
        const double depth = hit.Dot(forward);   // the smallest is in front
        if (depth >= nearest) {
            continue;
        }
        nearest = depth;
        int corner = 0;
        for (int i = 1; i < 3; ++i) {
            if ((c[i] - hit).SquareModulus() < (c[corner] - hit).SquareModulus()) {
                corner = i;
            }
        }
        number = n[corner];
    }
    if (nearest == 1e300) {
        // Just past the outline (a click right on a corner): the node nearest on the screen, of two on one spot the front one.
        double closest = 1e300, front = 1e300;
        for (int i = 1; i <= mesh->NbNodes(); ++i) {
            const gp_Pnt p = mesh->Node(i).Transformed(trsf);
            Standard_Integer sx = 0, sy = 0;
            view->Convert(p.X(), p.Y(), p.Z(), sx, sy);
            const double away = double(sx - x) * (sx - x) + double(sy - y) * (sy - y);
            const double depth = p.XYZ().Dot(forward);
            if (away < closest - 0.5 || (away <= closest + 0.5 && depth < front)) {
                closest = std::min(closest, away);
                front = depth;
                number = i;
            }
        }
        if (closest == 1e300) {
            return false;
        }
    }
    static std::map<std::pair<const void *, int>, std::pair<gp_Pnt, TopoDS_Shape>> made;
    const gp_Pnt at = mesh->Node(number).Transformed(trsf);
    auto &kept = made[{static_cast<const void *>(mesh.get()), number}];
    if (kept.second.IsNull() || kept.first.Distance(at) > 1e-9) {
        kept = {at, BRepBuilderAPI_MakeVertex(at).Vertex()};
    }
    vertex = kept.second;
    return true;
}

}  // namespace

void NgViewer::hover_element(const QPoint *at, bool of_chain_kind) {
    if (!initialized_) {
        return;
    }
    TopoDS_Shape found;
    if (at != nullptr) {
        occt_->context->MoveTo(qRound(at->x() * devicePixelRatioF()), qRound(at->y() * devicePixelRatioF()), occt_->view, false);
        Handle(StdSelect_BRepOwner) owner;
        if (of_chain_kind && mixed_picking_) {
            owner = owner_by_priority(occt_->context);
        } else if (of_chain_kind && !occt_->picks.empty()) {
            owner = owner_of_kind(occt_->context, occt_->picks.front().shape.ShapeType());
        } else if (under_datum()) {
            owner = owner_by_priority_below_face(occt_->context);
        } else if (const Handle(StdSelect_BRepOwner) vertex = vertex_in_front(occt_->context, occt_->shapes); !vertex.IsNull()) {
            owner = vertex;
        } else if (occt_->context->HasDetected()) {
            owner = Handle(StdSelect_BRepOwner)::DownCast(occt_->context->DetectedOwner());
        }
        if (!owner.IsNull() && owner->HasShape()) {
            const bool body = std::any_of(occt_->shapes.begin(), occt_->shapes.end(),
                                          [&owner](const Handle(AIS_Shape) &shape) { return shape == owner->Selectable(); });
            const TopAbs_ShapeEnum type = owner->Shape().ShapeType();
            if (body && (type == TopAbs_FACE || type == TopAbs_EDGE || type == TopAbs_VERTEX)) {
                found = owner->Shape();
            }
        }
        occt_->context->ClearDetected(false);
        // Measuring, a mesh is picked by its vertices.
        TopoDS_Shape node;
        int number = 0;
        if (measure_picking_ && mesh_node_at(found, occt_->view, qRound(at->x() * devicePixelRatioF()), qRound(at->y() * devicePixelRatioF()), node, number)) {
            found = node;
        }
    }
    // what is picked already is lit as picked
    for (const auto &pick : occt_->picks) {
        if (!found.IsNull() && pick.shape.IsSame(found)) {
            found.Nullify();
        }
    }
    if (found.IsNull() ? occt_->hover_shape.IsNull() : (!occt_->hover_shape.IsNull() && found.IsSame(occt_->hover_shape))) {
        if (!found.IsNull()) {
            setCursor(Qt::PointingHandCursor);
        }
        return;
    }
    if (!occt_->hover_marker.IsNull()) {
        occt_->context->Remove(occt_->hover_marker, false);
        occt_->hover_marker.Nullify();
    }
    if (!occt_->hover_axis.IsNull()) {
        occt_->context->Remove(occt_->hover_axis, false);
        occt_->hover_axis.Nullify();
    }
    occt_->hover_shape = found;
    if (axis_hover_ && !found.IsNull() && found.ShapeType() == TopAbs_FACE) {
        PickInfo round;
        fill_round_axis(found, round);
        if (round.has_axis) {
            const gp_Pnt origin(round.axis_origin[0], round.axis_origin[1], round.axis_origin[2]);
            const gp_Vec direction(round.axis_direction[0], round.axis_direction[1], round.axis_direction[2]);
            const gp_Pnt from = origin.Translated(direction * (round.axis_t0 - 10.0));
            const gp_Pnt to = origin.Translated(direction * (round.axis_t1 + 10.0));
            if (from.Distance(to) > 1e-6) {
                const Handle(AIS_Shape) line = new AIS_Shape(BRepBuilderAPI_MakeEdge(from, to).Edge());
                line->SetColor(Quantity_Color(0.15, 0.35, 0.95, Quantity_TOC_RGB));
                line->SetDisplayMode(AIS_WireFrame);
                line->SetWidth(2.0);
                line->Attributes()->WireAspect()->Aspect()->SetLinePattern(line_pattern(4));   // dash-dot
                line->SetZLayer(Graphic3d_ZLayerId_Top);
                occt_->hover_axis = line;
                occt_->context->Display(line, false);
                occt_->context->Deactivate(line);
            }
        }
    }
    if (!found.IsNull()) {
        const Quantity_Color under(1.00, 0.45, 0.00, Quantity_TOC_RGB);   // as a wireframe element under the cursor
        const TopAbs_ShapeEnum type = found.ShapeType();
        if (type == TopAbs_VERTEX) {
            const Handle(AIS_Point) dot = new AIS_Point(new Geom_CartesianPoint(BRep_Tool::Pnt(TopoDS::Vertex(found))));
            dot->SetColor(under);
            dot->SetMarker(Aspect_TOM_BALL);
            dot->Attributes()->PointAspect()->SetScale(4.0);
            dot->SetZLayer(Graphic3d_ZLayerId_Top);
            occt_->hover_marker = dot;
        } else {
            const Handle(AIS_Shape) shape = new AIS_Shape(found);
            shape->SetColor(under);
            if (type == TopAbs_FACE) {
                shape->SetDisplayMode(AIS_Shaded);
                shape->SetTransparency(0.65);
            } else {
                shape->SetDisplayMode(AIS_WireFrame);
                shape->SetWidth(4.0);
                shape->SetZLayer(Graphic3d_ZLayerId_Top);
            }
            occt_->hover_marker = shape;
        }
        occt_->context->Display(occt_->hover_marker, false);
        occt_->context->Deactivate(occt_->hover_marker);
        if (type == TopAbs_FACE) {
            occt_->context->SetPolygonOffsets(occt_->hover_marker, Aspect_POM_Fill, -2.0, -2.0, false);
        }
        setCursor(Qt::PointingHandCursor);
    } else if (hover_construct_.isEmpty() && cursor().shape() == Qt::PointingHandCursor) {
        unsetCursor();
    }
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::clear_picks() {
    if (!initialized_) {
        return;
    }
    for (const auto &pick : occt_->picks) {
        occt_->context->Remove(pick.marker, false);
    }
    occt_->picks.clear();
}

void NgViewer::select_bodies(const QStringList &uids, const QString &within) {
    select_body(uids.isEmpty() ? QString() : uids.first());
    selected_more_ = uids.mid(1);
    selected_within_ = within;   // after select_body, which lights every placement
    apply_selection_look();
}

void NgViewer::reframe_on(const QString &uid) {
    if (!initialized_) {
        return;
    }
    Bnd_Box box;
    for (size_t i = 0; i < occt_->shapes.size() && i < occt_->shape_uids.size(); ++i) {
        if (QString::fromStdString(occt_->shape_uids[i]) == uid && !occt_->shapes[i].IsNull()) {
            BRepBndLib::Add(occt_->shapes[i]->Shape(), box);
        }
    }
    if (!box.IsVoid()) {
        occt_->view->FitAll(box);
        occt_->view->ZFitAll();
        sync_datum_planes();
    }
}

void NgViewer::select_body(const QString &uid) {
    selected_more_.clear();
    selected_within_.clear();
    selected_uid_ = uid;
    if ((QGuiApplication::keyboardModifiers() & Qt::ControlModifier) == 0) {
        clear_picks();   // with Ctrl held the elements picked so far stay with the one added
    }
    apply_selection_look();
}

void NgViewer::apply_selection_look() {
    if (!initialized_) {
        return;
    }
    // The selected body: a translucent orange copy over it (the body's own colour is never touched,
    // taking a colour off an object with a material crashed OCCT).
    for (const auto &old : occt_->body_markers) {
        occt_->context->Remove(old, false);
    }
    occt_->body_markers.clear();
    // While something is being moved the handles say what is chosen: a marker would stay behind at the old place.
    for (size_t i = 0; occt_->moving.empty() && i < occt_->shapes.size(); ++i) {
        const QString shape_uid = QString::fromStdString(occt_->shape_uids[i]);
        if (shape_uid.isEmpty() || (shape_uid != selected_uid_ && !selected_more_.contains(shape_uid))
            || !runs_through(occt_->shape_paths[i], selected_within_) || !occt_->context->IsDisplayed(occt_->shapes[i])) {
            continue;
        }
        const Handle(AIS_Shape) marker = new AIS_Shape(occt_->shapes[i]->Shape());
        marker->SetDisplayMode(AIS_Shaded);
        marker->SetColor(occ_color(gfx_.selected));
        marker->SetTransparency(0.45);
        occt_->context->Display(marker, false);
        occt_->context->Deactivate(marker);
        occt_->context->SetPolygonOffsets(marker, Aspect_POM_Fill, -2.0, -2.0, false);
        occt_->body_markers.push_back(marker);
    }
    // The datums: sheet at 2k, its border at 2k + 1, the plane named by datum_keys[k].
    for (size_t k = 0; k < occt_->datum_keys.size() && 2 * k + 1 < occt_->datums.size(); ++k) {
        const bool picked =
            selected_uid_ == QStringLiteral("datum:") + QString::fromStdString(occt_->datum_keys[k]);
        const bool hovered = static_cast<int>(k) == hover_datum_;
        occt_->context->SetTransparency(occt_->datums[2 * k], picked ? 0.45 : hovered ? 0.6 : 0.85, false);
        occt_->context->SetWidth(occt_->datums[2 * k + 1], picked ? 3.5 : hovered ? 3.0 : 1.0, false);
    }
    apply_construction_look();
    occt_->context->UpdateCurrentViewer();
}

// The selected point, plane or axis of the part (the tree picked its row) is drawn heavier and in red; the others as made.
void NgViewer::apply_construction_look() {
    // A body of the assembly around the part, picked or chosen in the tree: orange; the others as they are drawn.
    for (size_t k = 0; k < occt_->context_shapes.size() && k < occt_->context_names.size(); ++k) {
        const bool picked = selected_uid_ == QStringLiteral("ctxbody:") + occt_->context_names[k];
        occt_->context->SetColor(occt_->context_shapes[k], picked ? occ_color(gfx_.selected)
                                                                  : Quantity_Color(0.62, 0.65, 0.72, Quantity_TOC_RGB), false);
        occt_->context->SetTransparency(occt_->context_shapes[k], picked ? 0.3 : 0.55, false);
    }
    const Quantity_Color ink(0.95, 0.62, 0.10, Quantity_TOC_RGB);
    const Quantity_Color chosen(0.90, 0.20, 0.10, Quantity_TOC_RGB);
    const Quantity_Color under(1.00, 0.45, 0.00, Quantity_TOC_RGB);
    for (size_t k = 0; k < occt_->construction.size() && k < occt_->construction_uid.size() && k < occt_->construction_part.size(); ++k) {
        const bool selected = selected_uid_ == QStringLiteral("construct:") + occt_->construction_uid[k] || chosen_.contains(occt_->construction_uid[k])
                              || held_wire_.contains(occt_->construction_uid[k]);
        const bool hovered = hover_construct_ == occt_->construction_uid[k];
        const bool picked = selected || hovered;   // lit: under the cursor, or chosen
        const Quantity_Color &lit = selected ? chosen : under;
        const bool endpoint = k < occt_->construction_look.size() && occt_->construction_look[k].endpoint;
        const Handle(AIS_InteractiveObject) &object = occt_->construction[k];
        const Quantity_Color base = k < occt_->construction_color.size() ? occt_->construction_color[k] : ink;
        switch (occt_->construction_part[k]) {
        case 0: {
            const Handle(AIS_Point) point = Handle(AIS_Point)::DownCast(object);
            if (!point.IsNull()) {
                point->SetColor(picked ? lit : base);
                const int own_symbol = k < occt_->construction_look.size() ? occt_->construction_look[k].symbol : 0;
                point->Attributes()->SetPointAspect(endpoint ? end_dot(picked ? lit : base, picked)
                                                             : point_mark(own_symbol > 0 ? own_symbol : 3, picked ? lit : base, picked ? 20.0 : 12.0));
                occt_->context->Redisplay(point, false);
            }
            break;
        }
        case 1:
            occt_->context->SetTransparency(object, picked ? 0.45 : (k < occt_->construction_look.size() ? occt_->construction_look[k].transparency : 0.8), false);
            break;
        case 2:
            occt_->context->SetColor(object, picked ? lit : base, false);
            occt_->context->SetWidth(object, picked ? 3.5 : (k < occt_->construction_look.size() && occt_->construction_look[k].width > 0 ? occt_->construction_look[k].width : 1.0), false);
            break;
        case 3:
            occt_->context->SetColor(object, picked ? lit : base, false);
            occt_->context->SetWidth(object, picked ? 4.0 : (k < occt_->construction_look.size() && occt_->construction_look[k].width > 0 ? occt_->construction_look[k].width : 1.5), false);
            break;
        case 4:
            occt_->context->SetWidth(object, picked ? 4.0 : 2.0, false);   // an axis system's axes keep their colours: only the width shows the pick
            break;
        default:
            break;
        }
    }
}

std::vector<TopoDS_Shape> NgViewer::picked_shapes() const {
    std::vector<TopoDS_Shape> out;
    for (const auto &pick : occt_->picks) {
        out.push_back(pick.shape);
    }
    return out;
}

void NgViewer::set_analysis(std::vector<Handle(AIS_InteractiveObject)> objects, bool cover) {
    if (occt_->context.IsNull()) {
        return;   // a view not drawn yet has nothing to add to
    }
    for (const Handle(AIS_InteractiveObject) &object : occt_->analysis_objects) {
        occt_->context->Remove(object, false);
    }
    occt_->analysis_objects = std::move(objects);
    // The bodies' shading off under a covering analysis (their edges stay as the analysis' outline), back after it.
    for (const Handle(AIS_Shape) &body : occt_->shapes) {
        if (cover && !occt_->analysis_objects.empty()) {
            occt_->context->SetDisplayMode(body, AIS_WireFrame, false);
        } else {
            occt_->context->UnsetDisplayMode(body, false);   // the view's own style again
        }
    }
    for (const Handle(AIS_InteractiveObject) &object : occt_->analysis_objects) {
        occt_->context->Display(object, object->HasDisplayMode() ? object->DisplayMode() : 0, -1, false);
        occt_->context->Deactivate(object);   // clicks go through to the model
        // a little in front of the faces it lies on; an object over everything says so itself (its own Z layer)
        occt_->context->SetPolygonOffsets(object, Aspect_POM_Fill, -1.0, -2.0, false);
    }
    occt_->context->UpdateCurrentViewer();
}

std::vector<TopoDS_Shape> NgViewer::box_shapes(const QSet<QString> &pieces) const {
    std::vector<TopoDS_Shape> out;
    for (size_t i = 0; i < occt_->shapes.size() && i < occt_->shape_uids.size(); ++i) {
        const QString piece = QString::fromStdString(occt_->shape_uids[i]) + QLatin1Char('|') + QString::fromStdString(occt_->shape_paths[i]);
        if (pieces.contains(piece) && !occt_->shapes[i].IsNull()) {
            out.push_back(occt_->shapes[i]->Shape());
        }
    }
    return out;
}

std::vector<TopoDS_Shape> NgViewer::box_shapes() const {
    std::vector<TopoDS_Shape> out;
    for (const Handle(AIS_Shape) &object : occt_->shapes) {
        const TopoDS_Shape body = object->Shape();
        bool wanted = occt_->picks.empty();
        for (const auto &pick : occt_->picks) {
            for (TopExp_Explorer part(body, pick.shape.ShapeType()); part.More() && !wanted; part.Next()) {
                wanted = part.Current().IsSame(pick.shape);
            }
        }
        if (wanted) {
            out.push_back(body);
        }
    }
    if (out.empty()) {
        // Picks that are no part of a body (the vertices of a mesh, a base plane): every body shown.
        for (const Handle(AIS_Shape) &object : occt_->shapes) {
            out.push_back(object->Shape());
        }
    }
    return out;
}

std::vector<std::array<double, 3>> NgViewer::picked_vertices() const {
    std::vector<std::array<double, 3>> out;
    for (const auto &pick : occt_->picks) {
        if (pick.shape.ShapeType() == TopAbs_VERTEX) {
            const gp_Pnt at = BRep_Tool::Pnt(TopoDS::Vertex(pick.shape));
            out.push_back({at.X(), at.Y(), at.Z()});
        }
    }
    return out;
}

bool NgViewer::toward_eye(std::array<double, 3> &eye) const {
    if (!initialized_) {
        return false;
    }
    const gp_Dir into = occt_->view->Camera()->Direction();
    eye = {-into.X(), -into.Y(), -into.Z()};
    return true;
}

bool NgViewer::screen_up(std::array<double, 3> &up) const {
    if (!initialized_) {
        return false;
    }
    const gp_Dir dir = occt_->view->Camera()->Up();
    up = {dir.X(), dir.Y(), dir.Z()};
    return true;
}

bool NgViewer::facing_normal(const std::array<double, 3> &eye, const std::array<double, 3> &from, const std::array<double, 3> &to,
                             std::array<double, 3> &normal) const {
    const gp_Vec line(gp_Pnt(from[0], from[1], from[2]), gp_Pnt(to[0], to[1], to[2]));
    const gp_Vec toward(eye[0], eye[1], eye[2]);
    if (line.Magnitude() < 1e-9 || toward.Magnitude() < 1e-9) {
        return false;
    }
    const double nearly = std::cos(15.0 * 3.14159265358979323846 / 180.0);
    double largest = 0;
    for (const auto &pick : occt_->picks) {
        if (pick.shape.ShapeType() != TopAbs_EDGE) {
            continue;
        }
        for (const Handle(AIS_Shape) &shown : occt_->shapes) {
            if (shown.IsNull()) {
                continue;
            }
            TopTools_IndexedMapOfShape edges;
            TopExp::MapShapes(shown->Shape(), TopAbs_EDGE, edges);
            if (!edges.Contains(pick.shape)) {
                continue;
            }
            for (TopExp_Explorer it(shown->Shape(), TopAbs_FACE); it.More(); it.Next()) {
                const TopoDS_Face face = TopoDS::Face(it.Current());
                const BRepAdaptor_Surface surface(face);
                if (surface.GetType() != GeomAbs_Plane) {
                    continue;
                }
                const gp_Dir n = surface.Plane().Axis().Direction();
                if (std::abs(gp_Vec(n).Dot(line.Normalized())) > 0.01 || std::abs(gp_Vec(n).Dot(toward.Normalized())) < nearly) {
                    continue;
                }
                GProp_GProps props;
                BRepGProp::SurfaceProperties(face, props);
                if (props.Mass() > largest) {
                    largest = props.Mass();
                    normal = {n.X(), n.Y(), n.Z()};
                }
            }
        }
    }
    return largest > 0;
}

bool NgViewer::shown_center(const QStringList &uids, std::array<double, 3> &center) const {
    if (!initialized_) {
        return false;
    }
    Bnd_Box box;
    for (size_t i = 0; i < occt_->shapes.size() && i < occt_->shape_uids.size(); ++i) {
        if (occt_->shapes[i].IsNull() || (!uids.isEmpty() && !uids.contains(QString::fromStdString(occt_->shape_uids[i])))) {
            continue;
        }
        BRepBndLib::Add(occt_->shapes[i]->Shape(), box);
    }
    if (box.IsVoid()) {
        return false;
    }
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    center = {(x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2};
    return true;
}

std::vector<NgPickedGeometry> NgViewer::picked_geometry() const {
    std::vector<NgPickedGeometry> out;
    for (const auto &pick : occt_->picks) {
        NgPickedGeometry found;
        if (pick.shape.ShapeType() == TopAbs_VERTEX) {
            const gp_Pnt at = BRep_Tool::Pnt(TopoDS::Vertex(pick.shape));
            found.a = {at.X(), at.Y(), at.Z()};
        } else if (pick.shape.ShapeType() == TopAbs_EDGE && !BRep_Tool::Degenerated(TopoDS::Edge(pick.shape))) {
            const BRepAdaptor_Curve curve(TopoDS::Edge(pick.shape));
            // A curved edge (a shaped surface has no straight ones) counts by its chord, from its start to its end; a closed one has none.
            const gp_Pnt first = curve.Value(curve.FirstParameter());
            const gp_Pnt last = curve.Value(curve.LastParameter());
            if (curve.GetType() != GeomAbs_Line && first.Distance(last) < 1e-6) {
                continue;
            }
            found.edge = true;
            found.a = {first.X(), first.Y(), first.Z()};
            found.b = {last.X(), last.Y(), last.Z()};
        } else {
            continue;
        }
        out.push_back(found);
    }
    return out;
}

std::vector<NgViewer::PickedName> NgViewer::picked_names(bool edges_without_names) const {
    std::vector<PickedName> out;
    if (!replayed_.empty()) {
        for (const PickedName &pick : replayed_) {
            if (edges_without_names || pick.kind != QLatin1String("free_edge")) {
                out.push_back(pick);
            }
        }
        return out;
    }
    for (const auto &pick : occt_->picks) {
        for (const NgBody &body : shown_) {
            const TopoDS_Shape local = kernel_shape(body, pick.shape);
            if (local.IsNull()) {
                continue;
            }
            const mitcad::geometry::Shape &shape = *body.shape;
            PickedName found;
            if (local.ShapeType() == TopAbs_FACE) {
                const mitcad::geometry::NameList &names = shape.names_of_face(local);
                if (!names.empty()) {
                    found.kind = QStringLiteral("face");
                    found.name = QString::fromStdString(names.front());
                    for (const std::string &each : names) {
                        found.all_names << QString::fromStdString(each);
                    }
                    found.planar = BRepAdaptor_Surface(TopoDS::Face(local)).GetType() == GeomAbs_Plane;
                }
            } else if (local.ShapeType() == TopAbs_EDGE) {
                if (!BRep_Tool::Degenerated(TopoDS::Edge(local))) {
                    const BRepAdaptor_Curve curve(TopoDS::Edge(local));
                    const gp_Pnt middle = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter()));
                    found.middle = {middle.X(), middle.Y(), middle.Z()};
                    if (curve.GetType() == GeomAbs_Line) {
                        // The vertices of a straight edge, the one at the curve's start first: a path along the edge that is
                        // gone later still runs between the points those vertices' faces meet in.
                        TopoDS_Vertex a, b;
                        TopExp::Vertices(TopoDS::Edge(local), a, b, true);
                        if (!a.IsNull() && !b.IsNull()) {
                            const gp_Pnt start = curve.Value(curve.FirstParameter());
                            if (BRep_Tool::Pnt(b).Distance(start) < BRep_Tool::Pnt(a).Distance(start)) {
                                std::swap(a, b);
                            }
                            const std::optional<std::string> first = shape.name_of_vertex(a), last = shape.name_of_vertex(b);
                            if (first && last) {
                                found.ends << QString::fromStdString(*first) << QString::fromStdString(*last);
                            }
                        }
                    }
                }
                if (const std::optional<std::string> name = shape.name_of_edge(local)) {
                    found.kind = QStringLiteral("edge");
                    found.name = QString::fromStdString(*name);
                } else if (edges_without_names) {
                    // the free edge of a surface: only this body's own, and told by its middle
                    for (TopExp_Explorer it(shape.occt(), TopAbs_EDGE); it.More(); it.Next()) {
                        if (it.Current().IsSame(local)) {
                            found.kind = QStringLiteral("free_edge");
                            found.name = QStringLiteral("%1 %2 %3").arg(found.middle[0], 0, 'g', 12).arg(found.middle[1], 0, 'g', 12).arg(found.middle[2], 0, 'g', 12);
                            break;
                        }
                    }
                }
            } else if (local.ShapeType() == TopAbs_VERTEX) {
                if (const std::optional<std::string> name = shape.name_of_vertex(local)) {
                    found.kind = QStringLiteral("vertex");
                    found.name = QString::fromStdString(*name);
                }
            }
            if (!found.name.isEmpty()) {
                found.body = QString::fromStdString(body.uid);
                found.occurrence = QString::fromStdString(body.occurrence);
                found.path = QString::fromStdString(body.path);
                out.push_back(found);
                break;
            }
        }
    }
    return out;
}

void NgViewer::set_plane_hover(bool on) {
    plane_hover_ = on;
    if (!on && hover_datum_ >= 0) {
        hover_datum_ = -1;
        if (initialized_) {
            apply_selection_look();
        }
    }
}

void NgViewer::set_datum_planes(bool on) {
    datum_planes_ = on;
    if (initialized_) {
        display_datum_planes();
        occt_->view->Redraw();
    }
}

void NgViewer::set_construction(std::vector<ConstructionItem> items) {
    construction_ = std::move(items);
    for (ConstructionItem &item : construction_) {
        if (item.kind != QLatin1String("curve") || item.polyline.empty()) {
            continue;
        }
        std::sort(item.breaks.begin(), item.breaks.end());   // walked in order by construction_at
        for (int k = 0; k < 3; ++k) {
            item.low[k] = item.high[k] = item.polyline.front()[k];
        }
        for (const std::array<double, 3> &q : item.polyline) {
            for (int k = 0; k < 3; ++k) {
                item.low[k] = std::min(item.low[k], q[k]);
                item.high[k] = std::max(item.high[k], q[k]);
            }
        }
    }
    if (initialized_) {
        display_construction();
        occt_->view->Redraw();
    }
}

QString NgViewer::construction_kind(const QString &uid) const {
    for (const ConstructionItem &item : construction_) {
        if (item.uid == uid) {
            return item.kind;
        }
    }
    return QString();
}

int NgViewer::vertex_number(const QString &body, const std::array<double, 3> &at) const {
    const gp_Pnt place(at[0], at[1], at[2]);
    for (size_t i = 0; i < occt_->shapes.size() && i < occt_->shape_uids.size(); ++i) {
        if (QString::fromStdString(occt_->shape_uids[i]) != body) {
            continue;
        }
        TopTools_IndexedMapOfShape all;
        TopExp::MapShapes(occt_->shapes[i]->Shape(), TopAbs_VERTEX, all);
        for (int n = 1; n <= all.Extent(); ++n) {
            // where the picture has it: the body's own placement is in the object's transformation
            if (BRep_Tool::Pnt(TopoDS::Vertex(all(n))).Distance(place) < 1e-6) {
                return n;
            }
        }
    }
    return 0;
}

bool NgViewer::vertex_at(const QPoint &pos) const {
    occt_->context->MoveTo(qRound(pos.x() * devicePixelRatioF()), qRound(pos.y() * devicePixelRatioF()), occt_->view, false);
    const bool found = !vertex_in_front(occt_->context, occt_->shapes).IsNull();
    occt_->context->ClearDetected(false);
    return found;
}

QString NgViewer::construction_at(const QPoint &pos) const {
    if (!initialized_ || construction_.empty()) {
        return QString();
    }
    const double k = devicePixelRatioF();
    const double mx = pos.x() * k;
    const double my = pos.y() * k;
    const double per_unit = pixels_per_model_unit();
    const double half = per_unit > 0.0 ? kDatumHalfPixels / per_unit : 10.0;
    const auto project = [this](double x, double y, double z) {
        int px = 0, py = 0;
        occt_->view->Convert(x, y, z, px, py);
        return QPointF(px, py);
    };
    QString best;
    double best_score = 1e18;
    int best_frame_axis = -1;
    for (const ConstructionItem &item : construction_) {
        if (hidden_by_kind(item) || (!unpickable_.isEmpty() && item.uid.section(QLatin1Char(':'), 0, 0) == unpickable_)) {
            continue;
        }
        double score = 1e18;
        int axis_here = -1;
        if (item.kind == QLatin1String("point")) {
            const QPointF at = project(item.a[0], item.a[1], item.a[2]);
            const double d = std::hypot(at.x() - mx, at.y() - my);
            if (d <= 10 * k) {
                score = d;
            }
        } else if (item.kind == QLatin1String("frame") && frames_shown_) {
            const gp_Vec x(item.b[0], item.b[1], item.b[2]), y(item.c[0], item.c[1], item.c[2]);
            if (x.Magnitude() > 1e-9 && y.Magnitude() > 1e-9) {
                const gp_Vec axes[3] = {x.Normalized(), y.Normalized(), x.Normalized().Crossed(y.Normalized())};
                const QPointF o = project(item.a[0], item.a[1], item.a[2]);
                for (const gp_Vec &axis : axes) {
                    const QPointF e = project(item.a[0] + axis.X() * 4.5 * half, item.a[1] + axis.Y() * 4.5 * half, item.a[2] + axis.Z() * 4.5 * half);
                    const double dx = e.x() - o.x(), dy = e.y() - o.y();
                    const double length2 = dx * dx + dy * dy;
                    const double t = length2 > 0 ? std::clamp(((mx - o.x()) * dx + (my - o.y()) * dy) / length2, 0.0, 1.0) : 0.0;
                    const double d = std::hypot(mx - (o.x() + t * dx), my - (o.y() + t * dy));
                    if (d <= 7 * k && 90 + d < score) {
                        score = 90 + d;
                        axis_here = static_cast<int>(&axis - axes);
                    }
                }
            }
        } else if (item.kind == QLatin1String("axis")) {
            const gp_Vec direction(item.b[0], item.b[1], item.b[2]);
            if (direction.Magnitude() > 1e-9) {
                const gp_Dir unit(direction);
                const double reach = per_unit > 0.0 ? 20.0 * (width() + height()) / per_unit : 3 * half;
                const double from = item.finite ? item.t0 : -reach, to = item.finite ? item.t1 : reach;
                const QPointF a = project(item.a[0] + unit.X() * from, item.a[1] + unit.Y() * from, item.a[2] + unit.Z() * from);
                const QPointF b = project(item.a[0] + unit.X() * to, item.a[1] + unit.Y() * to, item.a[2] + unit.Z() * to);
                const double dx = b.x() - a.x(), dy = b.y() - a.y();
                const double length2 = dx * dx + dy * dy;
                const double t = length2 > 0 ? std::clamp(((mx - a.x()) * dx + (my - a.y()) * dy) / length2, 0.0, 1.0) : 0.0;
                const double d = std::hypot(mx - (a.x() + t * dx), my - (a.y() + t * dy));
                if (d <= 7 * k) {
                    score = 100 + d;
                }
            }
        } else if (item.kind == QLatin1String("curve")) {
            // Far from the mouse when the mouse is off its box on the screen: its points are not projected one by one.
            double left = 1e18, right = -1e18, top = 1e18, bottom = -1e18;
            for (int corner = 0; corner < 8; ++corner) {
                const QPointF at = project(corner & 1 ? item.high[0] : item.low[0], corner & 2 ? item.high[1] : item.low[1],
                                           corner & 4 ? item.high[2] : item.low[2]);
                left = std::min(left, at.x());
                right = std::max(right, at.x());
                top = std::min(top, at.y());
                bottom = std::max(bottom, at.y());
            }
            const double margin = 8 * k;
            if (mx < left - margin || mx > right + margin || my < top - margin || my > bottom + margin) {
                continue;
            }
            QPointF before;
            size_t next_break = 0;
            for (size_t i = 0; i < item.polyline.size(); ++i) {
                const std::array<double, 3> &q = item.polyline[i];
                const QPointF at = project(q[0], q[1], q[2]);
                bool cut = false;
                while (next_break < item.breaks.size() && item.breaks[next_break] <= i) {
                    cut = cut || item.breaks[next_break] == i;
                    ++next_break;
                }
                if (i > 0 && !cut) {
                    const double dx = at.x() - before.x(), dy = at.y() - before.y();
                    const double length2 = dx * dx + dy * dy;
                    const double t = length2 > 0 ? std::clamp(((mx - before.x()) * dx + (my - before.y()) * dy) / length2, 0.0, 1.0) : 0.0;
                    const double d = std::hypot(mx - (before.x() + t * dx), my - (before.y() + t * dy));
                    if (d <= 7 * k) {
                        score = std::min(score, 100 + d);
                    }
                }
                before = at;
            }
        } else if (item.kind == QLatin1String("plane")) {
            QPointF corner[4];
            const double sx[4] = {-1, 1, 1, -1};
            const double sy[4] = {-1, -1, 1, 1};
            for (int c = 0; c < 4; ++c) {
                corner[c] = project(item.a[0] + sx[c] * half * item.b[0] + sy[c] * half * item.c[0],
                                    item.a[1] + sx[c] * half * item.b[1] + sy[c] * half * item.c[1],
                                    item.a[2] + sx[c] * half * item.b[2] + sy[c] * half * item.c[2]);
            }
            // Inside the projected quadrilateral: the same side of every edge.
            bool inside = true;
            double sign = 0;
            for (int c = 0; c < 4 && inside; ++c) {
                const QPointF &p = corner[c];
                const QPointF &q = corner[(c + 1) % 4];
                const double cross = (q.x() - p.x()) * (my - p.y()) - (q.y() - p.y()) * (mx - p.x());
                if (sign == 0) {
                    sign = cross;
                } else if (cross * sign < 0) {
                    inside = false;
                }
            }
            if (inside) {
                score = 200;
            }
        }
        if (score < best_score) {
            best_score = score;
            best = item.uid;
            construction_occurrence_ = item.occurrence;
            best_frame_axis = axis_here;
        }
    }
    if (!best.isEmpty() && best_score >= 90 && vertex_at(pos)) {   // a point of the wireframe (below 90) stays
        return QString();
    }
    if (best_frame_axis >= 0) {
        frame_picked_ = best;
        frame_axis_ = best_frame_axis;
    }
    return best;
}

QPoint NgViewer::window_of(double x, double y, double z) const {
    int px = 0, py = 0;
    if (initialized_) {
        occt_->view->Convert(x, y, z, px, py);
    }
    return QPoint(qRound(px / devicePixelRatioF()), qRound(py / devicePixelRatioF()));
}

bool NgViewer::shape_properties(int handle, ShapeProps &out) {
    out = ShapeProps();
    if (!initialized_ || occt_->kept.find(handle) == occt_->kept.end()) {
        return false;
    }
    const TopoDS_Shape &shape = occt_->kept[handle];
    const auto set3 = [](double *to, const gp_Pnt &p) {
        to[0] = p.X();
        to[1] = p.Y();
        to[2] = p.Z();
    };
    switch (shape.ShapeType()) {
    case TopAbs_VERTEX: {
        out.category = QStringLiteral("point");
        out.description = QCoreApplication::translate("cadcat", "Vertex");
        set3(out.point, BRep_Tool::Pnt(TopoDS::Vertex(shape)));
        set3(out.anchor, BRep_Tool::Pnt(TopoDS::Vertex(shape)));
        return true;
    }
    case TopAbs_EDGE: {
        const TopoDS_Edge edge = TopoDS::Edge(shape);
        const BRepAdaptor_Curve curve(edge);
        GProp_GProps properties;
        BRepGProp::LinearProperties(shape, properties);
        out.category = QStringLiteral("edge");
        out.has_length = true;
        out.length = properties.Mass();
        out.has_ends = true;
        set3(out.ends[0], BRep_Tool::Pnt(TopExp::FirstVertex(edge, true)));
        set3(out.ends[1], BRep_Tool::Pnt(TopExp::LastVertex(edge, true)));
        out.description = QCoreApplication::translate("cadcat", "Curve");
        if (curve.GetType() == GeomAbs_Line) {
            out.description = QCoreApplication::translate("cadcat", "Line");
            out.has_direction = true;
            const gp_Dir d = curve.Line().Direction();
            out.direction[0] = d.X();
            out.direction[1] = d.Y();
            out.direction[2] = d.Z();
        } else if (curve.GetType() == GeomAbs_Circle) {
            out.category = QStringLiteral("arc");
            out.has_radius = true;
            out.radius = curve.Circle().Radius();
            out.sweep = curve.LastParameter() - curve.FirstParameter();
            set3(out.center, curve.Circle().Location());
            out.description = out.sweep > 2 * M_PI - 1e-6 ? QCoreApplication::translate("cadcat", "Circle") : QCoreApplication::translate("cadcat", "Arc");
        }
        set3(out.anchor, properties.CentreOfMass());
        return true;
    }
    case TopAbs_WIRE: {
        GProp_GProps properties;
        BRepGProp::LinearProperties(shape, properties);
        TopoDS_Vertex first, last;
        TopExp::Vertices(TopoDS::Wire(shape), first, last);
        out.category = QStringLiteral("edge");
        out.description = QCoreApplication::translate("cadcat", "Curve");
        out.has_length = true;
        out.length = properties.Mass();
        if (!first.IsNull() && !last.IsNull()) {
            out.has_ends = true;
            set3(out.ends[0], BRep_Tool::Pnt(first));
            set3(out.ends[1], BRep_Tool::Pnt(last));
        }
        set3(out.anchor, properties.CentreOfMass());
        return true;
    }
    case TopAbs_FACE: {
        const TopoDS_Face face = TopoDS::Face(shape);
        const BRepAdaptor_Surface surface(face);
        GProp_GProps area;
        BRepGProp::SurfaceProperties(shape, area);
        out.category = QStringLiteral("surface");
        out.has_area = true;
        out.area = area.Mass();
        out.has_cog = true;
        set3(out.cog, area.CentreOfMass());
        set3(out.anchor, area.CentreOfMass());
        const TopoDS_Wire outer = BRepTools::OuterWire(face);
        if (!outer.IsNull()) {
            GProp_GProps rim;
            BRepGProp::LinearProperties(outer, rim);
            out.has_perimeter = true;
            out.perimeter = rim.Mass();
        }
        switch (surface.GetType()) {
        case GeomAbs_Plane: {
            out.description = QCoreApplication::translate("cadcat", "Plane");
            gp_Dir n = surface.Plane().Axis().Direction();
            if (face.Orientation() == TopAbs_REVERSED) {
                n.Reverse();
            }
            const gp_Pnt o = surface.Plane().Location();
            out.has_plane = true;
            out.plane[0] = n.X();
            out.plane[1] = n.Y();
            out.plane[2] = n.Z();
            out.plane[3] = n.X() * o.X() + n.Y() * o.Y() + n.Z() * o.Z();
            break;
        }
        case GeomAbs_Cylinder: out.description = QCoreApplication::translate("cadcat", "Cylinder"); out.has_radius = true; out.radius = surface.Cylinder().Radius(); break;
        case GeomAbs_Cone: out.description = QCoreApplication::translate("cadcat", "Cone"); break;
        case GeomAbs_Sphere: out.description = QCoreApplication::translate("cadcat", "Sphere"); out.has_radius = true; out.radius = surface.Sphere().Radius(); break;
        case GeomAbs_Torus: out.description = QCoreApplication::translate("cadcat", "Torus"); break;
        default: out.description = QCoreApplication::translate("cadcat", "Surface"); break;
        }
        return true;
    }
    default: {
        GProp_GProps volume, area;
        BRepGProp::VolumeProperties(shape, volume);
        BRepGProp::SurfaceProperties(shape, area);
        out.category = QStringLiteral("volume");
        out.description = QCoreApplication::translate("cadcat", "Volume");
        out.has_volume = true;
        out.volume = volume.Mass();
        out.has_area = true;
        out.area = area.Mass();
        out.has_cog = true;
        set3(out.cog, volume.CentreOfMass());
        set3(out.anchor, volume.CentreOfMass());
        return true;
    }
    }
}

NgViewer::ChainInfo NgViewer::chain_of(const QString &body_uid, const QString &edge_name, const std::vector<double> &fractions) {
    ChainInfo info;
    for (const NgBody &body : shown_) {
        if (body.shape == nullptr || QString::fromStdString(body.uid) != body_uid) {
            continue;
        }
        const std::optional<gp_Trsf> trsf = placement(body);
        const TopoDS_Shape &whole = body.shape->occt();
        TopoDS_Edge first;
        for (TopExp_Explorer edges(whole, TopAbs_EDGE); edges.More() && first.IsNull(); edges.Next()) {
            const std::optional<std::string> name = body.shape->name_of_edge(edges.Current());
            if (name && QString::fromStdString(*name) == edge_name) {
                first = TopoDS::Edge(edges.Current());
            }
        }
        if (first.IsNull()) {
            return info;
        }
        NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> at_vertex, faces_of;
        TopExp::MapShapesAndAncestors(whole, TopAbs_VERTEX, TopAbs_EDGE, at_vertex);
        TopExp::MapShapesAndAncestors(whole, TopAbs_EDGE, TopAbs_FACE, faces_of);

        struct Link { TopoDS_Edge edge; bool reversed; };   // reversed: the chain runs from the edge's last vertex to its first
        const auto first_vertex_of = [](const Link &l) { return TopExp::FirstVertex(l.edge, true); };
        const auto vertex_in = [&](const Link &l) { return l.reversed ? TopExp::LastVertex(l.edge, true) : TopExp::FirstVertex(l.edge, true); };
        const auto vertex_out = [&](const Link &l) { return l.reversed ? TopExp::FirstVertex(l.edge, true) : TopExp::LastVertex(l.edge, true); };
        (void)first_vertex_of;
        // The way the chain runs through an edge, at one of its vertices: a direction along the travel.
        const auto travel = [](const Link &l, const TopoDS_Vertex &v) {
            const BRepAdaptor_Curve curve(l.edge);
            gp_Pnt p;
            gp_Vec d;
            curve.D1(BRep_Tool::Parameter(v, l.edge), p, d);
            if (l.reversed) {
                d.Reverse();
            }
            return d;
        };
        const auto share_a_face = [&](const TopoDS_Edge &a, const TopoDS_Edge &b) {
            if (!faces_of.Contains(a) || !faces_of.Contains(b)) {
                return false;
            }
            for (NCollection_List<TopoDS_Shape>::Iterator fa(faces_of.FindFromKey(a)); fa.More(); fa.Next()) {
                for (NCollection_List<TopoDS_Shape>::Iterator fb(faces_of.FindFromKey(b)); fb.More(); fb.Next()) {
                    if (fa.Value().IsSame(fb.Value())) {
                        return true;
                    }
                }
            }
            return false;
        };
        std::vector<Link> chain{{first, false}};
        // `end`: at the chain's last vertex going on (forward) or at its first one going back.
        const auto extend = [&](bool forward) {
            for (int guard = 0; guard < 200; ++guard) {
                const Link current = forward ? chain.back() : chain.front();
                const TopoDS_Vertex v = forward ? vertex_out(current) : vertex_in(current);
                if (!at_vertex.Contains(v)) {
                    return;
                }
                gp_Vec arrive = travel(current, v);
                if (!forward) {
                    arrive.Reverse();   // going back: away from the chain
                }
                bool found = false;
                for (NCollection_List<TopoDS_Shape>::Iterator it(at_vertex.FindFromKey(v)); it.More() && !found; it.Next()) {
                    const TopoDS_Edge candidate = TopoDS::Edge(it.Value());
                    if (candidate.IsSame(current.edge) || !share_a_face(current.edge, candidate)) {
                        continue;
                    }
                    for (const bool reversed : {false, true}) {
                        const Link next{candidate, reversed};
                        // forward: the candidate leaves v; back: it arrives at v (travel reversed to look away)
                        const TopoDS_Vertex join = forward ? vertex_in(next) : vertex_out(next);
                        if (!join.IsSame(v)) {
                            continue;
                        }
                        gp_Vec away = travel(next, v);
                        if (!forward) {
                            away.Reverse();
                        }
                        if (arrive.Magnitude() < 1e-12 || away.Magnitude() < 1e-12 || arrive.Angle(away) > 0.01) {
                            continue;
                        }
                        // not already in the chain (a closed loop)
                        bool again = false;
                        for (const Link &l : chain) {
                            again = again || l.edge.IsSame(candidate);
                        }
                        if (again) {
                            info.open = false;
                            return;
                        }
                        if (forward) {
                            chain.push_back(next);
                        } else {
                            chain.insert(chain.begin(), next);
                        }
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    return;
                }
            }
        };
        extend(true);
        if (info.open) {
            extend(false);
        }
        const auto place_of = [&](const gp_Pnt &p) {
            return trsf ? p.Transformed(*trsf) : p;
        };
        const auto name_of = [&](const TopoDS_Vertex &v) {
            const std::optional<std::string> name = body.shape->name_of_vertex(v);
            return name ? QString::fromStdString(*name) : QString();
        };
        info.ok = true;
        if (info.open) {
            const TopoDS_Vertex a = vertex_in(chain.front()), b = vertex_out(chain.back());
            info.first_vertex = name_of(a);
            info.last_vertex = name_of(b);
            const gp_Pnt pa = place_of(BRep_Tool::Pnt(a)), pb = place_of(BRep_Tool::Pnt(b));
            info.first[0] = pa.X(); info.first[1] = pa.Y(); info.first[2] = pa.Z();
            info.last[0] = pb.X(); info.last[1] = pb.Y(); info.last[2] = pb.Z();
        }
        std::vector<double> lengths;
        for (const Link &l : chain) {
            const BRepAdaptor_Curve curve(l.edge);
            lengths.push_back(GCPnts_AbscissaPoint::Length(curve));
            info.length += lengths.back();
        }
        for (const double fraction : fractions) {
            double target = fraction * info.length;
            std::array<double, 3> where = {0, 0, 0};
            for (size_t i = 0; i < chain.size(); ++i) {
                if (target <= lengths[i] + 1e-9 || i + 1 == chain.size()) {
                    const BRepAdaptor_Curve curve(chain[i].edge);
                    const double along = std::max(0.0, std::min(target, lengths[i]));
                    const double distance = chain[i].reversed ? lengths[i] - along : along;
                    const GCPnts_AbscissaPoint walk(curve, distance, curve.FirstParameter());
                    const gp_Pnt p = place_of(curve.Value(walk.IsDone() ? walk.Parameter() : curve.FirstParameter()));
                    where = {p.X(), p.Y(), p.Z()};
                    break;
                }
                target -= lengths[i];
            }
            info.at.push_back(where);
        }
        return info;
    }
    return info;
}

void NgViewer::set_places(const std::vector<Place> &places) {
    if (!initialized_) {
        return;
    }
    for (const Handle(AIS_InteractiveObject) &old : occt_->place_markers) {
        occt_->context->Remove(old, false);
    }
    occt_->place_markers.clear();
    const Quantity_Color red(0.95, 0.15, 0.10, Quantity_TOC_RGB);
    for (const Place &place : places) {
        if (place.kind != QLatin1String("point")) {
            continue;
        }
        // A ring round the point, over everything.
        const Handle(AIS_Point) marker = new AIS_Point(new Geom_CartesianPoint(place.at[0], place.at[1], place.at[2]));
        marker->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_RING3, red, 4.0));
        marker->SetZLayer(Graphic3d_ZLayerId_Topmost);
        occt_->context->Display(marker, false);
        occt_->context->Deactivate(marker);
        occt_->place_markers.push_back(marker);
    }
    for (const NgBody &body : shown_) {
        if (body.shape == nullptr) {
            continue;
        }
        const QString uid = QString::fromStdString(body.uid);
        const std::optional<gp_Trsf> trsf = placement(body);
        const auto named = [&](const QString &kind, const QString &name) {
            for (const Place &place : places) {
                if (place.kind == kind && place.name == name && (place.body.isEmpty() || place.body == uid)) {
                    return true;
                }
            }
            return false;
        };
        const Quantity_Color blue(0.10, 0.40, 0.95, Quantity_TOC_RGB);
        const auto show = [&](const TopoDS_Shape &shape, bool face, bool stays = false) {
            TopoDS_Shape moved = shape;
            if (trsf) {
                moved = moved.Moved(TopLoc_Location(*trsf));
            }
            const Handle(AIS_Shape) marker = new AIS_Shape(moved);
            marker->SetColor(stays ? blue : red);
            if (face) {
                marker->SetDisplayMode(AIS_Shaded);
                marker->SetTransparency(0.35);
            } else {
                marker->SetDisplayMode(AIS_WireFrame);
                marker->SetWidth(5.0);
                marker->SetZLayer(Graphic3d_ZLayerId_Top);
            }
            occt_->context->Display(marker, false);
            occt_->context->Deactivate(marker);
            if (face) {
                occt_->context->SetPolygonOffsets(marker, Aspect_POM_Fill, -3.0, -3.0, false);
            }
            occt_->place_markers.push_back(marker);
        };
        const TopoDS_Shape &whole = body.shape->occt();
        for (TopExp_Explorer faces(whole, TopAbs_FACE); faces.More(); faces.Next()) {
            for (const std::string &name : body.shape->names_of_face(faces.Current())) {
                if (named(QStringLiteral("face"), QString::fromStdString(name))) {
                    show(faces.Current(), true, std::any_of(places.begin(), places.end(), [&](const Place &place) {
                        return place.blue && place.name == QString::fromStdString(name) && (place.body.isEmpty() || place.body == uid);
                    }));
                    break;
                }
            }
        }
        for (TopExp_Explorer edges(whole, TopAbs_EDGE); edges.More(); edges.Next()) {
            if (const std::optional<std::string> name = body.shape->name_of_edge(edges.Current())) {
                if (named(QStringLiteral("edge"), QString::fromStdString(*name))) {
                    show(edges.Current(), false);
                }
            }
        }
    }
    occt_->context->UpdateCurrentViewer();
}

int NgViewer::compound_handle(const QStringList &uids, const QString &within) {
    if (!initialized_) {
        return 0;
    }
    BRep_Builder builder;
    TopoDS_Compound compound;
    builder.MakeCompound(compound);
    int count = 0;
    for (size_t i = 0; i < occt_->shapes.size() && i < occt_->shape_uids.size(); ++i) {
        if (uids.contains(QString::fromStdString(occt_->shape_uids[i])) && !occt_->shapes[i].IsNull() && runs_through(occt_->shape_paths[i], within)) {
            builder.Add(compound, occt_->shapes[i]->Shape());
            ++count;
        }
    }
    if (count == 0) {
        return 0;
    }
    const int handle = occt_->next_handle++;
    occt_->kept[handle] = compound;
    return handle;
}

bool NgViewer::distance_between(int first, int second, double &distance, double on_first[3], double on_second[3]) {
    if (!initialized_ || occt_->kept.find(first) == occt_->kept.end() || occt_->kept.find(second) == occt_->kept.end()) {
        return false;
    }
    BRepExtrema_DistShapeShape extrema(occt_->kept[first], occt_->kept[second]);
    if (!extrema.IsDone() || extrema.NbSolution() < 1) {
        return false;
    }
    distance = extrema.Value();
    const gp_Pnt a = extrema.PointOnShape1(1);
    const gp_Pnt b = extrema.PointOnShape2(1);
    on_first[0] = a.X();
    on_first[1] = a.Y();
    on_first[2] = a.Z();
    on_second[0] = b.X();
    on_second[1] = b.Y();
    on_second[2] = b.Z();
    return true;
}

// The axis of a face of revolution (a hole, a cylinder, a cone, a torus) as the picture places it, and how far along it the face reaches.
void fill_round_axis(const TopoDS_Shape &shape, NgViewer::PickInfo &info) {
    if (shape.ShapeType() != TopAbs_FACE) {
        return;
    }
    const BRepAdaptor_Surface surface(TopoDS::Face(shape));
    gp_Ax1 axis;
    switch (surface.GetType()) {
    case GeomAbs_Cylinder: axis = surface.Cylinder().Axis(); break;
    case GeomAbs_Cone: axis = surface.Cone().Axis(); break;
    case GeomAbs_Torus: axis = surface.Torus().Axis(); break;
    default: return;
    }
    // How far the face reaches along the axis: the corners of its box, projected.
    Bnd_Box box;
    BRepBndLib::Add(shape, box);
    if (box.IsVoid()) {
        return;
    }
    double lo[3], hi[3];
    box.Get(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    double t0 = 1e300, t1 = -1e300;
    for (int corner = 0; corner < 8; ++corner) {
        const gp_Pnt p((corner & 1) ? hi[0] : lo[0], (corner & 2) ? hi[1] : lo[1], (corner & 4) ? hi[2] : lo[2]);
        const double t = gp_Vec(axis.Location(), p).Dot(gp_Vec(axis.Direction()));
        t0 = std::min(t0, t);
        t1 = std::max(t1, t);
    }
    info.has_axis = true;
    info.axis_origin[0] = axis.Location().X();
    info.axis_origin[1] = axis.Location().Y();
    info.axis_origin[2] = axis.Location().Z();
    info.axis_direction[0] = axis.Direction().X();
    info.axis_direction[1] = axis.Direction().Y();
    info.axis_direction[2] = axis.Direction().Z();
    info.axis_t0 = t0;
    info.axis_t1 = t1;
}

// The axis of the round face `face_name` of the displayed body `body_uid`, where the picture shows it (an assembly puts the part in place).
NgViewer::PickInfo NgViewer::axis_of_face(const QString &body_uid, const QString &face_name, const QString &occurrence) {
    PickInfo info;
    for (const NgBody &body : shown_) {
        if (QString::fromStdString(body.uid) != body_uid || (!occurrence.isEmpty() && QString::fromStdString(body.occurrence) != occurrence)) {
            continue;
        }
        for (const int i : body.shape->find_faces(face_name.toStdString())) {
            TopoDS_Shape face = body.shape->face(i);
            if (const std::optional<gp_Trsf> trsf = placement(body)) {
                face.Move(TopLoc_Location(*trsf));
            }
            fill_round_axis(face, info);
            if (info.has_axis) {
                return info;
            }
        }
    }
    return info;
}

NgViewer::PickInfo NgViewer::last_pick() {
    PickInfo info;
    Geometry &geometry = info.geometry;
    if (!initialized_ || occt_->picks.empty()) {
        return info;
    }
    info.has_click = click_has_point_;
    info.has_ray = click_has_ray_;
    for (int i = 0; i < 3; ++i) {
        info.click[i] = click_point_[i];
        info.ray_o[i] = click_ray_o_[i];
        info.ray_d[i] = click_ray_d_[i];
    }
    const TopoDS_Shape shape = occt_->picks.back().shape;
    switch (shape.ShapeType()) {
    case TopAbs_FACE: {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        fill_round_axis(shape, info);
        if (surface.GetType() == GeomAbs_Sphere) {
            const gp_Pnt centre = surface.Sphere().Location();
            info.has_center = true;
            info.center[0] = centre.X();
            info.center[1] = centre.Y();
            info.center[2] = centre.Z();
        }
        if (surface.GetType() == GeomAbs_Plane) {
            const gp_Pln plane = surface.Plane();
            geometry.type = QStringLiteral("plane");
            geometry.o[0] = plane.Location().X();
            geometry.o[1] = plane.Location().Y();
            geometry.o[2] = plane.Location().Z();
            geometry.d[0] = plane.Axis().Direction().X();
            geometry.d[1] = plane.Axis().Direction().Y();
            geometry.d[2] = plane.Axis().Direction().Z();
        }
        break;
    }
    case TopAbs_EDGE: {
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        {
            const gp_Pnt first = BRep_Tool::Pnt(TopExp::FirstVertex(TopoDS::Edge(shape), true));
            const gp_Pnt last = BRep_Tool::Pnt(TopExp::LastVertex(TopoDS::Edge(shape), true));
            info.has_ends = true;
            info.ends[0][0] = first.X();
            info.ends[0][1] = first.Y();
            info.ends[0][2] = first.Z();
            info.ends[1][0] = last.X();
            info.ends[1][1] = last.Y();
            info.ends[1][2] = last.Z();
        }
        if (curve.GetType() == GeomAbs_Circle) {
            const gp_Pnt centre = curve.Circle().Location();
            info.has_center = true;
            info.center[0] = centre.X();
            info.center[1] = centre.Y();
            info.center[2] = centre.Z();
        }
        if (curve.GetType() == GeomAbs_Line) {
            const gp_Lin line = curve.Line();
            geometry.type = QStringLiteral("line");
            geometry.o[0] = line.Location().X();
            geometry.o[1] = line.Location().Y();
            geometry.o[2] = line.Location().Z();
            geometry.d[0] = line.Direction().X();
            geometry.d[1] = line.Direction().Y();
            geometry.d[2] = line.Direction().Z();
        }
        break;
    }
    case TopAbs_VERTEX: {
        const gp_Pnt at = BRep_Tool::Pnt(TopoDS::Vertex(shape));
        geometry.type = QStringLiteral("point");
        geometry.o[0] = at.X();
        geometry.o[1] = at.Y();
        geometry.o[2] = at.Z();
        break;
    }
    default:
        break;
    }
    info.handle = occt_->next_handle++;
    occt_->kept[info.handle] = shape;
    return info;
}

int NgViewer::curve_handle(const QString &uid) {
    if (!initialized_) {
        return 0;
    }
    for (const ConstructionItem &item : construction_) {
        if (item.uid != uid || item.kind != QLatin1String("curve")) {
            continue;
        }
        if (!item.pieces.isEmpty()) {
            // Lines and arcs joined end to end.
            const auto point = [](const QJsonValue &value) {
                const QJsonArray a = value.toArray();
                return gp_Pnt(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
            };
            try {
                BRepBuilderAPI_MakeWire wire;
                for (const QJsonValue &value : item.pieces) {
                    const QJsonObject piece = value.toObject();
                    if (piece.contains(QStringLiteral("line"))) {
                        const QJsonObject line = piece.value(QStringLiteral("line")).toObject();
                        wire.Add(BRepBuilderAPI_MakeEdge(point(line.value(QStringLiteral("start"))), point(line.value(QStringLiteral("end")))).Edge());
                    } else {
                        const QJsonObject arc = piece.value(QStringLiteral("arc")).toObject();
                        const gp_Pnt n = point(arc.value(QStringLiteral("normal"))), x = point(arc.value(QStringLiteral("x_axis")));
                        const gp_Circ circle(gp_Ax2(point(arc.value(QStringLiteral("center"))), gp_Dir(n.XYZ()), gp_Dir(x.XYZ())),
                                             arc.value(QStringLiteral("radius")).toDouble());
                        wire.Add(BRepBuilderAPI_MakeEdge(circle, arc.value(QStringLiteral("start")).toDouble(), arc.value(QStringLiteral("end")).toDouble()).Edge());
                    }
                }
                const int handle = occt_->next_handle++;
                occt_->kept[handle] = wire.Wire();
                return handle;
            } catch (const Standard_Failure &) {
                return 0;
            }
        }
        if (item.degree < 1 || static_cast<int>(item.poles.size()) <= item.degree) {
            continue;
        }
        TColgp_Array1OfPnt poles(1, static_cast<int>(item.poles.size()));
        for (size_t i = 0; i < item.poles.size(); ++i) {
            poles.SetValue(static_cast<int>(i) + 1, gp_Pnt(item.poles[i][0], item.poles[i][1], item.poles[i][2]));
        }
        std::vector<double> values;
        std::vector<int> times;
        for (const double knot : item.knots) {
            if (values.empty() || knot > values.back()) {
                values.push_back(knot);
                times.push_back(1);
            } else {
                ++times.back();
            }
        }
        TColStd_Array1OfReal knots(1, static_cast<int>(values.size()));
        TColStd_Array1OfInteger multiplicities(1, static_cast<int>(times.size()));
        for (size_t i = 0; i < values.size(); ++i) {
            knots.SetValue(static_cast<int>(i) + 1, values[i]);
            multiplicities.SetValue(static_cast<int>(i) + 1, times[i]);
        }
        try {
            const Handle(Geom_BSplineCurve) curve = new Geom_BSplineCurve(poles, knots, multiplicities, item.degree);
            const int handle = occt_->next_handle++;
            occt_->kept[handle] = BRepBuilderAPI_MakeEdge(curve).Shape();
            return handle;
        } catch (const Standard_Failure &) {
            return 0;
        }
    }
    return 0;
}

int NgViewer::body_handle(const QString &uid, const QString &within) {
    if (!initialized_) {
        return 0;
    }
    for (size_t i = 0; i < occt_->shapes.size() && i < occt_->shape_uids.size(); ++i) {
        if (QString::fromStdString(occt_->shape_uids[i]) == uid && !occt_->shapes[i].IsNull() && runs_through(occt_->shape_paths[i], within)) {
            const int handle = occt_->next_handle++;
            occt_->kept[handle] = occt_->shapes[i]->Shape();
            return handle;
        }
    }
    return 0;
}

bool NgViewer::distance_to_infinite(int handle, const Geometry &infinite, double &distance, double on_shape[3], double on_infinite[3]) {
    if (!initialized_ || occt_->kept.find(handle) == occt_->kept.end()) {
        return false;
    }
    constexpr double kReach = 1e5;   // "infinite" for a model that is metres across
    TopoDS_Shape other;
    const gp_Pnt origin(infinite.o[0], infinite.o[1], infinite.o[2]);
    const gp_Dir direction(infinite.d[0], infinite.d[1], infinite.d[2]);
    if (infinite.type == QLatin1String("plane")) {
        other = BRepBuilderAPI_MakeFace(gp_Pln(origin, direction), -kReach, kReach, -kReach, kReach).Face();
    } else if (infinite.type == QLatin1String("line")) {
        other = BRepBuilderAPI_MakeEdge(gp_Lin(origin, direction), -kReach, kReach).Edge();
    } else if (infinite.type == QLatin1String("point")) {
        other = BRepBuilderAPI_MakeVertex(origin).Vertex();
    } else {
        return false;
    }
    BRepExtrema_DistShapeShape extrema(occt_->kept[handle], other);
    if (!extrema.IsDone() || extrema.NbSolution() < 1) {
        return false;
    }
    distance = extrema.Value();
    const gp_Pnt a = extrema.PointOnShape1(1);
    const gp_Pnt b = extrema.PointOnShape2(1);
    on_shape[0] = a.X();
    on_shape[1] = a.Y();
    on_shape[2] = a.Z();
    on_infinite[0] = b.X();
    on_infinite[1] = b.Y();
    on_infinite[2] = b.Z();
    return true;
}

void NgViewer::set_measure_marks(std::vector<MeasureMark> marks) {
    measure_marks_ = std::move(marks);
    if (initialized_) {
        display_measure();
        occt_->view->Redraw();
    }
}

void NgViewer::set_envelope_body(const TopoDS_Shape &body) {
    if (body.IsNull() && envelope_body_.IsNull()) {
        return;
    }
    envelope_body_ = body;
    if (initialized_) {
        display_measure();
        occt_->view->Redraw();
    }
}

void NgViewer::set_plane_body(const TopoDS_Shape &body) {
    if (body.IsNull() && plane_body_.IsNull()) {
        return;
    }
    plane_body_ = body;
    if (initialized_) {
        display_measure();
        occt_->view->Redraw();
    }
}

std::array<double, 3> NgViewer::towards_eye() const {
    double x = 0, y = 0, z = 1;
    if (initialized_) {
        occt_->view->Proj(x, y, z);
    }
    return {x, y, z};
}

void NgViewer::set_kept_marks(std::vector<MeasureMark> marks) {
    kept_marks_ = std::move(marks);
    if (initialized_) {
        display_measure();
        occt_->view->Redraw();
    }
}

void NgViewer::display_measure() {
    for (const Handle(AIS_InteractiveObject) &object : occt_->measure_objects) {
        occt_->context->Remove(object, false);
    }
    occt_->measure_objects.clear();
    // Modeleta's look of a measured length (the same as ui/View3d): a dashed line with round ends and its value white
    // on violet, over everything; the chosen result in the brand's violet, the pinned ones darker.
    const Quantity_Color chosen(0.427, 0.157, 0.851, Quantity_TOC_sRGB);   // #6D28D9
    const Quantity_Color kept(0.298, 0.114, 0.584, Quantity_TOC_sRGB);     // #4C1D95
    std::vector<MeasureMark> all = kept_marks_;
    all.insert(all.end(), measure_marks_.begin(), measure_marks_.end());
    if (!envelope_body_.IsNull()) {
        const Quantity_Color orange(0.851, 0.510, 0.169, Quantity_TOC_sRGB);   // #D9822B
        const Handle(AIS_Shape) body = new AIS_Shape(envelope_body_);
        body->SetColor(orange);
        body->SetTransparency(0.85);
        body->Attributes()->SetFaceBoundaryDraw(true);
        body->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(orange, Aspect_TOL_SOLID, 2.0));
        occt_->context->Display(body, AIS_Shaded, -1, false);
        occt_->context->Deactivate(body);
        occt_->measure_objects.push_back(body);
    }
    if (!plane_body_.IsNull()) {
        const Quantity_Color violet(0.427, 0.157, 0.851, Quantity_TOC_sRGB);
        const Handle(AIS_Shape) body = new AIS_Shape(plane_body_);
        body->SetColor(violet);
        body->SetTransparency(0.75);
        body->Attributes()->SetFaceBoundaryDraw(true);
        body->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(violet, Aspect_TOL_SOLID, 1.5));
        occt_->context->Display(body, AIS_Shaded, -1, false);
        occt_->context->Deactivate(body);
        occt_->measure_objects.push_back(body);
    }
    for (const MeasureMark &mark : all) {
        const gp_Pnt from(mark.a[0], mark.a[1], mark.a[2]);
        const gp_Pnt to(mark.b[0], mark.b[1], mark.b[2]);
        const Quantity_Color colour = mark.refused ? Quantity_Color(0.86, 0.15, 0.15, Quantity_TOC_sRGB) : mark.strong ? chosen : kept;
        TopoDS_Compound drawn;
        BRep_Builder builder;
        builder.MakeCompound(drawn);
        gp_Pnt middle((from.XYZ() + to.XYZ()) / 2.0);   // where the text stands
        if (mark.along.size() > 1) {
            // A length of a curve: along the curve (a straight line between its ends would read as the chord).
            for (std::size_t k = 1; k < mark.along.size(); ++k) {
                const gp_Pnt a(mark.along[k - 1][0], mark.along[k - 1][1], mark.along[k - 1][2]);
                const gp_Pnt b(mark.along[k][0], mark.along[k][1], mark.along[k][2]);
                if (a.Distance(b) > 1e-9) {
                    builder.Add(drawn, BRepBuilderAPI_MakeEdge(a, b).Edge());
                }
            }
            const std::array<double, 3> &at = mark.along[mark.along.size() / 2];
            middle = gp_Pnt(at[0], at[1], at[2]);
        } else if (from.Distance(to) > 1e-9) {
            builder.Add(drawn, BRepBuilderAPI_MakeEdge(from, to).Edge());
        }
        if (mark.ends) {
            builder.Add(drawn, BRepBuilderAPI_MakeVertex(from).Vertex());
            builder.Add(drawn, BRepBuilderAPI_MakeVertex(to).Vertex());
        }
        const Handle(AIS_Shape) line = new AIS_Shape(drawn);
        line->SetColor(colour);
        line->SetWidth(2.0);
        line->Attributes()->WireAspect()->SetTypeOfLine(Aspect_TOL_DASH);
        line->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_BALL, colour, 2.5));
        if (mark.line) {
            occt_->context->Display(line, AIS_WireFrame, -1, false);
            occt_->context->Deactivate(line);
            occt_->context->SetZLayer(line, Graphic3d_ZLayerId_Topmost);
            occt_->measure_objects.push_back(line);
        }
        if (!mark.text.isEmpty()) {
            const Handle(AIS_TextLabel) text = new AIS_TextLabel();
            text->SetText(TCollection_ExtendedString(mark.text.toUtf8().constData(), true));
            text->SetPosition(middle);
            text->SetColor(Quantity_NOC_WHITE);
            text->SetDisplayType(Aspect_TODT_SUBTITLE);
            text->SetColorSubTitle(colour);
            text->SetHeight(16);
            text->SetFont("Segoe UI");
            occt_->context->Display(text, 0, -1, false);
            occt_->context->Deactivate(text);
            occt_->context->SetZLayer(text, Graphic3d_ZLayerId_Topmost);
            occt_->measure_objects.push_back(text);
        }
    }
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::clear_clash() {
    if (initialized_ && !occt_->clash_object.IsNull()) {
        occt_->context->Remove(occt_->clash_object, true);
        occt_->clash_object.Nullify();
    }
}

TopoDS_Shape NgViewer::clash_shape(const QString &uid_a, const QString &path_a, const QString &uid_b, const QString &path_b) const {
    const auto placed = [this](const QString &uid, const QString &path) {
        for (const NgBody &body : shown_) {
            if (QString::fromStdString(body.uid) == uid && (path.isEmpty() || QString::fromStdString(body.path) == path)) {
                TopoDS_Shape shape = body.shape->occt();
                if (const std::optional<gp_Trsf> trsf = placement(body)) {
                    shape = BRepBuilderAPI_Transform(shape, *trsf, false);
                }
                return shape;
            }
        }
        return TopoDS_Shape();
    };
    const TopoDS_Shape a = placed(uid_a, path_a), b = placed(uid_b, path_b);
    if (a.IsNull() || b.IsNull()) {
        return TopoDS_Shape();
    }
    BRepAlgoAPI_Common common(a, b);
    return common.IsDone() ? common.Shape() : TopoDS_Shape();
}

std::vector<NgViewer::Contact> NgViewer::find_contacts() const {
    struct Face { TopoDS_Face face; Bnd_Box box; GeomAbs_SurfaceType type; };
    struct Part { QString name, key; Bnd_Box box; std::vector<Face> faces; };
    std::vector<Part> parts;
    for (const NgBody &body : shown_) {
        TopoDS_Shape shape = body.shape->occt();
        if (const std::optional<gp_Trsf> trsf = placement(body)) {
            shape = BRepBuilderAPI_Transform(shape, *trsf, false);
        }
        Part part;
        part.name = QString::fromStdString(body.occurrence.empty() ? body.name : body.occurrence).replace(QLatin1Char(':'), QLatin1Char('.'));
        part.key = body.path.empty() ? QString::fromStdString(body.uid) : QString::fromStdString(body.path);
        for (TopExp_Explorer it(shape, TopAbs_FACE); it.More(); it.Next()) {
            Face face;
            face.face = TopoDS::Face(it.Current());
            face.type = BRepAdaptor_Surface(face.face).GetType();
            if (face.type != GeomAbs_Plane && face.type != GeomAbs_Cylinder) {
                continue;
            }
            BRepBndLib::Add(face.face, face.box);
            face.box.Enlarge(0.001);
            part.box.Add(face.box);
            part.faces.push_back(face);
        }
        parts.push_back(std::move(part));
    }
    std::vector<Contact> contacts;
    for (size_t i = 0; i < parts.size(); ++i) {
        for (size_t j = i + 1; j < parts.size(); ++j) {
            const Part &a = parts[i], &b = parts[j];
            if (a.key == b.key || a.box.IsOut(b.box)) {
                continue;   // the bodies of one part do not count
            }
            TopoDS_Compound found;
            BRep_Builder builder;
            builder.MakeCompound(found);
            double area = 0;
            for (const Face &first : a.faces) {
                if (first.box.IsOut(b.box)) {
                    continue;
                }
                for (const Face &second : b.faces) {
                    if (first.type != second.type || first.box.IsOut(second.box)) {
                        continue;
                    }
                    // the same plane or cylinder: without this every crossing pair would be cut
                    const BRepAdaptor_Surface one(first.face), two(second.face);
                    if (first.type == GeomAbs_Plane) {
                        const gp_Pln p = one.Plane(), q = two.Plane();
                        if (!p.Axis().Direction().IsParallel(q.Axis().Direction(), 1e-6) || p.Distance(q.Location()) > 1e-4) {
                            continue;
                        }
                    } else {
                        const gp_Cylinder p = one.Cylinder(), q = two.Cylinder();
                        if (std::abs(p.Radius() - q.Radius()) > 1e-4 || !p.Axis().IsCoaxial(q.Axis(), 1e-6, 1e-4)) {
                            continue;
                        }
                    }
                    // they touch only when the material lies on opposite sides of the surface
                    const auto side = [&first](const TopoDS_Face &face) {
                        double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
                        BRepTools::UVBounds(face, u0, u1, v0, v1);
                        gp_Pnt at;
                        gp_Vec normal;
                        BRepGProp_Face(face).Normal(0.5 * (u0 + u1), 0.5 * (v0 + v1), at, normal);
                        if (first.type == GeomAbs_Plane) {
                            return gp_Dir(normal);
                        }
                        // a cylinder: out of the axis, or towards it
                        const gp_Cylinder cylinder = BRepAdaptor_Surface(first.face).Cylinder();
                        const gp_Vec from(cylinder.Location(), at);
                        const gp_Vec radial = from - gp_Vec(cylinder.Axis().Direction()) * from.Dot(gp_Vec(cylinder.Axis().Direction()));
                        return normal.Dot(radial) > 0 ? gp::DZ() : -gp::DZ();   // only the sign is compared
                    };
                    if (side(first.face).Dot(side(second.face)) > -0.99) {
                        continue;
                    }
                    BRepAlgoAPI_Common common(first.face, second.face);
                    if (!common.IsDone()) {
                        continue;
                    }
                    for (TopExp_Explorer it(common.Shape(), TopAbs_FACE); it.More(); it.Next()) {
                        GProp_GProps props;
                        BRepGProp::SurfaceProperties(it.Current(), props);
                        if (props.Mass() > 1e-4) {
                            area += props.Mass();
                            builder.Add(found, it.Current());
                        }
                    }
                }
            }
            if (area > 0) {
                contacts.push_back({a.name, b.name, area, found});
            }
        }
    }
    return contacts;
}

void NgViewer::show_interference(const TopoDS_Shape &shape, bool contact) {
    clear_clash();
    if (!initialized_ || shape.IsNull()) {
        return;
    }
    const Quantity_Color colour = contact ? Quantity_Color(0.00, 0.75, 0.25, Quantity_TOC_sRGB) : Quantity_Color(0.90, 0.10, 0.10, Quantity_TOC_sRGB);
    occt_->clash_object = new AIS_Shape(shape);
    occt_->clash_object->SetColor(colour);
    occt_->clash_object->Attributes()->SetFaceBoundaryDraw(true);
    occt_->clash_object->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(colour, Aspect_TOL_SOLID, 2.5));
    occt_->context->Display(occt_->clash_object, AIS_Shaded, -1, false);
    occt_->context->Deactivate(occt_->clash_object);
    occt_->context->SetZLayer(occt_->clash_object, Graphic3d_ZLayerId_Topmost);
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::set_constraint_marks(std::vector<ConstraintMark> marks) {
    constraint_marks_ = std::move(marks);
    display_constraint_marks();
}

void NgViewer::display_constraint_marks() {
    if (!initialized_) {
        return;
    }
    for (const Handle(AIS_InteractiveObject) &object : occt_->constraint_objects) {
        occt_->context->Remove(object, false);
    }
    occt_->constraint_objects.clear();
    if ((hidden_kinds_ & HideConstraintMarks) != 0 || !occt_->moving.empty()) {
        occt_->context->UpdateCurrentViewer();
        return;
    }
    const auto show = [this](const Handle(AIS_InteractiveObject) &object, int mode) {
        occt_->context->Display(object, mode, -1, false);
        occt_->context->Deactivate(object);
        occt_->context->SetZLayer(object, Graphic3d_ZLayerId_Topmost);
        occt_->constraint_objects.push_back(object);
    };
    // Where an element stands: the middle of the face or edge, or the vertex, moved with its placement.
    const auto middle_of = [this](const QString &occurrence, const QJsonObject &geometry, gp_Pnt &at) {
        const std::string uid = geometry.value(QStringLiteral("body")).toString().toStdString();
        for (const NgBody &body : shown_) {
            if (body.uid != uid || (!occurrence.isEmpty() && QString::fromStdString(body.occurrence) != occurrence)) {
                continue;
            }
            const mitcad::geometry::Shape &shape = *body.shape;
            TopoDS_Shape found;
            const QString face = geometry.value(QStringLiteral("face")).toString();
            const QString edge = geometry.value(QStringLiteral("edge")).toString();
            if (!face.isEmpty()) {
                for (const int i : shape.find_faces(face.toStdString())) {
                    found = shape.face(i);
                    break;
                }
            } else if (!edge.isEmpty()) {
                for (const int i : shape.find_edges(edge.toStdString())) {
                    found = shape.edge(i);
                    break;
                }
            }
            Bnd_Box box;
            BRepBndLib::Add(found.IsNull() ? shape.occt() : found, box);
            if (box.IsVoid()) {
                return false;
            }
            double x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
            box.Get(x0, y0, z0, x1, y1, z1);
            at = gp_Pnt(0.5 * (x0 + x1), 0.5 * (y0 + y1), 0.5 * (z0 + z1));
            if (const std::optional<gp_Trsf> trsf = placement(body)) {
                at.Transform(*trsf);
            }
            return true;
        }
        return false;
    };
    const Quantity_Color violet(0.427, 0.157, 0.851, Quantity_TOC_sRGB), red(0.86, 0.15, 0.15, Quantity_TOC_sRGB);
    for (const ConstraintMark &mark : constraint_marks_) {
        std::vector<gp_Pnt> places;
        for (const auto &[occurrence, geometry] : mark.elements) {
            gp_Pnt at;
            if (middle_of(occurrence, geometry, at)) {
                places.push_back(at);
            }
        }
        if (!mark.whole.isEmpty()) {
            Bnd_Box box;
            for (const NgBody &body : shown_) {
                if (QString::fromStdString(body.path).section(QLatin1Char('/'), 0, 0) != mark.whole) {
                    continue;
                }
                Bnd_Box own;
                BRepBndLib::Add(body.shape->occt(), own);
                const std::optional<gp_Trsf> trsf = placement(body);
                if (!own.IsVoid()) {
                    box.Add(trsf ? own.Transformed(*trsf) : own);
                }
            }
            if (!box.IsVoid()) {
                double x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
                box.Get(x0, y0, z0, x1, y1, z1);
                places.emplace_back(0.5 * (x0 + x1), 0.5 * (y0 + y1), 0.5 * (z0 + z1));
            }
        }
        if (places.empty() || mark.symbol.isNull()) {
            continue;
        }
        if (places.size() > 1 && places[0].Distance(places[1]) > 1e-6) {
            const Handle(AIS_Shape) line = new AIS_Shape(BRepBuilderAPI_MakeEdge(places[0], places[1]).Edge());
            line->SetColor(mark.broken ? red : violet);
            line->Attributes()->WireAspect()->SetTypeOfLine(Aspect_TOL_DASH);
            show(line, AIS_WireFrame);
        }
        // the marker is drawn from its last row up: the picture goes in upside down
        const QImage picture = mark.symbol.mirrored(false, true).convertToFormat(QImage::Format_RGBA8888);
        const Handle(Image_PixMap) pixels = new Image_PixMap();
        if (!pixels->InitZero(Image_Format_RGBA, picture.width(), picture.height())) {
            continue;
        }
        pixels->SetTopDown(true);
        for (int row = 0; row < picture.height(); ++row) {
            std::memcpy(pixels->ChangeRow(row), picture.constScanLine(row), static_cast<size_t>(picture.width()) * 4);
        }
        for (const gp_Pnt &at : places) {
            const Handle(AIS_Point) point = new AIS_Point(new Geom_CartesianPoint(at));
            point->Attributes()->SetPointAspect(new Prs3d_PointAspect(new Graphic3d_AspectMarker3d(pixels)));
            show(point, 0);
        }
        if (!mark.text.isEmpty()) {
            const Handle(AIS_TextLabel) text = new AIS_TextLabel();
            text->SetText(TCollection_ExtendedString(mark.text.toUtf8().constData(), true));
            gp_Pnt middle = places[0];
            if (places.size() > 1) {
                middle = gp_Pnt((places[0].XYZ() + places[1].XYZ()) / 2.0);
            }
            text->SetPosition(middle);
            text->SetColor(Quantity_NOC_WHITE);
            text->SetDisplayType(Aspect_TODT_SUBTITLE);
            text->SetColorSubTitle(mark.broken ? red : violet);
            text->SetHeight(14);
            text->SetFont("Segoe UI");
            show(text, 0);
        }
    }
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::set_end_marks(std::vector<std::array<double, 3>> places, std::vector<bool> hollow) {
    end_marks_ = std::move(places);
    if (!initialized_) {
        return;
    }
    for (const Handle(AIS_InteractiveObject) &object : occt_->end_marks) {
        occt_->context->Remove(object, false);
    }
    occt_->end_marks.clear();
    const Quantity_Color colour(0.10, 0.80, 0.95, Quantity_TOC_RGB);
    const Quantity_Color grey(0.55, 0.55, 0.55, Quantity_TOC_RGB);
    for (size_t i = 0; i < end_marks_.size(); ++i) {
        const std::array<double, 3> &place = end_marks_[i];
        const bool ring = i < hollow.size() && hollow[i];
        const Handle(AIS_Point) dot = new AIS_Point(new Geom_CartesianPoint(place[0], place[1], place[2]));
        dot->SetColor(ring ? grey : colour);
        dot->SetMarker(ring ? Aspect_TOM_O : Aspect_TOM_BALL);
        dot->Attributes()->PointAspect()->SetScale(ring ? 3.0 : 5.0);
        dot->SetZLayer(Graphic3d_ZLayerId_Topmost);
        occt_->context->Display(dot, false);
        occt_->context->SetZLayer(dot, Graphic3d_ZLayerId_Topmost);
        occt_->context->Deactivate(dot);
        occt_->end_marks.push_back(dot);
    }
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::display_construction(bool keep_curves) {
    QElapsedTimer clock;
    clock.start();
    // The curves are kept on a zoom; everything else is sized in pixels and drawn again.
    QSet<QString> curve_uids;
    if (keep_curves) {
        for (const ConstructionItem &item : construction_) {
            if (item.kind == QLatin1String("curve")) {
                curve_uids.insert(item.uid);
            }
        }
    }
    QSet<QString> kept_uids;
    QSet<QString> kept_planes;
    {
        struct {
            std::vector<Handle(AIS_InteractiveObject)> construction;
            std::vector<QString> uid;
            std::vector<Quantity_Color> color;
            std::vector<Occt::ConstructionLook> look;
            std::vector<int> part;
        } kept;
        for (size_t k = 0; k < occt_->construction.size(); ++k) {
            const int part = k < occt_->construction_part.size() ? occt_->construction_part[k] : -1;
            const bool plane = keep_curves && (part == 1 || part == 2);
            const bool keep = k < occt_->construction_uid.size() && (plane || (part == 3 && curve_uids.contains(occt_->construction_uid[k])));
            if (!keep) {
                occt_->context->Remove(occt_->construction[k], false);
                continue;
            }
            (plane ? kept_planes : kept_uids).insert(occt_->construction_uid[k]);
            kept.part.push_back(part);
            kept.construction.push_back(occt_->construction[k]);
            kept.uid.push_back(occt_->construction_uid[k]);
            kept.color.push_back(occt_->construction_color[k]);
            kept.look.push_back(occt_->construction_look[k]);
        }
        occt_->construction = std::move(kept.construction);
        occt_->construction_uid = std::move(kept.uid);
        occt_->construction_part = std::move(kept.part);
        occt_->construction_color = std::move(kept.color);
        occt_->construction_look = std::move(kept.look);
    }
    if (initialized_ && (!measure_marks_.empty() || !kept_marks_.empty())) {
        display_measure();   // drawn again whenever the wireframe is
    }
    if (!initialized_ || construction_.empty()) {
        return;
    }
    const double per_unit = pixels_per_model_unit();
    const double half = per_unit > 0.0 ? kDatumHalfPixels / per_unit : 10.0;
    const Quantity_Color ink(0.95, 0.62, 0.10, Quantity_TOC_RGB);
    for (const ConstructionItem &item : construction_) {
        if (hidden_by_kind(item)) {
            continue;
        }
        // Whose each object made below is; a kept one has its note already.
        struct Note {
            Occt &occt;
            const QString &top;
            size_t from;
            ~Note() {
                for (size_t k = from; k < occt.construction.size(); ++k) {
                    occt.construction_top[occt.construction[k].get()] = top;
                }
            }
        } note{*occt_, item.top, occt_->construction.size()};
        const Quantity_Color item_color = item.colored ? Quantity_Color(item.rgb[0], item.rgb[1], item.rgb[2], Quantity_TOC_RGB) : ink;
        Occt::ConstructionLook look_of_item;
        look_of_item.symbol = item.symbol;
        look_of_item.endpoint = item.endpoint;
        look_of_item.transparency = item.opacity >= 0 ? qBound(0.0, 1.0 - item.opacity / 100.0, 0.95) : 0.8;
        look_of_item.width = item.width > 0 ? item.width : 0.0;   // 0: the default of each part
        look_of_item.pattern = line_pattern(item.line_type);
        if (item.kind == QLatin1String("point")) {
            const Handle(AIS_Point) point = new AIS_Point(new Geom_CartesianPoint(item.a[0], item.a[1], item.a[2]));
            point->SetColor(item_color);
            point->Attributes()->SetPointAspect(item.endpoint ? end_dot(item_color, false)
                                                              : point_mark(item.symbol > 0 ? item.symbol : 3, item_color, 12.0));   // a visible cross
            point->SetZLayer(Graphic3d_ZLayerId_Top);   // wireframe geometry shows through the solid
            occt_->context->Display(point, false);
            occt_->context->SetZLayer(point, occt_->wire_layer);   // over the solid: seen in it and behind it
            occt_->construction.push_back(point);
            occt_->construction_uid.push_back(item.uid);
            occt_->construction_part.push_back(0);
            occt_->construction_color.push_back(item_color);
            occt_->construction_look.push_back(look_of_item);
        } else if (item.kind == QLatin1String("plane")) {
            if (kept_planes.contains(item.uid)) {
                continue;
            }
            const gp_Vec x(item.b[0], item.b[1], item.b[2]);
            const gp_Vec y(item.c[0], item.c[1], item.c[2]);
            if (x.Magnitude() < 1e-9 || y.Magnitude() < 1e-9 || x.Crossed(y).Magnitude() < 1e-9) {
                continue;
            }
            // In pixels about its own middle, which the view anchors at the plane: the same size at any zoom, made once.
            const gp_Pnt middle(item.a[0], item.a[1], item.a[2]);
            const gp_Pln plane(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(x.Crossed(y)), gp_Dir(x)));
            const TopoDS_Shape face = BRepBuilderAPI_MakeFace(plane, -kDatumHalfPixels, kDatumHalfPixels, -kDatumHalfPixels, kDatumHalfPixels);
            const Handle(AIS_Shape) sheet = new AIS_Shape(face);
            sheet->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_ZoomPers, middle));
            sheet->SetDisplayMode(AIS_Shaded);
            sheet->SetColor(item.colored ? item_color : Quantity_Color(0.98, 0.84, 0.30, Quantity_TOC_RGB));
            sheet->SetTransparency(look_of_item.transparency);
            sheet->SetZLayer(Graphic3d_ZLayerId_Top);
            occt_->context->Display(sheet, false);
            occt_->context->SetZLayer(sheet, occt_->wire_layer);   // over the solid: seen in it and behind it
            occt_->construction.push_back(sheet);
            occt_->construction_uid.push_back(item.uid);
            occt_->construction_part.push_back(1);
            occt_->construction_color.push_back(item_color);
            occt_->construction_look.push_back(look_of_item);
            const Handle(AIS_Shape) border = new AIS_Shape(face);
            border->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_ZoomPers, middle));
            border->SetDisplayMode(AIS_WireFrame);
            border->SetColor(item_color);
            if (item.width > 0) {
                border->SetWidth(item.width);
            }
            border->Attributes()->WireAspect()->Aspect()->SetLinePattern(look_of_item.pattern);
            border->SetZLayer(Graphic3d_ZLayerId_Top);
            occt_->context->Display(border, false);
            occt_->context->SetZLayer(border, occt_->wire_layer);   // over the solid: seen in it and behind it
            occt_->context->Deactivate(border);
            occt_->construction.push_back(border);
            occt_->construction_uid.push_back(item.uid);
            occt_->construction_part.push_back(2);
            occt_->construction_color.push_back(item_color);
            occt_->construction_look.push_back(look_of_item);
        } else if (item.kind == QLatin1String("frame") && frames_shown_) {
            // An axis system: its three axes from the origin, X red, Y green, Z blue, over the solid like the rest of the wireframe.
            const gp_Vec x(item.b[0], item.b[1], item.b[2]), y(item.c[0], item.c[1], item.c[2]);
            if (x.Magnitude() < 1e-9 || y.Magnitude() < 1e-9) {
                continue;
            }
            const gp_Pnt origin(item.a[0], item.a[1], item.a[2]);
            const gp_Vec axes[3] = {x.Normalized(), y.Normalized(), x.Normalized().Crossed(y.Normalized())};
            const Quantity_Color colors[3] = {Quantity_Color(0.90, 0.15, 0.10, Quantity_TOC_RGB), Quantity_Color(0.10, 0.65, 0.20, Quantity_TOC_RGB),
                                              Quantity_Color(0.15, 0.30, 0.90, Quantity_TOC_RGB)};
            for (int a = 0; a < 3; ++a) {
                const Handle(AIS_Shape) line = new AIS_Shape(BRepBuilderAPI_MakeEdge(origin, origin.Translated(axes[a] * (4.5 * half))));
                line->SetColor(colors[a]);
                line->SetWidth(2.5);
                line->SetZLayer(Graphic3d_ZLayerId_Top);
                occt_->context->Display(line, false);
                occt_->context->SetZLayer(line, occt_->wire_layer);
                occt_->construction.push_back(line);
                occt_->construction_uid.push_back(item.uid);
                occt_->construction_part.push_back(4);
                occt_->construction_color.push_back(colors[a]);
                occt_->construction_look.push_back(look_of_item);
            }
        } else if (item.kind == QLatin1String("curve")) {
            if (kept_uids.contains(item.uid)) {
                continue;   // drawn already, a zoom does not change it
            }
            // one polyline per run, nothing across a gap
            std::vector<std::vector<gp_Pnt>> runs(1);
            for (size_t i = 0; i < item.polyline.size(); ++i) {
                if (i > 0 && std::find(item.breaks.begin(), item.breaks.end(), i) != item.breaks.end()) {
                    runs.emplace_back();
                }
                const std::array<double, 3> &q = item.polyline[i];
                runs.back().emplace_back(q[0], q[1], q[2]);
            }
            if (std::none_of(runs.begin(), runs.end(), [](const std::vector<gp_Pnt> &run) { return run.size() >= 2; })) {
                continue;
            }
            const Handle(NgPolylineObject) line = new NgPolylineObject(std::move(runs), item_color, item.width > 0 ? item.width : 1.5);
            line->Attributes()->WireAspect()->Aspect()->SetLinePattern(look_of_item.pattern);
            line->SetZLayer(Graphic3d_ZLayerId_Top);
            occt_->context->Display(line, false);
            occt_->context->SetZLayer(line, occt_->wire_layer);
            occt_->construction.push_back(line);
            occt_->construction_uid.push_back(item.uid);
            occt_->construction_part.push_back(3);   // lit and picked as an axis is
            occt_->construction_color.push_back(item_color);
            occt_->construction_look.push_back(look_of_item);
        } else if (item.kind == QLatin1String("axis")) {
            const gp_Vec direction(item.b[0], item.b[1], item.b[2]);
            if (direction.Magnitude() < 1e-9) {
                continue;
            }
            const gp_Dir unit(direction);
            const gp_Pnt origin(item.a[0], item.a[1], item.a[2]);
            // An infinite line runs across the whole view (twenty screens each way, drawn again when the zoom changes); a line of a length from end to end.
            const double reach = per_unit > 0.0 ? 20.0 * (width() + height()) / per_unit : 3 * half;
            const double from = item.finite ? item.t0 : -reach, to = item.finite ? item.t1 : reach;
            if (to - from < 1e-9) {
                continue;   // a line of no length is not drawn
            }
            const Handle(AIS_Shape) line = new AIS_Shape(BRepBuilderAPI_MakeEdge(origin.Translated(gp_Vec(unit) * from),
                                                                                  origin.Translated(gp_Vec(unit) * to)));
            if (!item.finite) {
                line->SetInfiniteState(true);   // Fit All does not take an infinite line's length for the size of the part
            }
            line->SetColor(item_color);
            line->SetWidth(item.width > 0 ? item.width : 1.5);
            line->Attributes()->WireAspect()->Aspect()->SetLinePattern(look_of_item.pattern);
            line->SetZLayer(Graphic3d_ZLayerId_Top);
            occt_->context->Display(line, false);
            occt_->context->SetZLayer(line, occt_->wire_layer);   // over the solid: seen in it and behind it
            occt_->construction.push_back(line);
            occt_->construction_uid.push_back(item.uid);
            occt_->construction_part.push_back(3);
            occt_->construction_color.push_back(item_color);
            occt_->construction_look.push_back(look_of_item);
        }
    }
    for (size_t k = 0; k < occt_->construction.size() && k < occt_->construction_uid.size(); ++k) {
        if (!unpickable_.isEmpty() && occt_->construction_uid[k].section(QLatin1Char(':'), 0, 0) == unpickable_) {
            occt_->context->Deactivate(occt_->construction[k]);
        } else if (kept_uids.contains(occt_->construction_uid[k])
                   || (kept_planes.contains(occt_->construction_uid[k]) && occt_->construction_part[k] == 1)) {   // (a border is never picked)
            occt_->context->Activate(occt_->construction[k]);   // a kept one may have been unpickable before
        }
    }
    apply_selection_look();   // a selected element stays lit when the elements are drawn again
    const qint64 took = clock.elapsed();
    if (took >= 50) {
        cadcat::log_line(QStringLiteral("viewer: wireframe drawn in %1 ms (%2 elements, %3 curves kept)")
                             .arg(took).arg(construction_.size()).arg(kept_uids.size()));
    }
}

void NgViewer::display_datum_planes() {
    for (const Handle(AIS_Shape) &datum : occt_->datums) {
        occt_->context->Remove(datum, false);
    }
    occt_->datums.clear();
    occt_->datum_keys.clear();
    datum_scale_ = 0.0;
    if (!initialized_ || !datum_planes_) {
        return;
    }
    const double per_unit = pixels_per_model_unit();
    if (per_unit <= 0.0) {
        return;   // nothing measured to size the squares by
    }
    datum_scale_ = per_unit;
    const double half = kDatumHalfPixels;   // in pixels: the view holds the squares at this size at any zoom

    // The classic three origin datums, named and framed as the kernel
    // names its plane references: xy, yz and the kernel's xz for what
    // Classic CAD calls the zx plane.
    // Coloured like the compass arrows: the plane whose normal is X (yz) red, Y (zx) green, Z (xy) blue.
    const struct {
        gp_Dir normal;
        Quantity_Color color;
        const char *key;   // the kernel's plane reference
    } planes[3] = {{gp_Dir(1, 0, 0), Quantity_Color(0.88, 0.27, 0.24, Quantity_TOC_RGB), "yz"},
                   {gp_Dir(0, 1, 0), Quantity_Color(0.27, 0.69, 0.33, Quantity_TOC_RGB), "xz"},
                   {gp_Dir(0, 0, 1), Quantity_Color(0.27, 0.51, 0.92, Quantity_TOC_RGB), "xy"}};
    for (const auto &entry : planes) {
        if ((hidden_kinds_ & HideOriginPlanes) != 0) {
            break;
        }
        const gp_Pln plane(gp_Pnt(0, 0, 0), entry.normal);
        const TopoDS_Shape face = BRepBuilderAPI_MakeFace(plane, -half, half, -half, half);

        // The sheet: very transparent, the colour barely tints what is behind it.
        const Handle(AIS_Shape) sheet = new AIS_Shape(face);
        sheet->SetDisplayMode(AIS_Shaded);
        sheet->SetColor(entry.color);
        sheet->SetTransparency(0.85);
        sheet->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_ZoomPers, gp_Pnt(0, 0, 0)));
        occt_->context->Display(sheet, false);
        occt_->context->SetZLayer(sheet, Graphic3d_ZLayerId_Topmost);   // seen in the solid and behind it
        occt_->datums.push_back(sheet);   // stays pickable: a click on a plane selects it
        occt_->datum_keys.push_back(entry.key);

        // The border carries the colour: a clear line round the sheet, never swallowed by the shading.
        const Handle(AIS_Shape) edge = new AIS_Shape(face);
        edge->SetDisplayMode(AIS_WireFrame);
        edge->SetColor(entry.color);
        edge->SetZLayer(Graphic3d_ZLayerId_Top);
        edge->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_ZoomPers, gp_Pnt(0, 0, 0)));
        occt_->context->Display(edge, false);
        occt_->context->Deactivate(edge);
        occt_->datums.push_back(edge);
    }
    apply_selection_look();
    display_construction();
}

double NgViewer::pixels_per_model_unit() const {
    // The view's own zoom: how far in the model a run of pixels reaches. The same however the picture is turned - measured
    // along the model's axes it changed with every turn, and the planes sized by it pulsed while the part was rotated.
    constexpr Standard_Integer kProbe = 1000;
    const double model = occt_->view->Convert(kProbe);
    return model > 0.0 ? kProbe / model : 0.0;
}

void NgViewer::sync_datum_planes() {
    if (sketching_) {
        emit sketch_view_changed();   // what is sized in pixels follows the zoom
    }
    if (!initialized_ || (!datum_planes_ && construction_.empty())) {
        return;
    }
    const double per_unit = pixels_per_model_unit();
    if (per_unit <= 0.0) {
        return;
    }
    // Only a zoom that actually moved the picture is worth new squares.
    if (datum_scale_ > 0.0 && std::abs(per_unit - datum_scale_) <= 0.01 * datum_scale_) {
        return;
    }
    if (datum_planes_ && datum_scale_ <= 0.0) {
        display_datum_planes();   // not measured yet
    } else {
        // The planes keep their size in pixels by themselves; the points, axes and frames are drawn again.
        datum_scale_ = per_unit;
        display_construction(true);
    }
    occt_->view->Redraw();
}

bool NgViewer::dump_to(const QString &path) {
    if (!initialized_) {
        return false;
    }
    occt_->view->Redraw();
    return occt_->view->Dump(path.toUtf8().constData());
}

void NgViewer::clear_bodies() {
    pending_.clear();
    if (!initialized_) {
        return;
    }
    for (const Handle(AIS_Shape) & shape : occt_->shapes) {
        occt_->context->Remove(shape, false);
    }
    occt_->shapes.clear();
    for (const Handle(AIS_Shape) & wire : occt_->edge_sets) {
        occt_->context->Remove(wire, false);
    }
    occt_->edge_sets.clear();
    for (const Handle(AIS_Shape) &lines : occt_->edge_lines) {
        occt_->context->Remove(lines, false);
    }
    occt_->edge_lines.clear();
    display_datum_planes();
    occt_->view->Redraw();
}

void NgViewer::carry_camera(const std::array<double, 16> &motion) {
    if (!initialized_) {
        return;
    }
    gp_Trsf trsf;
    trsf.SetValues(motion[0], motion[1], motion[2], motion[3], motion[4], motion[5], motion[6], motion[7], motion[8], motion[9], motion[10], motion[11]);
    occt_->view->Camera()->Transform(trsf);
}

void NgViewer::fit_all() {
    held_pivot_.reset();
    if (initialized_ && (!occt_->shapes.empty() || !construction_.empty())) {
        occt_->view->FitAll();
        occt_->view->ZFitAll();
        sync_datum_planes();
    }
}

void NgViewer::fit_sketch_box(double u0, double v0, double u1, double v1) {
    if (!initialized_) {
        return;
    }
    const NgSketchFrame &f = sketch_frame_;
    Bnd_Box box;
    for (const double u : {u0, u1}) {
        for (const double v : {v0, v1}) {
            box.Add(gp_Pnt(f.origin[0] + u * f.x_axis[0] + v * f.y_axis[0], f.origin[1] + u * f.x_axis[1] + v * f.y_axis[1],
                           f.origin[2] + u * f.x_axis[2] + v * f.y_axis[2]));
        }
    }
    held_pivot_.reset();
    occt_->view->FitAll(box, 0.2);
    occt_->view->ZFitAll();
    occt_->view->Redraw();
    sync_datum_planes();
}

void NgViewer::zoom_step(double factor) {
    if (!initialized_) {
        return;
    }
    occt_->view->SetScale(occt_->view->Scale() * factor);
    occt_->view->Redraw();
    sync_datum_planes();
}

QString NgViewer::debug_timing() {
    if (!initialized_) {
        return QStringLiteral("view not initialized");
    }
    QElapsedTimer watch;
    watch.start();
    for (int i = 0; i < 10; ++i) {
        occt_->view->Turn(0.0, 0.0, 0.05);
        occt_->view->Redraw();
    }
    const qint64 turning = watch.restart();
    QStringList looks;
    for (int i = 0; i < 6; ++i) {
        const QPoint at(width() * (3 + i) / 10, height() / 2 + (i % 2) * height() / 10);
        hover_element(&at);
        looks << QString::number(watch.restart());
    }
    hover_element(nullptr);
    return QStringLiteral("10 turned redraws %1 ms; looks under the cursor %2 ms").arg(turning).arg(looks.join(QLatin1Char(' ')));
}

void NgViewer::sync_size() {
    if (initialized_) {
        occt_->view->MustBeResized();
        sync_datum_planes();
        occt_->view->Redraw();
    }
}

QSize NgViewer::picture_size() const {
    int width = 0, height = 0;
    if (initialized_ && !occt_->view->Window().IsNull()) {
        occt_->view->Window()->Size(width, height);
    }
    return QSize(width, height);
}

void NgViewer::view_along(double x, double y, double z) {
    if (!initialized_) {
        return;
    }
    occt_->view->SetProj(x, y, z);
    if (!occt_->shapes.empty()) {
        occt_->view->ZFitAll();
    }
    sync_datum_planes();
}

void NgViewer::set_hidden_kinds(int kinds) {
    if (kinds == hidden_kinds_) {
        return;
    }
    hidden_kinds_ = kinds;
    if (!initialized_) {
        return;
    }
    pending_ = shown_;   // drawn again, as when the graphics options change
    display_pending(false);
    if (!datum_planes_) {
        display_construction();
    }
    display_constraint_marks();
    apply_selection_look();
    occt_->view->Redraw();
}

QSet<QString> NgViewer::names_hidden_by_kind() const {
    QSet<QString> names;
    if (hidden_kinds_ == 0) {
        return names;
    }
    for (const ConstructionItem &item : construction_) {
        if (hidden_by_kind(item)) {
            names.insert(item.uid);
        }
    }
    // A feature, and a name, is hidden when every body of it is.
    QHash<QString, bool> all_hidden;
    const auto take = [this, &all_hidden](const QString &key, const NgBody &body) {
        all_hidden.insert(key, all_hidden.value(key, true) && hidden_by_kind(body));
    };
    for (const NgBody &body : pending_.empty() ? shown_ : pending_) {
        const QString uid = QString::fromStdString(body.uid);
        take(uid, body);
        take(uid.section(QLatin1Char('.'), 0, 0), body);
        take(QStringLiteral("ctxbody:") + QString::fromStdString(body.name), body);
    }
    for (const NgBody &body : context_) {
        take(QStringLiteral("ctxbody:") + QString::fromStdString(body.name), body);
    }
    for (auto it = all_hidden.cbegin(); it != all_hidden.cend(); ++it) {
        if (it.value() && !it.key().isEmpty()) {
            names.insert(it.key());
        }
    }
    return names;
}

bool NgViewer::hidden_by_kind(const NgBody &body) const {
    if ((hidden_kinds_ & (HideWireframe | HideSurfaces)) == 0) {
        return false;
    }
    const TopoDS_Shape shape = body.shape->occt();
    if (TopExp_Explorer(shape, TopAbs_SOLID).More()) {
        return false;
    }
    const TopExp_Explorer face(shape, TopAbs_FACE);
    if (!face.More()) {
        return (hidden_kinds_ & HideWireframe) != 0;
    }
    // A mesh (an STL: triangles with no surface under them) is not surface geometry.
    return (hidden_kinds_ & HideSurfaces) != 0 && !BRep_Tool::Surface(TopoDS::Face(face.Current())).IsNull();
}

bool NgViewer::hidden_by_kind(const ConstructionItem &item) const {
    if (item.kind == QLatin1String("plane")) {
        // (the origin planes of an assembly's parts come as "ctx:file|datum:xy")
        return (hidden_kinds_ & (item.uid.contains(QLatin1String("datum:")) ? HideOriginPlanes : HidePlanes)) != 0;
    }
    return (hidden_kinds_ & HideWireframe) != 0
           && (item.kind == QLatin1String("point") || item.kind == QLatin1String("axis") || item.kind == QLatin1String("curve"));
}

void NgViewer::set_frames_shown(bool shown) {
    frames_shown_ = shown;
    set_construction(construction_);
}

void NgViewer::set_direction(Direction direction) {
    if (!initialized_) {
        return;
    }
    occt_->view->SetProj(orientation(direction), perspective_);
    if (!occt_->shapes.empty()) {
        occt_->view->ZFitAll();
    }
    sync_datum_planes();
}

namespace {

gp_Pnt on_plane(const NgSketchFrame &f, double u, double v) {
    return gp_Pnt(f.origin[0] + u * f.x_axis[0] + v * f.y_axis[0], f.origin[1] + u * f.x_axis[1] + v * f.y_axis[1],
                  f.origin[2] + u * f.x_axis[2] + v * f.y_axis[2]);
}

// The edge a sketch curve is in space; null for a curve too small to draw.
TopoDS_Shape sketch_edge(const NgSketchFrame &frame, const NgSketchCurve &curve) {
    if (curve.kind == NgSketchCurve::Kind::Polyline) {
        if (curve.poly.size() < 2) {
            return TopoDS_Shape();
        }
        BRepBuilderAPI_MakePolygon polygon;
        for (const std::array<double, 2> &point : curve.poly) {
            polygon.Add(on_plane(frame, point[0], point[1]));
        }
        return polygon.IsDone() ? TopoDS_Shape(polygon.Wire()) : TopoDS_Shape();
    }
    if (curve.kind == NgSketchCurve::Kind::Line) {
        const gp_Pnt a = on_plane(frame, curve.a[0], curve.a[1]);
        const gp_Pnt b = on_plane(frame, curve.b[0], curve.b[1]);
        return a.Distance(b) < 1e-9 ? TopoDS_Shape() : TopoDS_Shape(BRepBuilderAPI_MakeEdge(a, b).Edge());
    }
    if (curve.radius <= 1e-9) {
        return TopoDS_Shape();
    }
    const gp_Dir normal(frame.normal[0], frame.normal[1], frame.normal[2]);
    const gp_Dir x_axis(frame.x_axis[0], frame.x_axis[1], frame.x_axis[2]);
    const gp_Circ circle(gp_Ax2(on_plane(frame, curve.a[0], curve.a[1]), normal, x_axis), curve.radius);
    if (curve.kind == NgSketchCurve::Kind::Arc) {
        if (std::abs(curve.end_angle - curve.start_angle) < 1e-9) {
            return TopoDS_Shape();
        }
        double end = curve.end_angle;
        while (end <= curve.start_angle) {
            end += 2.0 * 3.14159265358979323846;   // counter-clockwise from the start to the end
        }
        return BRepBuilderAPI_MakeEdge(circle, curve.start_angle, end).Edge();
    }
    return BRepBuilderAPI_MakeEdge(circle).Edge();
}

} // namespace

void NgViewer::set_displayed_sketches(const std::vector<NgDisplayedSketch> &sketches) {
    if (!initialized_) {
        return;
    }
    for (const Handle(AIS_Shape) &shape : occt_->shown_sketch_shapes) {
        occt_->context->Remove(shape, false);
    }
    occt_->shown_sketch_shapes.clear();
    for (const Handle(AIS_Point) &mark : occt_->shown_sketch_marks) {
        occt_->context->Remove(mark, false);
    }
    occt_->shown_sketch_marks.clear();
    sketch_elements_.clear();
    for (const NgDisplayedSketch &sketch : sketches) {
        const QString prefix = QStringLiteral("sketch:") + sketch.uid + QLatin1Char(':');
        // Where the drawn curves have an end or a centre: a point there is the curve's, not a point of its own.
        std::vector<gp_Pnt> owned;
        for (const NgSketchCurve &curve : sketch.curves) {
            const TopoDS_Shape edge = sketch_edge(sketch.frame, curve);
            if (edge.IsNull()) {
                continue;
            }
            if (curve.kind != NgSketchCurve::Kind::Line) {
                owned.push_back(on_plane(sketch.frame, curve.a[0], curve.a[1]));   // a centre
            }
            for (TopExp_Explorer explorer(edge, TopAbs_VERTEX); explorer.More(); explorer.Next()) {
                owned.push_back(BRep_Tool::Pnt(TopoDS::Vertex(explorer.Current())));
            }
        }
        for (const NgDisplayedSketch::Point &point : sketch.points) {
            const gp_Pnt at = on_plane(sketch.frame, point.u, point.v);
            sketch_elements_.push_back({prefix + point.id, {{at.X(), at.Y(), at.Z()}}});
            bool alone = true;
            for (const gp_Pnt &other : owned) {
                if (other.Distance(at) < 1e-6) {
                    alone = false;
                    break;
                }
            }
            if (alone) {
                // A point of the sketch that no curve owns: a cross in the colour of the sketch's curves.
                const Handle(AIS_Point) mark = new AIS_Point(new Geom_CartesianPoint(at));
                mark->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_PLUS, Quantity_Color(1.0, 0.82, 0.15, Quantity_TOC_RGB), 6.0));
                mark->SetColor(Quantity_Color(1.0, 0.82, 0.15, Quantity_TOC_RGB));
                occt_->context->Display(mark, false);
                occt_->context->SetZLayer(mark, Graphic3d_ZLayerId_Topmost);
                occt_->context->Deactivate(mark);
                occt_->shown_sketch_marks.push_back(mark);
            }
        }
        for (std::size_t i = 0; i < sketch.curves.size(); ++i) {
            const TopoDS_Shape edge = sketch_edge(sketch.frame, sketch.curves[i]);
            if (edge.IsNull() || sketch.curve_ids.value(static_cast<int>(i)).isEmpty()) {
                continue;
            }
            SketchElement element{prefix + sketch.curve_ids.value(static_cast<int>(i)), {}};
            for (TopExp_Explorer explorer(edge, TopAbs_EDGE); explorer.More(); explorer.Next()) {
                const BRepAdaptor_Curve adaptor(TopoDS::Edge(explorer.Current()));
                const double from = adaptor.FirstParameter(), to = adaptor.LastParameter();
                const int steps = adaptor.GetType() == GeomAbs_Line ? 1 : 96;
                for (int k = 0; k <= steps; ++k) {
                    const gp_Pnt at = adaptor.Value(from + (to - from) * k / steps);
                    element.run.push_back({at.X(), at.Y(), at.Z()});
                }
            }
            sketch_elements_.push_back(element);
            Handle(AIS_Shape) shape = new AIS_Shape(edge);
            shape->SetColor(Quantity_Color(1.0, 0.82, 0.15, Quantity_TOC_RGB));
            shape->SetWidth(2.0);
            occt_->context->Display(shape, AIS_WireFrame, -1, false);
            occt_->context->SetZLayer(shape, Graphic3d_ZLayerId_Topmost);
            occt_->shown_sketch_shapes.push_back(shape);
        }
    }
    light_sketch_elements();
    occt_->context->UpdateCurrentViewer();
}

QString NgViewer::sketch_element_at(const QPoint &pos) const {
    if (!initialized_) {
        return QString();
    }
    const double k = devicePixelRatioF();
    const double x = pos.x() * k, y = pos.y() * k;
    const auto pixel = [this](const std::array<double, 3> &at) {
        int px = 0, py = 0;
        occt_->view->Convert(at[0], at[1], at[2], px, py);
        return QPointF(px, py);
    };
    // A point wins over the curves that end in it.
    QString found;
    double best = 9 * k;
    for (const SketchElement &element : sketch_elements_) {
        if (element.run.size() == 1) {
            const QPointF p = pixel(element.run.front());
            const double distance = std::hypot(p.x() - x, p.y() - y);
            if (distance < best) {
                best = distance;
                found = element.key;
            }
        }
    }
    if (!found.isEmpty()) {
        return found;
    }
    best = 8 * k;
    for (const SketchElement &element : sketch_elements_) {
        for (std::size_t i = 0; i + 1 < element.run.size(); ++i) {
            const QPointF a = pixel(element.run[i]), b = pixel(element.run[i + 1]);
            const double dx = b.x() - a.x(), dy = b.y() - a.y(), length = dx * dx + dy * dy;
            const double t = length > 0 ? std::clamp(((x - a.x()) * dx + (y - a.y()) * dy) / length, 0.0, 1.0) : 0.0;
            const double distance = std::hypot(x - a.x() - t * dx, y - a.y() - t * dy);
            if (distance < best) {
                best = distance;
                found = element.key;
            }
        }
    }
    return found;
}

void NgViewer::light_sketch_elements() {
    if (!initialized_) {
        return;
    }
    for (const Handle(AIS_Shape) &shape : occt_->lit_sketch_shapes) {
        occt_->context->Remove(shape, false);
    }
    occt_->lit_sketch_shapes.clear();
    for (const SketchElement &element : sketch_elements_) {
        // A whole sketch picked in the tree ("sketch:F1:") lights all its curves.
        const QString whole = element.key.left(element.key.lastIndexOf(QLatin1Char(':')) + 1);
        const bool chosen = chosen_.contains(element.key) || (element.run.size() > 1 && chosen_.contains(whole));
        const bool pointed = (project_picking_ && element.key == hover_sketch_)
                             || (sketch_picking_ && !hover_sketch_.isEmpty() && element.key.startsWith(hover_sketch_.left(hover_sketch_.lastIndexOf(QLatin1Char(':')) + 1)));
        if (!chosen && !pointed) {
            continue;
        }
        const Quantity_Color color = chosen ? Quantity_Color(0.90, 0.20, 0.10, Quantity_TOC_RGB)
                                            : Quantity_Color(1.0, 0.5, 0.0, Quantity_TOC_RGB);
        TopoDS_Shape drawn;
        if (element.run.size() == 1) {
            drawn = BRepBuilderAPI_MakeVertex(gp_Pnt(element.run[0][0], element.run[0][1], element.run[0][2])).Vertex();
        } else {
            BRepBuilderAPI_MakePolygon polygon;
            for (const std::array<double, 3> &at : element.run) {
                polygon.Add(gp_Pnt(at[0], at[1], at[2]));
            }
            if (!polygon.IsDone()) {
                continue;
            }
            drawn = polygon.Wire();
        }
        Handle(AIS_Shape) shape = new AIS_Shape(drawn);
        shape->SetColor(color);
        shape->SetWidth(4.0);
        shape->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_BALL, color, 2.0));
        occt_->context->Display(shape, AIS_WireFrame, -1, false);
        occt_->context->SetZLayer(shape, Graphic3d_ZLayerId_TopOSD);   // over the sketch's own yellow line
        occt_->lit_sketch_shapes.push_back(shape);
    }
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::pick_wire(const QString &key, bool add) {
    if (!add) {
        clear_picks();
        const bool same = chosen_.size() == 1 && chosen_.front() == key;
        chosen_.clear();
        if (!same) {
            chosen_ << key;
        }
    } else if (chosen_.removeAll(key) == 0) {
        chosen_ << key;
    }
    selected_uid_.clear();
    apply_selection_look();
    apply_construction_look();
    light_sketch_elements();
    occt_->context->UpdateCurrentViewer();
    emit element_picked(QString(), QStringLiteral("wire"), 0, key);
}

void NgViewer::begin_sketch(const NgSketchFrame &frame) {
    set_sketch_grid(0.0);
    sketching_ = true;
    sketch_frame_ = frame;
    if (!initialized_) {
        return;
    }
    clear_picks();
    // Looking straight at the plane, the sketch's x to the right and y up (unless Options > Sketcher keeps the view).
    const bool turn = NgSketcherSettings::load().parallel_to_screen;
    if (turn) {
        occt_->view->SetProj(frame.normal[0], frame.normal[1], frame.normal[2]);
        occt_->view->SetUp(frame.y_axis[0], frame.y_axis[1], frame.y_axis[2]);
    }
    if (!turn) {
        // The view stays as the person has it.
    } else if (occt_->shapes.empty()) {
        // Nothing drawn yet: a window of 120 mm about the origin, so that a click lands somewhere sensible.
        Bnd_Box box;
        box.Add(on_plane(frame, -60, -40));
        box.Add(on_plane(frame, 60, 40));
        occt_->view->FitAll(box);
    } else {
        occt_->view->FitAll();
    }
    occt_->view->ZFitAll();
    sync_datum_planes();
    setCursor(Qt::CrossCursor);
}

void NgViewer::look_at_sketch() {
    if (!sketching_ || !initialized_) {
        return;
    }
    occt_->view->SetProj(sketch_frame_.normal[0], sketch_frame_.normal[1], sketch_frame_.normal[2]);
    occt_->view->SetUp(sketch_frame_.y_axis[0], sketch_frame_.y_axis[1], sketch_frame_.y_axis[2]);
    occt_->view->FitAll();
    occt_->view->ZFitAll();
    sync_datum_planes();
}

void NgViewer::end_sketch() {
    set_sketch_grid(0.0);
    sketching_ = false;
    unsetCursor();
    set_sketch_curves({}, {});
    set_sketch_labels({});
}

namespace {

// The classic sketch colours: white until fully constrained, then green; yellow axes; muted construction lines.
Quantity_Color color_of(int code, const Quantity_Color &fallback) {
    switch (code) {
    case SketchGreen:
    case SketchConstructionDone:
    case SketchAxisDone:
        return Quantity_Color(0.15, 0.85, 0.2, Quantity_TOC_RGB);
    case SketchBlue:
        return Quantity_Color(0.3, 0.55, 1.0, Quantity_TOC_RGB);   // the shape is defined, its place is not
    case SketchRed:
        return Quantity_Color(1.0, 0.2, 0.2, Quantity_TOC_RGB);    // over-constrained
    case SketchYellow:
        return Quantity_Color(1.0, 0.85, 0.1, Quantity_TOC_RGB);
    case SketchConstruction:
        return Quantity_Color(0.55, 0.7, 0.95, Quantity_TOC_RGB);
    case SketchSelected:
        return Quantity_Color(1.0, 0.5, 0.0, Quantity_TOC_RGB);
    case SketchAxis:
        return Quantity_Color(0.95, 0.55, 0.1, Quantity_TOC_RGB);   // the sketch's Axis element: orange, dash-dot
    case SketchHover:
        return Quantity_Color(1.0, 0.95, 0.3, Quantity_TOC_RGB);   // what a click would pick, lit before the click
    default:
        return fallback;
    }
}

} // namespace

void NgViewer::set_sketch_labels(const std::vector<NgSketchLabel> &labels) {
    if (!initialized_) {
        return;
    }
    for (const Handle(AIS_TextLabel) &label : occt_->sketch_labels) {
        occt_->context->Remove(label, false);
    }
    occt_->sketch_labels.clear();
    for (const NgSketchLabel &label : labels) {
        Handle(AIS_TextLabel) text = new AIS_TextLabel();
        text->SetText(TCollection_ExtendedString(label.text.toUtf8().constData(), true));
        text->SetPosition(on_plane(sketch_frame_, label.at[0], label.at[1]));
        text->SetHeight(15.0);
        text->SetColor(color_of(label.color, Quantity_Color(1, 1, 1, Quantity_TOC_RGB)));
        text->SetZLayer(Graphic3d_ZLayerId_Topmost);
        occt_->context->Display(text, 0, -1, false);
        occt_->sketch_labels.push_back(text);
    }
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::set_sketch_curves(const std::vector<NgSketchCurve> &saved, const std::vector<NgSketchCurve> &preview,
                                 const std::vector<NgSketchCurve> &selected) {
    if (!initialized_) {
        return;
    }
    for (const Handle(AIS_Shape) &shape : occt_->sketch_shapes) {
        occt_->context->Remove(shape, false);
    }
    occt_->sketch_shapes.clear();
    const auto add = [&](const std::vector<NgSketchCurve> &curves, const Quantity_Color &color) {
        for (const NgSketchCurve &curve : curves) {
            const TopoDS_Shape edge = sketch_edge(sketch_frame_, curve);
            if (edge.IsNull()) {
                continue;
            }
            Handle(AIS_Shape) shape = new AIS_Shape(edge);
            shape->SetColor(color_of(curve.color, color));
            shape->SetWidth(curve.color == SketchHover ? 4.0 : 2.0);
            if (curve.color == SketchAxis || curve.color == SketchAxisDone) {
                shape->Attributes()->WireAspect()->SetTypeOfLine(Aspect_TOL_DOTDASH);
            } else if (curve.color == SketchConstruction || curve.color == SketchConstructionDone) {
                shape->Attributes()->WireAspect()->SetTypeOfLine(Aspect_TOL_DASH);   // auxiliary geometry is dashed
            }
            occt_->context->Display(shape, AIS_WireFrame, -1, false);
            occt_->context->SetZLayer(shape, Graphic3d_ZLayerId_Topmost);
            occt_->sketch_shapes.push_back(shape);
        }
    };
    add(saved, Quantity_Color(1.0, 1.0, 1.0, Quantity_TOC_RGB));
    add(preview, Quantity_Color(0.3, 0.95, 0.45, Quantity_TOC_RGB));
    add(selected, occ_color(gfx_.selected));   // the picked ones, orange as in the tree
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::set_sketch_grid(double step, const QString &key) {
    if (!initialized_) {
        return;
    }
    if (!sketching_) {
        step = 0.0;
    }
    // The grid goes with the view: it is drawn about the block of a hundred squares under the middle of the picture.
    // About the origin alone a fine step would end a few millimetres from it.
    constexpr int kBlock = 100;
    long long at[2] = {0, 0};
    double u = 0.0, v = 0.0;
    if (step > 0.0 && sketch_point_at(QPoint(width() / 2, height() / 2), u, v)) {
        at[0] = std::llround(u / (kBlock * step));
        at[1] = std::llround(v / (kBlock * step));
    }
    if (step == occt_->sketch_grid_step && key == occt_->sketch_grid_words && at[0] == occt_->sketch_grid_at[0]
        && at[1] == occt_->sketch_grid_at[1] && (step <= 0.0 || !occt_->sketch_grid.empty())) {
        return;   // the overlay is made again often, the grid only with another step
    }
    for (const Handle(AIS_Shape) &shape : occt_->sketch_grid) {
        occt_->context->Remove(shape, false);
    }
    occt_->sketch_grid.clear();
    occt_->sketch_grid_step = step;
    occt_->sketch_grid_words = key;
    occt_->sketch_grid_at[0] = at[0];
    occt_->sketch_grid_at[1] = at[1];
    if (!occt_->sketch_grid_key.IsNull()) {
        occt_->context->Remove(occt_->sketch_grid_key, false);
        occt_->sketch_grid_key.Nullify();
    }
    if (step > 0.0 && !key.isEmpty()) {
        // Fixed to the corner of the window, on a plate of its own: readable over any background and body.
        Handle(AIS_TextLabel) text = new AIS_TextLabel();
        text->SetText(TCollection_ExtendedString(key.toUtf8().constData(), true));
        text->SetPosition(gp_Pnt(0.0, 0.0, 0.0));
        text->SetHeight(15.0 * devicePixelRatioF());
        text->SetColor(Quantity_Color(1.0, 1.0, 1.0, Quantity_TOC_sRGB));
        text->SetDisplayType(Aspect_TODT_SUBTITLE);
        text->SetColorSubTitle(Quantity_Color(0.20, 0.23, 0.28, Quantity_TOC_sRGB));
        text->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_2d, Aspect_TOTP_LEFT_LOWER, Graphic3d_Vec2i(16, 16)));
        text->SetZLayer(Graphic3d_ZLayerId_TopOSD);
        text->SetInfiniteState(true);
        occt_->context->Display(text, 0, -1, false);
        occt_->sketch_grid_key = text;
    }
    if (step > 0.0) {
        // Our own lines, over the bodies (the kernel's grid is hidden by them) and just behind the sketch's curves; every
        // tenth one is stronger. 300 to each side of the middle block: more than the window shows.
        constexpr int kLines = 300;
        const double reach = kLines * step;
        const double behind = -0.001 * step;
        const NgSketchFrame &f = sketch_frame_;
        const gp_Vec back(f.normal[0] * behind, f.normal[1] * behind, f.normal[2] * behind);
        BRep_Builder builder;
        TopoDS_Compound fine, tenth;
        builder.MakeCompound(fine);
        builder.MakeCompound(tenth);
        const double middle_u = at[0] * kBlock * step;
        const double middle_v = at[1] * kBlock * step;
        for (int i = -kLines; i <= kLines; ++i) {
            TopoDS_Compound &into = i % 10 == 0 ? tenth : fine;   // the block is a multiple of ten: the same lines stay strong
            const double at_u = middle_u + i * step;
            const double at_v = middle_v + i * step;
            builder.Add(into, BRepBuilderAPI_MakeEdge(on_plane(f, at_u, middle_v - reach).Translated(back), on_plane(f, at_u, middle_v + reach).Translated(back)).Edge());
            builder.Add(into, BRepBuilderAPI_MakeEdge(on_plane(f, middle_u - reach, at_v).Translated(back), on_plane(f, middle_u + reach, at_v).Translated(back)).Edge());
        }
        const auto add = [this](const TopoDS_Shape &lines, const Quantity_Color &color) {
            Handle(AIS_Shape) shape = new AIS_Shape(lines);
            shape->SetColor(color);
            shape->SetWidth(1.0);
            shape->SetInfiniteState(true);   // Fit All looks at the model, not at the grid
            occt_->context->Display(shape, AIS_WireFrame, -1, false);
            occt_->context->SetZLayer(shape, Graphic3d_ZLayerId_Topmost);
            occt_->sketch_grid.push_back(shape);
        };
        add(fine, Quantity_Color(0.55, 0.60, 0.68, Quantity_TOC_sRGB));
        add(tenth, Quantity_Color(0.36, 0.42, 0.52, Quantity_TOC_sRGB));
    }
    occt_->context->UpdateCurrentViewer();
}

double NgViewer::sketch_scale() const {
    // The plane's millimetres under one pixel of the widget, measured over ten pixels at the middle of the view.
    const QPoint a(width() / 2, height() / 2);
    const QPoint b(a.x() + 10, a.y());
    double u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    if (!sketch_point_at(a, u0, v0) || !sketch_point_at(b, u1, v1)) {
        return 0.5;
    }
    return std::hypot(u1 - u0, v1 - v0) / 10.0;
}

bool NgViewer::sketch_point_at(const QPoint &window_pos, double &u, double &v) const {
    if (!initialized_ || !sketching_) {
        return false;
    }
    Standard_Real px, py, pz, dx, dy, dz;
    occt_->view->ConvertWithProj(qRound(window_pos.x() * devicePixelRatioF()),
                                 qRound(window_pos.y() * devicePixelRatioF()), px, py, pz, dx, dy, dz);
    const NgSketchFrame &f = sketch_frame_;
    const double along = dx * f.normal[0] + dy * f.normal[1] + dz * f.normal[2];
    if (std::abs(along) < 1e-12) {
        return false;
    }
    const double t = ((f.origin[0] - px) * f.normal[0] + (f.origin[1] - py) * f.normal[1] + (f.origin[2] - pz) * f.normal[2])
                     / along;
    const double qx = px + t * dx - f.origin[0];
    const double qy = py + t * dy - f.origin[1];
    const double qz = pz + t * dz - f.origin[2];
    u = qx * f.x_axis[0] + qy * f.x_axis[1] + qz * f.x_axis[2];
    v = qx * f.y_axis[0] + qy * f.y_axis[1] + qz * f.y_axis[2];
    return true;
}

void NgViewer::set_style(Style style) {
    style_ = style;
    if (!initialized_) {
        return;
    }
    occt_->context->SetDisplayMode(shaded() ? AIS_Shaded : AIS_WireFrame, false);
    for (std::size_t i = 0; i < occt_->edge_sets.size(); ++i) {
        const Handle(AIS_Shape) &wire = occt_->edge_sets[i];
        if (style_ == Style::HiddenLines && !(i < shown_.size() && hidden_by_kind(shown_[i]))) {
            occt_->context->Display(wire, false);
            occt_->context->Deactivate(wire);
        } else if (occt_->context->IsDisplayed(wire)) {
            occt_->context->Erase(wire, false);
        }
    }
    occt_->view->Redraw();
}

void NgViewer::set_tool(Tool tool) {
    tool_ = tool;
    switch (tool) {
    case Tool::ZoomArea:
        if (rubber_band_ == nullptr) {
            rubber_band_ = new QRubberBand(QRubberBand::Rectangle, this);
        }
        setCursor(Qt::CrossCursor);
        break;
    case Tool::Pan:
        setCursor(Qt::ClosedHandCursor);
        break;
    case Tool::Rotate:
        setCursor(Qt::SizeAllCursor);
        break;
    case Tool::ZoomInOut:
        setCursor(Qt::PointingHandCursor);
        break;
    case Tool::Navigate:
        setCursor(Qt::ArrowCursor);
        break;
    }
}

void NgViewer::set_compass(bool on) {
    compass_ = on;
    if (!initialized_) {
        return;
    }
    if (on) {
        occt_->view->TriedronDisplay(Aspect_TOTP_RIGHT_LOWER,
                                     Quantity_Color(Quantity_NOC_GRAY85), 0.06,
                                     V3d_ZBUFFER);
    } else {
        occt_->view->TriedronErase();
    }
    occt_->view->Redraw();
}

void NgViewer::reset_compass() {
    set_compass(false);
    set_compass(true);
}

void NgViewer::set_perspective(bool perspective) {
    perspective_ = perspective;
    if (initialized_) {
        occt_->view->Camera()->SetProjectionType(
            perspective_ ? Graphic3d_Camera::Projection_Perspective
                         : Graphic3d_Camera::Projection_Orthographic);
        sync_datum_planes();
        occt_->view->Redraw();
    }
}

void NgViewer::keyPressEvent(QKeyEvent *event) {
    if (initialized_ && !occt_->mover.IsNull() && event->key() == Qt::Key_Escape) {
        emit move_cancelled();
        return;
    }
    if (event->key() == Qt::Key_Escape && tool_ != Tool::Navigate) {
        set_tool(Tool::Navigate);
        emit tool_done();   // the menu lets its action go with the key
        return;
    }
    if (event->key() == Qt::Key_Escape && initialized_) {
        // Classic CAD: Esc takes every selected element back.
        if (measure_picking_) {
            emit measure_dropped();
        }
        clear_picks();
        selected_uid_.clear();
        apply_selection_look();
        emit body_picked(QString());
        return;
    }
    QWidget::keyPressEvent(event);
}

void NgViewer::begin_orbit(const QPoint &at) {
    orbit_start_ = at;
    // The pivot: the element a middle click chose; else the middle of the box the bodies fill, or the origin when there
    // is nothing.
    Bnd_Box box;
    for (const Handle(AIS_Shape) &shape : occt_->shapes) {
        BRepBndLib::Add(shape->Shape(), box);
    }
    if (held_pivot_) {
        occt_->orbit_pivot = gp_Pnt((*held_pivot_)[0], (*held_pivot_)[1], (*held_pivot_)[2]);
    } else if (box.IsVoid()) {
        occt_->orbit_pivot = gp_Pnt(0, 0, 0);
    } else {
        const gp_Pnt low = box.CornerMin();
        const gp_Pnt high = box.CornerMax();
        occt_->orbit_pivot = gp_Pnt((low.X() + high.X()) / 2, (low.Y() + high.Y()) / 2,
                                    (low.Z() + high.Z()) / 2);
    }
    const Handle(Graphic3d_Camera) &camera = occt_->view->Camera();
    occt_->orbit_eye = camera->Eye();
    occt_->orbit_center = camera->Center();
    occt_->orbit_up = camera->Up();
    occt_->orbit_dir = camera->Direction();
}

void NgViewer::orbit_to(const QPoint &to) {
    // A drag to the right turns the part to the right (the camera goes left), a drag down tips its
    // top towards the viewer; about the screen's up axis first, then about the screen's right axis.
    const double kRadiansPerPixel = 0.008 * chords_.scheme().orbit_speed;
    const QPoint moved = to - orbit_start_;
    const double yaw = -moved.x() * kRadiansPerPixel;
    const double pitch = -moved.y() * kRadiansPerPixel;

    // The direction the camera looks in is the camera's own (its eye and centre can be one point: a camera at the
    // origin after a sketch looks the same way without a distance between them).
    const gp_Dir look = occt_->orbit_dir;
    const gp_Vec right_vector = gp_Vec(look).Crossed(gp_Vec(occt_->orbit_up));
    if (right_vector.Magnitude() < 1e-9) {
        begin_orbit(to);   // looking along the up direction: nothing to turn about, start over from the camera as it is
        return;
    }
    const gp_Dir right(right_vector);
    gp_Trsf turn;
    turn.SetRotation(gp_Ax1(occt_->orbit_pivot, occt_->orbit_up), yaw);
    const gp_Dir right_now = right.Transformed(turn);
    gp_Trsf tip;
    tip.SetRotation(gp_Ax1(occt_->orbit_pivot, right_now), pitch);
    const gp_Trsf both = tip * turn;

    const Handle(Graphic3d_Camera) &camera = occt_->view->Camera();
    camera->SetCenter(occt_->orbit_center.Transformed(both));
    camera->SetDirection(look.Transformed(both));
    camera->SetUp(occt_->orbit_up.Transformed(both));
    occt_->view->Redraw();
}

bool NgViewer::centre_of_element_at(const QPoint &pos, std::array<double, 3> &out) {
    // The wireframe wins over the solid it lies in or behind, as with a left click.
    const QString wire = construction_at(pos);
    if (!wire.isEmpty()) {
        for (const ConstructionItem &item : construction_) {
            if (item.uid != wire && item.uid != wire.section(QLatin1Char(':'), 0, 0)) {
                continue;
            }
            for (size_t k = 0; item.kind != QLatin1String("point") && k < occt_->construction.size(); ++k) {
                if (occt_->construction_uid[k] != item.uid) {
                    continue;
                }
                const Handle(NgPolylineObject) curve = Handle(NgPolylineObject)::DownCast(occt_->construction[k]);
                if (!curve.IsNull()) {
                    const gp_Pnt at = curve->centre();
                    out = {at.X(), at.Y(), at.Z()};
                    return true;
                }
                const Handle(AIS_Shape) drawn = Handle(AIS_Shape)::DownCast(occt_->construction[k]);
                if (!drawn.IsNull() && drawn->TransformPersistence().IsNull()) {
                    const gp_Pnt at = centre_of_gravity(drawn->Shape());
                    out = {at.X(), at.Y(), at.Z()};
                    return true;
                }
            }
            out = {item.a[0], item.a[1], item.a[2]};
            return true;
        }
    }
    occt_->context->MoveTo(qRound(pos.x() * devicePixelRatioF()), qRound(pos.y() * devicePixelRatioF()), occt_->view, false);
    bool found = false;
    if (occt_->context->HasDetected()) {
        const Handle(StdSelect_BRepOwner) owner = Handle(StdSelect_BRepOwner)::DownCast(occt_->context->DetectedOwner());
        if (!owner.IsNull() && owner->HasShape()) {
            TopoDS_Shape shape = owner->Shape();
            const Handle(SelectMgr_SelectableObject) hit = owner->Selectable();
            if (!hit.IsNull() && hit->HasTransformation()) {
                shape = shape.Moved(TopLoc_Location(hit->LocalTransformation()));
            }
            const gp_Pnt at = centre_of_gravity(shape);
            out = {at.X(), at.Y(), at.Z()};
            found = true;
        }
    }
    occt_->context->ClearDetected(false);
    return found;
}

void NgViewer::mousePressEvent(QMouseEvent *event) {
    if (initialized_ && event->button() == Qt::LeftButton && event->buttons() == Qt::LeftButton && on_section_arrow(event->pos())) {
        occt_->section_drag_origin = occt_->section_origin;
        occt_->section_drag_normal = occt_->section_normal;
        section_drag_start_ = section_parameter(event->pos());
        section_dragging_ = true;
        emit section_drag_started();
        return;   // the press is the arrow's
    }
    if (initialized_ && event->button() == Qt::LeftButton && event->buttons() == Qt::LeftButton && on_section_ring(event->pos())) {
        occt_->section_drag_origin = occt_->section_origin;
        occt_->section_turn_axis = occt_->section_axis;
        section_drag_start_ = section_bearing(event->pos());
        section_turning_ = true;
        emit section_turn_started();
        return;   // the press is the ring's
    }
    if (initialized_ && !occt_->mover.IsNull() && event->button() == Qt::LeftButton && event->buttons() == Qt::LeftButton
        && occt_->context->IsDisplayed(occt_->mover)) {
        const int x = qRound(event->pos().x() * devicePixelRatioF()), y = qRound(event->pos().y() * devicePixelRatioF());
        occt_->context->MoveTo(x, y, occt_->view, false);
        if (occt_->mover->HasActiveMode()) {
            occt_->mover->StartTransform(x, y, occt_->view);
            move_dragging_handle_ = true;
            return;   // the press is the handle's: nothing is picked or turned
        }
    }
    if (sketching_) {
        setFocus();   // Esc while sketching is meant for the sketch, wherever the focus was
    }
    last_pos_ = event->pos();
    dragging_ = event->button();
    sketch_press_ = sketching_ && event->buttons() == Qt::LeftButton;
    sketch_dragging_ = false;
    if (sketch_press_) {
        press_pos_ = event->pos();
    }
    chords_.press(event->buttons(), event->button());
    click_candidate_ = event->buttons() == Qt::LeftButton && tool_ == Tool::Navigate;
    if (click_candidate_) {
        press_pos_ = event->pos();
    }
    nav_ = chords_.action(event->buttons(), event->modifiers());
    if (initialized_ && nav_ != NgNavAction::None) {
        // A chord began. The orbit turns about the point the joining
        // button pressed on; outside the middle of the view also about
        // the screen axis (the classic trackball turns at the view's centre
        // otherwise). The pan and the zoom anchor at the cursor.
        if (nav_ == NgNavAction::Orbit) {
            begin_orbit(last_pos_);
        }
        if (nav_ == NgNavAction::Pan) {
            setCursor(Qt::SizeAllCursor);   // the classic cross while the part is slid
        }
    } else if (initialized_ && dragging_ == Qt::LeftButton && tool_ == Tool::Rotate) {
        begin_orbit(last_pos_);
    } else if (initialized_ && dragging_ == Qt::LeftButton && tool_ == Tool::ZoomArea
               && rubber_band_ != nullptr) {
        zoom_anchor_ = last_pos_;
        rubber_band_->setGeometry(QRect(zoom_anchor_, QSize()));
        rubber_band_->show();
    }
    QWidget::mousePressEvent(event);
}

void NgViewer::hover_construction(const QString &uid) {
    if (uid == hover_construct_) {
        return;
    }
    hover_construct_ = uid;
    if (initialized_) {
        apply_construction_look();
        occt_->context->UpdateCurrentViewer();
    }
    if (tool_ == Tool::Navigate) {
        if (uid.isEmpty()) {
            unsetCursor();
        } else {
            setCursor(Qt::PointingHandCursor);   // the classic hand: a click takes what is lit
        }
    }
    emit construction_hovered(uid);
}

void NgViewer::leaveEvent(QEvent *event) {
    hover_construction(QString());
    hover_element(nullptr);
    QWidget::leaveEvent(event);
}

void NgViewer::mouseMoveEvent(QMouseEvent *event) {
    if (section_dragging_) {
        emit section_dragged(section_parameter(event->pos()) - section_drag_start_);
        return;
    }
    if (section_turning_) {
        emit section_turned(std::remainder(section_bearing(event->pos()) - section_drag_start_, 360.0));
        return;
    }
    if (move_dragging_handle_ && !occt_->mover.IsNull()) {
        const gp_Trsf motion = occt_->mover->Transform(qRound(event->pos().x() * devicePixelRatioF()),
                                                       qRound(event->pos().y() * devicePixelRatioF()), occt_->view);
        emit move_dragged(motion);
        occt_->view->Redraw();
        return;
    }
    if (initialized_ && !sketching_) {
        // The wireframe under the cursor lights up; not during a drag, nor while a command takes faces and edges only.
        const bool free = event->buttons() == Qt::NoButton && !chain_picking_ && !project_picking_ && tool_ == Tool::Navigate
;
        hover_construction(free ? construction_at(event->pos()) : QString());
    }
    if (event->buttons() == Qt::NoButton) {
        // No button is down, so no drag is on: a release that took an early way out has left this behind, and the
        // chosen tool (Rotate, Pan ...) would act on every move.
        dragging_ = Qt::NoButton;
    }
    if (sketching_ && event->buttons() == Qt::NoButton) {
        double u = 0, v = 0;
        if (sketch_point_at(event->pos(), u, v)) {
            emit sketch_moved(u, v);
        }
    }
    if (initialized_ && (plane_hover_ || click_tracking_) && event->buttons() == Qt::NoButton) {
        // A plane is awaited: the one under the cursor is lit before the click.
        occt_->context->MoveTo(qRound(event->pos().x() * devicePixelRatioF()),
                               qRound(event->pos().y() * devicePixelRatioF()), occt_->view, false);
        {
            // Where the click fell: the point on the surface it met and the ray through the screen (the measure's picking point and axis).
            Standard_Real x = 0, y = 0, z = 0, vx = 0, vy = 0, vz = 1;
            occt_->view->ConvertWithProj(qRound(event->pos().x() * devicePixelRatioF()), qRound(event->pos().y() * devicePixelRatioF()),
                                         x, y, z, vx, vy, vz);
            click_has_ray_ = true;
            click_ray_o_[0] = x;
            click_ray_o_[1] = y;
            click_ray_o_[2] = z;
            click_ray_d_[0] = vx;
            click_ray_d_[1] = vy;
            click_ray_d_[2] = vz;
            const Handle(StdSelect_ViewerSelector3d) &selector = occt_->context->MainSelector();
            click_has_point_ = selector->NbPicked() > 0;
            if (click_has_point_) {
                const gp_Pnt at = selector->PickedPoint(1);
                click_point_[0] = at.X();
                click_point_[1] = at.Y();
                click_point_[2] = at.Z();
            }
        }
        int found = -1;
        if (plane_hover_ && occt_->context->HasDetected() && !under_datum()) {
            const Handle(SelectMgr_SelectableObject) hit = occt_->context->DetectedInteractive();
            for (size_t k = 0; k < occt_->datum_keys.size() && 2 * k < occt_->datums.size(); ++k) {
                if (occt_->datums[2 * k] == hit) {
                    found = static_cast<int>(k);
                }
            }
        }
        occt_->context->ClearDetected(false);
        if (plane_hover_ && found != hover_datum_) {
            hover_datum_ = found;
            apply_selection_look();
        }
    }
    if (initialized_ && sketch_picking_ && !project_picking_ && event->buttons() == Qt::NoButton) {
        const QString element = construction_at(event->pos()).isEmpty() ? sketch_element_at(event->pos()) : QString();
        if (element != hover_sketch_) {
            hover_sketch_ = element;
            light_sketch_elements();
            if (!element.isEmpty()) {
                setCursor(Qt::PointingHandCursor);
            } else {
                unsetCursor();
            }
        }
    }
    if (initialized_ && project_picking_ && event->buttons() == Qt::NoButton) {
        // A projection waits: the wireframe or the element of another sketch under the cursor lights up.
        const QString wire = construction_at(event->pos());
        hover_construction(wire);
        const QString element = wire.isEmpty() ? sketch_element_at(event->pos()) : QString();
        if (element != hover_sketch_) {
            hover_sketch_ = element;
            light_sketch_elements();
            if (!element.isEmpty()) {
                setCursor(Qt::PointingHandCursor);
            } else if (wire.isEmpty()) {
                unsetCursor();
            }
        }
    }
    if (initialized_) {
        // The face, edge or vertex under the cursor lights up before the click (the classic preselection).
        const bool aim = selection_.preselect && event->buttons() == Qt::NoButton && tool_ == Tool::Navigate && (!sketching_ || project_picking_)
                         && hover_construct_.isEmpty() && hover_sketch_.isEmpty();
        const QPoint here = event->pos();
        hover_element(aim ? &here : nullptr, chain_picking_ || (event->modifiers() & Qt::ControlModifier) != 0);
    }
    if (initialized_ && event->buttons() == Qt::NoButton) {
        // With Ctrl held over a running chain, a spot with nothing of the chain's kind is forbidden.
        if ((event->modifiers() & Qt::ControlModifier) && !occt_->picks.empty() && hover_construct_.isEmpty()) {
            occt_->context->MoveTo(qRound(event->pos().x() * devicePixelRatioF()),
                                   qRound(event->pos().y() * devicePixelRatioF()), occt_->view, false);
            const bool fits = !owner_of_kind(occt_->context, occt_->picks.front().shape.ShapeType()).IsNull();
            occt_->context->ClearDetected(false);
            setCursor(fits ? QCursor(Qt::ArrowCursor) : QCursor(Qt::ForbiddenCursor));
        } else if (cursor().shape() == Qt::ForbiddenCursor) {
            unsetCursor();
        }
    }
    const QPoint pos = event->pos();
    const QPoint delta = pos - last_pos_;
    if (initialized_) {
        // The chord reads the held buttons, so a button joining or
        // leaving mid-drag switches the action here; re-anchoring at
        // the cursor is what keeps the view from jumping.
        if (delta != QPoint()) {
            chords_.moved();
        }
        if (click_candidate_ && (pos - press_pos_).manhattanLength() > 4) {
            click_candidate_ = false;
        }
        const NgNavAction action = chords_.action(event->buttons(), event->modifiers());
        if (action != nav_) {
            nav_ = action;
            last_pos_ = pos;
            if (action == NgNavAction::Orbit) {
                begin_orbit(pos);
            }
            if (action == NgNavAction::Pan) {
                setCursor(Qt::SizeAllCursor);
            } else {
                unsetCursor();
            }
        }
        if (nav_ != NgNavAction::None) {
            if (drag_stats_.steps == 0) {
                drag_stats_.since.start();
            }
            QElapsedTimer step;
            step.start();
            switch (nav_) {
            case NgNavAction::Pan: {
                const double k = devicePixelRatioF() * chords_.scheme().pan_speed;
                occt_->view->Pan(qRound(delta.x() * k), -qRound(delta.y() * k));
                break;
            }
            case NgNavAction::Orbit:
                orbit_to(pos);
                break;
            case NgNavAction::Zoom: {
                // Drag up comes closer, down steps back, the classic way; the zoom
                // works about the middle of the view, so Fit All In and a
                // centring click decide what stays in view.
                const int cx = qRound(width() * devicePixelRatioF() / 2);
                const int cy = qRound(height() * devicePixelRatioF() / 2);
                occt_->view->StartZoomAtPoint(cx, cy);
                occt_->view->ZoomAtPoint(cx, cy, cx, cy - qRound(delta.y() * devicePixelRatioF() * chords_.scheme().zoom_speed));
                break;
            }
            case NgNavAction::None:
                break;
            }
            sync_datum_planes();
            const double took = step.nsecsElapsed() / 1e6;
            ++drag_stats_.steps;
            drag_stats_.total_ms += took;
            drag_stats_.worst_ms = std::max(drag_stats_.worst_ms, took);
            last_pos_ = pos;
            return;   // OCCT repaints through its own GL context
        }
    }
    if (sketching_ && sketch_press_ && event->buttons() == Qt::LeftButton && nav_ == NgNavAction::None) {
        double u = 0, v = 0;
        if (!sketch_dragging_ && (pos - press_pos_).manhattanLength() > 4) {
            sketch_dragging_ = true;
            if (sketch_point_at(press_pos_, u, v)) {
                emit sketch_drag_begin(u, v);
            }
        }
        if (sketch_dragging_ && sketch_point_at(pos, u, v)) {
            emit sketch_drag_to(u, v);
        }
        last_pos_ = pos;
        if (sketch_dragging_) {
            return;
        }
    }
    if (initialized_ && dragging_ == Qt::LeftButton && tool_ != Tool::Navigate
        && !(event->buttons() & Qt::MiddleButton)) {
        switch (tool_) {
        case Tool::ZoomArea:
            if (rubber_band_ != nullptr) {
                rubber_band_->setGeometry(QRect(zoom_anchor_, pos).normalized());
            }
            break;
        case Tool::Pan:
            occt_->view->Pan(qRound(delta.x() * devicePixelRatioF()), -qRound(delta.y() * devicePixelRatioF()));
            break;
        case Tool::Rotate:
            orbit_to(pos);
            break;
        case Tool::ZoomInOut: {
            // Drag up to come closer, down to step back, like the classic.
            const int cx = qRound(width() * devicePixelRatioF() / 2);
            const int cy = qRound(height() * devicePixelRatioF() / 2);
            occt_->view->StartZoomAtPoint(cx, cy);
            occt_->view->ZoomAtPoint(cx, cy, cx, cy - qRound(delta.y() * devicePixelRatioF()));
            break;
        }
        case Tool::Navigate:
            break;
        }
        sync_datum_planes();
        last_pos_ = pos;
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void NgViewer::mouseDoubleClickEvent(QMouseEvent *event) {
    if (sketching_ && event->button() == Qt::LeftButton) {
        double u = 0, v = 0;
        if (sketch_point_at(event->pos(), u, v)) {
            emit sketch_double_clicked(u, v);
        }
        return;
    }
    if (event->button() == Qt::LeftButton && initialized_ && !edit_spots_.empty()) {
        const double k = devicePixelRatioF();
        for (size_t i = 0; i < edit_spots_.size(); ++i) {
            int x = 0, y = 0;
            occt_->view->Convert(edit_spots_[i][0], edit_spots_[i][1], edit_spots_[i][2], x, y);
            if (std::hypot(x - event->pos().x() * k, y - event->pos().y() * k) <= 24 * k) {
                emit spot_double_clicked(static_cast<int>(i));
                return;
            }
        }
    }
    if (event->button() == Qt::LeftButton && initialized_ && !chain_picking_ && !project_picking_) {
        const QString wire = construction_at(event->pos());
        if (!wire.isEmpty()) {
            emit construction_double_clicked(wire);
            return;
        }
        // A face of a feature (the first click of the double click picked it): the feature is edited.
        for (const PickedName &name : picked_names()) {
            if (name.kind == QLatin1String("face")) {
                emit face_double_clicked(feature_of_names(name.all_names));
                return;
            }
        }
        emit body_double_clicked();
    }
    QWidget::mouseDoubleClickEvent(event);
}

void NgViewer::log_drag() {
    if (drag_stats_.steps >= 5) {
        const double lasted = drag_stats_.since.nsecsElapsed() / 1e6;
        log_line(QStringLiteral("viewer: drag %1: %2 steps in %3 ms, a step %4 ms (worst %5), %6 repaints beside them (%7 ms)")
                     .arg(int(nav_)).arg(drag_stats_.steps).arg(qRound(lasted)).arg(drag_stats_.total_ms / drag_stats_.steps, 0, 'f', 1)
                     .arg(drag_stats_.worst_ms, 0, 'f', 1).arg(drag_stats_.paints).arg(qRound(drag_stats_.paint_ms)));
    }
    drag_stats_ = {};
}

void NgViewer::mouseReleaseEvent(QMouseEvent *event) {
    if (section_dragging_ || section_turning_) {
        section_dragging_ = section_turning_ = false;
        hatch_section();
        return;
    }
    if (nav_ != NgNavAction::None) {
        log_drag();
    }
    if (move_dragging_handle_ && event->button() == Qt::LeftButton) {
        move_dragging_handle_ = false;
        if (!occt_->mover.IsNull()) {
            const gp_Trsf motion = occt_->mover->Transform(qRound(event->pos().x() * devicePixelRatioF()),
                                                           qRound(event->pos().y() * devicePixelRatioF()), occt_->view);
            occt_->mover->StopTransform(true);
            occt_->mover->DeactivateCurrentMode();
            emit move_released(motion);
        }
        return;
    }
    if (sketch_dragging_ && event->button() == Qt::LeftButton) {
        sketch_dragging_ = false;
        sketch_press_ = false;
        click_candidate_ = false;
        double u = 0, v = 0;
        if (sketch_point_at(event->pos(), u, v)) {
            emit sketch_drag_end(u, v);
        }
        return;
    }
    if (sketching_ && event->button() == Qt::RightButton && nav_ == NgNavAction::None) {
        double u = 0, v = 0;
        if (sketch_point_at(event->pos(), u, v)) {
            emit sketch_context(u, v, event->globalPosition().toPoint());
        }
        return;
    }
    if (!sketching_ && initialized_ && event->button() == Qt::RightButton && nav_ == NgNavAction::None) {
        // While a view's direction is picked the menu is about what is picked already: the click picks nothing.
        if (mixed_picking_) {
            emit context_menu_requested(event->globalPosition().toPoint());
            return;
        }
        // The element under the cursor is picked as a left click picks it, then its menu is asked for.
        click_candidate_ = true;
        press_pos_ = event->pos();
        QMouseEvent as_left(QEvent::MouseButtonRelease, event->position(), event->globalPosition(), Qt::LeftButton,
                            Qt::NoButton, event->modifiers());
        mouseReleaseEvent(&as_left);
        emit context_menu_requested(event->globalPosition().toPoint());
        return;
    }
    if (sketching_ && !project_picking_ && event->button() == Qt::LeftButton && click_candidate_) {
        click_candidate_ = false;   // a click while sketching draws; it picks no body
        double u = 0, v = 0;
        if (sketch_point_at(event->pos(), u, v)) {
            emit sketch_clicked(u, v);
        }
        return;
    }
    if (placing_ && event->button() == Qt::LeftButton && click_candidate_ && initialized_) {
        // The point of the surface clicked, else where the ray meets the plane through the middle of the view.
        click_candidate_ = false;
        const int x = qRound(event->pos().x() * devicePixelRatioF());
        const int y = qRound(event->pos().y() * devicePixelRatioF());
        occt_->context->MoveTo(x, y, occt_->view, false);
        const Handle(StdSelect_ViewerSelector3d) &selector = occt_->context->MainSelector();
        gp_Pnt at;
        if (selector->NbPicked() > 0) {
            at = selector->PickedPoint(1);
        } else {
            Standard_Real px = 0, py = 0, pz = 0, vx = 0, vy = 0, vz = 1;
            occt_->view->ConvertWithProj(x, y, px, py, pz, vx, vy, vz);
            const gp_XYZ from(px, py, pz), along(vx, vy, vz), middle = occt_->view->Camera()->Center().XYZ();
            at = gp_Pnt(from + along * ((middle - from).Dot(along) / along.SquareModulus()));
        }
        occt_->context->ClearDetected(false);
        emit place_clicked(at.X(), at.Y(), at.Z());
        return;
    }
    if (event->button() == Qt::LeftButton && click_candidate_ && initialized_) {
        // A click of the left button, not a drag: pick the body under the cursor.
        click_candidate_ = false;
        hover_element(nullptr);
        for (size_t i = 0; i < end_marks_.size(); ++i) {
            int x = 0, y = 0;
            occt_->view->Convert(end_marks_[i][0], end_marks_[i][1], end_marks_[i][2], x, y);
            const double k = devicePixelRatioF();
            if (std::hypot(x - event->pos().x() * k, y - event->pos().y() * k) <= 10 * k) {
                emit end_mark_picked(static_cast<int>(i));   // over whatever lies under it
                return;
            }
        }
        if (sketch_picking_ && !project_picking_ && construction_at(event->pos()).isEmpty()) {
            const QString element = sketch_element_at(event->pos());   // "sketch:<uid>:<curve>"
            if (!element.isEmpty()) {
                hover_sketch_.clear();
                light_sketch_elements();
                emit sketch_picked(element.section(QLatin1Char(':'), 1, 1));
                return;
            }
        }
        if (project_picking_) {
            // A projection also takes wireframe curves (lines, circles, splines ...) and the elements of other sketches:
            // one click picks, Ctrl adds or takes out.
            QString wire = construction_at(event->pos());
            if (wire.isEmpty()) {
                wire = sketch_element_at(event->pos());
            }
            if (!wire.isEmpty()) {
                pick_wire(wire, (event->modifiers() & Qt::ControlModifier) != 0);
                return;
            }
        }
        if (project_picking_) {
            // A base plane (xy, yz, xz) of the part is projected as the line where it cuts the sketch's plane.
            occt_->context->MoveTo(qRound(event->pos().x() * devicePixelRatioF()), qRound(event->pos().y() * devicePixelRatioF()), occt_->view, false);
            if (occt_->context->HasDetected()) {
                const Handle(SelectMgr_SelectableObject) hit = occt_->context->DetectedInteractive();
                for (size_t k = 0; k < occt_->datum_keys.size() && 2 * k < occt_->datums.size(); ++k) {
                    if (occt_->datums[2 * k] != hit) {
                        continue;
                    }
                    const QString plane = QStringLiteral("datum:") + QString::fromStdString(occt_->datum_keys[k]);
                    if ((event->modifiers() & Qt::ControlModifier) == 0) {
                        clear_picks();
                        chosen_.clear();
                    }
                    if (chosen_.removeAll(plane) == 0) {
                        chosen_ << plane;
                    }
                    selected_uid_ = chosen_.size() == 1 ? chosen_.front() : QString();
                    apply_selection_look();
                    apply_construction_look();
                    occt_->context->UpdateCurrentViewer();
                    emit element_picked(QString(), QStringLiteral("wire"), 0, plane);
                    return;
                }
            }
        }
        if ((event->modifiers() & Qt::ControlModifier) == 0) {
            chosen_.clear();
            if (project_picking_) {
                light_sketch_elements();
            }
        } else if (!chain_picking_ && !project_picking_) {
            // Ctrl + click adds a wireframe element to those picked, or takes it out. One picked alone before stays with them.
            if (chosen_.isEmpty() && selected_uid_.startsWith(QLatin1String("construct:"))) {
                chosen_ << selected_uid_.mid(10);
            }
            const QString wire = construction_at(event->pos());
            if (!wire.isEmpty()) {
                selected_uid_.clear();
                const bool out = chosen_.removeAll(wire) > 0;
                if (!out) {
                    chosen_ << wire;
                }
                apply_selection_look();
                apply_construction_look();
                occt_->context->UpdateCurrentViewer();
                if (!out) {
                    emit body_picked(QStringLiteral("construct:") + wire);
                }
                return;
            }
        }
        if (!chain_picking_ && !project_picking_ && (event->modifiers() & Qt::ControlModifier) == 0) {
            // A point, axis or plane of the wireframe wins over the solid it lies in or behind: it is what is drawn on top.
            const QString wire = construction_at(event->pos());
            if (!wire.isEmpty()) {
                clear_picks();
                selected_uid_.clear();
                apply_selection_look();
                emit body_picked(QStringLiteral("construct:") + wire);
                return;
            }
        }
        occt_->context->MoveTo(qRound(event->pos().x() * devicePixelRatioF()),
                               qRound(event->pos().y() * devicePixelRatioF()), occt_->view, false);
        // A Ctrl chain keeps to the kind of its first element (faces with faces, edges with edges ...):
        // the nearest element of that kind is taken, wherever other kinds lie in front of it.
        const bool additive = (event->modifiers() & Qt::ControlModifier) != 0 || chain_picking_ || measure_picking_;
        Handle(StdSelect_BRepOwner) forced;
        bool ignore = false;
        if (additive && !measure_picking_ && !mixed_picking_ && !occt_->picks.empty()) {
            forced = owner_of_kind(occt_->context, occt_->picks.front().shape.ShapeType());
            ignore = forced.IsNull();   // nothing of the chain's kind there: the click does nothing
        } else if ((additive && mixed_picking_) || point_first_
                   || (measure_picking_ && (event->modifiers() & Qt::ControlModifier) != 0)) {
            forced = owner_by_priority(occt_->context);   // a vertex wins over the edge and the face it lies on
        }
        if (!ignore && forced.IsNull() && under_datum()) {
            forced = owner_by_priority_below_face(occt_->context);
        }
        if (!ignore && forced.IsNull()) {
            forced = vertex_in_front(occt_->context, occt_->shapes);   // over a curve drawn across it
        }
        // Measuring, a base plane is an element as a face is.
        const int datum = measure_picking_ && forced.IsNull() ? detected_datum() : -1;
        // (DetectedInteractive() must not be asked when nothing was detected: it dereferences the owner.)
        Handle(SelectMgr_SelectableObject) hit;
        if (!forced.IsNull()) {
            hit = forced->Selectable();
        } else if (!ignore && occt_->context->HasDetected()) {
            hit = occt_->context->DetectedInteractive();
        }
        QString uid;
        clicked_path_.clear();
        if (!ignore && (!forced.IsNull() || occt_->context->HasDetected())) {
            for (size_t i = 0; i < occt_->shapes.size(); ++i) {
                if (occt_->shapes[i] == hit) {
                    uid = QString::fromStdString(occt_->shape_uids[i]);
                    clicked_path_ = QString::fromStdString(occt_->shape_paths[i]);
                    break;
                }
            }
            for (size_t k = 0; uid.isEmpty() && k < occt_->datum_keys.size() && 2 * k < occt_->datums.size(); ++k) {
                if (occt_->datums[2 * k] == hit) {
                    uid = QStringLiteral("datum:") + QString::fromStdString(occt_->datum_keys[k]);
                }
            }
            for (size_t k = 0; uid.isEmpty() && k < occt_->construction.size(); ++k) {
                if (occt_->construction[k] == hit) {
                    uid = QStringLiteral("construct:") + occt_->construction_uid[k];   // a point, plane or axis the part holds
                }
            }
            for (size_t k = 0; uid.isEmpty() && k < occt_->context_shapes.size() && k < occt_->context_names.size(); ++k) {
                if (occt_->context_shapes[k] == hit) {
                    uid = QStringLiteral("ctxbody:") + occt_->context_names[k];   // a body of another part of the assembly
                }
            }
        }
        if (ignore) {
            occt_->context->ClearDetected(false);
        } else {
        // A face, an edge or a vertex of a body: say what it is.
        QString kind;
        QString what;
        int number = 0;
        TopoDS_Shape picked;
        if (!uid.isEmpty() && !uid.startsWith(QLatin1String("datum:")) && !uid.startsWith(QLatin1String("construct:"))
            && !uid.startsWith(QLatin1String("ctxbody:"))) {
            const Handle(StdSelect_BRepOwner) owner =
                forced.IsNull() ? Handle(StdSelect_BRepOwner)::DownCast(occt_->context->DetectedOwner()) : forced;
            if (!owner.IsNull() && owner->HasShape()) {
                picked = owner->Shape();
                for (size_t i = 0; i < occt_->shapes.size(); ++i) {
                    if (occt_->shapes[i] != hit) {
                        continue;
                    }
                    // Measuring, a mesh is picked by its vertices (the node under the click).
                    TopoDS_Shape node;
                    if (measure_picking_ && mesh_node_at(picked, occt_->view, qRound(event->pos().x() * devicePixelRatioF()),
                                                         qRound(event->pos().y() * devicePixelRatioF()), node, number)) {
                        picked = node;
                        kind = QStringLiteral("vertex");
                        what = QStringLiteral("%1 %2").arg(QCoreApplication::translate("cadcat", "Vertex")).arg(number);
                        break;
                    }
                    const TopAbs_ShapeEnum type = picked.ShapeType();
                    TopTools_IndexedMapOfShape all;
                    TopExp::MapShapes(occt_->shapes[i]->Shape(), type, all);
                    number = all.FindIndex(picked);
                    kind = type == TopAbs_FACE ? QStringLiteral("face")
                           : type == TopAbs_EDGE ? QStringLiteral("edge")
                                                 : QStringLiteral("vertex");
                    what = QStringLiteral("%1 %2")
                               .arg(type == TopAbs_FACE ? QCoreApplication::translate("cadcat", "Face")
                                    : type == TopAbs_EDGE ? QCoreApplication::translate("cadcat", "Edge")
                                                          : QCoreApplication::translate("cadcat", "Vertex"))
                               .arg(number);
                    if (type == TopAbs_FACE) {
                        switch (BRepAdaptor_Surface(TopoDS::Face(picked)).GetType()) {
                        case GeomAbs_Plane: what += QCoreApplication::translate("cadcat", " (plane)"); break;
                        case GeomAbs_Cylinder: what += QCoreApplication::translate("cadcat", " (cylinder)"); break;
                        case GeomAbs_Cone: what += QCoreApplication::translate("cadcat", " (cone)"); break;
                        case GeomAbs_Sphere: what += QCoreApplication::translate("cadcat", " (sphere)"); break;
                        case GeomAbs_Torus: what += QCoreApplication::translate("cadcat", " (torus)"); break;
                        default: break;
                        }
                    }
                    break;
                }
            }
        }
        if (qEnvironmentVariableIsSet("CADCAT_PICK_LOG")) {
            // Diagnostics: where the click was and what it hit.
            QFile log(qEnvironmentVariable("CADCAT_PICK_LOG"));
            if (log.open(QIODevice::Append | QIODevice::Text)) {
                log.write(QStringLiteral("click %1,%2 detected=%3 uid=%4 kind=%5 number=%6 ctrl=%7")
                              .arg(event->pos().x()).arg(event->pos().y())
                              .arg(occt_->context->HasDetected() ? 1 : 0).arg(uid, kind).arg(number)
                              .arg((event->modifiers() & Qt::ControlModifier) ? 1 : 0)
                              .toUtf8() + '\n');
            }
        }
        if (datum >= 0) {
            // Far wider than any part, so that the distance to it is the distance to the whole plane.
            const std::string &key = occt_->datum_keys[datum];
            const gp_Dir normal = key == "yz" ? gp::DX() : key == "xz" ? gp::DY() : gp::DZ();
            picked = BRepBuilderAPI_MakeFace(gp_Pln(gp_Pnt(0, 0, 0), normal), -1e5, 1e5, -1e5, 1e5).Face();
            number = 1;
            kind = QStringLiteral("face");
            what = QCoreApplication::translate("cadcat", "Base plane %1").arg(QString::fromStdString(key == "xz" ? "zx" : key).toUpper());
        }
        occt_->context->ClearDetected(false);   // no hover glow left behind

        // Measuring with Ctrl held: the vertices go into a plane, not into the selection (NgShellMeasurePlane.cpp).
        if (measure_picking_ && (event->modifiers() & Qt::ControlModifier) != 0) {
            if (!picked.IsNull() && picked.ShapeType() == TopAbs_VERTEX) {
                const gp_Pnt at = BRep_Tool::Pnt(TopoDS::Vertex(picked));
                emit plane_point_picked(at.X(), at.Y(), at.Z());
            }
            return;
        }

        // The selection: a click replaces it, Ctrl + click adds an element to it or takes it out again
        // (the chain); a click on nothing clears it, with Ctrl it leaves it.
        if (!additive) {
            clear_picks();
        }
        if (measure_picking_ && !picked.IsNull() && occt_->picks.size() >= 2) {
            clear_picks();   // a measure holds two elements: the third begins a new pair
        }
        selected_uid_ = picked.IsNull() ? uid : QString();   // a picked element leaves the body's colour alone
        selected_within_ = clicked_path_;   // of a part placed several times: the one clicked
        if (!picked.IsNull() && number > 0) {
            bool removed = false;
            for (size_t i = 0; i < occt_->picks.size(); ++i) {
                if (occt_->picks[i].shape.IsSame(picked) || (datum >= 0 && occt_->picks[i].text == what)) {
                    occt_->context->Remove(occt_->picks[i].marker, false);
                    occt_->picks.erase(occt_->picks.begin() + i);
                    removed = true;
                    break;
                }
            }
            if (!removed) {
                const Quantity_Color chosen_red(0.90, 0.20, 0.10, Quantity_TOC_RGB);   // chosen: red, as a chosen line (under the cursor: orange)
                const TopAbs_ShapeEnum type = picked.ShapeType();
                Handle(AIS_InteractiveObject) marker;
                if (type == TopAbs_VERTEX) {
                    // a vertex is a dot: a round marker, drawn over everything
                    const Handle(AIS_Point) dot =
                        new AIS_Point(new Geom_CartesianPoint(BRep_Tool::Pnt(TopoDS::Vertex(picked))));
                    dot->SetColor(chosen_red);
                    dot->SetMarker(Aspect_TOM_BALL);
                    dot->Attributes()->PointAspect()->SetScale(5.0);   // a visible dot
                    dot->SetZLayer(Graphic3d_ZLayerId_Top);
                    marker = dot;
                } else {
                    // A base plane is marked by its square on the screen, not by the wide face it is measured as.
                    const Handle(AIS_Shape) shape =
                        new AIS_Shape(datum >= 0 ? Handle(AIS_Shape)::DownCast(occt_->datums[2 * datum])->Shape() : picked);
                    shape->SetColor(chosen_red);
                    if (type == TopAbs_FACE) {
                        shape->SetDisplayMode(AIS_Shaded);
                        shape->SetTransparency(0.35);
                    } else {
                        shape->SetDisplayMode(AIS_WireFrame);
                        shape->SetWidth(4.0);
                        shape->SetZLayer(Graphic3d_ZLayerId_Top);
                    }
                    if (datum >= 0) {
                        shape->SetTransformPersistence(occt_->datums[2 * datum]->TransformPersistence());
                    }
                    marker = shape;
                }
                if (datum >= 0) {
                    marker->SetZLayer(Graphic3d_ZLayerId_Topmost);   // where the plane itself is drawn
                }
                occt_->context->Display(marker, false);
                occt_->context->Deactivate(marker);
                if (type == TopAbs_FACE) {
                    occt_->context->SetPolygonOffsets(marker, Aspect_POM_Fill, -2.0, -2.0, false);
                }
                occt_->picks.push_back({picked, marker, what});
            }
        }
        apply_selection_look();
        QStringList names;
        for (const auto &pick : occt_->picks) {
            names << pick.text;
        }
        if (!occt_->picks.empty()) {
            emit element_picked(uid, kind, number, names.join(QStringLiteral(", ")));
        }
        emit body_picked(uid);
        }
    }
    if (event->button() == Qt::LeftButton && tool_ == Tool::ZoomArea
        && rubber_band_ != nullptr && rubber_band_->isVisible()) {
        rubber_band_->hide();
        const QRect box = rubber_band_->geometry();
        if (initialized_ && box.width() > 2 && box.height() > 2) {
            const double k = devicePixelRatioF();   // the view works in device pixels
            occt_->view->Zoom(qRound(box.left() * k), qRound(box.top() * k), qRound(box.right() * k),
                              qRound(box.bottom() * k));
            sync_datum_planes();
        }
        set_tool(Tool::Navigate);   // one frame per press, as in classic CAD
        emit tool_done();
    }
    if (event->button() == dragging_) {
        dragging_ = Qt::NoButton;
    }
    // What is left of the chord after this button: the pan keeps going
    // when the joining button lets go first, None ends the navigation.
    chords_.release(event->buttons(), event->button());
    if (initialized_ && chords_.take_centre_click()) {
        // A middle click without a drag brings the clicked point to the middle of the view. On an element it is the
        // element's centre of gravity that comes there, and the view turns about it until a click beside the part or
        // Fit All In.
        int x = qRound(event->pos().x() * devicePixelRatioF());
        int y = qRound(event->pos().y() * devicePixelRatioF());
        if (!sketching_) {
            std::array<double, 3> centre{};
            if (centre_of_element_at(event->pos(), centre)) {
                held_pivot_ = centre;
                occt_->view->Convert(centre[0], centre[1], centre[2], x, y);
            } else {
                held_pivot_.reset();
            }
        }
        occt_->view->SetCenter(x, y);
        sync_datum_planes();
        update();
    }
    nav_ = chords_.action(event->buttons(), event->modifiers());
    if (nav_ == NgNavAction::Pan) {
        setCursor(Qt::SizeAllCursor);
    } else {
        unsetCursor();
    }
    QWidget::mouseReleaseEvent(event);
}

void NgViewer::wheelEvent(QWheelEvent *event) {
    if (appearance_wheel_ && initialized_ && (event->modifiers() & Qt::ControlModifier) != 0 && !sketching_) {
        // The face under the cursor, asked of the picking without keeping anything picked.
        occt_->context->MoveTo(qRound(event->position().x() * devicePixelRatioF()), qRound(event->position().y() * devicePixelRatioF()), occt_->view, false);
        const Handle(StdSelect_BRepOwner) owner = occt_->context->HasDetected()
                                                      ? Handle(StdSelect_BRepOwner)::DownCast(occt_->context->DetectedOwner())
                                                      : Handle(StdSelect_BRepOwner)();
        if (!owner.IsNull() && owner->HasShape() && owner->Shape().ShapeType() == TopAbs_FACE) {
            for (std::size_t i = 0; i < occt_->shapes.size() && i < shown_.size(); ++i) {
                if (occt_->shapes[i] != owner->Selectable()) {
                    continue;
                }
                TopExp_Explorer kernel(shown_[i].shape->occt(), TopAbs_FACE);
                for (TopExp_Explorer faces(Handle(AIS_Shape)::DownCast(occt_->shapes[i])->Shape(), TopAbs_FACE); faces.More() && kernel.More();
                     faces.Next(), kernel.Next()) {
                    if (faces.Current().IsSame(owner->Shape())) {
                        const std::vector<std::string> names = shown_[i].shape->names_of_face(kernel.Current());
                        if (!names.empty()) {
                            emit face_wheel(QString::fromStdString(shown_[i].uid), QString::fromStdString(names.front()), event->angleDelta().y() > 0 ? 1 : -1);
                        }
                        break;
                    }
                }
                break;
            }
        }
        occt_->context->ClearDetected(false);
        event->accept();
        return;
    }
    // In a sketch, and in the classic scheme without Ctrl, the wheel scrolls the tree and leaves the view as it is.
    if (sketching_ || (chords_.scheme().classic() && (event->modifiers() & Qt::ControlModifier) == 0)) {
        emit sketch_wheel(event->angleDelta().y());
        event->accept();
        return;
    }
    if (initialized_) {
        // Zoom about the cursor: the point under it stays put; a turn
        // of the wheel moves the camera a fifth of the way in or out.
        const int x = qRound(event->position().x() * devicePixelRatioF());
        const int y = qRound(event->position().y() * devicePixelRatioF());
        const int steps = qRound(event->angleDelta().y() / 8 * 2 * chords_.scheme().zoom_speed
                                 * (chords_.scheme().reverse_wheel ? -1.0 : 1.0));
        occt_->view->StartZoomAtPoint(x, y);
        occt_->view->ZoomAtPoint(x, y, x, y - steps);
        sync_datum_planes();   // the squares stay the same size on the screen
    }
    event->accept();
}


// ---- Section Analysis ------------------------------------------------------------------------------------------------

bool NgViewer::model_box(gp_Pnt &low, gp_Pnt &high) const {
    Bnd_Box box;
    for (const Handle(AIS_Shape) &body : occt_->shapes) {
        if (!body.IsNull()) {
            BRepBndLib::Add(body->Shape().Moved(TopLoc_Location(body->LocalTransformation())), box);
        }
    }
    if (box.IsVoid()) {
        return false;
    }
    low = box.CornerMin();
    high = box.CornerMax();
    return true;
}

// A hole: a cylinder face whose matter lies outside it, going half round at least (a hole of two halves, not a fillet).
std::vector<gp_Ax1> NgViewer::hole_axes() const {
    std::vector<gp_Ax1> axes;
    for (const Handle(AIS_Shape) &body : occt_->shapes) {
        if (body.IsNull()) {
            continue;
        }
        const TopoDS_Shape shape = body->Shape().Moved(TopLoc_Location(body->LocalTransformation()));
        for (TopExp_Explorer face(shape, TopAbs_FACE); face.More(); face.Next()) {
            const BRepAdaptor_Surface surface(TopoDS::Face(face.Current()));
            if (surface.GetType() != GeomAbs_Cylinder || surface.LastUParameter() - surface.FirstUParameter() < 0.9 * M_PI) {
                continue;
            }
            const gp_Cylinder cylinder = surface.Cylinder();
            if ((face.Current().Orientation() == TopAbs_REVERSED) == cylinder.Direct()) {
                axes.push_back(cylinder.Axis());
            }
        }
    }
    return axes;
}

double NgViewer::model_length(int pixels) const {
    return initialized_ ? occt_->view->Convert(qRound(pixels * devicePixelRatioF())) : 0.0;
}

bool NgViewer::section_plane(gp_Pnt &origin, gp_Dir &normal) const {
    if (occt_->section_clip.IsNull()) {
        return false;
    }
    origin = occt_->section_origin;
    normal = occt_->section_normal;
    return true;
}

void NgViewer::set_section(const gp_Pnt &origin, const gp_Dir &normal, const gp_Dir &turn_axis, bool handles) {
    occt_->section_handles = handles;
    occt_->section_origin = origin;
    occt_->section_normal = normal;
    occt_->section_axis = turn_axis;
    // the clip plane keeps the side its normal points to
    const gp_Pln keep(origin, normal.Reversed());
    if (occt_->section_clip.IsNull()) {
        occt_->section_clip = new Graphic3d_ClipPlane(keep);
        occt_->section_clip->SetCapping(true);
        occt_->section_clip->SetUseObjectMaterial(false);
        occt_->section_clip->SetCappingColor(Quantity_Color(0.96, 0.62, 0.04, Quantity_TOC_sRGB));
    } else {
        occt_->section_clip->SetEquation(keep);
    }
    if (initialized_) {
        draw_section();   // else when the bodies are first shown
    }
}

void NgViewer::draw_section() {
    // the bodies and everything drawn along with them: their edges and the copies lit over chosen ones
    for (const std::vector<Handle(AIS_Shape)> *set : {&occt_->shapes, &occt_->edge_lines, &occt_->edge_sets, &occt_->body_markers}) {
        for (const Handle(AIS_Shape) &body : *set) {
            if (body.IsNull()) {
                continue;
            }
            const Handle(Graphic3d_SequenceOfHClipPlane) &planes = body->ClipPlanes();
            bool has = false;
            if (!planes.IsNull()) {
                for (Graphic3d_SequenceOfHClipPlane::Iterator it(*planes); it.More(); it.Next()) {
                    has = has || it.Value() == occt_->section_clip;
                }
            }
            if (!has) {
                body->AddClipPlane(occt_->section_clip);
            }
        }
    }
    drop_section_marks(false);
    gp_Pnt low, high;
    if (occt_->section_handles && model_box(low, high)) {
        const gp_Ax3 frame(occt_->section_origin, occt_->section_normal);
        const gp_Vec x(frame.XDirection()), y(frame.YDirection());
        double u0 = 1e100, u1 = -1e100, v0 = 1e100, v1 = -1e100;
        for (int k = 0; k < 8; ++k) {
            const gp_Vec at(occt_->section_origin, gp_Pnt(k & 1 ? high.X() : low.X(), k & 2 ? high.Y() : low.Y(), k & 4 ? high.Z() : low.Z()));
            u0 = std::min(u0, at.Dot(x));
            u1 = std::max(u1, at.Dot(x));
            v0 = std::min(v0, at.Dot(y));
            v1 = std::max(v1, at.Dot(y));
        }
        const double diagonal = low.Distance(high);
        const double margin = 0.04 * diagonal;
        occt_->section_length = std::max(0.14 * diagonal, 1e-3);
        // a hair behind the cut, so that the hatched faces in the same plane stay in front of it
        const gp_Ax3 behind(occt_->section_origin.Translated(gp_Vec(occt_->section_normal) * (-5e-4 * diagonal)), occt_->section_normal, frame.XDirection());
        const BRepBuilderAPI_MakeFace face(gp_Pln(behind), u0 - margin, u1 + margin, v0 - margin, v1 + margin);
        occt_->section_sheet = new AIS_Shape(face.Face());
        occt_->section_sheet->SetColor(Quantity_Color(0.23, 0.51, 0.96, Quantity_TOC_sRGB));
        occt_->section_sheet->SetTransparency(0.9);
        occt_->section_sheet->Attributes()->SetFaceBoundaryDraw(true);
        occt_->section_sheet->Attributes()->SetFaceBoundaryAspect(
            new Prs3d_LineAspect(Quantity_Color(0.12, 0.45, 1.0, Quantity_TOC_sRGB), Aspect_TOL_SOLID, 2.0));
        occt_->context->Display(occt_->section_sheet, AIS_Shaded, -1, false);

        const double length = occt_->section_length;
        const gp_Ax2 along(occt_->section_origin, occt_->section_normal);
        const gp_Ax2 tip(occt_->section_origin.Translated(gp_Vec(occt_->section_normal) * (0.7 * length)), occt_->section_normal);
        BRep_Builder builder;
        TopoDS_Compound arrow;
        builder.MakeCompound(arrow);
        builder.Add(arrow, BRepPrimAPI_MakeCylinder(along, 0.025 * length, 0.7 * length).Shape());
        builder.Add(arrow, BRepPrimAPI_MakeCone(tip, 0.09 * length, 0.0, 0.3 * length).Shape());
        occt_->section_arrow = new AIS_Shape(arrow);
        occt_->section_arrow->SetColor(Quantity_Color(0.96, 0.55, 0.04, Quantity_TOC_sRGB));
        occt_->context->Display(occt_->section_arrow, AIS_Shaded, -1, false);
        occt_->context->SetZLayer(occt_->section_arrow, Graphic3d_ZLayerId_Topmost);

        // the turning ring: an arc about the axis around the arrow's direction, a ball at each end
        const gp_Vec axis(occt_->section_axis);
        gp_Vec toward(occt_->section_normal);
        toward -= axis * toward.Dot(axis);
        occt_->section_ring_points.clear();
        if (toward.Magnitude() > 1e-6) {
            const double radius = 1.2 * length, half = 40.0 * M_PI / 180.0;
            const gp_Circ circle(gp_Ax2(occt_->section_origin, occt_->section_axis, gp_Dir(toward)), radius);
            TopoDS_Compound ring;
            builder.MakeCompound(ring);
            builder.Add(ring, BRepBuilderAPI_MakeEdge(circle, -half, half).Edge());
            for (int k = 0; k <= 16; ++k) {
                occt_->section_ring_points.push_back(ElCLib::Value(-half + 2 * half * k / 16.0, circle));
            }
            builder.Add(ring, BRepPrimAPI_MakeSphere(occt_->section_ring_points.front(), 0.06 * length).Shape());
            builder.Add(ring, BRepPrimAPI_MakeSphere(occt_->section_ring_points.back(), 0.06 * length).Shape());
            const Handle(AIS_Shape) turning = new AIS_Shape(ring);
            turning->SetColor(Quantity_Color(0.96, 0.55, 0.04, Quantity_TOC_sRGB));
            turning->Attributes()->SetWireAspect(
                new Prs3d_LineAspect(Quantity_Color(0.96, 0.55, 0.04, Quantity_TOC_sRGB), Aspect_TOL_SOLID, 4.0));
            turning->Attributes()->SetFreeBoundaryAspect(turning->Attributes()->WireAspect());
            occt_->section_ring = turning;
            occt_->context->Display(occt_->section_ring, AIS_Shaded, -1, false);
            occt_->context->SetZLayer(occt_->section_ring, Graphic3d_ZLayerId_Topmost);
        }
    }
    occt_->context->UpdateCurrentViewer();
}

void NgViewer::clear_section() {
    if (occt_->section_clip.IsNull()) {
        return;
    }
    for (const std::vector<Handle(AIS_Shape)> *set : {&occt_->shapes, &occt_->edge_lines, &occt_->edge_sets, &occt_->body_markers}) {
        for (const Handle(AIS_Shape) &body : *set) {
            if (!body.IsNull()) {
                body->RemoveClipPlane(occt_->section_clip);
            }
        }
    }
    drop_section_marks(false);
    occt_->section_clip.Nullify();
    section_dragging_ = section_turning_ = false;
    occt_->context->UpdateCurrentViewer();
}

QPoint NgViewer::section_arrow_middle() const {
    if (occt_->section_clip.IsNull()) {
        return {};
    }
    const gp_Pnt at = occt_->section_origin.Translated(gp_Vec(occt_->section_normal) * (0.5 * occt_->section_length));
    int x = 0, y = 0;
    occt_->view->Convert(at.X(), at.Y(), at.Z(), x, y);
    return QPoint(qRound(x / devicePixelRatioF()), qRound(y / devicePixelRatioF()));
}

void NgViewer::drop_section_marks(bool fill_only) {
    const auto drop = [this](Handle(AIS_InteractiveObject) &mark) {
        if (!mark.IsNull()) {
            occt_->context->Remove(mark, false);
            mark.Nullify();
        }
    };
    drop(occt_->section_caps);
    drop(occt_->section_lines);
    if (fill_only) {
        return;
    }
    drop(occt_->section_ring);
    occt_->section_ring_points.clear();
    for (Handle(AIS_Shape) *mark : {&occt_->section_sheet, &occt_->section_arrow}) {
        if (!mark->IsNull()) {
            occt_->context->Remove(*mark, false);
            mark->Nullify();
        }
    }
}

// The faces where the plane cuts the solids shown, filled flat and hatched as Mitcad hatches its sections: lines a 150th of
// the model's diagonal apart.
void NgViewer::hatch_section() {
    if (occt_->section_clip.IsNull() || section_dragging_ || section_turning_) {
        return;
    }
    drop_section_marks(true);
    gp_Pnt low, high;
    if (!model_box(low, high)) {
        return;
    }
    const double diagonal = low.Distance(high);
    const gp_Ax3 frame(occt_->section_origin, occt_->section_normal);
    const gp_Pln plane(frame);
    BRep_Builder builder;
    TopoDS_Compound caps;
    builder.MakeCompound(caps);
    bool any = false;
    for (const Handle(AIS_Shape) &body : occt_->shapes) {
        if (body.IsNull()) {
            continue;
        }
        const TopoDS_Shape shape = body->Shape().Moved(TopLoc_Location(body->LocalTransformation()));
        Bnd_Box box;
        BRepBndLib::Add(shape, box);
        if (box.IsVoid() || box.IsOut(plane)) {
            continue;
        }
        const gp_Pnt middle((box.CornerMin().XYZ() + box.CornerMax().XYZ()) / 2.0);
        const double reach = box.CornerMin().Distance(box.CornerMax());
        const gp_Vec x(frame.XDirection()), y(frame.YDirection()), to(occt_->section_origin, middle);
        const double u = to.Dot(x), v = to.Dot(y);
        const TopoDS_Face sheet = BRepBuilderAPI_MakeFace(plane, u - reach, u + reach, v - reach, v + reach).Face();
        for (TopExp_Explorer solid(shape, TopAbs_SOLID); solid.More(); solid.Next()) {
            BRepAlgoAPI_Common common(solid.Current(), sheet);
            if (!common.IsDone()) {
                continue;
            }
            for (TopExp_Explorer face(common.Shape(), TopAbs_FACE); face.More(); face.Next()) {
                builder.Add(caps, face.Current());
                any = true;
            }
        }
    }
    if (any) {
        BRepMesh_IncrementalMesh(caps, diagonal * 2e-4, false, 0.3);
        // slanted as the part is first seen (from front, right, above): the lines fall to the right whatever the plane
        const gp_Vec right = gp_Vec(1, 1, 0).Normalized(), up = gp_Vec(-1, 1, 2).Normalized();
        gp_Vec run = gp_Vec(occt_->section_normal) ^ (right + up);
        if (run.Magnitude() < 1e-3) {
            run = gp_Vec(occt_->section_normal) ^ gp_Vec(0, 0, 1);
        }
        const gp_Ax3 lie(occt_->section_origin, occt_->section_normal,
                         gp_Dir(run).Rotated(gp_Ax1(occt_->section_origin, occt_->section_normal), -M_PI / 4.0));
        const TopoDS_Shape lines = section_hatch(caps, lie, diagonal / 150.0);
        // a hair toward the removed side, so that the fill stands over the clip's own capping and the lines over the fill
        const auto lifted = [this, diagonal](const TopoDS_Shape &shape, double part) {
            gp_Trsf up;
            up.SetTranslation(gp_Vec(occt_->section_normal) * (part * diagonal));
            return shape.Moved(TopLoc_Location(up));
        };
        const Handle(AIS_Shape) fill = new AIS_Shape(lifted(caps, 5e-5));
        fill->SetColor(Quantity_Color(0.96, 0.62, 0.04, Quantity_TOC_sRGB));
        fill->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        fill->Attributes()->SetFaceBoundaryDraw(true);
        fill->Attributes()->SetFaceBoundaryAspect(
            new Prs3d_LineAspect(Quantity_Color(0.10, 0.07, 0.02, Quantity_TOC_sRGB), Aspect_TOL_SOLID, 1.5));
        occt_->section_caps = fill;
        occt_->context->Display(occt_->section_caps, AIS_Shaded, -1, false);
        occt_->context->Deactivate(occt_->section_caps);
        if (!lines.IsNull()) {
            const Handle(AIS_Shape) hatch = new AIS_Shape(lifted(lines, 1e-4));
            const Handle(Prs3d_LineAspect) thin =
                new Prs3d_LineAspect(Quantity_Color(0.35, 0.22, 0.02, Quantity_TOC_sRGB), Aspect_TOL_SOLID, 1.0);
            hatch->Attributes()->SetWireAspect(thin);
            hatch->Attributes()->SetFreeBoundaryAspect(thin);
            hatch->Attributes()->SetUnFreeBoundaryAspect(thin);
            occt_->section_lines = hatch;
            occt_->context->Display(occt_->section_lines, AIS_WireFrame, -1, false);
            occt_->context->Deactivate(occt_->section_lines);
        }
    }
    occt_->context->UpdateCurrentViewer();
}

// The cursor's direction about the turning axis, in degrees: where its ray meets the plane across the axis.
double NgViewer::section_bearing(const QPoint &pos) const {
    double x = 0, y = 0, z = 0, dx = 0, dy = 0, dz = 0;
    occt_->view->ConvertWithProj(qRound(pos.x() * devicePixelRatioF()), qRound(pos.y() * devicePixelRatioF()), x, y, z, dx, dy, dz);
    const gp_Ax2 across(occt_->section_drag_origin, occt_->section_turn_axis);
    const gp_Vec ray = gp_Vec(gp_Dir(dx, dy, dz)), axis(occt_->section_turn_axis);
    const double lean = ray.Dot(axis);
    if (std::abs(lean) < 0.1) {
        return 0.4 * pos.x();   // the ring seen edge on: the cursor's sideways way turns
    }
    const double t = gp_Vec(gp_Pnt(x, y, z), occt_->section_drag_origin).Dot(axis) / lean;
    const gp_Vec at(occt_->section_drag_origin, gp_Pnt(x, y, z).Translated(ray * t));
    return std::atan2(at.Dot(gp_Vec(across.YDirection())), at.Dot(gp_Vec(across.XDirection()))) * 180.0 / M_PI;
}

bool NgViewer::on_section_ring(const QPoint &pos) const {
    if (occt_->section_ring.IsNull()) {
        return false;
    }
    const double ratio = devicePixelRatioF();
    const QPointF p(pos.x() * ratio, pos.y() * ratio);
    for (const gp_Pnt &at : occt_->section_ring_points) {
        int x = 0, y = 0;
        occt_->view->Convert(at.X(), at.Y(), at.Z(), x, y);
        if (std::hypot(p.x() - x, p.y() - y) <= 12.0 * ratio) {
            return true;
        }
    }
    return false;
}

QPoint NgViewer::section_ring_handle() const {
    if (occt_->section_ring_points.empty()) {
        return {};
    }
    const gp_Pnt &at = occt_->section_ring_points.back();
    int x = 0, y = 0;
    occt_->view->Convert(at.X(), at.Y(), at.Z(), x, y);
    return QPoint(qRound(x / devicePixelRatioF()), qRound(y / devicePixelRatioF()));
}

bool NgViewer::on_section_arrow(const QPoint &pos) const {
    if (occt_->section_arrow.IsNull()) {
        return false;
    }
    const gp_Pnt a = occt_->section_origin;
    const gp_Pnt b = a.Translated(gp_Vec(occt_->section_normal) * occt_->section_length);
    int ax = 0, ay = 0, bx = 0, by = 0;
    occt_->view->Convert(a.X(), a.Y(), a.Z(), ax, ay);
    occt_->view->Convert(b.X(), b.Y(), b.Z(), bx, by);
    const double ratio = devicePixelRatioF();
    const QPointF p(pos.x() * ratio, pos.y() * ratio), from(ax, ay), to(bx, by), line = to - from;
    const double square = QPointF::dotProduct(line, line);
    const double t = square > 0 ? std::clamp(QPointF::dotProduct(p - from, line) / square, 0.0, 1.0) : 0.0;
    const QPointF off = p - (from + line * t);
    return std::hypot(off.x(), off.y()) <= 10.0 * ratio;
}

// Where along the line of the drag (the arrow as it stood at the press) the cursor's ray passes nearest.
double NgViewer::section_parameter(const QPoint &pos) const {
    double x = 0, y = 0, z = 0, dx = 0, dy = 0, dz = 0;
    occt_->view->ConvertWithProj(qRound(pos.x() * devicePixelRatioF()), qRound(pos.y() * devicePixelRatioF()), x, y, z, dx, dy, dz);
    const gp_Vec ray = gp_Vec(gp_Dir(dx, dy, dz)), along(occt_->section_drag_normal);
    const gp_Vec from(gp_Pnt(x, y, z), occt_->section_drag_origin);
    const double b = along.Dot(ray), rest = 1.0 - b * b;
    return rest < 1e-6 ? 0.0 : (b * ray.Dot(from) - along.Dot(from)) / rest;   // seen end on it cannot be dragged
}

} // namespace cadcat
