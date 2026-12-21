// SPDX-License-Identifier: MIT
//
// Copy and paste of a body on real kernel parts, without a window (app/NgBodyCopy.hpp). ctest `body.copy`.

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"
#include "NgPad.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

QJsonObject command(cadcat::NgDocument &document, const QJsonObject &json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(
        document.command(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString()))).object();
}

QJsonObject query(const cadcat::NgDocument &document, const char *json) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(json))).object();
}

QJsonArray bodies(const cadcat::NgDocument &document) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(R"({"query":"bodies"})"))).array();
}

double volume_of(const cadcat::NgDocument &document, const QString &uid) {
    for (const QJsonValue &row : query(document, R"({"query":"properties"})").value("bodies").toArray()) {
        if (row.toObject().value("uid").toString() == uid) {
            return row.toObject().value("volume").toDouble(-1);
        }
    }
    return -1;
}

// A sketch with a rectangle (width x height) on the xy plane; returns its uid.
QString rectangle(cadcat::NgDocument &document, double width, double height) {
    const QString sketch = command(document, {{"cmd", "sketch.create"}, {"plane", "xy"}}).value("uid").toString();
    command(document, {{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"},
                       {"a", QJsonArray{0, 0}}, {"b", QJsonArray{width, height}}});
    return sketch;
}

QString pad(cadcat::NgDocument &document, const QString &sketch, double length, const QString &operation, const QString &target) {
    const QJsonObject answer = query(document, QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toUtf8().constData());
    const QString key = answer.value("regions").toArray().at(0).toObject().value("key").toString();
    QJsonObject def{{"type", "extrude"},
                    {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", key}}}},
                    {"extent", QJsonObject{{"type", "distance"}, {"distance", length}}},
                    {"flip", false},
                    {"operation", operation}};
    if (!target.isEmpty()) {
        def.insert("participants", QJsonArray{target});
    }
    const QJsonObject made = command(document, {{"cmd", "add_feature"}, {"def", def}});
    check(made.value("error").toString().isEmpty(), "the pad is made");
    return made.value("uid").toString();
}

} // namespace

int main(int argc, char **argv) {
    if (argc >= 3) {   // a probe on a real file: cadcat-bodycopy-tests file.mitpart F1,F2 F2.b0
        auto file = cadcat::NgDocument::open(argv[1]);
        if (argc >= 5) {
            const QJsonObject sk = query(*file, QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(argv[4]).toUtf8().constData());
            std::printf("keys: %s\n", cadcat::pad_region_keys(sk.value("regions").toArray()).join(" ; ").toUtf8().constData());
        }
        const cadcat::NgBodySnapshot snap = cadcat::snapshot_body(*file, QString::fromLocal8Bit(argv[3]),
                                                                  QString::fromLocal8Bit(argv[2]).split(','));
        const double before = volume_of(*file, QString::fromLocal8Bit(argv[3]));
        const cadcat::NgPasteResult made = cadcat::paste_with_history(*file, snap);
        std::printf("error=[%s] source=%f copy=%f\n", made.error.toUtf8().constData(), before, volume_of(*file, made.body_uid));
        return 0;
    }
    auto document = cadcat::NgDocument::new_part();
    const QString s1 = rectangle(*document, 40, 20);
    const QString base = pad(*document, s1, 10, "new_body", QString());
    const QString s2 = rectangle(*document, 10, 10);
    const QString boss = pad(*document, s2, 30, "join", base + ".b0");
    const QString body = base + ".b0";
    check(bodies(*document).size() == 1, "one body to start with");
    const double volume = volume_of(*document, body);

    // As Result: one new body, the same volume, nothing that looks back at the source.
    const cadcat::NgPasteResult dead = cadcat::paste_as_result(*document, body);
    check(dead.error.isEmpty(), "dead copy works");
    check(bodies(*document).size() == 2, "dead copy adds a body");
    check(std::abs(volume_of(*document, dead.body_uid) - volume) < 1e-6, "dead copy has the volume of the source");

    // With Link follows its source, As Result does not: the source's Pad gets longer, the linked copy grows, the dead one stays.
    {
        auto twin = cadcat::NgDocument::new_part();
        const QString twin_sketch = rectangle(*twin, 40, 20);
        const QString twin_pad = pad(*twin, twin_sketch, 10, "new_body", QString());
        const double was = volume_of(*twin, twin_pad + ".b0");
        const cadcat::NgPasteResult dead_one = cadcat::paste_as_result(*twin, twin_pad + ".b0");
        const cadcat::NgPasteResult linked_one = cadcat::paste_body_linked(*twin, twin_pad + ".b0");
        check(dead_one.error.isEmpty() && linked_one.error.isEmpty(), "a dead and a linked copy are made");
        check(std::abs(volume_of(*twin, dead_one.body_uid) - was) < 1e-3 && std::abs(volume_of(*twin, linked_one.body_uid) - was) < 1e-3,
              "both start as the source is");
        QJsonObject def = query(*twin, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(twin_pad).toUtf8().constData())
                              .value("def").toObject();
        def.insert("extent", QJsonObject{{"type", "distance"}, {"distance", 30.0}});
        command(*twin, {{"cmd", "edit_feature"}, {"uid", twin_pad}, {"def", def}});
        check(std::abs(volume_of(*twin, twin_pad + ".b0") - 3 * was) < 1e-3, "the source grew");
        check(std::abs(volume_of(*twin, linked_one.body_uid) - 3 * was) < 1e-3, "the linked copy grew with it");
        check(std::abs(volume_of(*twin, dead_one.body_uid) - was) < 1e-3, "the dead copy did not");

        // A copy placed by the assembly's placement lies elsewhere, with the same shape.
        const auto centre_x = [&](const QString &uid) {
            for (const QJsonValue &row : query(*twin, R"({"query":"properties"})").value("bodies").toArray()) {
                if (row.toObject().value("uid").toString() == uid) {
                    return row.toObject().value("center_of_mass").toArray().at(0).toDouble();
                }
            }
            return -1e9;
        };
        const double before_x = centre_x(dead_one.body_uid);
        const cadcat::NgPasteResult placed = cadcat::place_bodies(*twin, {dead_one.body_uid}, {1, 0, 0, 100, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
        check(placed.error.isEmpty(), "a pasted body is placed");
        check(std::abs(centre_x(dead_one.body_uid) - before_x - 100) < 1e-6, "and lies 100 further along x");
        check(std::abs(volume_of(*twin, dead_one.body_uid) - 3 * was / 3) < 1e-3 || std::abs(volume_of(*twin, dead_one.body_uid) - was) < 1e-3,
              "with the same volume");

        // The same for a plane: the linked one moves with its source, the dead one stays.
        const QString source_plane = command(*twin, {{"cmd", "add_feature"},
                                                     {"def", QJsonObject{{"type", "construction_plane"},
                                                                         {"definition", QJsonObject{{"type", "offset"}, {"plane", "xy"}, {"distance", 10}}}}}})
                                         .value("uid").toString();
        const cadcat::NgPasteResult dead_plane = cadcat::paste_datum_as_result(*twin, *twin, source_plane);
        const cadcat::NgPasteResult linked_plane = cadcat::paste_datum_linked(*twin, source_plane);
        check(dead_plane.error.isEmpty() && linked_plane.error.isEmpty(), "a dead and a linked plane are made");
        QJsonObject plane_def = query(*twin, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(source_plane).toUtf8().constData())
                                    .value("def").toObject();
        QJsonObject offset = plane_def.value("definition").toObject();
        offset.insert("distance", 25.0);
        plane_def.insert("definition", offset);
        command(*twin, {{"cmd", "edit_feature"}, {"uid", source_plane}, {"def", plane_def}});
        const auto height = [&](const QString &uid) {
            return query(*twin, QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid).toUtf8().constData())
                .value("origin").toArray().at(2).toDouble();
        };
        check(std::abs(height(linked_plane.features.first()) - 25) < 1e-9, "the linked plane moved with its source");
        check(std::abs(height(dead_plane.features.first()) - 10) < 1e-9, "the dead plane did not");
        // Placed by the product: the same plane, moved 7 along z.
        const std::array<double, 16> lift = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 7, 0, 0, 0, 1};
        const cadcat::NgPasteResult placed_plane = cadcat::paste_datum_as_result(*twin, *twin, linked_plane.features.first(), &lift);
        check(placed_plane.error.isEmpty() && std::abs(height(placed_plane.features.first()) - 32) < 1e-9,
              "a plane copied out of a product lies where the product places it");
        const cadcat::NgPasteResult placed_sketch = cadcat::paste_sketch_as_result(*twin, *twin, twin_sketch, true, &lift);
        check(placed_sketch.error.isEmpty() && placed_sketch.planes.size() == 1 && std::abs(height(placed_sketch.planes.first()) - 7) < 1e-9,
              "a sketch comes on a plane moved by the placement");
        for (const char *what : {"construction_point", "construction_axis"}) {
            const QJsonObject definition = QString(what) == "construction_point"
                ? QJsonObject{{"type", "fixed"}, {"point", QJsonArray{1, 2, 3}}}
                : QJsonObject{{"type", "fixed"}, {"origin", QJsonArray{0, 0, 0}}, {"direction", QJsonArray{0, 0, 1}}};
            const QString element = command(*twin, {{"cmd", "add_feature"}, {"def", QJsonObject{{"type", what}, {"definition", definition}}}})
                                        .value("uid").toString();
            check(cadcat::paste_datum_linked(*twin, element).error.isEmpty(), "a point and an axis can be linked too");
        }
    }

    // An external link: a copy in another part is brought up to date by hand (Synchronize) when its source changed.
    {
        auto from = cadcat::NgDocument::new_part();
        const QString from_sketch = rectangle(*from, 40, 20);
        const QString from_pad = pad(*from, from_sketch, 10, "new_body", QString());
        const QString ref = from_pad + ".b0";
        auto into = cadcat::NgDocument::new_part();
        const cadcat::NgPasteResult first = cadcat::paste_as_result_from(*into, *from, ref);
        check(first.error.isEmpty(), "the solid comes into the other part");
        const QString stamp = cadcat::reference_stamp(*from, ref, true);
        check(!stamp.isEmpty() && stamp == cadcat::reference_stamp(*from, ref, true), "a reference has a steady stamp");
        QJsonObject def = query(*from, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(from_pad).toUtf8().constData()).value("def").toObject();
        def.insert("extent", QJsonObject{{"type", "distance"}, {"distance", 25.0}});
        command(*from, {{"cmd", "edit_feature"}, {"uid", from_pad}, {"def", def}});
        check(cadcat::reference_stamp(*from, ref, true) != stamp, "the stamp changes when the source does: the copy is out of date");
        const cadcat::NgPasteResult synced = cadcat::update_linked_body(*into, *from, cadcat::feature_number(first.features.first()) ? first.features.first() : QString(), ref);
        check(synced.error.isEmpty() && bodies(*into).size() == 1, "Synchronize brings the solid again and the old one goes");
        check(std::abs(volume_of(*into, synced.body_uid) - 40 * 20 * 25) < 1e-3, "and the solid is the source as it is now");

        const QString from_plane = command(*from, {{"cmd", "add_feature"},
                                                   {"def", QJsonObject{{"type", "construction_plane"},
                                                                       {"definition", QJsonObject{{"type", "offset"}, {"plane", "xy"}, {"distance", 10}}}}}})
                                       .value("uid").toString();
        const cadcat::NgPasteResult copy_plane = cadcat::paste_datum_as_result(*into, *from, from_plane);
        const QString plane_stamp = cadcat::reference_stamp(*from, from_plane, false);
        QJsonObject plane_def = query(*from, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(from_plane).toUtf8().constData()).value("def").toObject();
        QJsonObject offset = plane_def.value("definition").toObject();
        offset.insert("distance", 33.0);
        plane_def.insert("definition", offset);
        command(*from, {{"cmd", "edit_feature"}, {"uid", from_plane}, {"def", plane_def}});
        check(cadcat::reference_stamp(*from, from_plane, false) != plane_stamp, "a moved plane makes its copy out of date");
        check(cadcat::update_linked_datum(*into, *from, copy_plane.features.first(), from_plane).error.isEmpty(), "a plane is synchronized");
        const double z = query(*into, QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(copy_plane.features.first()).toUtf8().constData())
                             .value("origin").toArray().at(2).toDouble();
        check(std::abs(z - 33) < 1e-9, "and lies where its source lies now");
    }

    // A sketch is an element too: As Result brings its geometry without constraints and dimensions, a link keeps it in step.
    {
        auto from = cadcat::NgDocument::new_part();
        const QString plane = command(*from, {{"cmd", "add_feature"},
                                              {"def", QJsonObject{{"type", "construction_plane"},
                                                                  {"definition", QJsonObject{{"type", "offset"}, {"plane", "xy"}, {"distance", 12}}}}}})
                                  .value("uid").toString();
        const QString sketch = command(*from, {{"cmd", "sketch.create"}, {"plane", plane}}).value("uid").toString();
        command(*from, {{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{0, 0}}, {"b", QJsonArray{30, 20}}});
        command(*from, {{"cmd", "sketch.add_dimension"}, {"sketch", sketch}, {"dimension", QJsonObject{{"type", "length"}, {"line", "c1"}}}, {"value", 30}});
        auto into = cadcat::NgDocument::new_part();
        const cadcat::NgPasteResult dead = cadcat::paste_sketch_as_result(*into, *from, sketch, false);
        check(dead.error.isEmpty() && dead.features.size() == 2 && dead.planes.size() == 1, "a sketch comes with its plane into another part");
        const QJsonObject copy = query(*into, QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(dead.features.last()).toUtf8().constData());
        check(copy.value("constraints").toArray().isEmpty() && copy.value("dimensions").toArray().isEmpty(), "and has no constraints and no dimensions");
        check(copy.value("regions").toArray().size() == 1, "its profile is a region you can raise");
        const double z = query(*into, QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(dead.planes.first()).toUtf8().constData())
                             .value("origin").toArray().at(2).toDouble();
        check(std::abs(z - 12) < 1e-9, "the plane lies where the source plane lies");
        const QString stamp = cadcat::reference_stamp(*from, sketch, QStringLiteral("sketch"));
        command(*from, {{"cmd", "sketch.circle"}, {"sketch", sketch}, {"mode", "center"}, {"center", QJsonArray{15, 10}}, {"radius", 4}});
        check(cadcat::reference_stamp(*from, sketch, QStringLiteral("sketch")) != stamp, "a drawn circle makes the copy out of date");
        const cadcat::NgPasteResult synced = cadcat::update_linked_sketch(*into, *from, dead.features.last(), sketch);
        check(synced.error.isEmpty(), "the sketch is synchronized");
        const QJsonObject after = query(*into, QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(dead.features.last()).toUtf8().constData());
        check(after.value("regions").toArray().size() == 2, "and has the circle now, on the plane it stood on");
        // In the same part the plane stays the original one.
        const cadcat::NgPasteResult here = cadcat::paste_sketch_as_result(*from, *from, sketch, true);
        check(here.error.isEmpty() && here.features.size() == 1 && here.planes.isEmpty(), "in the same part the plane is shared");
    }

    // A part edited in the context of its product sees the product's other bodies, placed from its own frame.
    {
        // The product is built here: a block at the origin and a cylinder-like second part at (50, 50, -30).
        const QString dir = QDir::tempPath();
        const QString block_file = dir + QStringLiteral("/cadcat_ctx_block.mitpart");
        const QString other_file = dir + QStringLiteral("/cadcat_ctx_other.mitpart");
        for (const QString &file : {block_file, other_file}) {
            auto part = cadcat::NgDocument::new_part();
            pad(*part, rectangle(*part, 20, 20), 10, QStringLiteral("new_body"), QString());
            part->save_as(file.toStdString());
        }
        auto product = cadcat::NgDocument::new_product();
        const QJsonObject first = command(*product, {{"cmd", "insert_component"}, {"path", block_file}, {"link", false}, {"name", "Block"}});
        const QJsonObject second = command(*product, {{"cmd", "insert_component"}, {"path", other_file}, {"link", false}, {"name", "Other"},
                                                      {"transform", QJsonObject{{"translation", QJsonArray{50, 50, -30}}}}});
        check(first.value("error").isNull() && second.value("error").isNull(), "the product's two components are inserted");
        const QString block_uid = first.value("component").toString();
        const QString other_uid = second.value("component").toString();
        const std::vector<cadcat::NgBody> around = product->bodies_around(cadcat::NgPartRef{other_uid.toStdString(), "", {}});
        check(around.size() == 1, "the product's other body stands around the part");
        bool found = false;
        for (const cadcat::NgBody &body : around) {
            // The product puts the second part at (50, 50, -30) and the block at the origin: seen from the second part the block is the other way.
            found = std::abs(body.transform[3] + 50) < 1e-9 && std::abs(body.transform[7] + 50) < 1e-9 && std::abs(body.transform[11] - 30) < 1e-9;
        }
        check(found, "and a body stands where the part's own frame sees it");
        const std::array<double, 16> between = product->placement_between(cadcat::NgPartRef{other_uid.toStdString(), "", {}},
                                                                           cadcat::NgPartRef{block_uid.toStdString(), "", {}});
        check(std::abs(between[3] + 50) < 1e-9 && std::abs(between[7] + 50) < 1e-9 && std::abs(between[11] - 30) < 1e-9,
              "a copy of the block that goes into the other part is moved by the assembly's placement");
    }

    // With history: the features come again (sketch, pad, sketch, pad) under new ids, the copy is its own body.
    const int before = query(*document, R"({"query":"timeline"})").value("features").toArray().size();
    const cadcat::NgBodySnapshot snapshot = cadcat::snapshot_body(*document, body, {boss, s2, base, s1});
    check(snapshot.features.first().first == s1, "the snapshot is in timeline order");
    const cadcat::NgPasteResult copy = cadcat::paste_with_history(*document, snapshot);
    check(copy.error.isEmpty(), "history copy works");
    check(copy.features.size() == 4, "history copy makes four features");
    check(query(*document, R"({"query":"timeline"})").value("features").toArray().size() == before + 4, "four more features");
    check(bodies(*document).size() == 3, "history copy adds one body, not two");
    check(std::abs(volume_of(*document, copy.body_uid) - volume) < 1e-6, "history copy has the volume of the source");

    // The copy edits without touching the source: the source's pad stays as it was.
    QJsonObject def = query(*document, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(copy.features.at(1)).toUtf8().constData())
                          .value("def").toObject();
    def.insert("extent", QJsonObject{{"type", "distance"}, {"distance", 25.0}});
    command(*document, {{"cmd", "edit_feature"}, {"uid", copy.features.at(1)}, {"def", def}});
    check(std::abs(volume_of(*document, body) - volume) < 1e-6, "the source did not change");
    check(volume_of(*document, copy.body_uid) > volume + 1.0, "the copy did change");

    // The copy owns its dimensions: the Pad's length is a parameter of its own, not the original's.
    const auto distance_of = [&](const QString &uid) {
        return query(*document, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData())
            .value("def").toObject().value("extent").toObject().value("distance").toString();
    };
    check(!distance_of(base).isEmpty() && distance_of(base) != distance_of(copy.features.at(1)),
          "the copy has a dimension of its own, not the original's");

    // Into another part: the history comes along, the volume is the same.
    {
        auto other = cadcat::NgDocument::new_part();
        const cadcat::NgPasteResult across = cadcat::paste_with_history(*other, snapshot, true);
        check(across.error.isEmpty(), "history goes into another part");
        check(bodies(*other).size() == 1, "one body arrived in the other part");
        check(std::abs(volume_of(*other, across.body_uid) - volume) < 1e-6, "the body in the other part has the volume of the source");

        // A piece that stands on a feature outside the copy cannot go alone into another part.
        const cadcat::NgBodySnapshot partial = cadcat::snapshot_body(*document, body, {boss, s2});
        check(!partial.unresolved.isEmpty(), "a copy that stands on the Pad below it says so");
        auto third = cadcat::NgDocument::new_part();
        check(!cadcat::paste_with_history(*third, partial, true).error.isEmpty(), "such a copy is refused in another part");

        // As Result into another part: a ready solid of the same volume.
        auto fourth = cadcat::NgDocument::new_part();
        const cadcat::NgPasteResult solid = cadcat::paste_as_result_from(*fourth, *document, body);
        check(solid.error.isEmpty(), "a dead solid goes into another part");
        check(bodies(*fourth).size() == 1, "one solid arrived");
        check(std::abs(volume_of(*fourth, solid.body_uid) - volume) < 1e-3, "the solid has the volume of the source");
    }

    // A body modelled on a plane of its own brings that plane along, in the same part and in another: the paste lists it
    // so that the window can put it in a Geometrical Set, and the copy owns its offset.
    {
        auto lifted = cadcat::NgDocument::new_part();
        const QString plane = command(*lifted, {{"cmd", "add_feature"},
                                                {"def", QJsonObject{{"type", "construction_plane"},
                                                                    {"definition", QJsonObject{{"type", "offset"}, {"plane", "xy"}, {"distance", 10}}}}}})
                                  .value("uid").toString();
        const QString sketch = command(*lifted, {{"cmd", "sketch.create"}, {"plane", plane}}).value("uid").toString();
        command(*lifted, {{"cmd", "sketch.rectangle"}, {"sketch", sketch}, {"mode", "two_point"}, {"a", QJsonArray{0, 0}}, {"b", QJsonArray{30, 20}}});
        const QString raised = pad(*lifted, sketch, 5, "new_body", QString());
        const double raised_volume = volume_of(*lifted, raised + ".b0");
        const cadcat::NgBodySnapshot snap = cadcat::snapshot_body(*lifted, raised + ".b0", {sketch, raised});
        check(snap.extras.size() == 1 && snap.unresolved.isEmpty(), "the plane the body stands on is found");
        const cadcat::NgPasteResult here = cadcat::paste_with_history(*lifted, snap);
        check(here.error.isEmpty() && here.planes.size() == 1 && here.features.size() == 3, "the plane comes along in the same part");
        check(std::abs(volume_of(*lifted, here.body_uid) - raised_volume) < 1e-6, "the copy on its own plane has the volume of the source");
        const auto offset_of = [&](const QString &uid) {
            return query(*lifted, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData())
                .value("def").toObject().value("definition").toObject().value("distance").toString();
        };
        check(!here.planes.isEmpty() && offset_of(here.planes.first()) != offset_of(plane), "the copied plane has an offset of its own");
        auto elsewhere = cadcat::NgDocument::new_part();
        const cadcat::NgPasteResult there = cadcat::paste_with_history(*elsewhere, snap, true);
        check(there.error.isEmpty() && there.planes.size() == 1, "the plane comes along into another part");
        check(std::abs(volume_of(*elsewhere, there.body_uid) - raised_volume) < 1e-6, "and the body on it has the same volume");
    }

    // Elements: a plane, a point, an axis copy the same two ways as a body.
    {
        auto part = cadcat::NgDocument::new_part();
        const auto add = [&](const QJsonObject &def) { return command(*part, {{"cmd", "add_feature"}, {"def", def}}).value("uid").toString(); };
        const QString plane = add({{"type", "construction_plane"}, {"definition", QJsonObject{{"type", "offset"}, {"plane", "xy"}, {"distance", 20}}}});
        const QString point = add({{"type", "construction_point"}, {"definition", QJsonObject{{"type", "fixed"}, {"point", QJsonArray{1, 2, 3}}}}});
        const QString axis = add({{"type", "construction_axis"}, {"definition", QJsonObject{{"type", "fixed"}, {"origin", QJsonArray{0, 0, 0}}, {"direction", QJsonArray{0, 0, 1}}}}});
        const QString above = add({{"type", "construction_plane"}, {"definition", QJsonObject{{"type", "offset"}, {"plane", plane}, {"distance", 5}}}});
        const auto datum = [&](cadcat::NgDocument &in, const QString &uid) {
            return query(in, QStringLiteral(R"({"query":"datum","uid":"%1"})").arg(uid).toUtf8().constData());
        };
        const auto offset_of = [&](const QString &uid) {
            return query(*part, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData())
                .value("def").toObject().value("definition").toObject().value("distance").toString();
        };

        // With its parameters: the copy of a plane has an offset of its own; a plane that stands on another keeps standing on it.
        const cadcat::NgBodySnapshot one = cadcat::snapshot_elements(*part, {above});
        const cadcat::NgPasteResult copy_one = cadcat::paste_with_history(*part, one);
        check(copy_one.error.isEmpty() && copy_one.features.size() == 1, "an element is copied alone in its own part");
        check(offset_of(copy_one.features.first()) != offset_of(above), "the copied plane has an offset of its own");
        check(std::abs(datum(*part, copy_one.features.first()).value("origin").toArray().at(2).toDouble() - 25) < 1e-9, "and lies where the original does");

        // Into another part the plane it stands on comes along.
        auto elsewhere = cadcat::NgDocument::new_part();
        const cadcat::NgPasteResult moved = cadcat::paste_with_history(*elsewhere, one, true);
        check(moved.error.isEmpty() && moved.features.size() == 2 && moved.planes.size() == 1, "an element brings what it stands on into another part");
        check(std::abs(datum(*elsewhere, moved.features.last()).value("origin").toArray().at(2).toDouble() - 25) < 1e-9, "and lies at the same height there");

        // As Result: fixed, no parameters, the same place - plane, point and axis, in this part and in another.
        for (const QString &uid : {plane, point, axis, above}) {
            const cadcat::NgPasteResult dead_same = cadcat::paste_datum_as_result(*part, *part, uid);
            check(dead_same.error.isEmpty(), "a dead element is made");
            const QJsonObject was = datum(*part, uid);
            const QJsonObject now = datum(*part, dead_same.features.first());
            check(was.value("origin") == now.value("origin") && was.value("point") == now.value("point")
                      && was.value("direction") == now.value("direction"), "a dead element lies where its source lies");
            const cadcat::NgPasteResult dead_far = cadcat::paste_datum_as_result(*elsewhere, *part, uid);
            check(dead_far.error.isEmpty() && datum(*elsewhere, dead_far.features.first()).value("origin") == was.value("origin"),
                  "and in another part too");
        }
        // A line has ends: dead, it is the line between the two places they had, and so it comes into another part.
        const QString line = add({{"type", "line"}, {"end", 5},
                                  {"definition", QJsonObject{{"type", "two_points"}, {"point1", point}, {"point2", QJsonObject{{"point", QJsonArray{11, 2, 3}}}}}}});
        const auto segment = [&](cadcat::NgDocument &in, const QString &uid) { return datum(in, uid).value("drawn").toObject().value("segment").toObject(); };
        const cadcat::NgPasteResult dead_line = cadcat::paste_datum_as_result(*elsewhere, *part, line);
        check(dead_line.error.isEmpty() && !dead_line.features.isEmpty() && segment(*elsewhere, dead_line.features.first()) == segment(*part, line),
              "a dead line has the ends of its source");
        const QString kind = query(*part, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(plane).toUtf8().constData()).value("type").toString();
        check(kind == "construction_plane", "(sanity) the plane is a plane");
        check(!cadcat::paste_datum_as_result(*document, *document, base).error.isEmpty(), "a Pad is no datum: As Result is refused");
    }

    // A paste that fails halfway leaves nothing behind.
    cadcat::NgBodySnapshot broken = snapshot;
    QJsonObject bad = broken.features[1].second;
    bad.insert("profiles", QJsonArray{QJsonObject{{"sketch", "F1"}, {"region", "no such region"}}});
    broken.features[1].second = bad;
    const int timeline_before = query(*document, R"({"query":"timeline"})").value("features").toArray().size();
    const cadcat::NgPasteResult failed = cadcat::paste_with_history(*document, broken);
    check(!failed.error.isEmpty(), "a broken history is refused");
    check(query(*document, R"({"query":"timeline"})").value("features").toArray().size() == timeline_before,
          "a refused paste leaves the timeline as it was");


    // A Pad whose sketch has a hole: the copy keeps the hole.
    {
        auto holed = cadcat::NgDocument::new_part();
        const QString sketch = rectangle(*holed, 40, 20);
        command(*holed, {{"cmd", "sketch.circle"}, {"sketch", sketch}, {"mode", "center"}, {"center", QJsonArray{20, 10}}, {"radius", 5}});
        const QJsonObject answer = query(*holed, QStringLiteral(R"({"query":"sketch","uid":"%1"})").arg(sketch).toUtf8().constData());
        QString key;
        for (const QJsonValue &region : answer.value("regions").toArray()) {
            if (region.toObject().value("loops").toArray().size() > 1) {
                key = region.toObject().value("key").toString();
            }
        }
        QJsonObject def{{"type", "extrude"}, {"profiles", QJsonArray{QJsonObject{{"sketch", sketch}, {"region", key}}}},
                        {"extent", QJsonObject{{"type", "distance"}, {"distance", 10}}}, {"flip", false}, {"operation", "new_body"}};
        const QString holed_pad = command(*holed, {{"cmd", "add_feature"}, {"def", def}}).value("uid").toString();
        const double with_hole = volume_of(*holed, holed_pad + ".b0");
        check(std::abs(with_hole - (800 - 78.5398163) * 10) < 1e-3, "the source pad has its hole");
        const cadcat::NgBodySnapshot snap = cadcat::snapshot_body(*holed, holed_pad + ".b0", {sketch, holed_pad});
        const cadcat::NgPasteResult again = cadcat::paste_with_history(*holed, snap);
        check(again.error.isEmpty(), "the holed body is pasted");
        check(std::abs(volume_of(*holed, again.body_uid) - with_hole) < 1e-3, "the copy of a pad with a hole has the hole");
    }

    // An edit may take an element made after the feature: the timeline makes room for it.
    {
        auto part = cadcat::NgDocument::new_part();
        const auto add = [&part](const QJsonObject &def) { return command(*part, {{"cmd", "add_feature"}, {"def", def}}).value("uid").toString(); };
        const auto order = [&part] {
            QStringList uids;
            for (const QJsonValue &f : query(*part, R"({"query":"timeline"})").value("features").toArray()) {
                uids << f.toObject().value("uid").toString();
            }
            return uids.join(' ');
        };
        const auto fixed = [&add](double x, double y, double z) {
            return add({{"type", "construction_point"}, {"definition", QJsonObject{{"type", "fixed"}, {"point", QJsonArray{x, y, z}}}}});
        };
        const QString a = fixed(0, 0, 0), b = fixed(50, 0, 0);
        const QString spline = add({{"type", "spline"}, {"points", QJsonArray{QJsonObject{{"point", a}}, QJsonObject{{"point", b}}}}});
        const QString c = fixed(0, 30, 0);
        // Names given once, when the application asks for them: they stay through the moves below.
        cadcat::NgDocument::names_to_give = [](const cadcat::NgDocument &doc) {
            QHash<QString, QString> out;
            for (const QJsonValue &f : query(doc, R"({"query":"timeline"})").value("features").toArray()) {
                const QString uid = f.toObject().value("uid").toString();
                if (!f.toObject().value("name").toString().contains('.')) {
                    out.insert(uid, "Named." + uid.mid(1));
                }
            }
            return out;
        };
        const auto name_of = [&part](const QString &uid) {
            return query(*part, QStringLiteral(R"({"query":"feature","uid":"%1"})").arg(uid).toUtf8().constData()).value("name").toString();
        };
        const QString named = fixed(0, 40, 0);
        check(name_of(named) == "Named." + named.mid(1) && name_of(a) == "Named." + a.mid(1), "a command names what it makes, and what had no name");
        command(*part, {{"cmd", "undo"}});
        check(name_of(a) != "Named." + a.mid(1), "one undo takes back the feature and the names with it");
        command(*part, {{"cmd", "redo"}});
        check(name_of(named) == "Named." + named.mid(1), "and one redo brings them back");
        command(*part, {{"cmd", "delete_feature"}, {"uid", named}});
        check(name_of(a) == "Named." + a.mid(1), "a deletion renames nothing");
        const QString line = add({{"type", "line"}, {"definition", QJsonObject{{"type", "normal_to_face_at_point"}, {"face", "xy"}, {"point", c}}}, {"end", 20}});
        const QString before = order();
        const auto with_tangent = [&](const QString &on) {
            return QJsonObject{{"type", "spline"}, {"points", QJsonArray{QJsonObject{{"point", a}, {"tangent", QJsonObject{{"line", on}}}}, QJsonObject{{"point", b}}}}};
        };
        const QJsonObject edited = command(*part, {{"cmd", "edit_feature"}, {"uid", spline}, {"def", with_tangent(line)}});
        check(edited.value("error").toString().isEmpty(), "a spline takes a line drawn after it as its tangent");
        check(order() == QStringList({a, b, c, line, spline}).join(' '), "the line and its point moved before the spline");
        command(*part, {{"cmd", "undo"}});
        check(order() == before, "one undo takes the edit and the moves back");
        // A line built on the spline cannot become its tangent.
        const QString on_spline = add({{"type", "line"}, {"definition", QJsonObject{{"type", "point_direction"}, {"point", spline + ":end"}, {"direction", "z"}}}, {"end", 10}});
        const QString kept = order();
        bool refused = false;
        try {
            command(*part, {{"cmd", "edit_feature"}, {"uid", spline}, {"def", with_tangent(on_spline)}});
        } catch (const cadcat::KernelError &error) {
            refused = QString::fromStdString(error.what()).contains("is built on");
        }
        check(refused, "a line built on the spline is refused in words");
        check(order() == kept, "a refused edit leaves the timeline as it was");
        cadcat::NgDocument::names_to_give = nullptr;
    }

    // A source that is not there is a clean refusal.
    check(!cadcat::paste_as_result(*document, QStringLiteral("F99.b0")).error.isEmpty(), "a missing body is refused");

    std::printf(failures == 0 ? "body.copy OK\n" : "body.copy FAILED\n");
    return failures == 0 ? 0 : 1;
}
