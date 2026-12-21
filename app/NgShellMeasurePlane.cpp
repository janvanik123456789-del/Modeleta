// SPDX-License-Identifier: MIT
//
// Measuring to a plane that is not there: Ctrl + click collects vertices, letting Ctrl go puts a plane through them
// (ui/Envelope.hpp, fit_plane), and a vertex picked afterwards is measured to it. A second such plane gives the angle
// and the distance of the two. Esc drops them.

#include "NgShell.hpp"

#include "MeasurePanel.hpp"
#include "NgDocument.hpp"
#include "NgLog.hpp"
#include "NgViewer.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QLabel>
#include <QTimer>

#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>

namespace cadcat {

void NgShell::measure_plane_point(const gp_Pnt &point) {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr || measure_panel_ == nullptr) {
        return;
    }
    if (plane_points_.empty()) {
        if (planes_.size() >= 2 || (plane_viewer_ != nullptr && plane_viewer_ != doc->viewer)) {
            drop_planes();   // a third plane begins anew; planes of another document mean nothing here
        }
        plane_viewer_ = doc->viewer;
        measure_box_.clear();
        measure_box_on_ = false;
        measure_panel_->set_around(modeleta::MeasurePanel::Around::None);
        doc->viewer->drop_picks();
        measured_.clear();
        measure_panel_->show_results({}, measured_);
    }
    // A point clicked again is taken out, as a picked element is.
    bool removed = false;
    for (auto it = plane_points_.begin(); it != plane_points_.end(); ++it) {
        if (it->Distance(point) < 1e-7) {
            plane_points_.erase(it);
            removed = true;
            break;
        }
    }
    if (!removed) {
        plane_points_.push_back(point);
    }
    if (plane_timer_ == nullptr) {
        // Asked of the system, not waited for as a key event: the release is not lost when the focus is elsewhere.
        plane_timer_ = new QTimer(this);
        plane_timer_->setInterval(60);
        connect(plane_timer_, &QTimer::timeout, this, [this] {
            if ((QGuiApplication::queryKeyboardModifiers() & Qt::ControlModifier) == 0) {
                finish_plane();
            }
        });
    }
    plane_timer_->start();
    if (plane_points_.size() == 1 && !removed) {
        // The second plane runs parallel to the first; with Shift held too it takes its own direction.
        plane_free_ = planes_.empty() || (QGuiApplication::keyboardModifiers() & Qt::ShiftModifier) != 0;
    }
    hint_->setText(QCoreApplication::translate("cadcat", "Plane from %1 point(s): let Ctrl go to make it").arg(plane_points_.size()));
    measure_show_planes();
}

void NgShell::finish_plane() {
    if (plane_timer_ != nullptr) {
        plane_timer_->stop();
    }
    if (plane_points_.empty()) {
        return;
    }
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr || doc->viewer != plane_viewer_) {
        drop_planes();
        return;
    }
    const std::array<double, 3> eye = doc->viewer->towards_eye();
    modeleta::FittedPlane plane;
    if (planned_plane(gp_Vec(eye[0], eye[1], eye[2]), plane)) {
        planes_.push_back(plane);
        hint_->setText(planes_.size() == 1
                           ? QCoreApplication::translate("cadcat", "Plane made: Ctrl again makes a parallel one, a vertex clicked is measured to it")
                           : QCoreApplication::translate("cadcat", "Both planes made: Esc drops them"));
    } else {
        hint_->setText(QCoreApplication::translate("cadcat", "A plane takes at least three points that are not on one line"));
    }
    plane_points_.clear();
    measure_plane_results({});
}

// The plane the points collected would give now.
bool NgShell::planned_plane(const gp_Vec &towards, modeleta::FittedPlane &plane) const {
    return !plane_free_ && planes_.size() == 1 ? modeleta::fit_parallel_plane(planes_.front(), plane_points_, plane)
                                               : modeleta::fit_plane(plane_points_, towards, plane);
}

void NgShell::drop_planes() {
    if (plane_timer_ != nullptr) {
        plane_timer_->stop();
    }
    const bool any = !planes_.empty() || !plane_points_.empty();
    planes_.clear();
    plane_points_.clear();
    plane_viewer_ = nullptr;
    if (any) {
        measured_.clear();
        if (measure_panel_ != nullptr) {
            measure_panel_->show_results({}, measured_);
        }
        measure_show_planes();
    }
}

// The rows of the planes: one alone, two together, or a picked point to the last one. False: the picks say nothing to
// a plane (no plane, or an edge or face was picked), so they are measured as usual.
bool NgShell::measure_plane_results(const std::vector<TopoDS_Shape> &picked) {
    Doc *doc = active_doc();
    if (planes_.empty() || doc == nullptr || doc->viewer == nullptr || doc->viewer != plane_viewer_ || measure_panel_ == nullptr) {
        return false;
    }
    if (!picked.empty() && picked.back().ShapeType() != TopAbs_VERTEX) {
        return false;
    }
    const auto name_of = [](const modeleta::FittedPlane &plane) {
        return plane.parallel ? QCoreApplication::translate("cadcat", "Parallel plane (points: %1)").arg(plane.points.size())
                              : QCoreApplication::translate("cadcat", "Plane from %1 points").arg(plane.points.size());
    };
    QStringList names;
    if (!picked.empty()) {
        // Of a parallel pair the first is the datum: its direction and its tolerance.
        const modeleta::FittedPlane &to = planes_.back().parallel ? planes_.front() : planes_.back();
        names << name_of(to) << modeleta::describe(picked.back());
        measured_ = modeleta::plane_point_rows(to, BRep_Tool::Pnt(TopoDS::Vertex(picked.back())));
    } else if (planes_.size() == 2) {
        names << name_of(planes_[0]) << name_of(planes_[1]);
        measured_ = modeleta::plane_plane_rows(planes_[0], planes_[1]);
    } else {
        names << name_of(planes_[0]);
        measured_ = modeleta::plane_rows(planes_[0]);
    }
    measure_panel_->show_results(names, measured_);
    measure_show_planes();
    log_line(QStringLiteral("measure: %1 plane(s), %2 rows").arg(planes_.size()).arg(measured_.size()));
    return true;
}

// The planes' rectangles, their points and the line of the chosen row.
void NgShell::measure_show_planes() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr) {
        return;
    }
    TopoDS_Compound faces;
    BRep_Builder builder;
    builder.MakeCompound(faces);
    bool any = false;
    if (doc->viewer == plane_viewer_) {
        std::vector<modeleta::FittedPlane> shown = planes_;
        // While points are being collected the plane they would give is shown already.
        const std::array<double, 3> eye = doc->viewer->towards_eye();
        if (modeleta::FittedPlane next; !plane_points_.empty() && planned_plane(gp_Vec(eye[0], eye[1], eye[2]), next)) {
            shown.push_back(next);
        }
        for (std::size_t i = 0; i < shown.size(); ++i) {
            // A parallel plane is drawn as large as its datum.
            const std::vector<gp_Pnt> also = shown[i].parallel ? shown.front().points
                                             : shown.size() == 2 && shown[1].parallel ? shown[1].points
                                                                                       : std::vector<gp_Pnt>{};
            builder.Add(faces, modeleta::plane_face(shown[i], also));
            any = true;
        }
    }
    doc->viewer->set_plane_body(any ? TopoDS_Shape(faces) : TopoDS_Shape());
    measure_show_marks();
}

} // namespace cadcat
