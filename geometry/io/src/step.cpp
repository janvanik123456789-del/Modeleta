// SPDX-License-Identifier: MIT
#include "mitcad/io/step.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <istream>
#include <iterator>
#include <memory>
#include <optional>
#include <streambuf>
#include <stdexcept>
#include <string>
#include <vector>

#include <BRepAdaptor_Curve.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <DESTEP_Parameters.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <Interface_InterfaceModel.hxx>
#include <Interface_Protocol.hxx>
#include <StepData_StepModel.hxx>
#include <StepRepr_NextAssemblyUsageOccurrence.hxx>
#include <StepRepr_RepresentationContext.hxx>
#include <StepVisual_MechanicalDesignGeometricPresentationRepresentation.hxx>
#include <StepVisual_StyledItem.hxx>
#include <OSD_FileSystem.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <STEPConstruct.hxx>
#include <STEPControl_Writer.hxx>
#include <NCollection_HArray1.hxx>
#include <StepData_StepModel.hxx>
#include <StepGeom_CartesianPoint.hxx>
#include <StepGeom_Circle.hxx>
#include <StepGeom_CompositeCurve.hxx>
#include <StepGeom_CompositeCurveSegment.hxx>
#include <StepGeom_Line.hxx>
#include <StepGeom_TrimmedCurve.hxx>
#include <StepGeom_TrimmingSelect.hxx>
#include <StepGeom_Axis2Placement3d.hxx>
#include <StepRepr_ShapeRepresentationRelationship.hxx>
#include <StepShape_AdvancedBrepShapeRepresentation.hxx>
#include <StepShape_GeometricSet.hxx>
#include <StepShape_GeometricSetSelect.hxx>
#include <StepShape_GeometricallyBoundedSurfaceShapeRepresentation.hxx>
#include <StepShape_ManifoldSolidBrep.hxx>
#include <StepShape_ManifoldSurfaceShapeRepresentation.hxx>
#include <StepShape_ShapeRepresentation.hxx>
#include <StepShape_ShellBasedSurfaceModel.hxx>
#include <NCollection_HArray1.hxx>
#include <StepRepr_RepresentationItem.hxx>
#include <StepShape_ClosedShell.hxx>
#include <StepShape_ConnectedFaceSet.hxx>
#include <StepShape_ManifoldSolidBrep.hxx>
#include <StepShape_OpenShell.hxx>
#include <StepShape_Shell.hxx>
#include <StepShape_ShellBasedSurfaceModel.hxx>
#include <TCollection_AsciiString.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt.hxx>
#include <Transfer_FinderProcess.hxx>
#include <UnitsMethods_LengthUnit.hxx>
#include <XSControl_TransferWriter.hxx>
#include <XSControl_WorkSession.hxx>

#include "mitcad/geometry/cancel.hpp"
#include "mitcad/geometry/guard.hpp"
#include "mitcad/geometry/user_error.hpp"
#include "step_names.hpp"
#include "xcaf.hpp"

namespace mitcad::io {

namespace {

UnitsMethods_LengthUnit occt_unit(LengthUnit unit) {
  switch (unit) {
  case LengthUnit::Millimeter:
    return UnitsMethods_LengthUnit_Millimeter;
  case LengthUnit::Centimeter:
    return UnitsMethods_LengthUnit_Centimeter;
  case LengthUnit::Meter:
    return UnitsMethods_LengthUnit_Meter;
  case LengthUnit::Inch:
    return UnitsMethods_LengthUnit_Inch;
  case LengthUnit::Foot:
    return UnitsMethods_LengthUnit_Foot;
  }
  return UnitsMethods_LengthUnit_Millimeter;
}

double unit_in_mm(LengthUnit unit) {
  switch (unit) {
  case LengthUnit::Millimeter:
    return 1.0;
  case LengthUnit::Centimeter:
    return 10.0;
  case LengthUnit::Meter:
    return 1000.0;
  case LengthUnit::Inch:
    return 25.4;
  case LengthUnit::Foot:
    return 304.8;
  }
  return 1.0;
}

// A file opened for reading as OCCT opens it (UTF-8 paths on every
// platform), or null.
std::shared_ptr<std::istream> open_file(const std::string& path) {
  std::shared_ptr<std::istream> stream = OSD_FileSystem::DefaultFileSystem()->OpenIStream(
      TCollection_AsciiString(path.c_str()), std::ios::in | std::ios::binary);
  if (!stream || stream->fail()) {
    return nullptr;
  }
  return stream;
}

// Whether a file has a byte outside ASCII, read in blocks.
bool has_byte_outside_ascii(std::istream& stream) {
  std::string block(1 << 20, '\0');
  while (stream) {
    stream.read(block.data(), static_cast<std::streamsize>(block.size()));
    const std::size_t count = static_cast<std::size_t>(stream.gcount());
    for (std::size_t i = 0; i < count; ++i) {
      if (static_cast<unsigned char>(block[i]) >= 0x80) {
        return true;
      }
    }
  }
  return false;
}

// The text of a STEP file with its names in raw bytes of another code page
// than UTF-8 rewritten as STEP escapes (mitcad#1002, recode_step_names),
// or nothing when no name needs it. A file in ASCII is only scanned.
std::optional<std::string> recoded_step_text(const std::string& path) {
  std::shared_ptr<std::istream> stream = open_file(path);
  if (!stream || !has_byte_outside_ascii(*stream)) {
    return std::nullopt;
  }
  stream = open_file(path);
  if (!stream) {
    return std::nullopt;
  }
  std::string text{std::istreambuf_iterator<char>(*stream), std::istreambuf_iterator<char>()};
  stream.reset();
  const detail::StepNameRecoding recoding = detail::recode_step_names(text, step_name_language());
  if (recoding.not_ascii > 0) {
    std::fprintf(stderr, "%s\n", detail::describe(recoding).c_str());
  }
  if (recoding.decoded == 0) {
    return std::nullopt;
  }
  return text;
}

// Reads a text in memory as a stream, without copying it.
class TextBuffer : public std::streambuf {
public:
  explicit TextBuffer(std::string& text) {
    char* begin = text.data();
    setg(begin, begin, begin + text.size());
  }
};

// A part of Part Design written as one product has its solids, its surfaces and its wireframe in separate shape representations of that product, each
// related to the part's own, as classic CAD writes it (a MANIFOLD_SURFACE_SHAPE_REPRESENTATION for the surface models, a
// GEOMETRICALLY_BOUNDED_SURFACE_SHAPE_REPRESENTATION for the geometric sets, an ADVANCED_BREP_SHAPE_REPRESENTATION for the solids): a single
// representation that mixes them is read by classic CAD as two parts. The OCCT writer's model is changed after the transfer, before the file is written.
void split_representations(STEPCAFControl_Writer& writer) {
  const occ::handle<StepData_StepModel> model = writer.ChangeWriter().Model();
  if (model.IsNull()) {
    return;
  }
  // the representations that hold more than one kind of item
  std::vector<occ::handle<StepShape_ShapeRepresentation>> wholes;
  for (int i = 1; i <= model->NbEntities(); ++i) {
    const occ::handle<StepShape_ShapeRepresentation> rep = occ::down_cast<StepShape_ShapeRepresentation>(model->Value(i));
    if (rep.IsNull() || !rep->IsKind(STANDARD_TYPE(StepShape_ShapeRepresentation)) || rep->DynamicType() != STANDARD_TYPE(StepShape_ShapeRepresentation)) {
      continue;
    }
    wholes.push_back(rep);
  }
  for (const occ::handle<StepShape_ShapeRepresentation>& whole : wholes) {
    if (whole->Items().IsNull()) {
      continue;
    }
    std::vector<occ::handle<StepRepr_RepresentationItem>> keep, solids, surfaces, sets;
    for (int k = whole->Items()->Lower(); k <= whole->Items()->Upper(); ++k) {
      const occ::handle<StepRepr_RepresentationItem> item = whole->Items()->Value(k);
      if (occ::down_cast<StepShape_ManifoldSolidBrep>(item)) {
        solids.push_back(item);
      } else if (occ::down_cast<StepShape_ShellBasedSurfaceModel>(item)) {
        surfaces.push_back(item);
      } else if (occ::down_cast<StepShape_GeometricSet>(item)) {
        sets.push_back(item);
      } else {
        keep.push_back(item);   // the placement of the part
      }
    }
    if (solids.size() + surfaces.size() + sets.size() == 0 || (solids.empty() + surfaces.empty() + sets.empty() >= 2 && keep.size() >= 1 && false)) {
      continue;
    }
    const auto make_items = [](const std::vector<occ::handle<StepRepr_RepresentationItem>>& list) {
      occ::handle<NCollection_HArray1<occ::handle<StepRepr_RepresentationItem>>> array =
          new NCollection_HArray1<occ::handle<StepRepr_RepresentationItem>>(1, static_cast<int>(list.size()));
      for (std::size_t n = 0; n < list.size(); ++n) {
        array->SetValue(static_cast<int>(n) + 1, list[n]);
      }
      return array;
    };
    const auto relate = [&](const occ::handle<StepShape_ShapeRepresentation>& part) {
      model->AddWithRefs(part);
      occ::handle<StepRepr_ShapeRepresentationRelationship> relation = new StepRepr_ShapeRepresentationRelationship;
      relation->Init(new TCollection_HAsciiString(" "), new TCollection_HAsciiString(" "), whole, part);
      model->AddWithRefs(relation);
    };
    const occ::handle<TCollection_HAsciiString> none = new TCollection_HAsciiString("NONE");
    if (!solids.empty()) {
      occ::handle<StepShape_AdvancedBrepShapeRepresentation> part = new StepShape_AdvancedBrepShapeRepresentation;
      part->Init(none, make_items(solids), whole->ContextOfItems());
      relate(part);
    }
    if (!surfaces.empty()) {
      occ::handle<StepShape_ManifoldSurfaceShapeRepresentation> part = new StepShape_ManifoldSurfaceShapeRepresentation;
      part->Init(none, make_items(surfaces), whole->ContextOfItems());
      relate(part);
    }
    if (!sets.empty()) {
      occ::handle<StepShape_GeometricallyBoundedSurfaceShapeRepresentation> part = new StepShape_GeometricallyBoundedSurfaceShapeRepresentation;
      part->Init(none, make_items(sets), whole->ContextOfItems());
      relate(part);
    }
    if (keep.empty()) {
      continue;   // (never: the part has its placement) the whole stays as it was
    }
    whole->SetItems(make_items(keep));
  }
}

// A body that is a wire of several lines and arcs (a Polyline, a Corner) comes out of the OCCT writer as loose trimmed
// curves in a geometric set. Classic CAD writes such a curve as one COMPOSITE_CURVE of its name, so the pieces are gathered
// into one, in the order of the wire. They are told apart by their kind and ends; a wire with a piece that is not found
// that way (a spline) stays as the writer wrote it. `unit` is the file's length unit in millimetres.
bool trim_point(const occ::handle<NCollection_HArray1<StepGeom_TrimmingSelect>>& trim, double unit, gp_Pnt& point) {
  if (trim.IsNull()) {
    return false;
  }
  for (int i = trim->Lower(); i <= trim->Upper(); ++i) {
    const occ::handle<StepGeom_CartesianPoint> at = trim->Value(i).CartesianPoint();
    if (!at.IsNull() && at->NbCoordinates() == 3) {
      point.SetCoord(unit * at->CoordinatesValue(1), unit * at->CoordinatesValue(2), unit * at->CoordinatesValue(3));
      return true;
    }
  }
  return false;
}

// The trimmed curve among `elements` that is this edge, taken out of them; `same` is whether it runs the edge's way.
occ::handle<StepGeom_TrimmedCurve> take_piece(std::vector<StepShape_GeometricSetSelect>& elements, const TopoDS_Edge& edge,
                                              double unit, bool& same) {
  const GeomAbs_CurveType type = BRepAdaptor_Curve(edge).GetType();
  if (type != GeomAbs_Line && type != GeomAbs_Circle) {
    return nullptr;
  }
  const gp_Pnt from = BRep_Tool::Pnt(TopExp::FirstVertex(edge, true));
  const gp_Pnt to = BRep_Tool::Pnt(TopExp::LastVertex(edge, true));
  constexpr double near = 1.0e-4;
  for (auto it = elements.begin(); it != elements.end(); ++it) {
    const occ::handle<StepGeom_TrimmedCurve> curve = occ::down_cast<StepGeom_TrimmedCurve>(it->Value());
    if (curve.IsNull()) {
      continue;
    }
    const bool kind = type == GeomAbs_Line ? !occ::down_cast<StepGeom_Line>(curve->BasisCurve()).IsNull()
                                           : !occ::down_cast<StepGeom_Circle>(curve->BasisCurve()).IsNull();
    gp_Pnt a, b;
    if (!kind || !trim_point(curve->Trim1(), unit, a) || !trim_point(curve->Trim2(), unit, b)) {
      continue;
    }
    const bool forward = a.Distance(from) < near && b.Distance(to) < near;
    if (!forward && !(a.Distance(to) < near && b.Distance(from) < near)) {
      continue;
    }
    same = forward;
    elements.erase(it);
    return curve;
  }
  return nullptr;
}

void join_wires(STEPCAFControl_Writer& writer, const std::vector<Body>& bodies, double unit) {
  const occ::handle<StepData_StepModel> model = writer.ChangeWriter().Model();
  if (model.IsNull()) {
    return;
  }
  std::vector<occ::handle<StepShape_GeometricSet>> sets;
  for (int i = 1; i <= model->NbEntities(); ++i) {
    const occ::handle<StepShape_GeometricSet> set = occ::down_cast<StepShape_GeometricSet>(model->Value(i));
    if (!set.IsNull() && !set->Elements().IsNull()) {
      sets.push_back(set);
    }
  }
  for (const Body& body : bodies) {
    if (body.shape.IsNull() || body.shape.ShapeType() != TopAbs_WIRE) {
      continue;
    }
    std::vector<TopoDS_Edge> edges;
    for (BRepTools_WireExplorer it(TopoDS::Wire(body.shape)); it.More(); it.Next()) {
      edges.push_back(it.Current());
    }
    if (edges.size() < 2) {
      continue;
    }
    TopoDS_Vertex first, last;
    TopExp::Vertices(TopoDS::Wire(body.shape), first, last);
    const bool closed = !first.IsNull() && first.IsSame(last);
    for (const occ::handle<StepShape_GeometricSet>& set : sets) {
      std::vector<StepShape_GeometricSetSelect> elements;
      for (int k = 1; k <= set->NbElements(); ++k) {
        elements.push_back(set->ElementsValue(k));
      }
      occ::handle<NCollection_HArray1<occ::handle<StepGeom_CompositeCurveSegment>>> segments =
          new NCollection_HArray1<occ::handle<StepGeom_CompositeCurveSegment>>(1, static_cast<int>(edges.size()));
      std::size_t found = 0;
      for (; found < edges.size(); ++found) {
        bool same = true;
        const occ::handle<StepGeom_TrimmedCurve> piece = take_piece(elements, edges[found], unit, same);
        if (piece.IsNull()) {
          break;
        }
        occ::handle<StepGeom_CompositeCurveSegment> segment = new StepGeom_CompositeCurveSegment;
        const bool open_end = !closed && found + 1 == edges.size();
        segment->Init(open_end ? StepGeom_tcDiscontinuous : StepGeom_tcContinuous, same, piece);
        segments->SetValue(static_cast<int>(found) + 1, segment);
      }
      if (found != edges.size()) {
        continue;
      }
      occ::handle<StepGeom_CompositeCurve> curve = new StepGeom_CompositeCurve;
      curve->Init(new TCollection_HAsciiString(TCollection_AsciiString(detail::extended(body.name)).ToCString()), segments, StepData_LUnknown);
      StepShape_GeometricSetSelect whole;
      whole.SetValue(curve);
      elements.push_back(whole);
      occ::handle<NCollection_HArray1<StepShape_GeometricSetSelect>> array =
          new NCollection_HArray1<StepShape_GeometricSetSelect>(1, static_cast<int>(elements.size()));
      for (std::size_t n = 0; n < elements.size(); ++n) {
        array->SetValue(static_cast<int>(n) + 1, elements[n]);
      }
      set->SetElements(array);
      model->AddWithRefs(curve);
      break;
    }
  }
}

// The presentations of the parts' colours in a fixed order (mitcad#3747).
// OCCT's writer adds them (MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_
// REPRESENTATION, one per part with a coloured body, and with each the
// styles and colours it is the first to use) last, in the order of a map
// keyed by the parts' shapes, whose hash is the shapes' place in memory: a
// design of two coloured parts was written with them in one order or the
// other from one write to the next. Here they are taken in the order of
// the numbers of their representation contexts and of the items they
// colour (entities written before them, so numbered the same in every
// write), each added with what it uses as OCCT adds it; the entities
// before the first of them keep their numbers. A model that holds reports
// (of a read, not a write) is left as it is.
void order_presentations(const occ::handle<Interface_InterfaceModel>& model) {
  if (model.IsNull() || model->Protocol().IsNull()) {
    return;
  }
  struct Presentation {
    std::vector<int> key;
    occ::handle<Standard_Transient> entity;
  };
  std::vector<Presentation> presentations;
  std::vector<occ::handle<Standard_Transient>> entities;
  const int count = model->NbEntities();
  entities.reserve(static_cast<std::size_t>(count));
  std::size_t first = 0;
  for (int i = 1; i <= count; ++i) {
    if (model->IsReportEntity(i)) {
      return;
    }
    entities.push_back(model->Value(i));
    const occ::handle<StepVisual_MechanicalDesignGeometricPresentationRepresentation> presentation =
        occ::down_cast<StepVisual_MechanicalDesignGeometricPresentationRepresentation>(entities.back());
    if (presentation.IsNull()) {
      continue;
    }
    if (presentations.empty()) {
      first = entities.size() - 1;
    }
    Presentation entry;
    entry.entity = presentation;
    entry.key.push_back(model->Number(presentation->ContextOfItems()));
    if (const occ::handle<NCollection_HArray1<occ::handle<StepRepr_RepresentationItem>>> items =
            presentation->Items();
        !items.IsNull()) {
      for (int k = items->Lower(); k <= items->Upper(); ++k) {
        const occ::handle<StepVisual_StyledItem> styled = occ::down_cast<StepVisual_StyledItem>(items->Value(k));
        entry.key.push_back(styled.IsNull() || styled->Item().IsNull() ? 0 : model->Number(styled->Item()));
      }
    }
    presentations.push_back(std::move(entry));
  }
  if (presentations.size() < 2) {
    return;
  }
  std::stable_sort(presentations.begin(), presentations.end(),
                   [](const Presentation& a, const Presentation& b) { return a.key < b.key; });
  model->ClearEntities();
  for (std::size_t i = 0; i < first; ++i) {
    model->AddEntity(entities[i]);
  }
  for (const Presentation& presentation : presentations) {
    model->AddWithRefs(presentation.entity);
  }
  // Anything after the first presentation that none of them uses, in its
  // order (OCCT adds nothing else there; kept should that change).
  for (std::size_t i = first; i < entities.size(); ++i) {
    if (!model->Contains(entities[i])) {
      model->AddEntity(entities[i]);
    }
  }
  if (model->NbEntities() != count) {
    // Not expected: the references reached more or fewer entities than
    // OCCT added. The file is then written as OCCT ordered it.
    model->ClearEntities();
    for (const occ::handle<Standard_Transient>& entity : entities) {
      model->AddEntity(entity);
    }
  }
}

// The assembly's occurrences (NEXT_ASSEMBLY_USAGE_OCCURRENCE) numbered 1,
// 2, … in the file's order (mitcad#3747). OCCT numbers them by a counter
// that runs on through the program's life, so a second export of the same
// design in one session got other numbers. An id that is not a number
// (not OCCT's counter) is kept; the numbers stay unique in the file.
void number_occurrences(const occ::handle<Interface_InterfaceModel>& model) {
  if (model.IsNull()) {
    return;
  }
  int number = 0;
  for (int i = 1; i <= model->NbEntities(); ++i) {
    const occ::handle<StepRepr_NextAssemblyUsageOccurrence> occurrence =
        occ::down_cast<StepRepr_NextAssemblyUsageOccurrence>(model->Value(i));
    if (occurrence.IsNull()) {
      continue;
    }
    const occ::handle<TCollection_HAsciiString> id = occurrence->Id();
    if (id.IsNull() || id->IsEmpty() || !id->IsIntegerValue()) {
      continue;
    }
    occurrence->SetId(new TCollection_HAsciiString(++number));
  }
}

// Writes a document to a STEP file (the caller holds the exchange lock),
// naming the representation items of `items` once it is transferred.
void write_document(const occ::handle<TDocStd_Document>& document, const std::string& path,
                    const StepWriteOptions& options, const std::vector<detail::ItemName>& items,
                    const std::vector<Body>& wires = {}) {
  DESTEP_Parameters parameters;
  parameters.WriteSchema = options.schema == StepSchema::AP242
                               ? DESTEP_Parameters::WriteMode_StepSchema_AP242DIS
                               : DESTEP_Parameters::WriteMode_StepSchema_AP214IS;
  parameters.WriteUnit = occt_unit(options.unit);
  parameters.WriteColor = true;
  parameters.WriteName = true;

  STEPCAFControl_Writer writer;
  writer.SetColorMode(true);
  writer.SetNameMode(true);
  writer.SetLayerMode(false);
  writer.SetPropsMode(false);
  if (!writer.Transfer(document, parameters)) {
    throw Error("cannot write STEP file " + path);
  }
  // The same design, the same file (mitcad#3747).
  order_presentations(writer.ChangeWriter().Model());
  number_occurrences(writer.ChangeWriter().Model());
  // XCAF's writer names products and instances only: the solids and sheets
  // of a part made of several bodies get their bodies' names here
  // (read_step reads them back as the bodies' names). Their shells carry
  // the name too (mitcad#2897): the reader names a sheet by its shell, and
  // a solid by its own item only when its part holds several solids; on
  // the design's part, the solids whose shells carry the same name are the
  // pieces of one body (mitcad#2958), so a component's part leaves its
  // solids' shells unnamed.
  if (!items.empty()) {
    const occ::handle<Transfer_FinderProcess> process = writer.ChangeWriter().WS()->TransferWriter()->FinderProcess();
    for (const detail::ItemName& item : items) {
      TopLoc_Location location;
      const occ::handle<StepRepr_RepresentationItem> found = STEPConstruct::FindEntity(process, item.shape, location);
      TCollection_AsciiString name(detail::extended(item.name));
      name.LeftAdjust();
      name.RightAdjust();
      if (found.IsNull() || name.IsEmpty()) {
        continue;
      }
      found->SetName(new TCollection_HAsciiString(name));
      if (const occ::handle<StepShape_ManifoldSolidBrep> solid = occ::down_cast<StepShape_ManifoldSolidBrep>(found);
          !solid.IsNull() && item.name_shell) {
        if (const occ::handle<StepShape_ConnectedFaceSet> outer = solid->Outer(); !outer.IsNull()) {
          outer->SetName(new TCollection_HAsciiString(name));
        }
      } else if (const occ::handle<StepShape_ShellBasedSurfaceModel> sheet =
                     occ::down_cast<StepShape_ShellBasedSurfaceModel>(found);
                 !sheet.IsNull()) {
        const occ::handle<NCollection_HArray1<StepShape_Shell>> shells = sheet->SbsmBoundary();
        if (shells.IsNull()) {
          continue;
        }
        for (int i = shells->Lower(); i <= shells->Upper(); ++i) {
          const StepShape_Shell& shell = shells->Value(i);
          if (const occ::handle<StepShape_OpenShell> open = shell.OpenShell(); !open.IsNull()) {
            open->SetName(new TCollection_HAsciiString(name));
          } else if (const occ::handle<StepShape_ClosedShell> closed = shell.ClosedShell(); !closed.IsNull()) {
            closed->SetName(new TCollection_HAsciiString(name));
          }
        }
      }
    }
  }
  join_wires(writer, wires, unit_in_mm(options.unit));
  if (options.single_part) {
    split_representations(writer);
  }
  if (writer.Write(path.c_str()) != IFSelect_RetDone) {
    throw Error("cannot write STEP file " + path);
  }
}

} // namespace

void write_step(const std::string& path, const std::vector<Body>& bodies,
                const StepWriteOptions& options) {
  detail::require_shapes(bodies);
  const auto lock = detail::exchange_lock();
  const occ::handle<TDocStd_Document> document = detail::new_document();
  if (options.single_part) {
    // One part holding every body (Part Design's own shape), not a part per body.
    const std::vector<detail::ItemName> items = detail::add_single_part(document, bodies, detail::file_stem(path));
    write_document(document, path, options, items, bodies);
    return;
  }
  // Bodies that move go into an assembly named after the file, as the
  // instances of their parts (mitcad#19); otherwise the parts alone.
  if (std::any_of(bodies.begin(), bodies.end(), detail::placed)) {
    detail::add_assembly(document, bodies, detail::file_stem(path));
  } else {
    detail::add_bodies(document, bodies);
  }
  write_document(document, path, options, {});
}

void write_step_tree(const std::string& path, const StepTree& tree, const StepWriteOptions& options) {
  const auto lock = detail::exchange_lock();
  const occ::handle<TDocStd_Document> document = detail::new_document();
  const std::vector<detail::ItemName> items = detail::add_tree(document, tree, detail::file_stem(path));
  write_document(document, path, options, items);
}

namespace {

// A STEP file read into a new document (the caller holds the exchange
// lock), in two steps (mitcad#2032): OCCT parses the file into its
// entities (ReadFile, ReadStream), which takes no progress range and
// cannot be stopped, then transfers them into the document within `range`
// (detail::stoppable_transfer), which the command's memory guard and the
// user's cancel stop.
occ::handle<TDocStd_Document> read_step_document(const std::string& path,
                                                 const Message_ProgressRange& range) {
  const occ::handle<TDocStd_Document> document = detail::new_document();

  DESTEP_Parameters parameters;
  parameters.ReadColor = true;
  parameters.ReadName = true;
  parameters.ReadSubshapeNames = true;
  parameters.ReadLayer = false;
  parameters.ReadProps = false;
  parameters.ReadMetadata = false;

  STEPCAFControl_Reader reader;
  reader.SetColorMode(true);
  reader.SetNameMode(true);
  reader.SetLayerMode(false);
  reader.SetPropsMode(false);
  reader.SetGDTMode(false);
  reader.SetMatMode(false);
  reader.SetViewMode(false);
  reader.SetMetaMode(false);
  // Names in raw bytes of another code page than UTF-8 are rewritten as
  // escapes first, and OCCT reads the rewritten text (under the file's
  // name, for the files an assembly refers to).
  std::optional<std::string> recoded = recoded_step_text(path);
  IFSelect_ReturnStatus parsed = IFSelect_RetVoid;
  bool done = false;
  // The parse and the transfer are one of the geometry's operations
  // (guard.hpp, mitcad#2028): a crash or an exception inside OCCT's reader
  // is an error that says in words that the file could not be read, with
  // OCCT's message only in its detail (user_error.hpp), and the caller's
  // exchange lock and the document are released as it unwinds. A stop
  // (Cancelled) passes as it is. MITCAD_TEST_OCCT_CRASH=step crashes it.
  try {
    geometry::run_operation("step", [&] {
      if (recoded) {
        TextBuffer buffer(*recoded);
        std::istream stream(&buffer);
        parsed = reader.ChangeReader().ReadStream(path.c_str(), parameters, stream);
      } else {
        parsed = reader.ChangeReader().ReadFile(path.c_str(), parameters);
      }
      // (The parsed entities are the reader's own: the text is not needed
      // for the transfer.)
      recoded.reset();
      if (parsed != IFSelect_RetDone) {
        return;
      }
      done = detail::stoppable_transfer(
          range, [&](const Message_ProgressRange& transfer) { return reader.Transfer(document, transfer); });
    });
  } catch (const Cancelled&) {
    throw;
  } catch (const geometry::Cancelled&) {
    throw;
  } catch (const std::runtime_error& failure) {
    const std::string what = failure.what();
    // An allocation that failed stays "out of memory" for the model
    // (KernelError::OUT_OF_MEMORY).
    const bool memory = what.size() >= 13 && what.compare(what.size() - 13, 13, "out of memory") == 0;
    const std::string message =
        memory ? "the STEP file could not be read: out of memory" : "the STEP file could not be read";
    throw Error(geometry::placed_error(message, "cannot read STEP file " + path + ": " + what));
  }
  if (parsed != IFSelect_RetDone || !done) {
    throw Error("cannot read STEP file " + path);
  }
  return document;
}

} // namespace

std::vector<Body> read_step(const std::string& path, const Message_ProgressRange& range) {
  const auto lock = detail::exchange_lock();
  std::vector<Body> bodies = detail::document_bodies(read_step_document(path, range));
  if (bodies.empty()) {
    throw Error("STEP file " + path + " has no shapes");
  }
  return bodies;
}

StepRead read_step_structured(const std::string& path, bool keep_assembly,
                              const Message_ProgressRange& range) {
  const auto lock = detail::exchange_lock();
  const occ::handle<TDocStd_Document> document = read_step_document(path, range);
  StepRead read;
  if (keep_assembly) {
    read.assembly = detail::document_assembly(document);
    if (read.assembly) {
      return read;
    }
  }
  read.bodies = detail::document_bodies(document);
  if (read.bodies.empty()) {
    throw Error("STEP file " + path + " has no shapes");
  }
  return read;
}

} // namespace mitcad::io
