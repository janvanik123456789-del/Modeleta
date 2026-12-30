// SPDX-License-Identifier: MIT
//
// Copy and paste of a body (the classic Copy on a body, Paste and Paste Special). The kernel has no "paste a body" of
// its own, so the two ways are made from what it has:
//   * As Result - a dead solid: in the same part the kernel's `move` with `copy`; from another part the body is
//     written as a STEP file and read back as a ready solid (the same thing a STEP import makes);
//   * with history - the body's features are added again with fresh ids, in the same part or another one.
//     The copy owns its dimensions: every parameter the copied features owned becomes a plain number again, so
//     editing the copy never moves the original.
// Functions of their own so that a test can run them on a real kernel without a window (ctest `body.copy`).
#pragma once

#include <array>

#include <QHash>
#include <QJsonObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

namespace cadcat {

class NgDocument;

// One parameter of the source design, as the `parameters` query gave it.
struct NgParam {
    QString kind;      // "model" (owned by a feature), "user", "reference"
    QString owner;     // the feature that owns a model parameter
    double value = 0;  // millimetres or radians, or the bare number of a unitless slot
};

// What Copy took from a body: the features that made it, in timeline order, as the kernel defines them.
struct NgBodySnapshot {
    QString body_uid;                                  // the body copied (its birth feature's uid + ".b<n>")
    QVector<QPair<QString, QJsonObject>> features;     // (uid, definition), oldest first
    QVector<QPair<QString, QJsonObject>> extras;       // planes, axes and points the features stand on: brought along into another part
    QHash<QString, NgParam> params;                    // the source's parameters
    QStringList unresolved;                            // features outside the copy that the copy refers to and cannot bring along
    // A body's planes are made again with it. A copied element (a plane, a point, a whole Geometrical Set) keeps
    // pointing at the datums it stands on while it stays in its own part; only into another part do they come along.
    bool copy_datums_here = true;
    bool empty() const { return features.isEmpty(); }
};

struct NgPasteResult {
    QString error;             // the kernel's reason; empty when it worked
    QString body_uid;          // the new body (its birth feature's uid + ".b0")
    QStringList features;      // the new features, in order (the birth feature among them)
    QStringList planes;        // among them the planes, axes and points brought along: they belong in a Geometrical Set
};

// The features `uids` (any order) of `document`, read for pasting.
NgBodySnapshot snapshot_body(const NgDocument &document, const QString &body_uid, const QStringList &uids);

// Pastes the snapshot as a new body with its own history. `other_document` is true when `document` is not the part
// it was copied from: then what cannot come along (another body) refuses the paste. The planes, axes and points it stands on always come along.
// The names are the kernel's own numbering.
NgPasteResult paste_with_history(NgDocument &document, const NgBodySnapshot &snapshot, bool other_document = false);

// What Copy takes from elements of a part (a plane, an axis, a point, a surface, or all members of a Geometrical Set).
NgBodySnapshot snapshot_elements(const NgDocument &document, const QStringList &uids);

// Pastes the plane, axis or point `uid` of `source` as a dead element in `target` (a part, maybe the same): the same
// place and direction, no parameters, nothing it depends on. Anything else is refused.
NgPasteResult paste_datum_as_result(NgDocument &target, NgDocument &source, const QString &uid,
                                    const std::array<double, 16> *placement = nullptr);

// Pastes the body `body_uid` of `document` as a dead solid: no history and no tie to the original (it goes through a
// STEP file, as a solid from another program does), in this part.
NgPasteResult paste_as_result(NgDocument &document, const QString &body_uid);

// Pastes the body `body_uid` as a copy that follows its source: what changes in the source changes in the copy (the
// kernel's `move` with `copy`, which is computed again with its source). Same part only.
NgPasteResult paste_body_linked(NgDocument &document, const QString &body_uid);

// The same for a plane, axis or point: an element that stands on the source and nothing else, so it follows it.
NgPasteResult paste_datum_linked(NgDocument &document, const QString &uid);

// Pastes the body `body_uid` of `source` as a dead solid into `target`, another part (through a STEP file).
NgPasteResult paste_as_result_from(NgDocument &target, NgDocument &source, const QString &body_uid);

// External links (the classic Paste Special > As Result With Link into another document). The copy stands in this part as a
// dead solid or element and remembers where it came from; it is brought up to date by hand (Synchronize).
//
// What the reference looks like now, as one text: a body's volume, area and centre, a plane's, axis's or point's place.
// A copy whose stamp differs from it is out of date. "" when the reference is not there (or is no body/element).
QString reference_stamp(NgDocument &source, const QString &ref, bool body);
// The same for any kind of reference: "body", "datum" (plane, axis, point) or "sketch" (its geometry).
QString reference_stamp(NgDocument &source, const QString &ref, const QString &kind);

// A plane, axis, point or sketch of `source` made again in `target` as a dead element (paste_datum_as_result or
// paste_sketch_as_result by what it is).
// `placement` (optional, a row-major 4x4) moves the copy: an element that came out of a product lies where the product has it.
NgPasteResult paste_element_as_result(NgDocument &target, NgDocument &source, const QString &uid, bool same_part,
                                      const std::array<double, 16> *placement = nullptr);

// A sketch as a dead element: its geometry, with no constraints and no dimensions (they are made again where the copy
// stands), on a plane of the target. A sketch standing on a construction plane brings that plane along as a fixed one
// (`planes` of the result), unless `same_part` and the plane is there already. Sketches on a face are refused.
NgPasteResult paste_sketch_as_result(NgDocument &target, NgDocument &source, const QString &uid, bool same_part,
                                     const std::array<double, 16> *placement = nullptr);

// Brings the sketch `target_uid` (made by paste_sketch_as_result) up to date with `ref` of `source`; it stays where it is
// in the timeline and on its own plane, so a Pad that uses it keeps standing.
NgPasteResult update_linked_sketch(NgDocument &target, NgDocument &source, const QString &target_uid, const QString &ref);

// Brings the element `target_uid` (a plane, axis or point made by paste_datum_as_result) up to date with `ref` of `source`.
NgPasteResult update_linked_datum(NgDocument &target, NgDocument &source, const QString &target_uid, const QString &ref,
                                  const std::array<double, 16> *placement = nullptr);

// Brings the solid made by paste_as_result_from (the feature `target_uid`) up to date with the body `ref` of `source`:
// the body is brought in again and the old feature goes. The result names the new feature and body.
NgPasteResult update_linked_body(NgDocument &target, NgDocument &source, const QString &target_uid, const QString &ref);

// Every body of the part (their uids).
QStringList body_uids_in(NgDocument &document);

// Moves the bodies by a placement (a row-major 4x4, a rotation and a translation): the kernel's `move` without a copy, so the
// bodies keep their ids and the names of their faces. Does nothing for the identity.
NgPasteResult place_bodies(NgDocument &document, const QStringList &bodies, const std::array<double, 16> &placement);
// The placement of a copy the assembly placed before, set anew (or made).
NgPasteResult move_to_placement(NgDocument &document, const QString &body, const std::array<double, 16> &placement);

// The bodies a feature made (a surface's: what it is pasted as); empty for a wireframe element or a sketch.
QStringList bodies_of_feature(NgDocument &document, const QString &uid);

// The number of a feature uid ("F12" -> 12), 0 when it is not one.
int feature_number(const QString &uid);

} // namespace cadcat
