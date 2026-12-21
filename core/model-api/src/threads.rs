// SPDX-License-Identifier: MIT
//! The `threads` query: the threads on the bodies at the timeline marker,
//! cosmetic or modelled, from thread features and tapped holes, with what a
//! view needs to draw them (cosmetic threads are drawn on their faces).
//! A pattern's or mirror's copy of a threaded face has the thread too: it is
//! found on the bodies by its name, `<pattern>:inst<element>(<face>)`; the
//! copy of a modelled tapped hole's wall by the names of its thread's faces
//! too, as a thread may leave nothing of the wall.
//! And the `thread_sizes` query: the size table of the panels (P9), and the
//! `thread_chamfer` query: a size's default end chamfer (mitcad#304).

use std::collections::{BTreeMap, HashSet};

use serde::Deserialize;
use serde_json::{Value, json};

use super::ApiError;
use mitcad_model::Document;
use mitcad_model::FeatureStatus;
use mitcad_model::features::hole::hole_face;
use mitcad_model::features::thread::{CustomSize, DEFAULT_CHAMFER_ANGLE, default_chamfer_diameter};
use mitcad_model::features::thread_table;
use mitcad_model::features::{
    FeatureDef, FeatureEntry, PatternObjects, ThreadData, ThreadEnd, ThreadSize, ThreadStandard,
};
use mitcad_model::ids::{BodyUid, FeatureUid};
use mitcad_model::internal::features::CREST_ON_FACE;
use mitcad_model::kernel::{Cylinder, Kernel};
use mitcad_model::parameters::ParamId;
use mitcad_model::topo::{FaceName, RoleKey};
use mitcad_model::transform::{Instance, Transform};

/// (length, offset, from the high end) of a partial thread.
type Part = Option<(f64, f64, bool)>;

/// What the query reads of a thread's definition.
struct ThreadOf<'a> {
    entry: &'a FeatureEntry,
    size: ThreadSize,
    /// The size's dimensions: the table's, or a custom thread's of its
    /// parameters' values (mitcad#893); None when there are none.
    data: Option<ThreadData>,
    /// The number of starts (mitcad#893).
    starts: u32,
    modeled: bool,
    part: Part,
    /// The end chamfers asked for (mitcad#304): the angle and the diameter
    /// (the size's default without).
    chamfer: Option<(f64, Option<f64>)>,
    /// A modelled thread's major and minor diameters when given, and its
    /// radial clearance: where its crest and root lie.
    profile: (Option<(f64, f64)>, f64),
    /// The feature threads faces of the bodies before it (a thread
    /// feature), not faces it makes itself (a hole's walls).
    on_input: bool,
    /// A taper pipe thread that tapers (mitcad#733).
    tapers: bool,
}

/// The document's methods of this module used across the api, as an
/// extension trait (mitcad#777): the api can then live in a crate above
/// the model.
pub(super) trait ThreadsOps<K: Kernel> {
    fn threads_json(&self) -> Value {
        self.threads_json_of(false)
    }

    /// The `threads` query; with `cosmetic`, only the threads a view draws
    /// (cosmetic ones): a modelled thread is in the geometry, and measuring
    /// its face (on the body before it, too) is what made the query cost
    /// the window 0.3-0.6 s each time it showed a design with modelled
    /// threads (mitcad#878).
    fn threads_json_of(&self, cosmetic: bool) -> Value;
}

impl<K: Kernel> ThreadsOps<K> for Document<K> {
    fn threads_json_of(&self, cosmetic: bool) -> Value {
        let params = self.parameters();
        let value = |id: Option<ParamId>| id.and_then(|id| params.value(id));
        // A size's dimensions and starts: a custom thread's of its values,
        // else the table's; the starts given, else the designation's
        // (mitcad#893).
        let sized = |size: &ThreadSize, custom: Option<&CustomSize>, starts: Option<ParamId>| {
            let data = match custom {
                Some(c) => value(Some(c.major))
                    .zip(value(Some(c.pitch)))
                    .and_then(|(major, pitch)| ThreadData::custom(major, pitch).ok()),
                None => size.data().ok(),
            };
            let starts = value(starts)
                .map(|n| n.round().max(1.0) as u32)
                .or(data.as_ref().map(|d| d.starts))
                .unwrap_or(1);
            (data, starts)
        };
        let mut threads = Vec::new();
        // The bodies' face names, listed once, for the copies.
        let mut names = FaceNames::new();
        for entry in self.features() {
            if self.status(entry.uid) != Some(&FeatureStatus::Ok) {
                continue;
            }
            match &entry.def {
                FeatureDef::Thread(def) => {
                    if cosmetic && def.modeled {
                        continue;
                    }
                    let part = value(def.length).map(|length| {
                        (
                            length,
                            value(def.offset).unwrap_or(0.0),
                            def.location == ThreadEnd::HighEnd,
                        )
                    });
                    let chamfer = def.chamfer.map(|_| {
                        (
                            value(def.chamfer_angle).unwrap_or(DEFAULT_CHAMFER_ANGLE),
                            value(def.chamfer_diameter),
                        )
                    });
                    let diameters = def
                        .diameters
                        .as_ref()
                        .and_then(|d| Some((value(Some(d.major))?, value(Some(d.minor))?)));
                    let (data, starts) = sized(&def.thread, def.custom.as_ref(), def.starts);
                    let of = ThreadOf {
                        entry,
                        size: def.thread.clone(),
                        data,
                        starts,
                        modeled: def.modeled,
                        part,
                        chamfer,
                        profile: (diameters, value(def.radial_clearance).unwrap_or(0.0)),
                        on_input: true,
                        tapers: def.tapers(),
                    };
                    for face in &def.faces {
                        let face_of = std::slice::from_ref(&face.face);
                        threads.extend(self.thread_json(&of, face.body, face_of));
                    }
                    let faces: Vec<FaceName> = def.faces.iter().map(|f| f.face.clone()).collect();
                    for body in self.bodies() {
                        // The copies of a pattern that repeats the thread,
                        // or copies whole bodies or faces.
                        let thread = Some(entry.uid);
                        for copy in self.face_copies(&mut names, body.uid, &faces, thread, def.modeled) {
                            threads.extend(self.thread_json(&of, body.uid, &copy));
                        }
                    }
                }
                FeatureDef::Hole(def) => {
                    let Some(thread) = def.thread.as_ref().filter(|t| !(cosmetic && t.modeled))
                    else {
                        continue;
                    };
                    // Measured from the hole's start: the low end of the wall's
                    // axis, which points into the material.
                    let part = value(thread.length)
                        .map(|length| (length, value(thread.offset).unwrap_or(0.0), false));
                    let size = thread.size();
                    let (data, starts) = sized(&size, thread.custom.as_ref(), thread.starts);
                    let of = ThreadOf {
                        entry,
                        size,
                        data,
                        starts,
                        modeled: thread.modeled,
                        part,
                        chamfer: None,
                        profile: (None, value(thread.radial_clearance).unwrap_or(0.0)),
                        on_input: false,
                        tapers: thread.tapers(),
                    };
                    let walls: Vec<FaceName> = (0..def.count())
                        .map(|i| hole_face(entry.uid, i, "wall"))
                        .collect();
                    for body in self.bodies() {
                        for wall in &walls {
                            let wall = std::slice::from_ref(wall);
                            threads.extend(self.thread_json(&of, body.uid, wall));
                        }
                        for copy in
                            self.face_copies(&mut names, body.uid, &walls, None, of.modeled)
                        {
                            threads.extend(self.thread_json(&of, body.uid, &copy));
                        }
                    }
                }
                // A gear's threaded bore, cosmetic (mitcad#472).
                FeatureDef::Gear(def) => {
                    let Some(mitcad_model::features::gear::Bore::Thread { thread }) = &def.bore
                    else {
                        continue;
                    };
                    let of = ThreadOf {
                        entry,
                        size: thread.clone(),
                        data: thread.data().ok(),
                        starts: 1,
                        modeled: false,
                        part: None,
                        chamfer: None,
                        profile: (None, 0.0),
                        on_input: false,
                        tapers: false,
                    };
                    let bore = FaceName::new(entry.uid, "bore", None);
                    for body in self.bodies() {
                        threads.extend(self.thread_json(&of, body.uid, std::slice::from_ref(&bore)));
                        let bores = std::slice::from_ref(&bore);
                        for copy in self.face_copies(&mut names, body.uid, bores, None, false) {
                            threads.extend(self.thread_json(&of, body.uid, &copy));
                        }
                    }
                }
                // A pulley's threaded bore and its set screws' tap drills,
                // cosmetic (mitcad#562).
                FeatureDef::Pulley(def) => {
                    let mut faces: Vec<(ThreadSize, FaceName)> = Vec::new();
                    if let Some(mitcad_model::features::gear::Bore::Thread { thread }) = &def.bore {
                        faces.push((thread.clone(), FaceName::new(entry.uid, "bore", None)));
                    }
                    if let Some(screws) = &def.set_screws {
                        let count = value(Some(screws.count)).unwrap_or(0.0).round() as u32;
                        for k in 1..=count {
                            faces.push((
                                screws.thread.clone(),
                                FaceName::new(entry.uid, "set_screw", Some(RoleKey::Index(k))),
                            ));
                        }
                    }
                    for (size, face) in faces {
                        let data = size.data().ok();
                        let of = ThreadOf {
                            entry,
                            size,
                            data,
                            starts: 1,
                            modeled: false,
                            part: None,
                            chamfer: None,
                            profile: (None, 0.0),
                            on_input: false,
                            tapers: false,
                        };
                        for body in self.bodies() {
                            let face_of = std::slice::from_ref(&face);
                            threads.extend(self.thread_json(&of, body.uid, face_of));
                            let faces = std::slice::from_ref(&face);
                            for copy in self.face_copies(&mut names, body.uid, faces, None, false) {
                                threads.extend(self.thread_json(&of, body.uid, &copy));
                            }
                        }
                    }
                }
                _ => {}
            }
        }
        let mut listed = HashSet::new();
        threads.retain(|t| {
            listed.insert(format!("{}|{}|{}", t["feature"], t["body"], t["face"]))
        });
        Value::Array(threads)
    }
}

/// The document's methods used only in this module, as an
/// extension trait (mitcad#777): the api can then live in a crate above
/// the model.
trait ThreadsLocal<K: Kernel> {
    /// A thread on a face of a body at the marker, if the face is there or
    /// the thread took its place (mitcad#433, a tapped hole's wall
    /// mitcad#436). `pieces` are the names the face goes by: one, or those
    /// of a copy of a face that was in pieces.
    fn thread_json(&self, of: &ThreadOf<'_>, body: BodyUid, pieces: &[FaceName]) -> Option<Value>;

    /// The copies of `faces` on a body that patterns and mirrors made. With
    /// `thread` (a thread feature), only those that took the thread along: a
    /// pattern of features does when the thread is among them. Each copy
    /// comes with its names (more than one where it copies pieces). With
    /// `through_thread`, a copy is also known by a thread's face made from
    /// it or copied with it.
    fn face_copies(
        &self,
        names: &mut FaceNames,
        body: BodyUid,
        faces: &[FaceName],
        thread: Option<FeatureUid>,
        through_thread: bool,
    ) -> Vec<Vec<FaceName>>;

    /// Where the instances (outermost first) of a copied face took it.
    fn copied_by(&self, instances: &[Instance]) -> Option<Transform>;

    /// Whether an instance turns a modelled thread the other way.
    fn turns_thread(&self, instance: Instance, internal: bool) -> bool;

    /// Whether the copies a pattern or mirror makes keep a thread. A scaled
    /// copy is not the thread's size.
    fn copies_thread(&self, pattern: FeatureUid, thread: Option<FeatureUid>) -> bool;

    /// The face a modelled thread is on as it was before the thread, with
    /// its cylinder, while the faces the thread made from it are on the
    /// body at the marker.
    fn face_before(
        &self,
        of: &ThreadOf<'_>,
        body: BodyUid,
        face: &FaceName,
    ) -> Option<(FaceName, Option<Cylinder>)>;
}

impl<K: Kernel> ThreadsLocal<K> for Document<K> {
    fn thread_json(&self, of: &ThreadOf<'_>, body: BodyUid, pieces: &[FaceName]) -> Option<Value> {
        let face = pieces.first()?;
        let shape = self.body_shape(body)?;
        let kernel = self.kernel();
        let entry = of.entry;
        let size = &of.size;
        let data = of.data.clone()?;
        // The face on the body at the marker. It shows where the thread
        // runs (less the cones of its end chamfers) when pieces of it stay
        // between the grooves: a cosmetic thread's face, or a modelled
        // thread's whose crest lies on it. A modelled thread whose crest
        // lies off its face (a class's diameters, a radial clearance) cuts
        // away, or covers, all of the face along the thread: what is left
        // of it lies outside the thread's part only (nothing for a thread
        // over the whole face), so it is measured as it was before the
        // thread instead (mitcad#628), as is a modelled thread's face whose
        // pieces at the marker are no one cylinder.
        let at_marker = find_face(kernel, shape, face).map(|found| {
            let cylinder = if pieces.len() > 1 {
                spanned(
                    pieces
                        .iter()
                        .filter_map(|p| kernel.face_cylinder(shape, p).ok()),
                )
            } else {
                kernel.face_cylinder(shape, &found).ok()
            };
            (found, cylinder)
        });
        let spans = at_marker.as_ref().is_some_and(|(_, cylinder)| {
            !of.modeled || cylinder.as_ref().is_some_and(|c| !crest_off(of, &data, c))
        });
        // The face the thread is on, its cylinder, and whether that face
        // lost the ends the chamfers took (measured on the body at the
        // marker) or not (as it was before the thread). Without the face as
        // it was (a result stored before mitcad#628 has no wall of a part),
        // the face at the marker is measured.
        let before = if spans {
            None
        } else {
            self.face_before(of, body, face)
        };
        let (base, instances) = copied_face(face);
        // What a modelled thread with its crest off the face leaves of a
        // copy's face is not where the thread runs, and nothing keeps the
        // copy's face as it was.
        if of.modeled && !instances.is_empty() && !spans && before.is_none() {
            return None;
        }
        let (face, cylinder, trimmed) = match (before, at_marker) {
            (Some((found, cylinder)), _) => (found, cylinder, false),
            (None, Some((found, cylinder))) => (found, cylinder, true),
            (None, None) => return None,
        };
        let face = &face;
        // A mirror turns a modelled thread the other way where it copies the
        // geometry (a body or faces, or an external thread); a mirrored
        // tapped hole is tapped again with the original's hand.
        let internal = cylinder.as_ref().is_some_and(|c| c.internal);
        let mirrored = of.modeled
            && instances.iter().fold(false, |mirrored, i| {
                mirrored != self.turns_thread(*i, internal)
            });
        let mut thread = json!({
            "feature": entry.uid,
            "name": entry.name,
            "body": body,
            "face": face,
            "standard": size.standard,
            "designation": data.designation,
            "class": size.class,
            "right_handed": size.right_handed != mirrored,
            "modeled": of.modeled,
            "major_diameter": data.major,
            "minor_diameter": data.minor,
            "pitch": data.pitch,
        });
        // A taper pipe thread's taper on the diameter (mitcad#733).
        if let Some(taper) = data.taper.filter(|_| of.tapers) {
            thread["taper"] = json!(taper.per_length);
        }
        // A multi-start thread's starts and lead (mitcad#893).
        if of.starts > 1 {
            thread["starts"] = json!(of.starts);
            thread["lead"] = json!(data.pitch * f64::from(of.starts));
        }
        if let Some(cylinder) = cylinder {
            // The cones of end chamfers take `low` and `high` off the face's
            // ends, and the thread starts where a cone meets the cylinder.
            // On the face at the marker that is a cosmetic thread's face
            // (what a modelled thread whose crest lies on its face leaves of
            // it ends at the cones already); the part is measured on the
            // face as it was. On the face as it was before a modelled
            // thread, the cones are measured to its crest (mitcad#433,
            // mitcad#628).
            let chamfer = of.chamfer.filter(|_| !trimmed || !of.modeled);
            let (low, high) = match chamfer {
                Some((angle, diameter)) => {
                    let depth = if of.modeled {
                        // From the chamfer's diameter at the end to the
                        // crest, which the cut profile leaves.
                        let (crest, root) = profile_diameters(of, &data, cylinder.internal);
                        let diameter = diameter.unwrap_or_else(|| {
                            default_chamfer_diameter(&data, cylinder.internal, Some(root))
                        });
                        (crest - diameter).abs() / 2.0 / angle.tan()
                    } else {
                        let diameter = diameter.unwrap_or_else(|| {
                            default_chamfer_diameter(&data, cylinder.internal, None)
                        });
                        (cylinder.radius - diameter / 2.0).abs() / angle.tan()
                    };
                    // A copy's cone is named by the pattern that applied
                    // the thread again, or is the copy of the original's.
                    let cut = |role: &str| {
                        let applied = instances
                            .iter()
                            .map(|i| derived(i.feature, role, face))
                            .any(|name| has_face(kernel, shape, &name));
                        let copied = instances
                            .iter()
                            .rev()
                            .fold(derived(entry.uid, role, base), |name, i| i.face(name));
                        if applied || has_face(kernel, shape, &copied) {
                            depth
                        } else {
                            0.0
                        }
                    };
                    (cut("thread_chamfer_low"), cut("thread_chamfer_high"))
                }
                None => (0.0, 0.0),
            };
            // The face as it was, and where the face measured starts on it.
            let (whole, base) = if trimmed {
                (cylinder.length + low + high, low)
            } else {
                (cylinder.length, 0.0)
            };
            let (from, to) = match of.part {
                None => (0.0, whole),
                Some((length, offset, true)) => (whole - offset - length, whole - offset),
                Some((length, offset, false)) => (offset, offset + length),
            };
            let (from, to) = (from.max(low) - base, to.min(whole - high) - base);
            let at = |t: f64| -> [f64; 3] {
                std::array::from_fn(|i| cylinder.axis.origin[i] + t * cylinder.axis.direction[i])
            };
            thread["internal"] = json!(cylinder.internal);
            thread["radius"] = json!(cylinder.radius);
            thread["start"] = json!(at(from));
            thread["end"] = json!(at(to));
        }
        Some(thread)
    }

    fn face_copies(
        &self,
        names: &mut FaceNames,
        body: BodyUid,
        faces: &[FaceName],
        thread: Option<FeatureUid>,
        through_thread: bool,
    ) -> Vec<Vec<FaceName>> {
        let all = names.entry(body).or_insert_with(|| {
            self.body_shape(body)
                .and_then(|shape| self.kernel().faces(shape).ok())
                .into_iter()
                .flatten()
                .flat_map(|f| f.names)
                .filter_map(|n| n.parse().ok())
                .collect()
        });
        // By the copy without any piece numbers, its names.
        let mut copies: Vec<(FaceName, Vec<FaceName>)> = Vec::new();
        // A face of a copy: the copy it is of, and its name without piece
        // numbers.
        let copy_of = |name: &FaceName| {
            let (base, instances) = copied_face(name);
            if instances.is_empty()
                || !faces.iter().any(|f| base.matches(f))
                || !instances
                    .iter()
                    .all(|i| self.copies_thread(i.feature, thread))
            {
                return None;
            }
            // The pieces of a split copy are one face, and so are the
            // copies of a face's pieces.
            let mut piece = name.clone();
            piece.split.clear();
            let mut face = base.clone();
            face.split.clear();
            let copy = instances.iter().rev().fold(face, |name, i| i.face(name));
            Some((copy, piece))
        };
        for (copy, piece) in all.iter().filter_map(copy_of) {
            match copies.iter_mut().find(|(c, _)| *c == copy) {
                Some((_, pieces)) if !pieces.contains(&piece) => pieces.push(piece),
                Some(_) => {}
                None => copies.push((copy, vec![piece])),
            }
        }
        // The copies nothing is left of but the thread's faces.
        if through_thread {
            for (copy, _) in all.iter().filter_map(|name| copy_of(&unthreaded(name))) {
                if !copies.iter().any(|(c, _)| *c == copy) {
                    copies.push((copy.clone(), vec![copy]));
                }
            }
        }
        copies.into_iter().map(|(_, pieces)| pieces).collect()
    }

    fn copied_by(&self, instances: &[Instance]) -> Option<Transform> {
        instances
            .iter()
            .rev()
            .try_fold(Transform::IDENTITY, |done, i| {
                Some(self.pattern_element(i.feature, i.index)?.after(&done))
            })
    }

    fn turns_thread(&self, instance: Instance, internal: bool) -> bool {
        let tapped_again = internal
            && matches!(
                self.feature(instance.feature).and_then(|f| match &f.def {
                    FeatureDef::Mirror(def) => Some(&def.objects),
                    FeatureDef::RectangularPattern(def) => Some(&def.objects),
                    FeatureDef::CircularPattern(def) => Some(&def.objects),
                    FeatureDef::PathPattern(def) => Some(&def.objects),
                    FeatureDef::PatternAtPoints(def) => Some(&def.objects),
                    _ => None,
                }),
                Some(PatternObjects::Features { .. })
            );
        !tapped_again
            && self
                .copied_by(&[instance])
                .is_some_and(|at| at.determinant() < 0.0)
    }

    fn copies_thread(&self, pattern: FeatureUid, thread: Option<FeatureUid>) -> bool {
        let objects = |uid: FeatureUid| match &self.feature(uid)?.def {
            FeatureDef::RectangularPattern(def) => Some(&def.objects),
            FeatureDef::CircularPattern(def) => Some(&def.objects),
            FeatureDef::PathPattern(def) => Some(&def.objects),
            FeatureDef::PatternAtPoints(def) => Some(&def.objects),
            FeatureDef::Mirror(def) => Some(&def.objects),
            _ => None,
        };
        match (objects(pattern), thread) {
            (None, _) => false,
            // The thread itself, or in a pattern among the features.
            (Some(PatternObjects::Features { features }), Some(thread)) => {
                let mut todo = features.clone();
                let mut seen = HashSet::new();
                while let Some(uid) = todo.pop() {
                    if uid == thread {
                        return true;
                    }
                    if seen.insert(uid)
                        && let Some(PatternObjects::Features { features }) = objects(uid)
                    {
                        todo.extend(features.iter().copied());
                    }
                }
                false
            }
            (Some(_), _) => true,
        }
    }

    fn face_before(
        &self,
        of: &ThreadOf<'_>,
        body: BodyUid,
        face: &FaceName,
    ) -> Option<(FaceName, Option<Cylinder>)> {
        let shape = self.body_shape(body)?;
        let kernel = self.kernel();
        let entry = of.entry;
        if of.on_input {
            // A thread feature's face is on the body before the feature
            // (mitcad#433); the faces the feature made from it stand in its
            // place.
            let original = self
                .body_before(entry.uid, body)
                .and_then(|before| Some((before, find_face(kernel, before, face)?)));
            if let Some((before, found)) = original {
                let made = ["thread", "thread_chamfer_low", "thread_chamfer_high"]
                    .into_iter()
                    .any(|role| has_face(kernel, shape, &derived(entry.uid, role, &found)));
                if !made {
                    return None;
                }
                let cylinder = kernel.face_cylinder(before, &found).ok();
                return Some((found, cylinder));
            }
        }
        let (base, instances) = copied_face(face);
        if instances.is_empty() {
            if of.on_input {
                return None;
            }
            // A tapped hole makes its wall in the same step as the thread,
            // so no body before the hole has it: the hole measured it
            // before cutting the thread (mitcad#436, mitcad#628). Its
            // thread faces stand in its place.
            let cylinder = *self.threaded_wall(entry.uid, body, face)?;
            if !has_face(kernel, shape, &derived(entry.uid, "thread", face)) {
                return None;
            }
            return Some((face.clone(), Some(cylinder)));
        }
        // A copy of a threaded face: the face as it was, taken where the
        // copy is, while the copy has its thread (cut by the pattern, or
        // copied with the body). By the faces' names taken apart: piece
        // numbers can sit anywhere inside a copied name.
        let has_thread = kernel
            .faces(shape)
            .ok()?
            .into_iter()
            .flat_map(|f| f.names)
            .filter_map(|n| n.parse::<FaceName>().ok())
            .any(|name| {
                let plain = unthreaded(&name);
                let (of_face, by) = copied_face(&plain);
                plain != name && by == instances && of_face.matches(base)
            });
        if !has_thread {
            return None;
        }
        let mut cylinder = self.bodies().into_iter().find_map(|b| {
            if of.on_input {
                let before = self.body_before(entry.uid, b.uid)?;
                let found = find_face(kernel, before, base)?;
                kernel.face_cylinder(before, &found).ok()
            } else {
                self.threaded_wall(entry.uid, b.uid, base).copied()
            }
        })?;
        let at = self.copied_by(&instances)?;
        cylinder.axis.origin = at.apply_point(cylinder.axis.origin);
        cylinder.axis.direction = at.apply_vector(cylinder.axis.direction);
        Some((face.clone(), Some(cylinder)))
    }
}

/// A modelled thread's crest and root diameters on a face (internal or
/// external): the size's major and minor diameters (a trapezoidal thread's
/// with its crest clearance, `ThreadData::profile`) or the class's given
/// ones, moved by the radial clearance.
fn profile_diameters(of: &ThreadOf<'_>, data: &ThreadData, internal: bool) -> (f64, f64) {
    let (diameters, radial) = of.profile;
    let (major, minor) = diameters.unwrap_or_else(|| {
        let (major, minor, _) = data.profile(internal);
        (major, minor)
    });
    if internal {
        (minor + 2.0 * radial, major + 2.0 * radial)
    } else {
        (major - 2.0 * radial, minor - 2.0 * radial)
    }
}

/// Whether a modelled thread's crest lies off the face's cylinder (by more
/// than the kernel's 1e-6 mm), so that the thread takes or covers all of
/// the face along its part (mitcad#628).
fn crest_off(of: &ThreadOf<'_>, data: &ThreadData, cylinder: &Cylinder) -> bool {
    let (crest, _) = profile_diameters(of, data, cylinder.internal);
    (crest / 2.0 - cylinder.radius).abs() > CREST_ON_FACE
}

/// A face of a shape by its name, or the face a sketch change renamed, as
/// the thread feature finds it (mitcad#272).
fn find_face<K: Kernel>(kernel: &K, shape: &K::Shape, face: &FaceName) -> Option<FaceName> {
    if kernel.count_faces(shape, face).ok()? > 0 {
        return Some(face.clone());
    }
    mitcad_model::internal::features::find_face(kernel, shape, face).ok()?
}

fn has_face<K: Kernel>(kernel: &K, shape: &K::Shape, face: &FaceName) -> bool {
    kernel.count_faces(shape, face).is_ok_and(|n| n > 0)
}

/// A face a thread feature made from a face it threads:
/// `<feature>:<role>(<face>)`.
fn derived(feature: FeatureUid, role: &str, face: &FaceName) -> FaceName {
    FaceName::new(feature, role, Some(RoleKey::Face(Box::new(face.clone()))))
}

/// The one cylinder that pieces of a cylinder lie on, from the lowest end
/// to the highest.
fn spanned(pieces: impl Iterator<Item = Cylinder>) -> Option<Cylinder> {
    pieces.reduce(|all, piece| {
        let along = |p: [f64; 3]| -> f64 {
            (0..3)
                .map(|i| (p[i] - all.axis.origin[i]) * all.axis.direction[i])
                .sum()
        };
        let ends = [
            along(piece.axis.origin),
            along(std::array::from_fn(|i| {
                piece.axis.origin[i] + piece.length * piece.axis.direction[i]
            })),
        ];
        let low = ends[0].min(ends[1]).min(0.0);
        let high = ends[0].max(ends[1]).max(all.length);
        let mut spanned = all;
        spanned.axis.origin =
            std::array::from_fn(|i| all.axis.origin[i] + low * all.axis.direction[i]);
        spanned.length = high - low;
        spanned
    })
}

/// The face names of the bodies the query has looked at.
type FaceNames = BTreeMap<BodyUid, Vec<FaceName>>;

/// A face's name without the threads made from it: `M:inst1(H:thread(f))`
/// and `P:thread(P:inst1(f))` name what became of copies of `f`.
fn unthreaded(face: &FaceName) -> FaceName {
    match &face.key {
        Some(RoleKey::Face(inner)) if face.role == "thread" => unthreaded(inner),
        Some(RoleKey::Face(inner)) if face.role.starts_with("inst") => FaceName {
            key: Some(RoleKey::Face(Box::new(unthreaded(inner)))),
            ..face.clone()
        },
        _ => face.clone(),
    }
}

/// A face taken apart into the face it is a copy of and the instances that
/// copied it, outermost first (none for a face that is no copy).
fn copied_face(mut face: &FaceName) -> (&FaceName, Vec<Instance>) {
    let mut instances = Vec::new();
    while let (Some(index), Some(RoleKey::Face(inner))) = (
        face.role
            .strip_prefix("inst")
            .and_then(|digits| digits.parse().ok()),
        &face.key,
    ) {
        instances.push(Instance {
            feature: face.feature,
            index,
        });
        face = inner;
    }
    (face, instances)
}

/// The `thread_sizes` query (P9, P11): the size table of the Hole and
/// Thread panels, every standard (or the one asked for), ISO metric first
/// and the default.
pub(super) fn thread_sizes_json(standard: Option<ThreadStandard>) -> Value {
    let mut standards: Vec<Value> = ThreadStandard::ALL
        .into_iter()
        .filter(|s| standard.is_none_or(|wanted| wanted == *s))
        .map(|s| {
            let sizes: Vec<Value> = thread_table::sizes(s)
                .into_iter()
                .map(|size| {
                    // A taper pipe thread's tap drill (mitcad#733).
                    let drill = size
                        .designations
                        .last()
                        .and_then(|d| thread_table::lookup(s, d).ok())
                        .and_then(|data| data.tap_drill());
                    let mut entry = json!({"size": size.size, "major_diameter": size.major,
                           "designations": size.designations});
                    if let Some(drill) = drill {
                        entry["tap_drill"] = json!(drill);
                    }
                    entry
                })
                .collect();
            let (external, internal) = thread_table::classes(s);
            json!({
                "standard": s,
                "title": s.title(),
                "default": s == ThreadStandard::default(),
                "sizes": sizes,
                "classes_external": external,
                "classes_internal": internal,
                "default_class_external": s.default_class(false),
                "default_class_internal": s.default_class(true),
            })
        })
        .collect();
    // A custom thread (mitcad#893) last: no sizes and no classes, its major
    // diameter and pitch given.
    if standard.is_none_or(|wanted| wanted == ThreadStandard::Custom) {
        let custom = ThreadStandard::Custom;
        standards.push(json!({
            "standard": custom,
            "title": custom.title(),
            "default": false,
            "custom": true,
            "sizes": [],
            "classes_external": [],
            "classes_internal": [],
            "default_class_external": custom.default_class(false),
            "default_class_internal": custom.default_class(true),
        }));
    }
    json!({"standards": standards})
}

/// The `thread_chamfer` query (mitcad#304): a thread size's default end
/// chamfer, for the Thread panel's fields.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub(crate) struct ThreadChamferQuery {
    #[serde(default)]
    standard: ThreadStandard,
    #[serde(default)]
    designation: String,
    #[serde(default)]
    internal: bool,
    /// A custom thread's major diameter and pitch (mitcad#893).
    #[serde(default)]
    major: Option<f64>,
    #[serde(default)]
    pitch: Option<f64>,
}

pub(super) fn thread_chamfer_json(query: &ThreadChamferQuery) -> Result<Value, ApiError> {
    let data = if query.standard == ThreadStandard::Custom {
        let (Some(major), Some(pitch)) = (query.major, query.pitch) else {
            return Err(ApiError(
                "a custom thread's chamfer needs its `major` diameter and `pitch`".to_owned(),
            ));
        };
        ThreadData::custom(major, pitch).map_err(ApiError)?
    } else {
        thread_table::lookup(query.standard, &query.designation).map_err(ApiError)?
    };
    Ok(json!({
        "diameter": default_chamfer_diameter(&data, query.internal, None),
        "angle": DEFAULT_CHAMFER_ANGLE.to_degrees(),
    }))
}

#[cfg(test)]
mod tests {
    use mitcad_model::kernel::Axis;

    use super::*;

    #[test]
    fn a_copy_is_taken_apart_into_its_face_and_instances() {
        let name = |text: &str| text.parse::<FaceName>().unwrap();
        let wall = name("F3:hole0.wall");
        assert_eq!(copied_face(&wall), (&wall, Vec::new()));
        let copy = name("F5:inst1(F4:inst2(F3:hole0.wall#1))");
        let (base, instances) = copied_face(&copy);
        assert!(base.matches(&wall));
        let taken: Vec<String> = instances.iter().map(Instance::prefix).collect();
        assert_eq!(taken, ["F5:inst1", "F4:inst2"]);
        // A face made from a copy is not a copy of the face.
        let derived = name("F7:thread(F4:inst2(F3:hole0.wall))");
        assert!(copied_face(&derived).1.is_empty());
    }

    #[test]
    fn a_copy_is_known_by_its_thread_faces() {
        let name = |text: &str| text.parse::<FaceName>().unwrap();
        let copy = name("F5:inst1(F3:hole0.wall)");
        assert_eq!(unthreaded(&name("F5:thread(F5:inst1(F3:hole0.wall))")), copy);
        assert_eq!(unthreaded(&name("F5:inst1(F3:thread(F3:hole0.wall))")), copy);
        assert_eq!(unthreaded(&copy), copy);
    }

    #[test]
    fn pieces_of_a_cylinder_span_it() {
        let piece = |from: f64, length: f64| Cylinder {
            axis: Axis {
                origin: [1.0, 2.0, from],
                direction: [0.0, 0.0, 1.0],
            },
            radius: 3.0,
            length,
            internal: true,
        };
        let all = spanned([piece(4.0, 2.0), piece(0.0, 1.0), piece(9.0, 3.0)].into_iter()).unwrap();
        assert_eq!(all.axis.origin, [1.0, 2.0, 0.0]);
        assert_eq!(all.length, 12.0);
        assert!(spanned(std::iter::empty()).is_none());
    }
}
