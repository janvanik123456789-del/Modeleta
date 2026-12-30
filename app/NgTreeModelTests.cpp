// SPDX-License-Identifier: MIT
//
// The unit test of the specification tree's rules (app/NgTreeModel.hpp): the kernel's
// JSON answers go in as literals, the tree comes out as indented text and is compared
// with the text the classic tree shows (docs/STROM.md). No window, no GPU, no kernel.
// Runs as ctest `tree.model`.
//
// To add a rule: write the expected tree here FIRST (a new expect_tree), see it fail,
// then change NgTreeModel.cpp until it passes.

#include "NgTreeModel.hpp"

#include <QJsonDocument>

#include <cstdio>

namespace {

using namespace cadcat;

int failures = 0;

QJsonObject object(const char *json) {
    return QJsonDocument::fromJson(QByteArray(json)).object();
}

QJsonArray array(const char *json) {
    return QJsonDocument::fromJson(QByteArray(json)).array();
}

void expect_text(const QString &got, const QString &wanted, const char *what) {
    if (got != wanted) {
        std::printf("FAIL %s\n--- got ---\n%s--- wanted ---\n%s", what,
                    qPrintable(got), qPrintable(wanted));
        ++failures;
    }
}

void expect_true(bool value, const char *what) {
    if (!value) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

// ---- Part ----------------------------------------------------------------------------------

void part_with_one_box() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Box1","type":"box","status":"ok"}]})json");
    answers.bodies = array(R"json([{"uid":"F1.b0","name":"Body1","visible":true}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("Part1"), answers)),
                QStringLiteral("Part1 [root]\n"
                               "  xy plane [datum]\n"
                               "  yz plane [datum]\n"
                               "  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Box1 [feature]\n"),
                "a part with one box: datums, the feature inside PartBody");
}

void empty_part_has_only_the_datums() {
    expect_text(dump_tree(build_part_tree(QStringLiteral("Part1"), NgTreeAnswers{})),
                QStringLiteral("Part1 [root]\n"
                               "  xy plane [datum]\n"
                               "  yz plane [datum]\n"
                               "  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"),
                "an empty part: the three datums and an empty PartBody, no Axis Systems");
}

void empty_part_body_can_be_the_work_object() {
    const NgTreeNode tree = build_part_tree(QStringLiteral("P"), NgTreeAnswers{});
    expect_true(tree.children.last().kind == NgNodeKind::PartBody && tree.children.last().uid == kEmptyPartBody,
                "an empty PartBody has a uid of its own, so Define In Work Object can choose it among other bodies");
}

void a_mesh_stands_in_its_own_folder() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[{"uid":"F1","name":"Base1","type":"base","status":"ok","suppressed":false}],"marker":1})json");
    answers.bodies = array(R"json([{"uid":"F1.b0","name":"cube","mesh":true,"visible":true}])json");
    const NgTreeNode tree = build_part_tree(QStringLiteral("P"), answers);
    const NgTreeNode &meshes = tree.children.last();
    expect_true(meshes.kind == NgNodeKind::MeshSet && meshes.children.size() == 1 && meshes.children.first().uid == QLatin1String("F1.b0")
                    && meshes.children.first().label == QLatin1String("cube")
                    && meshes.children.first().children.first().label == QLatin1String("Mesh.1")
                    && meshes.children.first().icon == QLatin1String("mesh_body") && meshes.children.first().children.first().icon == QLatin1String("mesh_part"),
                "a mesh body stands in Meshes");
    const NgTreeNode &part_body = tree.children.at(tree.children.size() - 2);
    expect_true(part_body.kind == NgNodeKind::PartBody && part_body.uid == kEmptyPartBody && part_body.children.isEmpty(),
                "and the PartBody stays empty");
}

void datum_carries_the_kernel_plane() {
    const NgTreeNode tree = build_part_tree(QStringLiteral("P"), NgTreeAnswers{});
    // The classic "zx plane" is the kernel's "xz" (STROM.md §9, row 1).
    expect_true(tree.children.size() == 4 && tree.children.at(0).plane == QLatin1String("xy")
                    && tree.children.at(1).plane == QLatin1String("yz")
                    && tree.children.at(2).plane == QLatin1String("xz"),
                "the datums carry the kernel's plane references xy, yz, xz");
}

void axis_folder_only_with_a_coordinate_system() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Axis System.1","type":"coordinate_system","status":"ok"},
        {"uid":"F2","name":"Box1","type":"box","status":"ok"}]})json");
    answers.bodies = array(R"json([{"uid":"F2.b0","name":"Body1"}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("Part1"), answers)),
                QStringLiteral("Part1 [root]\n"
                               "  xy plane [datum]\n"
                               "  yz plane [datum]\n"
                               "  zx plane [datum]\n"
                               "  Axis Systems [axis_folder closed]\n"
                               "    Axis System.1 [feature]\n"
                               "  PartBody [part_body current]\n"
                               "    Box1 [feature]\n"),
                "Axis Systems: after the datums, closed, holding the coordinate systems");
}

void feature_states() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"A","type":"box","status":"ok"},
        {"uid":"F2","name":"B","type":"box","status":"ok","suppressed":true},
        {"uid":"F3","name":"C","type":"fillet","status":"warning","notices":[{"level":"warning","message":"a region found again"}]},
        {"uid":"F4","name":"D","type":"fillet","status":"error","error":"radius too large"},
        {"uid":"F5","name":"E","type":"fillet","status":"ok","suppressed":true,"error":"stale"}]})json");
    const NgTreeNode tree = build_part_tree(QStringLiteral("P"), answers);
    expect_text(dump_tree(tree),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    A [feature]\n"
                               "    B [feature suppressed]\n"
                               "    C [feature warning]\n"
                               "    D [feature error]\n"
                               "    E [feature error suppressed]\n"),
                "states: an error beats suppression, suppression a warning");
    expect_true(tree.children.at(3).children.at(3).tooltip == QLatin1String("radius too large"),
                "a failed feature's tooltip is its error");
    expect_true(tree.children.at(3).children.at(2).tooltip == QLatin1String("a region found again"),
                "a warning's tooltip is what it is about");
    expect_true(tree.children.at(3).children.at(0).tooltip == QLatin1String("box - ok"),
                "a feature's tooltip is `type - status`");
}

void bodies_hidden_and_orphans() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[{"uid":"F1","name":"Box1","type":"box"}]})json");
    answers.bodies = array(R"json([
        {"uid":"F1.b0","name":"Body1","visible":false},
        {"uid":"X9.b0","name":"Loose"}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body hidden current]\n"
                               "    Box1 [feature]\n"),
                "kernel result bodies get no row in a part");
}

void bodies_answer_in_both_shapes() {
    const QJsonArray plain = bodies_of(QJsonDocument::fromJson(R"([{"uid":"F1.b0"}])"));
    const QJsonArray wrapped = bodies_of(QJsonDocument::fromJson(R"({"bodies":[{"uid":"F1.b0"}]})"));
    expect_true(plain.size() == 1 && wrapped.size() == 1,
                "the bodies query is read as an array and as an object holding one");
}

// ---- T1: the classic names of features (STROM.md §1.4) ---------------------------------------------

void classic_names_table() {
    expect_text(classic_feature_name(QStringLiteral("extrude"), 1), QStringLiteral("Pad.1"), "extrude -> Pad.1");
    expect_text(classic_feature_name(QStringLiteral("extrude"), 2, QStringLiteral("cut")),
                QStringLiteral("Pocket.2"), "extrude that cuts -> Pocket.2");
    expect_text(classic_feature_name(QStringLiteral("revolve"), 1), QStringLiteral("Shaft.1"), "revolve -> Shaft.1");
    expect_text(classic_feature_name(QStringLiteral("revolve"), 1, QStringLiteral("cut")),
                QStringLiteral("Groove.1"), "revolve that cuts -> Groove.1");
    expect_text(classic_feature_name(QStringLiteral("fillet"), 3), QStringLiteral("Edge Fillet.3"), "fillet");
    expect_text(classic_feature_name(QStringLiteral("draft"), 1), QStringLiteral("Basic Draft.1"), "draft");
    expect_text(classic_feature_name(QStringLiteral("pattern_at_points"), 1), QStringLiteral("User Pattern.1"),
                "pattern at points -> User Pattern");
    expect_text(classic_feature_name(QStringLiteral("box"), 1), QString(), "a type classic CAD has no feature for: no name");
}

void features_get_classic_names_by_kind() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch","status":"ok"},
        {"uid":"F2","name":"Extrude1","type":"extrude","status":"ok"},
        {"uid":"F3","name":"Extrude2","type":"extrude","status":"ok"},
        {"uid":"F4","name":"Fillet1","type":"fillet","status":"ok"},
        {"uid":"F5","name":"Holder","type":"extrude","status":"ok"},
        {"uid":"F6","name":"Extrude4","type":"extrude","status":"ok"},
        {"uid":"F7","name":"Box1","type":"box","status":"ok"}]})json");
    answers.bodies = array(R"json([{"uid":"F2.b0","name":"Body1"}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("Part1"), answers)),
                QStringLiteral("Part1 [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Sketch.1 [feature]\n"
                               "    Pad.1 [feature]\n"
                               "    Pad.2 [feature]\n"
                               "    Edge Fillet.1 [feature]\n"
                               "    Holder [feature]\n"
                               "    Pad.4 [feature]\n"
                               "    Box1 [feature]\n"),
                "default names become the classic, numbered per kind; a name the user chose stays "
                "(and still takes a number); a type classic CAD has no feature for keeps the kernel's name");
}

void operation_makes_a_pocket_or_a_groove() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Extrude1","type":"extrude"},
        {"uid":"F2","name":"Extrude2","type":"extrude"},
        {"uid":"F3","name":"Revolve1","type":"revolve"}]})json");
    answers.operations.insert(QStringLiteral("F2"), QStringLiteral("cut"));
    answers.operations.insert(QStringLiteral("F3"), QStringLiteral("cut"));
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "    Pocket.1 [feature]\n"
                               "    Groove.1 [feature]\n"),
                "an extrude that cuts is a Pocket and a revolve that cuts a Groove, each numbered by itself");
}

// ---- T2: a sketch hangs under the feature made from it (STROM.md §1.3) --------------------------
// The timeline row of a feature carries `sketches`: the uids of the sketches it uses, in timeline
// order. The FIRST feature that uses a sketch, if the sketch is older, owns it; later users only
// refer to it. A sketch nobody uses, or one made after its user, stays on the first level.

void sketch_hangs_under_its_pad() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch","status":"ok"},
        {"uid":"F2","name":"Extrude1","type":"extrude","status":"ok","sketches":["F1"]}]})json");
    answers.bodies = array(R"json([{"uid":"F2.b0","name":"Body1"}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("Part1"), answers)),
                QStringLiteral("Part1 [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "      Sketch.1 [feature]\n"),
                "the sketch of a Pad hangs under it, before the body");
}

void hidden_sketch_under_its_feature_is_grey() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch","status":"ok","visible":false,"visible_set":false},
        {"uid":"F2","name":"Extrude1","type":"extrude","status":"ok","sketches":["F1"]}]})json");
    answers.bodies = array(R"json([{"uid":"F2.b0","name":"Body1"}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("Part1"), answers)),
                QStringLiteral("Part1 [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "      Sketch.1 [feature hidden]\n"),
                "a hidden sketch is grey under the feature that used it");
}

void second_user_only_refers_to_the_sketch() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch"},
        {"uid":"F2","name":"Extrude1","type":"extrude","sketches":["F1"]},
        {"uid":"F3","name":"Extrude2","type":"extrude","sketches":["F1"]}]})json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "      Sketch.1 [feature]\n"
                               "    Pad.2 [feature]\n"),
                "a sketch used by two features belongs to the first, the second only refers to it");
}

void sketch_stays_when_nobody_owns_it() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch"},
        {"uid":"F2","name":"Extrude1","type":"extrude","sketches":["F3"]},
        {"uid":"F3","name":"Sketch2","type":"sketch"},
        {"uid":"F4","name":"Box1","type":"box"}]})json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Sketch.1 [feature]\n"
                               "    Pad.1 [feature]\n"
                               "    Sketch.2 [feature]\n"
                               "    Box1 [feature]\n"),
                "a sketch no feature uses, or one made after the feature that refers to it, stays "
                "on the first level");
}

void rib_takes_its_two_sketches_in_timeline_order() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch"},
        {"uid":"F2","name":"Sketch2","type":"sketch"},
        {"uid":"F3","name":"Rib1","type":"rib","sketches":["F1","F2"]}]})json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Rib.1 [feature]\n"
                               "      Sketch.1 [feature]\n"
                               "      Sketch.2 [feature]\n"),
                "a feature that uses two sketches carries both, in timeline order");
}

void moved_sketch_keeps_its_state() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch","suppressed":true},
        {"uid":"F2","name":"Extrude1","type":"extrude","status":"warning","sketches":["F1"]}]})json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature warning]\n"
                               "      Sketch.1 [feature suppressed]\n"),
                "a sketch keeps its own state under its feature");
}

// ---- T3: more bodies and Boolean operations (Part Design help: Body, Boolean Operations) ----------
// The first body born is the PartBody. A feature whose operation is new_body starts the next one
// (Body.2 ...), which takes the features that follow it. A `combine` feature (Add / Remove /
// Intersect) lives in its target's body and carries the bodies it used as tools.

void second_body_stands_beside_the_part_body() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch"},
        {"uid":"F2","name":"Extrude1","type":"extrude","sketches":["F1"]},
        {"uid":"F3","name":"Sketch2","type":"sketch"},
        {"uid":"F4","name":"Extrude2","type":"extrude","sketches":["F3"]},
        {"uid":"F5","name":"Fillet1","type":"fillet"}]})json");
    answers.operations.insert(QStringLiteral("F2"), QStringLiteral("new_body"));
    answers.operations.insert(QStringLiteral("F4"), QStringLiteral("new_body"));
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "      Sketch.1 [feature]\n"
                               "  Body.2 [body]\n"
                               "    Pad.2 [feature]\n"
                               "      Sketch.2 [feature]\n"
                               "    Edge Fillet.1 [feature]\n"),
                "a second new_body starts Body.2 beside the PartBody and takes what follows");
}

void a_join_does_not_start_a_body() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Extrude1","type":"extrude"},
        {"uid":"F2","name":"Extrude2","type":"extrude"}]})json");
    answers.operations.insert(QStringLiteral("F1"), QStringLiteral("new_body"));
    answers.operations.insert(QStringLiteral("F2"), QStringLiteral("join"));
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "    Pad.2 [feature]\n"),
                "a join stays in the body it works on");
}

void combine_moves_the_tool_body_under_it() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Extrude1","type":"extrude"},
        {"uid":"F2","name":"Extrude2","type":"extrude"},
        {"uid":"F3","name":"Combine1","type":"combine"},
        {"uid":"F4","name":"Extrude3","type":"extrude"},
        {"uid":"F5","name":"Combine2","type":"combine"}]})json");
    answers.operations.insert(QStringLiteral("F1"), QStringLiteral("new_body"));
    answers.operations.insert(QStringLiteral("F2"), QStringLiteral("new_body"));
    answers.operations.insert(QStringLiteral("F4"), QStringLiteral("new_body"));
    answers.combines.insert(QStringLiteral("F3"), object(R"json({"target":"F1.b0",
        "tools":["F2.b0"],"operation":"join"})json"));
    answers.combines.insert(QStringLiteral("F5"), object(R"json({"target":"F1.b0",
        "tools":["F4.b0"],"operation":"cut"})json"));
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "    Add.1 [feature]\n"
                               "      Body.2 [body]\n"
                               "        Pad.2 [feature]\n"
                               "    Remove.1 [feature]\n"
                               "      Body.3 [body]\n"
                               "        Pad.3 [feature]\n"),
                "Add / Remove sit in the target's body and carry the tool bodies they consumed");
}

void renamed_body_keeps_its_name() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Extrude1","type":"extrude"},
        {"uid":"F2","name":"Extrude2","type":"extrude"}]})json");
    answers.operations.insert(QStringLiteral("F1"), QStringLiteral("new_body"));
    answers.operations.insert(QStringLiteral("F2"), QStringLiteral("new_body"));
    answers.bodies = array(R"json([{"uid":"F1.b0","name":"Body1"},{"uid":"F2.b0","name":"Bracket"}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "  Bracket [body]\n"
                               "    Pad.2 [feature]\n"),
                "a body the user named keeps the name");
}

// ---- T3: rolled back features and the current one (Define In Work Object) ---------------------------
// `timeline.marker` is the number of features before the marker; the ones after it come with status
// `rolled_back`. The last feature before the marker is the current one (the work object): new
// features are made below it. Without a roll back it is simply the last feature.

void rolled_back_features_and_the_current_one() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":2,"features":[
        {"uid":"F1","name":"Extrude1","type":"extrude","status":"ok"},
        {"uid":"F2","name":"Fillet1","type":"fillet","status":"ok"},
        {"uid":"F3","name":"Fillet2","type":"fillet","status":"rolled_back"},
        {"uid":"F4","name":"Fillet3","type":"fillet","status":"rolled_back","suppressed":true}]})json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "    Edge Fillet.1 [feature current]\n"
                               "    Edge Fillet.2 [feature rolled_back]\n"
                               "    Edge Fillet.3 [feature suppressed]\n"),
                "features after the marker are rolled back, the one before it is current; "
                "suppression beats rolling back");
}

void without_a_roll_back_the_last_feature_is_current() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":2,"features":[
        {"uid":"F1","name":"Extrude1","type":"extrude","status":"ok"},
        {"uid":"F2","name":"Fillet1","type":"fillet","status":"ok"}]})json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature]\n"
                               "    Edge Fillet.1 [feature current]\n"),
                "marker at the end: the last feature is current");
}

void current_sketch_is_marked_under_its_feature() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":1,"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch","status":"ok"},
        {"uid":"F2","name":"Extrude1","type":"extrude","status":"rolled_back","sketches":["F1"]}]})json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature rolled_back]\n"
                               "      Sketch.1 [feature current]\n"),
                "a current sketch keeps its mark when it hangs under a rolled back feature");
}

// ---- Product -------------------------------------------------------------------------------

NgTreeAnswers two_level_product() {
    NgTreeAnswers answers;
    answers.components = object(R"json({
        "active":"C2",
        "components":[
          {"uid":"C0","name":"Product1","link":null},
          {"uid":"C1","name":"Base","link":null},
          {"uid":"C2","name":"Cover","link":"Cover.mitpart"}],
        "occurrences":[
          {"uid":"","name":"","component":"C0","children":[
            {"uid":"O1","name":"Base:1","component":"C1","path":"O1","visible":true,"children":[
              {"uid":"O2","name":"Cover:1","component":"C2","path":"O1/O2","visible":true,"children":[]}
            ]}]}]})json");
    answers.bodies = array(R"json([
        {"uid":"F1.b0","name":"Body1","component":"C1"},
        {"uid":"F2.b0","name":"Body2","component":"C2"}])json");
    return answers;
}

void product_placements_and_definitions() {
    expect_text(dump_tree(build_product_tree(QStringLiteral("Product1"), two_level_product())),
                QStringLiteral("Product1 [root]\n"
                               "  Base (Base.1) [occurrence]\n"
                               "    Base [component]\n"
                               "      Body1 [body]\n"
                               "      Cover (Cover.1) [occurrence]\n"
                               "        Cover [component current]\n"
                               "          Body2 [body]\n"),
                "Product tree: `Name (Name.n)`, the definition under it, bodies and nested placements on it");
}

void product_rows_carry_component_and_link() {
    const NgTreeNode tree = build_product_tree(QStringLiteral("Product1"), two_level_product());
    const NgTreeNode &base = tree.children.at(0);
    const NgTreeNode &cover = base.children.at(0).children.at(1);   // Cover (Cover.1)
    expect_true(base.component == QLatin1String("C1") && base.component_name == QLatin1String("Base")
                    && base.uid == QLatin1String("O1") && base.link.isEmpty(),
                "a placement carries its uid, its component and no link when internal");
    expect_true(cover.link == QLatin1String("Cover.mitpart")
                    && cover.children.at(0).link == QLatin1String("Cover.mitpart"),
                "a linked component's file is on the placement and on its definition row");
}

void product_shows_a_linked_sub_product() {
    NgTreeAnswers answers;
    answers.components = object(R"json({"active":"C0","components":[
        {"uid":"C0","name":"S"},{"uid":"C1","name":"Sub","link":"Sub.mitproduct","link_abs":"/d/Sub.mitproduct"}],
        "occurrences":[{"component":"C0","children":[
          {"uid":"O1","name":"Sub:1","component":"C1","visible":true,"children":[]}]}]})json");
    answers.bodies = array(R"json([{"uid":"F1.b0","name":"Body1","component":"C1"}])json");
    NgLinkedAnswers sub;
    sub.components = object(R"json({"active":"C0","components":[
        {"uid":"C0","name":"Sub"},{"uid":"C1","name":"Pin","link":"Pin.mitpart","link_abs":"/d/Pin.mitpart"}],
        "occurrences":[{"component":"C0","children":[
          {"uid":"O7","name":"Pin:1","component":"C1","visible":true,"children":[]}]}]})json");
    sub.bodies = array(R"json([{"uid":"F9.b0","name":"BodyPin","component":"C1"}])json");
    answers.linked.insert(QStringLiteral("/d/Sub.mitproduct"), sub);
    const NgTreeNode tree = build_product_tree(QStringLiteral("S"), answers);
    expect_text(dump_tree(tree),
                QStringLiteral("S [root]\n"
                               "  Sub (Sub.1) [occurrence]\n"
                               "    Pin (Pin.1) [occurrence]\n"
                               "      Pin [component]\n"
                               "        BodyPin [body]\n"),
                "a linked sub-product hangs the placements of its file straight on its row");
    const NgTreeNode &pin = tree.children.at(0).children.at(0);
    expect_true(pin.uid.isEmpty() && pin.component.isEmpty() && pin.link == QLatin1String("/d/Pin.mitpart"),
                "rows from a linked file carry no ids of the product and the file's absolute path");
}

void product_shows_the_inside_of_a_linked_part() {
    NgTreeAnswers answers;
    answers.components = object(R"json({"active":"C0","components":[
        {"uid":"C0","name":"S"},{"uid":"C1","name":"Pin","link":"Pin.mitpart","link_abs":"/d/Pin.mitpart"}],
        "occurrences":[{"component":"C0","children":[
          {"uid":"O1","name":"Pin:1","component":"C1","visible":true,"children":[]}]}]})json");
    NgLinkedAnswers part;
    part.components = object(R"json({"active":"C0","components":[{"uid":"C0","name":"Pin"}],"occurrences":[]})json");
    part.timeline = object(R"json({"features":[{"uid":"F1","type":"box","name":"Base1","component":"C0"}]})json");
    part.bodies = array(R"json([{"uid":"F1.b0","name":"Pin_body","feature":"F1","component":"C0"}])json");
    answers.linked.insert(QStringLiteral("/d/Pin.mitpart"), part);
    const QString text = dump_tree(build_product_tree(QStringLiteral("S"), answers));
    expect_true(text.contains(QStringLiteral("xy plane [datum]")) && text.contains(QStringLiteral("Pin_body")),
                "a linked part shows its planes and its bodies under the component");
}

void part_lists_every_body_a_feature_makes() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":1,"features":[{"uid":"F1","type":"base","name":"Base2"}]})json");
    answers.bodies = array(R"json([{"name":"Valec_1","uid":"F1.b0"},{"name":"Valec_2","uid":"F1.b1"}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("Valec"), answers)),
                QStringLiteral("Valec [root]\n  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  Valec_1 [part_body current]\n    Solid.1 [feature current]\n"
                               "  Valec_2 [body]\n"
                               "    Solid.1 [feature]\n"),
                "a feature that makes two solids lists both as bodies, the first one the PartBody");
}

void part_hidden_body_is_greyed_and_can_be_shown() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":1,"features":[{"uid":"F1","type":"base","name":"Base2"}]})json");
    answers.bodies = array(R"json([{"name":"Valec_1","uid":"F1.b0","visible":false},{"name":"Valec_2","uid":"F1.b1"}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("Valec"), answers)),
                QStringLiteral("Valec [root]\n  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  Valec_1 [part_body hidden current]\n    Solid.1 [feature current]\n"
                               "  Valec_2 [body]\n"
                               "    Solid.1 [feature]\n"),
                "a hidden body of a part is marked hidden (greyed, its menu says Show)");
}

void part_shows_a_pasted_dead_solid() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":2,"features":[{"uid":"F1","type":"base","name":"Base1"},{"uid":"F2","type":"move","name":"Move1"}]})json");
    answers.bodies = array(R"json([{"name":"Body1","uid":"F1.b0"},{"name":"Body2","uid":"F2.b0"}])json");
    answers.operations.insert(QStringLiteral("F2"), QStringLiteral("link"));
    const NgTreeNode tree = build_part_tree(QStringLiteral("P"), answers);
    expect_text(dump_tree(tree),
                QStringLiteral("P [root]\n  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n    Solid.1 [feature]\n"
                               "  Body.2 [body]\n    Solid.2 [feature current]\n"),
                "a dead copy stands in a body of its own as a Solid");
    expect_true(tree.children.at(3).children.at(0).icon == QLatin1String("solid_dead")
                    && tree.children.at(4).children.at(0).icon == QLatin1String("solid_link"),
                "a ready solid wears the red flash, a copy pasted with a link the blue arrow");
}

void part_shows_a_pasted_dead_plane() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":2,"features":[{"uid":"F1","type":"construction_plane","name":"Plane1"},{"uid":"F2","type":"construction_plane","name":"Plane2"}]})json");
    answers.operations.insert(QStringLiteral("F2"), QStringLiteral("dead"));
    const NgTreeNode tree = build_part_tree(QStringLiteral("P"), answers);
    const NgTreeNode &live = tree.children.at(tree.children.size() - 2);
    const NgTreeNode &dead = tree.children.last();
    expect_true(live.icon == QLatin1String("plane") && dead.icon == QLatin1String("plane_dead"),
                "a plane pasted as a result wears the red flash, a parametric one does not");
}

void part_shows_a_body_inserted_but_still_empty() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":1,"features":[{"uid":"F1","type":"base","name":"Base1"}]})json");
    answers.bodies = array(R"json([{"name":"Body1","uid":"F1.b0"}])json");
    answers.empty_bodies = QStringList{QStringLiteral("empty:1")};
    answers.work_body = QStringLiteral("empty:1");   // what Insert > Body sets
    const QString text = dump_tree(build_part_tree(QStringLiteral("P"), answers));
    expect_true(text.endsWith(QStringLiteral("  Body.2 [body current]\n")),
                "Insert > Body puts an empty Body.2 at the end, the work object");
}

void part_work_object_can_be_chosen() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":4,"features":[
        {"uid":"F1","type":"sketch","name":"Sketch1"},{"uid":"F2","type":"extrude","name":"Extrude1","sketches":["F1"]},
        {"uid":"F3","type":"extrude","name":"Extrude2"},{"uid":"F4","type":"sketch","name":"Sketch2"}]})json");
    answers.bodies = array(R"json([{"name":"Body1","uid":"F2.b0"},{"name":"Body2","uid":"F3.b0"}])json");
    answers.operations.insert(QStringLiteral("F2"), QStringLiteral("new_body"));
    answers.operations.insert(QStringLiteral("F3"), QStringLiteral("new_body"));
    answers.work_body = QStringLiteral("F2.b0");
    const QString text = dump_tree(build_part_tree(QStringLiteral("P"), answers));
    expect_true(text.contains(QStringLiteral("PartBody [part_body current]\n")) && text.contains(QStringLiteral("    Sketch.2 [feature"))
                    && text.indexOf(QStringLiteral("Sketch.2")) < text.indexOf(QStringLiteral("Body.2")),
                "Define In Work Object underlines the chosen body and the waiting sketch lies in it");
}

void product_second_placement_and_hidden() {
    NgTreeAnswers answers;
    answers.components = object(R"json({"active":"C0","components":[
        {"uid":"C0","name":"P"},{"uid":"C1","name":"Pin"}],
        "occurrences":[{"component":"C0","children":[
          {"uid":"O1","name":"Pin:1","component":"C1","visible":true,"children":[]},
          {"uid":"O2","name":"Pin:2","component":"C1","visible":false,"children":[]}]}]})json");
    expect_text(dump_tree(build_product_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  Pin (Pin.1) [occurrence]\n"
                               "    Pin [component]\n"
                               "  Pin (Pin.2) [occurrence hidden]\n"
                               "    Pin [component]\n"),
                "two placements of one component are numbered; a hidden one is marked");
}

void product_root_bodies_join_the_placements() {
    NgTreeAnswers answers;
    answers.components = object(R"json({"active":"C0","components":[{"uid":"C0","name":"P"}],
        "occurrences":[]})json");
    answers.bodies = array(R"json([{"uid":"F1.b0","name":"Plate"}])json");   // no "component": root's
    expect_text(dump_tree(build_product_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n  Plate [body]\n"),
                "the root's own bodies hang on the product");
}

// ---- T4: the Constraints folder of a product (STROM.md section 2.3) ---------------------------------
// The kernel's `joints` query lists constraint sets with their rows. Classic CAD shows one line per
// constraint, `Kind.n (Name.1,Name.2)`, numbered by one counter through the whole folder, in a folder
// `Constraints` at the end of the product.

void constraint_names_follow_the_row_type() {
    expect_text(classic_constraint_kind(QStringLiteral("align")), QStringLiteral("Coincidence"), "align");
    expect_text(classic_constraint_kind(QStringLiteral("angle")), QStringLiteral("Angle"), "angle");
    expect_text(classic_constraint_kind(QStringLiteral("tangent")), QStringLiteral("Contact"), "tangent");
    expect_text(classic_constraint_kind(QStringLiteral("insert")), QStringLiteral("Constraint"),
                "a row classic CAD has no single name for");
}

void constraints_folder_ends_the_product() {
    NgTreeAnswers answers = two_level_product();
    answers.joints = object(R"json({"constraints":[
        {"uid":"F7","name":"Set1","type":"constraint_set","state":"satisfied","solved":true,"rows":[
          {"row":1,"type":"align","a":{"occurrence":"Base:1"},"b":{"occurrence":"Cover:1"},"holds":true},
          {"row":2,"type":"angle","a":{"occurrence":"Base:1"},"b":{"occurrence":"Cover:1"},"holds":false}]},
        {"uid":"F8","name":"Set2","type":"constraint_set","state":"failed","error":"no solution","rows":[
          {"row":1,"type":"insert","a":{"occurrence":"Cover:1"},"b":{"occurrence":"Base:1"},"holds":true}]}
    ]})json");
    expect_text(dump_tree(build_product_tree(QStringLiteral("Product1"), answers)),
                QStringLiteral("Product1 [root]\n"
                               "  Base (Base.1) [occurrence]\n"
                               "    Base [component]\n"
                               "      Body1 [body]\n"
                               "      Cover (Cover.1) [occurrence]\n"
                               "        Cover [component current]\n"
                               "          Body2 [body]\n"
                               "  Constraints [constraints_folder]\n"
                               "    Coincidence.1 (Base.1,Cover.1) [constraint]\n"
                               "    Angle.2 (Base.1,Cover.1) [constraint warning]\n"
                               "    Constraint.3 (Cover.1,Base.1) [constraint error]\n"),
                "the folder lists every row, one counter; a row that does not hold warns, a failed set errs");
}

void no_constraints_no_folder() {
    NgTreeAnswers answers = two_level_product();
    answers.joints = object(R"json({"constraints":[]})json");
    expect_true(!dump_tree(build_product_tree(QStringLiteral("P"), answers)).contains(QLatin1String("Constraints")),
                "a product without constraint sets has no folder");
}

// ---- T5: the key of a row's icon (STROM.md section 6) -------------------------------------------
// The model only names the icon (`NgTreeNode::icon`); NgIcons draws it. One line per row:
// `label: key`.

void part_rows_have_icon_keys() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":6,"features":[
        {"uid":"F1","name":"Axis System.1","type":"coordinate_system"},
        {"uid":"F2","name":"Sketch1","type":"sketch"},
        {"uid":"F3","name":"Extrude1","type":"extrude","sketches":["F2"]},
        {"uid":"F4","name":"Extrude2","type":"extrude"},
        {"uid":"F5","name":"Hole1","type":"hole"},
        {"uid":"F6","name":"Fillet1","type":"fillet"},
        {"uid":"F7","name":"Cylinder1","type":"cylinder"}]})json");
    answers.operations.insert(QStringLiteral("F3"), QStringLiteral("new_body"));
    answers.operations.insert(QStringLiteral("F4"), QStringLiteral("cut"));
    expect_text(dump_icons(build_part_tree(QStringLiteral("Part1"), answers)),
                QStringLiteral("Part1: part\n"
                               "  xy plane: plane_xy\n"
                               "  yz plane: plane_yz\n"
                               "  zx plane: plane_zx\n"
                               "  Axis Systems: axis_folder\n"
                               "    Axis System.1: axis_system\n"
                               "  PartBody: body\n"
                               "    Pad.1: pad\n"
                               "      Sketch.1: sketch\n"
                               "    Pocket.1: pocket\n"
                               "    Hole.1: hole\n"
                               "    Edge Fillet.1: fillet\n"
                               "    Cylinder1: feature\n"),
                "a part's rows: the datums are planes, a cutting extrude is a pocket, an unknown type is a feature");
}

void boolean_rows_and_bodies_have_icon_keys() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Extrude1","type":"extrude"},
        {"uid":"F2","name":"Extrude2","type":"extrude"},
        {"uid":"F3","name":"Combine1","type":"combine"}]})json");
    answers.operations.insert(QStringLiteral("F1"), QStringLiteral("new_body"));
    answers.operations.insert(QStringLiteral("F2"), QStringLiteral("new_body"));
    answers.combines.insert(QStringLiteral("F3"), object(R"json({"target":"F1.b0",
        "tools":["F2.b0"],"operation":"cut"})json"));
    expect_text(dump_icons(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P: part\n"
                               "  xy plane: plane_xy\n  yz plane: plane_yz\n  zx plane: plane_zx\n"
                               "  PartBody: body\n"
                               "    Pad.1: pad\n"
                               "    Remove.1: remove\n"
                               "      Body.2: body\n"
                               "        Pad.2: pad\n"),
                "Remove carries the remove icon, a second body the body icon");
}

void product_rows_have_icon_keys() {
    NgTreeAnswers answers = two_level_product();
    answers.joints = object(R"json({"constraints":[
        {"uid":"F7","name":"Set1","rows":[
          {"row":1,"type":"align","a":{"occurrence":"Base:1"},"b":{"occurrence":"Cover:1"},"holds":true}]}]})json");
    expect_text(dump_icons(build_product_tree(QStringLiteral("Product1"), answers)),
                QStringLiteral("Product1: product\n"
                               "  Base (Base.1): product\n"
                               "    Base: product\n"
                               "      Body1: body\n"
                               "      Cover (Cover.1): part\n"
                               "        Cover: part\n"
                               "          Body2: body\n"
                               "  Constraints: constraints\n"
                               "    Coincidence.1 (Base.1,Cover.1): constraint_coincidence\n"),
                "a product and a component that holds other placements are products, the rest parts");
}

// ---- T6: how deep an expansion opens (STROM.md section 3) --------------------------------------------

void expansion_depth_rule() {
    expect_true(open_at_depth(0, 0), "Collapse All: the root stays open");
    expect_true(!open_at_depth(1, 0), "Collapse All: the first level is closed");
    expect_true(open_at_depth(1, 1) && !open_at_depth(2, 1),
                "First Level opens the first level's rows, so the second level shows");
    expect_true(open_at_depth(2, 2) && !open_at_depth(3, 2), "Second Level opens one level deeper");
    expect_true(open_at_depth(7, 1000), "All opens everything");
}

void renamed_part_body_keeps_its_name() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[{"uid":"F1","name":"Extrude1","type":"extrude"}]})json");
    answers.operations.insert(QStringLiteral("F1"), QStringLiteral("new_body"));
    answers.bodies = array(R"json([{"uid":"F1.b0","name":"Kvadr"}])json");
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  Kvadr [part_body current]\n"
                               "    Pad.1 [feature]\n"),
                "the first body shows the name it was given instead of PartBody");
}

// ---- T8: what a sketch holds (STROM.md, the expanded Sketch.1 of classic CAD) ------------------------------
// The `sketch` query lists entities (curves c#, points p#), constraints and dimensions (one id sequence
// k#). Classic CAD files them under the sketch in three folders: AbsoluteAxis (always), Geometry (curves and
// free points, numbered per kind) and Constraints (one counter through the whole folder, creation order).

NgTreeAnswers answers_with_a_rectangle_sketch() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"marker":2,"features":[
        {"uid":"F1","name":"Sketch1","type":"sketch"},
        {"uid":"F2","name":"Extrude1","type":"extrude","sketches":["F1"]}]})json");
    answers.sketches.insert(QStringLiteral("F1"), object(R"json({"uid":"F1","entities":[
        {"id":"c1","type":"line","start":"p5","end":"p6"},
        {"id":"c2","type":"line","start":"p6","end":"p7"},
        {"id":"c3","type":"circle","center":"p9"},
        {"id":"p5","type":"point"},{"id":"p6","type":"point"},{"id":"p7","type":"point"},
        {"id":"p9","type":"point"},{"id":"p10","type":"point"}],
        "constraints":[{"id":"k1","type":"horizontal","line":"c1"},{"id":"k2","type":"vertical","line":"c2"},
                       {"id":"k4","type":"midpoint"}],
        "dimensions":[{"id":"k3","type":"length","line":"c1"},{"id":"k5","type":"radius"}]})json"));
    return answers;
}

void sketch_holds_axes_geometry_and_constraints() {
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers_with_a_rectangle_sketch())),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n  yz plane [datum]\n  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "    Pad.1 [feature current]\n"
                               "      Sketch.1 [feature closed]\n"
                               "        AbsoluteAxis [sketch_folder]\n"
                               "          Origin [sketch_item]\n"
                               "          HDirection [sketch_item]\n"
                               "          VDirection [sketch_item]\n"
                               "        Geometry [sketch_folder]\n"
                               "          Line.1 [sketch_item]\n"
                               "          Line.2 [sketch_item]\n"
                               "          Circle.1 [sketch_item]\n"
                               "          Point.1 [sketch_item]\n"
                               "        Constraints [sketch_folder]\n"
                               "          Horizontality.1 [sketch_item]\n"
                               "          Verticality.2 [sketch_item]\n"
                               "          Length.3 [sketch_item]\n"
                               "          Middle Point.4 [sketch_item]\n"
                               "          Radius.5 [sketch_item]\n"),
                "Sketch.1 holds AbsoluteAxis, Geometry (curves and free points, numbered per kind) and "
                "Constraints (one counter, in the kernel's id order)");
}

void sketch_names_of_constraints() {
    expect_text(classic_sketch_constraint_kind(QStringLiteral("parallel")), QStringLiteral("Parallelism"), "parallel");
    expect_text(classic_sketch_constraint_kind(QStringLiteral("perpendicular")), QStringLiteral("Perpendicularity"),
                "perpendicular");
    expect_text(classic_sketch_constraint_kind(QStringLiteral("tangent")), QStringLiteral("Tangency"), "tangent");
    expect_text(classic_sketch_constraint_kind(QStringLiteral("some_new_kind")), QStringLiteral("Some New Kind"),
                "an unknown kind is written out in words");
}

void sketch_icons_of_constraints() {
    expect_text(sketch_constraint_icon(QStringLiteral("horizontal_points")), QStringLiteral("sk_horizontal"), "horizontal points");
    expect_text(sketch_constraint_icon(QStringLiteral("coincident")), QStringLiteral("sk_coincident"), "coincident");
    expect_text(sketch_constraint_icon(QStringLiteral("radius")), QStringLiteral("dimension"), "a radius is a dimension");
    expect_text(sketch_constraint_icon(QStringLiteral("some_new_kind")), QStringLiteral("constraint"), "an unknown kind keeps the plain icon");
}

} // namespace

void drawings_have_a_folder_at_the_end() {
    NgTreeAnswers answers;
    answers.drawings = QJsonArray{QJsonObject{{"id", "D1"}, {"name", "Drawing 1"}}};
    expect_text(dump_tree(build_part_tree(QStringLiteral("P"), answers)),
                QStringLiteral("P [root]\n"
                               "  xy plane [datum]\n"
                               "  yz plane [datum]\n"
                               "  zx plane [datum]\n"
                               "  PartBody [part_body current]\n"
                               "  Drawings [drawing_folder]\n"
                               "    Drawing 1 [drawing]\n"),
                "the drawings are listed in a folder after the part");
}

// An imported body a Boolean used up is gone from the kernel's bodies: its row stays, under the operation.
void a_used_up_imported_body_stays_under_the_operation() {
    NgTreeAnswers answers;
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Base1","type":"base","status":"ok"},
        {"uid":"F2","name":"Combine1","type":"combine","status":"ok"}]})json");
    // two solids came in; the second was added to the first
    answers.bodies = array(R"json([{"uid":"F1.b0","name":"Body1","visible":true}])json");
    answers.combines.insert(QStringLiteral("F2"), object(R"json({"target":"F1.b0","tools":["F1.b1"],"operation":"join"})json"));
    const NgTreeNode tree = build_part_tree(QStringLiteral("P"), answers);
    const NgTreeNode &first = tree.children.last();
    expect_true(first.kind == NgNodeKind::PartBody, "used up: only the target stays at the top, the tool is not a row of its own there");
    const NgTreeNode &operation = first.children.last();
    expect_true(operation.uid == QLatin1String("F2") && operation.children.size() == 1
                    && operation.children.first().uid == QLatin1String("F1.b1") && operation.children.first().label == QLatin1String("Body.2"),
                "used up: the tool body stands under the operation");

    // A body of a later import used up whole.
    answers.timeline = object(R"json({"features":[
        {"uid":"F1","name":"Base1","type":"base","status":"ok"},
        {"uid":"F2","name":"Base2","type":"base","status":"ok"},
        {"uid":"F3","name":"Combine1","type":"combine","status":"ok"}]})json");
    answers.combines.clear();
    answers.combines.insert(QStringLiteral("F3"), object(R"json({"target":"F1.b0","tools":["F2.b0"],"operation":"cut"})json"));
    const NgTreeNode second = build_part_tree(QStringLiteral("P"), answers);
    const NgTreeNode &cut = second.children.last().children.last();
    expect_true(second.children.last().kind == NgNodeKind::PartBody && cut.uid == QLatin1String("F3") && cut.children.size() == 1
                    && cut.children.first().uid == QLatin1String("F2.b0"),
                "used up: a whole imported body stands under the operation");
}

int main() {
    drawings_have_a_folder_at_the_end();
    part_with_one_box();
    empty_part_has_only_the_datums();
    a_mesh_stands_in_its_own_folder();
    datum_carries_the_kernel_plane();
    empty_part_body_can_be_the_work_object();
    axis_folder_only_with_a_coordinate_system();
    feature_states();
    bodies_hidden_and_orphans();
    bodies_answer_in_both_shapes();
    classic_names_table();
    features_get_classic_names_by_kind();
    operation_makes_a_pocket_or_a_groove();
    sketch_hangs_under_its_pad();
    hidden_sketch_under_its_feature_is_grey();
    second_user_only_refers_to_the_sketch();
    sketch_stays_when_nobody_owns_it();
    rib_takes_its_two_sketches_in_timeline_order();
    moved_sketch_keeps_its_state();
    second_body_stands_beside_the_part_body();
    a_join_does_not_start_a_body();
    combine_moves_the_tool_body_under_it();
    renamed_body_keeps_its_name();
    rolled_back_features_and_the_current_one();
    without_a_roll_back_the_last_feature_is_current();
    current_sketch_is_marked_under_its_feature();
    product_placements_and_definitions();
    product_rows_carry_component_and_link();
    product_second_placement_and_hidden();
    part_work_object_can_be_chosen();
    part_shows_a_body_inserted_but_still_empty();
    part_lists_every_body_a_feature_makes();
    part_hidden_body_is_greyed_and_can_be_shown();
    part_shows_a_pasted_dead_solid();
    part_shows_a_pasted_dead_plane();
    product_shows_a_linked_sub_product();
    product_shows_the_inside_of_a_linked_part();
    product_root_bodies_join_the_placements();
    constraint_names_follow_the_row_type();
    constraints_folder_ends_the_product();
    no_constraints_no_folder();
    expansion_depth_rule();
    sketch_holds_axes_geometry_and_constraints();
    sketch_names_of_constraints();
    sketch_icons_of_constraints();
    renamed_part_body_keeps_its_name();
    part_rows_have_icon_keys();
    boolean_rows_and_bodies_have_icon_keys();
    product_rows_have_icon_keys();
    a_used_up_imported_body_stays_under_the_operation();
    if (failures == 0) {
        std::printf("tree.model: all rules hold\n");
    }
    return failures == 0 ? 0 : 1;
}
