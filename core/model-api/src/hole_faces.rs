// SPDX-License-Identifier: MIT
//! The `hole_faces` query (Modeleta, see `reference/dress-ups.md`, "Hole
//! faces"): from one face of a hole all of them, for Remove Face.

use serde::Deserialize;
use serde_json::{Value, json};

use super::ApiError;
use super::prelude::*;
use mitcad_model::Document;
use mitcad_model::ids::BodyUid;
use mitcad_model::kernel::Kernel;
use mitcad_model::topo::FaceName;

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub(crate) struct HoleFacesQuery {
    body: BodyUid,
    face: FaceName,
    /// Faces the gap closes into: never taken.
    #[serde(default)]
    stop: Vec<FaceName>,
}

pub(super) trait HoleFacesOps<K: Kernel> {
    fn hole_faces_json(&self, query: &HoleFacesQuery) -> Result<Value, ApiError>;
}

impl<K: Kernel> HoleFacesOps<K> for Document<K> {
    fn hole_faces_json(&self, query: &HoleFacesQuery) -> Result<Value, ApiError> {
        let shape = self.require_body(query.body)?;
        let stop: Vec<String> = query.stop.iter().map(ToString::to_string).collect();
        let (faces, into) = self
            .kernel()
            .hole_faces(shape, &query.face.to_string(), &stop)
            .map_err(|e| ApiError(e.to_string()))?;
        Ok(json!({"faces": faces, "into": into}))
    }
}
