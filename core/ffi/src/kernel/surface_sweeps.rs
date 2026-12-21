// SPDX-License-Identifier: MIT
//! Surface modelling, surface sweeps: surface bodies swept from chains of
//! sketch curves and a sweep's walls without its caps
//! (`geometry/include/mitcad/geometry/surface_sweeps.hpp`, mitcad#455).

#[cxx::bridge(namespace = "mitcad::bridge")]
pub mod ffi {
    unsafe extern "C++" {
        include!("bridge/surface_sweeps.hpp");
        include!("bridge/trycatch.hpp");

        #[namespace = "mitcad::geometry"]
        type Shape = crate::kernel::shape::ffi::Shape;
        type SweepCurve = crate::kernel::sweeps::ffi::SweepCurve;
        type ShapeList = crate::kernel::shape::ffi::ShapeList;

        /// Extrapolate (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn extrapolate_surface(
            feature: &str,
            body: &Shape,
            edge: &str,
            data: &[f64],
        ) -> Result<SharedPtr<Shape>>;

        /// Extract (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn extract_faces(
            feature: &str,
            body: &Shape,
            names: &[String],
            data: &[f64],
        ) -> Result<SharedPtr<Shape>>;

        /// Healing (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn heal_faces(
            feature: &str,
            shapes: &ShapeList,
            names: &[String],
            data: &[f64],
        ) -> Result<SharedPtr<Shape>>;

        /// Blend (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn ruled_blend(
            feature: &str,
            shapes: &ShapeList,
            names: &[String],
            data: &[f64],
        ) -> Result<SharedPtr<Shape>>;

        /// Intersection (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn surface_intersection(shapes: &ShapeList, data: &[f64]) -> Result<SharedPtr<Shape>>;

        /// Projection (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn curve_projection(
            curves: &[SweepCurve],
            shapes: &ShapeList,
            names: &[String],
            data: &[f64],
        ) -> Result<SharedPtr<Shape>>;

        /// Multi-sections Surface (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn multi_loft(
            feature: &str,
            curves: &[SweepCurve],
            shapes: &ShapeList,
            names: &[String],
            data: &[f64],
        ) -> Result<SharedPtr<Shape>>;

        /// Boundary (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn surface_boundary(body: &Shape, edge: &str, data: &[f64]) -> Result<SharedPtr<Shape>>;

        /// Fill (CADCAT): see `bridge/surface_sweeps.hpp`.
        #[allow(clippy::too_many_arguments)]
        fn fill_surface(
            feature: &str,
            shapes: &ShapeList,
            names: &[String],
            data: &[f64],
            curves: &[SweepCurve],
            counts: &[usize],
            through: &[f64],
        ) -> Result<SharedPtr<Shape>>;

        /// Join (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn join_faces(
            feature: &str,
            shapes: &ShapeList,
            names: &[String],
            options: &[f64],
        ) -> Result<SharedPtr<Shape>>;
        fn join_curves(
            feature: &str,
            curves: &[SweepCurve],
            options: &[f64],
        ) -> Result<SharedPtr<Shape>>;

        /// Split (CADCAT): see `bridge/surface_sweeps.hpp`.
        fn split_element(
            feature: &str,
            solid_element: bool,
            shapes: &ShapeList,
            curves: &[SweepCurve],
            wire_count: usize,
            counts: &[usize],
            data: &[f64],
            rest: bool,
        ) -> Result<SharedPtr<Shape>>;

        /// A curve sweep (CADCAT): the profile carried along the guide,
        /// `turn` 0 with the least rotation, 1 keeping its angles to
        /// `direction`, 2 to the faces of the one shape in `surface`.
        fn curve_sweep_sheet(
            feature: &str,
            profile: &[SweepCurve],
            guide: &[SweepCurve],
            turn: u32,
            direction: &[f64],
            surface: &ShapeList,
        ) -> Result<SharedPtr<Shape>>;

        /// The shape's faces but the feature's faces in the roles.
        fn open_faces(shape: &Shape, feature: &str, roles: &[String]) -> Result<SharedPtr<Shape>>;
        /// The chains (`chains[i]` curves each, one after another) moved by
        /// `shift` (x, y, z) and swept from `-two` to `one` along
        /// `direction`.
        fn extrude_sheet(
            feature: &str,
            curves: &[SweepCurve],
            chains: &[usize],
            shift: &[f64],
            direction: &[f64],
            one: f64,
            two: f64,
            taper1: f64,
            taper2: f64,
        ) -> Result<SharedPtr<Shape>>;
        /// The chains turned about the axis through `origin` along
        /// `direction` by `angle1` and `angle2` the other way.
        fn revolve_sheet(
            feature: &str,
            curves: &[SweepCurve],
            chains: &[usize],
            origin: &[f64],
            direction: &[f64],
            angle1: f64,
            angle2: f64,
        ) -> Result<SharedPtr<Shape>>;
        /// The chains swept along the path from where it crosses the plane
        /// (origin and normal: x, y, z, nx, ny, nz), `extents` of the path
        /// after and before that point.
        fn sweep_sheet(
            feature: &str,
            curves: &[SweepCurve],
            chains: &[usize],
            path: &[SweepCurve],
            plane: &[f64],
            extents: &[f64],
            parallel: bool,
        ) -> Result<SharedPtr<Shape>>;
        /// A surface through the sections (one chain each); `merge_tangent`:
        /// each chain's tangent curves joined first (mitcad#2162).
        fn loft_sheet(
            feature: &str,
            curves: &[SweepCurve],
            chains: &[usize],
            ruled: bool,
            closed: bool,
            merge_tangent: bool,
        ) -> Result<SharedPtr<Shape>>;
        /// The chains moved by the screw motion about the axis (x, y, z,
        /// dx, dy, dz) that rises `pitch` per turn for `revolutions` turns
        /// (mitcad#1777), moving out `growth` per turn, with the ends
        /// (start flat, start transition, end transition, end flat;
        /// radians; mitcad#1797).
        #[allow(clippy::too_many_arguments)]
        fn helix_sheet(
            feature: &str,
            curves: &[SweepCurve],
            chains: &[usize],
            axis: &[f64],
            pitch: f64,
            revolutions: f64,
            left_handed: bool,
            growth: f64,
            ends: &[f64],
        ) -> Result<SharedPtr<Shape>>;
    }
}

use mitcad_model::PathCurve;

use super::sweeps;

/// The chains' curves one after another and how many each has.
pub(crate) fn chains(chains: &[Vec<PathCurve>]) -> (Vec<sweeps::ffi::SweepCurve>, Vec<usize>) {
    (
        chains.iter().flatten().map(sweeps::curve).collect(),
        chains.iter().map(Vec::len).collect(),
    )
}
