// SPDX-License-Identifier: MIT
#include "NgPartDrawings.hpp"

#include "NgDocument.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>

namespace cadcat {
namespace {

constexpr double kGap = 16.0;      // between the views, mm of paper (room for dimensions)
constexpr double kLeft = 28.0;     // from the sheet's edges to the views, clear of the frame (20 mm at the left, 10 elsewhere)
constexpr double kRight = 16.0;
constexpr double kTop = 18.0;

QJsonObject run(NgDocument &document, const QJsonObject &command) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
}

QJsonDocument ask(const NgDocument &document, const QJsonObject &query) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(document.query(QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString())));
}

struct Box {
    double width = 0.0;
    double height = 0.0;
};

struct Sheet {
    const char *size;
    double width;
    double height;
};

// The sheets in the order they are tried, as they usually lie.
constexpr Sheet kSheets[] = {{"A4", 210, 297}, {"A3", 420, 297}, {"A2", 594, 420}, {"A1", 841, 594}};

// How a part is turned in the assembly (the rows of its occurrence's placement): the views are taken along the
// part's own axes, so that a part lying askew in the assembly is still drawn square.
using Turn = std::array<std::array<double, 3>, 3>;
constexpr Turn kUpright = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

QJsonObject direction_of(const QString &view, const Turn &turn) {
    std::array<double, 3> toward = {0, -1, 0}, up = {0, 0, 1};   // front
    if (view == QLatin1String("top")) {
        toward = {0, 0, 1};
        up = {0, 1, 0};
    } else if (view == QLatin1String("right")) {
        toward = {1, 0, 0};
    } else if (view == QLatin1String("iso")) {
        toward = {0.57735026919, -0.57735026919, 0.57735026919};
        up = {-0.40824829046, 0.40824829046, 0.81649658093};
    }
    const auto turned = [&turn](const std::array<double, 3> &v) {
        QJsonArray out;
        for (const auto &row : turn) {
            out.append(row[0] * v[0] + row[1] * v[1] + row[2] * v[2]);
        }
        return out;
    };
    return {{"toward_eye", turned(toward)}, {"up", turned(up)}};
}

class Maker {
public:
    Maker(NgDocument &document, const QString &drawing) : document_(document), drawing_(drawing) {}

    QJsonObject sheet_answer(int sheet) const {
        return ask(document_, {{"query", "drawing"}, {"drawing", drawing_}, {"sheet", sheet}, {"geometry", true}}).object().value("sheets").toArray().at(sheet).toObject();
    }

    // A view; its number, 0 when the kernel made none.
    int add_view(int sheet, QJsonObject view) {
        const QSet<int> before = views(sheet);
        view.insert("cmd", "add_drawing_view");
        view.insert("drawing", drawing_);
        view.insert("sheet", sheet);
        run(document_, view);
        const QSet<int> fresh = views(sheet) - before;
        return fresh.isEmpty() ? 0 : *fresh.begin();
    }

    void delete_view(int view) { run(document_, {{"cmd", "delete_drawing_view"}, {"drawing", drawing_}, {"view", view}}); }

    // The view's size on paper.
    Box size_of(int sheet, int view) const {
        for (const QJsonValue &value : sheet_answer(sheet).value("views").toArray()) {
            const QJsonObject shown = value.toObject();
            if (shown.value("view").toInt(shown.value("id").toInt()) != view) {
                continue;
            }
            const QJsonArray box = shown.value("box").toArray();
            if (box.size() == 2) {
                return {std::abs(box[1].toArray()[0].toDouble() - box[0].toArray()[0].toDouble()),
                        std::abs(box[1].toArray()[1].toDouble() - box[0].toArray()[1].toDouble())};
            }
        }
        return {};
    }

    // The front view, the views from the side and from above, and the isometry of `subject` on the sheet, on the
    // smallest sheet they fit, at the largest usual scale. False when the subject shows nothing.
    bool lay_out(int sheet, const QJsonObject &subject, const Turn &turn) {
        // Measured at 1:1: the largest face goes to the front view.
        QString direction = QStringLiteral("front");
        double width = 0.0, height = 0.0, depth = 0.0;
        const auto measure = [&](const QString &toward) {
            const int base = add_view(sheet, {{"type", "base"}, {"direction", direction_of(toward, turn)}, {"scale", "1:1"}, {"subject", subject}, {"at", QJsonArray{100, 150}}});
            if (base == 0) {
                return false;
            }
            const int side = add_view(sheet, {{"type", "projected"}, {"parent", base}, {"side", "right"}});
            const Box front = size_of(sheet, base);
            width = front.width;
            height = front.height;
            depth = side != 0 ? size_of(sheet, side).width : 0.0;
            if (side != 0) {
                delete_view(side);
            }
            delete_view(base);
            return width > 0.0 || height > 0.0;
        };
        if (!measure(direction)) {
            return false;
        }
        const double front = width * height, top = width * depth, right = depth * height;
        if (top > front * 1.05 && top >= right) {
            direction = QStringLiteral("top");
            measure(direction);
        } else if (right > front * 1.05) {
            direction = QStringLiteral("right");
            measure(direction);
        }

        // The isometry's size, roughly, at 1:1.
        const double iso_width = (width + depth) * 0.71;
        const double iso_height = height * 0.82 + (width + depth) * 0.41;
        struct Fit {
            Sheet sheet;
            double scale, iso_scale, iso_x, iso_y;
        };
        const double title = 46.0;   // the title block's top
        const auto fit = [&](const Sheet &paper, double scale) -> std::optional<Fit> {
            const double left = kLeft, top_edge = paper.height - kTop, bottom = title + 8, edge = paper.width - kRight;
            const double block_width = (width + depth) * scale + kGap, block_height = (height + depth) * scale + kGap;
            if (left + block_width > edge || top_edge - block_height < bottom) {
                return std::nullopt;
            }
            // The isometry: right of the side view, else under it beside the view from above.
            struct Room {
                double x0, x1, y0, y1;
            };
            const Room rooms[] = {
                {left + block_width + kGap, edge, bottom, top_edge},
                {left + width * scale + kGap, edge, bottom, top_edge - height * scale - kGap},
            };
            for (const double iso : {scale, scale / 2.0}) {
                for (const Room &room : rooms) {
                    if (room.x1 - room.x0 >= iso_width * iso && room.y1 - room.y0 >= iso_height * iso) {
                        return Fit{paper, scale, iso, (room.x0 + room.x1) / 2.0, (room.y0 + room.y1) / 2.0};
                    }
                }
            }
            return std::nullopt;
        };
        std::optional<Fit> chosen;
        const double largest = std::max({width, height, depth});
        largest_ = largest;
        if (largest < 40.0) {   // a small part is drawn enlarged
            for (const double scale : {5.0, 2.0}) {
                if (!chosen) {
                    chosen = fit(kSheets[0], scale);
                }
            }
        }
        for (const double scale : {1.0, 0.5, 0.2, 0.1, 0.05, 0.02, 0.01}) {
            for (const Sheet &paper : kSheets) {
                if (!chosen) {
                    chosen = fit(paper, scale);
                }
            }
        }
        const Fit used = chosen ? *chosen : Fit{kSheets[3], 0.01, 0.01, 600, 200};
        const Sheet &paper = used.sheet;
        run(document_, {{"cmd", "edit_drawing_sheet"}, {"drawing", drawing_}, {"sheet", sheet}, {"size", paper.size},
                        {"orientation", paper.width < paper.height ? "portrait" : "landscape"}});

        const double s = used.scale;
        const double x = kLeft, y = paper.height - kTop;
        const QString scale = scale_text(s);
        const int base = add_view(sheet, {{"type", "base"}, {"direction", direction_of(direction, turn)}, {"scale", scale}, {"subject", subject},
                                          {"at", QJsonArray{x + width * s / 2, y - height * s / 2}}});
        if (base == 0) {
            return false;
        }
        // First angle: the view from the left stands right of the front one, the view from above under it.
        add_view(sheet, {{"type", "projected"}, {"parent", base}, {"side", "right"},
                         {"at", QJsonArray{x + width * s + kGap + depth * s / 2, y - height * s / 2}}});
        add_view(sheet, {{"type", "projected"}, {"parent", base}, {"side", "below"},
                         {"at", QJsonArray{x + width * s / 2, y - height * s - kGap - depth * s / 2}}});
        add_view(sheet, {{"type", "base"}, {"direction", direction_of("iso", turn)}, {"scale", scale_text(used.iso_scale)}, {"subject", subject},
                         {"at", QJsonArray{used.iso_x, used.iso_y}}});
        return true;
    }

    static QString scale_text(double scale) {
        return scale >= 1.0 ? QStringLiteral("%1:1").arg(std::lround(scale)) : QStringLiteral("1:%1").arg(std::lround(1.0 / scale));
    }

public:
    // The longest side of what was laid out last, model millimetres.
    double largest() const { return largest_; }

private:
    double largest_ = 0.0;

    QSet<int> views(int sheet) const {
        QSet<int> found;
        for (const QJsonValue &value : sheet_answer(sheet).value("views").toArray()) {
            const QJsonObject view = value.toObject();
            found.insert(view.value("view").toInt(view.value("id").toInt()));
        }
        return found;
    }

    NgDocument &document_;
    QString drawing_;
};

}   // namespace

int make_part_drawings(NgDocument &document, QJsonObject add, QString *error) {
    const QJsonObject components = ask(document, {{"query", "components"}}).object();
    // Where each component is first used and how many times.
    QHash<QString, QString> first;
    QHash<QString, Turn> turns;
    QHash<QString, int> count;
    QStringList order;
    const std::function<void(const QJsonArray &)> walk = [&](const QJsonArray &occurrences) {
        for (const QJsonValue &value : occurrences) {
            const QJsonObject occurrence = value.toObject();
            if (!occurrence.value("visible").toBool(true)) {
                continue;
            }
            const QString component = occurrence.value("component").toString();
            if (!first.contains(component)) {
                first.insert(component, occurrence.value("uid").toString());
                order << component;
                Turn turn = kUpright;
                const QJsonArray rows = occurrence.value("world").toArray();
                for (int r = 0; r < 3 && r < rows.size(); ++r) {
                    for (int k = 0; k < 3; ++k) {
                        turn[r][k] = rows[r].toArray()[k].toDouble();
                    }
                }
                turns.insert(component, turn);
            }
            ++count[component];
            walk(occurrence.value("children").toArray());
        }
    };
    walk(components.value("occurrences").toArray());
    if (order.isEmpty()) {
        *error = QCoreApplication::translate("cadcat", "The assembly has no parts to draw.");
        return 0;
    }
    QHash<QString, QString> names;
    QHash<QString, QStringList> bodies;
    for (const QJsonValue &value : components.value("components").toArray()) {
        const QJsonObject component = value.toObject();
        const QString uid = component.value("uid").toString();
        names.insert(uid, component.value("name").toString());
        for (const QJsonValue &body : component.value("bodies").toArray()) {
            bodies[uid] << body.toString();
        }
    }
    QHash<QString, QString> body_names;
    for (const QJsonValue &value : ask(document, {{"query", "bodies"}}).array()) {
        body_names.insert(value.toObject().value("uid").toString(), value.toObject().value("name").toString());
    }

    add.insert("cmd", "add_drawing");
    add.insert("size", "A3");
    add.insert("orientation", "landscape");
    const QString drawing = run(document, add).value("drawing").toString();
    if (drawing.isEmpty()) {
        *error = QCoreApplication::translate("cadcat", "The drawing could not be made.");
        return 0;
    }
    Maker maker(document, drawing);
    const auto title = [&](int sheet, const QString &text) {
        run(document, {{"cmd", "edit_drawing_sheet"}, {"drawing", drawing}, {"sheet", sheet}, {"name", text},
                       {"title_block", QJsonObject{{"title", text}, {"author", add.value("title_block").toObject().value("author").toString()}}}});
    };
    int sheets = 1;
    double longest = 0.0;
    Turn whole = kUpright;
    for (const QString &component : std::as_const(order)) {
        const QStringList own = bodies.value(component);
        for (const QString &body : own) {
            run(document, {{"cmd", "add_drawing_sheet"}, {"drawing", drawing}});
            const QJsonObject subject{{"type", "bodies"},
                                      {"bodies", QJsonArray{QJsonObject{{"body", body}, {"occurrence", first.value(component)}}}}};
            if (!maker.lay_out(sheets, subject, turns.value(component, kUpright))) {
                run(document, {{"cmd", "delete_drawing_sheet"}, {"drawing", drawing}, {"sheet", sheets}});
                continue;
            }
            if (maker.largest() > longest) {
                longest = maker.largest();
                whole = turns.value(component, kUpright);
            }
            const QString name = own.size() > 1 ? names.value(component) + QStringLiteral(" - ") + body_names.value(body) : names.value(component);
            title(sheets, name);
            run(document, {{"cmd", "add_drawing_annotation"}, {"drawing", drawing}, {"sheet", sheets}, {"type", "text"},
                           {"at", QJsonArray{24, 52}},
                           {"text", QCoreApplication::translate("cadcat", "Quantity: %1").arg(count.value(component))}});
            ++sheets;
        }
    }
    maker.lay_out(0, QJsonObject{{"type", "design"}}, whole);
    title(0, QCoreApplication::translate("cadcat", "Assembly"));
    return sheets;
}

}   // namespace cadcat
