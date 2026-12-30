// SPDX-License-Identifier: MIT
//! The faces of a hole, grown from one of them (Modeleta, Remove Face;
//! `geometry/include/mitcad/geometry/hole_faces.hpp`).

#[cxx::bridge(namespace = "mitcad::bridge")]
pub mod ffi {
    /// The faces to remove and the ones round them (each by its first name).
    struct HoleFaceNames {
        faces: Vec<String>,
        into: Vec<String>,
    }

    unsafe extern "C++" {
        include!("bridge/hole_faces.hpp");
        include!("bridge/trycatch.hpp");

        #[namespace = "mitcad::geometry"]
        type Shape = crate::kernel::shape::ffi::Shape;

        fn hole_faces(shape: &Shape, seed: &str, stop: &Vec<String>) -> Result<HoleFaceNames>;
    }
}
