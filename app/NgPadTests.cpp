// SPDX-License-Identifier: MIT
//
// How the Pad Definition's settings become the kernel's extent and thin wall, and back (app/NgPad.hpp).
// ctest `pad.extent`.

#include "NgPad.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

#include <cstdio>

namespace {

int failures = 0;

void expect_json(const QJsonObject &got, const char *wanted, const char *what) {
    const QString text = QString::fromUtf8(QJsonDocument(got).toJson(QJsonDocument::Compact));
    const QString expected = QString::fromUtf8(QJsonDocument::fromJson(wanted).toJson(QJsonDocument::Compact));
    if (text != expected) {
        std::printf("FAIL %s\n  got    %s\n  wanted %s\n", what, text.toUtf8().constData(), expected.toUtf8().constData());
        ++failures;
    }
}

void expect(bool value, const char *what) {
    if (!value) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using cadcat::NgPadLimit;
    using cadcat::NgPadSettings;
    NgPadSettings pad;
    expect_json(cadcat::pad_extent(pad), R"({"type":"distance","distance":20})", "a plain Pad is one distance");

    pad.second.length = 5;
    expect_json(cadcat::pad_extent(pad),
                R"({"type":"two_sides","side1":{"type":"distance","distance":20},"side2":{"type":"distance","distance":5}})",
                "a second limit makes the extent two-sided");

    pad = NgPadSettings();
    pad.mirrored = true;
    expect_json(cadcat::pad_extent(pad), R"({"type":"symmetric","distance":20,"full_length":false})",
                "a mirrored extent is the first limit each way");

    pad = NgPadSettings();
    pad.first.kind = NgPadLimit::Kind::UpToLast;
    expect_json(cadcat::pad_extent(pad), R"({"type":"through_all"})", "Up to last goes through all");

    pad = NgPadSettings();
    pad.first.kind = NgPadLimit::Kind::UpToPlane;
    pad.first.object = QJsonObject{{"type", "plane"}, {"plane", "xz"}};
    pad.first.offset = -3;
    expect_json(cadcat::pad_extent(pad),
                R"({"type":"to_object","object":{"type":"plane","plane":"xz"},"offset":-3})",
                "Up to plane carries the plane and the offset");

    pad.mirrored = true;
    expect_json(cadcat::pad_extent(pad),
                R"({"type":"two_sides","side1":{"type":"to_object","object":{"type":"plane","plane":"xz"},"offset":-3},)"
                R"("side2":{"type":"to_object","object":{"type":"plane","plane":"xz"},"offset":-3}})",
                "mirrored up to a plane takes the same limit on both sides");

    pad = NgPadSettings();
    pad.first.kind = NgPadLimit::Kind::UpToNext;
    pad.next_body = "F2.b0";
    expect_json(cadcat::pad_extent(pad),
                R"({"type":"to_object","object":{"type":"body","body":"F2.b0","through":false},"offset":0})",
                "Up to next reaches the first face of the body");

    pad = NgPadSettings();
    expect_json(cadcat::pad_thin(pad), "{}", "a Pad that is not thick has no wall");

    pad.thick = true;
    expect_json(cadcat::pad_thin(pad), R"({"location":"side1","thickness":1})", "Thickness1 alone is one wall");
    pad.reverse_side = true;
    expect_json(cadcat::pad_thin(pad), R"({"location":"side2","thickness":1})", "Reverse Side takes the other side");
    pad.reverse_side = false;
    pad.thickness2 = 2;
    expect_json(cadcat::pad_thin(pad), R"({"location":"both","thickness":1,"thickness2":2})", "both thicknesses: both sides");
    pad.neutral_fiber = true;
    expect_json(cadcat::pad_thin(pad), R"({"location":"center","thickness":1})", "Neutral Fiber centres the wall");

    // And back: what the kernel keeps of a Pad (the length is a parameter) gives the settings.
    const QJsonObject distance_def = QJsonDocument::fromJson(
        R"({"type":"extrude","profiles":[{"sketch":"F1","region":"r{c1}"}],"extent":{"type":"distance","distance":"d3"},"flip":true})")
                                         .object();
    const NgPadSettings read = cadcat::pad_settings_of(distance_def, {{"d3", 12.5}});
    expect(read.first.kind == NgPadLimit::Kind::Dimension && read.first.length == 12.5 && read.reverse && read.profile == "F1",
           "a Pad's length is read through its parameter, the direction and the sketch with it");

    const QJsonObject plane_def = QJsonDocument::fromJson(
        R"({"type":"extrude","profiles":[{"sketch":"F3","region":"r{c1}"}],"extent":{"type":"to_object","object":{"type":"plane","plane":"yz"},"offset":"d5"}})")
                                      .object();
    const NgPadSettings plane = cadcat::pad_settings_of(plane_def, {{"d5", 3}});
    expect(plane.first.kind == NgPadLimit::Kind::UpToPlane && plane.first.offset == 3
               && plane.first.object.value("plane").toString() == "yz",
           "a limit up to a plane is read with its offset");

    const QJsonObject two = QJsonDocument::fromJson(
        R"({"type":"extrude","profiles":[],"extent":{"type":"two_sides","side1":{"type":"distance","distance":8},"side2":{"type":"distance","distance":2}},"thin":{"location":"both","thickness":1,"thickness2":3}})")
                                .object();
    const NgPadSettings both = cadcat::pad_settings_of(two, {});
    expect(both.first.length == 8 && both.second.length == 2 && !both.mirrored && both.thick && both.thickness2 == 3,
           "two sides and a thin wall are read back");

    // The regions a Pad raises: a closed profile inside another is a hole (the kernel gives the plate with the
    // hole as a loop, and the disc in it as a region of its own).
    const auto keys_of = [](const char *json) {
        return cadcat::pad_region_keys(QJsonDocument::fromJson(json).array());
    };
    const QStringList plate = keys_of(
        R"([{"key":"plate","loops":[["c1","c4"],["c18"]]},{"key":"disc","loops":[["c18"]]}])");
    expect(plate == QStringList{QStringLiteral("plate")}, "a plate with a hole: the disc in the hole is not raised");

    const QStringList island = keys_of(
        R"([{"key":"plate","loops":[["c1","c4"],["c18"]]},{"key":"ring","loops":[["c18"],["c20"]]},{"key":"core","loops":[["c20"]]}])");
    expect(island == (QStringList{QStringLiteral("plate"), QStringLiteral("core")}),
           "an island in the hole is raised again, the ring between is not");

    const QStringList apart = keys_of(R"([{"key":"a","loops":[["c1"]]},{"key":"b","loops":[["c2"]]}])");
    expect(apart == (QStringList{QStringLiteral("a"), QStringLiteral("b")}), "two separate profiles are both raised");

    const QStringList bare = keys_of(R"(["r1","r2"])");
    expect(bare == (QStringList{QStringLiteral("r1"), QStringLiteral("r2")}), "regions given as bare keys are all taken");

    const QStringList on_face = keys_of(
        R"([{"key":"disc","loops":[["c1"]]},{"key":"face","face_bounded":true,"loops":[["b{e1}","b{e2}"],["c1"]]}])");
    expect(on_face == QStringList{QStringLiteral("disc")}, "a sketch on a face: the face's own outline is not a profile");

    // An arc drawn across a face makes two regions: the lens the drawing closes, and the rest of the face, which is bounded by the arc
    // and by the face's own edges. Only the lens is a profile (the rest taken with it would cut the whole face away).
    const QStringList lens = keys_of(
        R"([{"key":"lens","loops":[["c1","c4"]]},{"key":"rest","face_bounded":true,"loops":[["c4","b{e1}","b{e2}","b{e3}"]]}])");
    expect(lens == QStringList{QStringLiteral("lens")}, "an arc across a face: the lens is the profile, not the rest of the face");

    // Circles drawn round holes the face already has: every region is face_bounded, still only the circles count.
    const QStringList round_holes = keys_of(
        R"([{"key":"ring","face_bounded":true,"loops":[["c3"],["b{h}"]]},
            {"key":"face","face_bounded":true,"loops":[["b{e1}","b{e2}"],["c3"],["b{g}"]]},
            {"key":"hole","face_bounded":true,"loops":[["b{h}"]]},
            {"key":"other","face_bounded":true,"loops":[["b{g}"]]}])");
    expect(round_holes == (QStringList{QStringLiteral("ring"), QStringLiteral("hole")}),
           "a circle round a face's hole takes its whole disc, not the face and not the other holes");

    // Open lines give a Pad only as a wall; anything closed does not, nor does a drawn region.
    const auto open_of = [](const char *json) { return cadcat::pad_profile_open(QJsonDocument::fromJson(json).object()); };
    expect(open_of(R"({"regions":[],"entities":[{"type":"line","geometry":{"start":[0,0],"end":[10,0]}},
                      {"type":"line","geometry":{"start":[10,0],"end":[10,5]}}]})"), "two lines of an L are open");
    expect(!open_of(R"({"regions":[],"entities":[{"type":"circle","geometry":{"center":[0,0],"radius":2}}]})"), "a circle is closed");
    expect(!open_of(R"({"regions":[],"entities":[{"type":"line","geometry":{"start":[0,0],"end":[10,0]}},
                       {"type":"line","geometry":{"start":[10,0],"end":[0,5]}},{"type":"line","geometry":{"start":[0,5],"end":[0,0]}}]})"),
           "a triangle is closed");
    expect(open_of(R"({"regions":[{"key":"face","face_bounded":true}],"entities":[{"type":"line","geometry":{"start":[0,0],"end":[3,0]}}]})"),
           "a line on a face is open though the face has its own region");
    expect(!open_of(R"({"regions":[{"key":"r"}],"entities":[{"type":"line","geometry":{"start":[0,0],"end":[3,0]}}]})"),
           "a drawn region is taken as it is");
    expect(!open_of(R"({"regions":[],"entities":[{"type":"line","construction":true,"geometry":{"start":[0,0],"end":[3,0]}}]})"),
           "construction lines alone are no profile");

    const QVector<QPointF> ends = cadcat::pad_open_ends(QJsonDocument::fromJson(
        R"({"entities":[{"type":"line","geometry":{"start":[0,0],"end":[10,0]}},{"type":"line","geometry":{"start":[10,0],"end":[10,5]}},
            {"type":"circle","geometry":{"center":[0,0],"radius":2}}]})").object());
    expect(ends == (QVector<QPointF>{QPointF(0, 0), QPointF(10, 5)}), "the free ends of an L are its two far ends");

    if (failures == 0) {
        std::printf("pad.extent: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
