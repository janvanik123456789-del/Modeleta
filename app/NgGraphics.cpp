// SPDX-License-Identifier: MIT

#include "NgGraphics.hpp"

#include <QRegularExpression>
#include <QVariant>

namespace cadcat {

namespace {

// What `from` sets and `into` does not yet.
void take_missing(NgGraphic &into, const NgGraphic &from) {
    if (!into.color.isValid()) {
        into.color = from.color;
    }
    if (!into.edge_color.isValid()) {
        into.edge_color = from.edge_color;
    }
    if (into.opacity < 0) {
        into.opacity = from.opacity;
    }
    if (into.width == 0) {
        into.width = from.width;
    }
    if (into.line_type == 0) {
        into.line_type = from.line_type;
    }
    if (into.symbol == 0) {
        into.symbol = from.symbol;
    }
}

} // namespace

QString feature_key(const QString &body_uid, const QString &feature_uid) { return QStringLiteral("p:%1|%2").arg(body_uid, feature_uid); }
QString part_key() { return QStringLiteral("a:"); }
QString occurrence_key(const QString &path) { return QStringLiteral("o:") + path; }

QStringList features_of_face_name(const QString &face_name) {
    static const QRegularExpression head(QStringLiteral("^(F\\d+):"));
    static const QRegularExpression copy(QStringLiteral("^inst\\d+\\((.*)\\)(#\\d+)*$"));
    QStringList features;
    QString rest = face_name;
    for (;;) {
        const QRegularExpressionMatch made = head.match(rest);
        if (!made.hasMatch()) {
            break;
        }
        features << made.captured(1);
        const QRegularExpressionMatch of = copy.match(rest.mid(made.capturedLength()));
        if (!of.hasMatch()) {
            break;
        }
        rest = of.captured(1);
    }
    return features;
}

NgGraphic body_look(const NgGraphics &graphics, const QString &body_uid, const QString &path) {
    NgGraphic look = graphics.value(body_key(body_uid));
    take_missing(look, graphics.value(part_key()));
    for (QString at = path; !at.isEmpty(); at = at.left(qMax(0, at.lastIndexOf(QLatin1Char('/'))))) {
        take_missing(look, graphics.value(occurrence_key(at)));
    }
    take_missing(look, graphics.value(QLatin1Char('~') + body_key(body_uid)));
    take_missing(look, graphics.value(QStringLiteral("~a:") + body_uid));
    return look;
}

NgGraphic face_look(const NgGraphics &graphics, const QString &body_uid, const QString &path, const QStringList &face_names) {
    // The assembly's own face, feature, body and part; then the same as the part's file has them.
    NgGraphic look;
    const auto level = [&](const QString &prefix) {
        for (const QString &name : face_names) {
            take_missing(look, graphics.value(prefix + face_key(body_uid, name)));
        }
        for (const QString &name : face_names) {
            for (const QString &feature : features_of_face_name(name)) {
                take_missing(look, graphics.value(prefix + feature_key(body_uid, feature)));
            }
        }
    };
    level(QString());
    NgGraphics own = graphics;
    own.remove(QLatin1Char('~') + body_key(body_uid));
    own.remove(QStringLiteral("~a:") + body_uid);
    take_missing(look, body_look(own, body_uid, path));
    level(QStringLiteral("~"));
    take_missing(look, body_look(graphics, body_uid, path));
    return look;
}

QJsonObject NgGraphic::to_json() const {
    QJsonObject object;
    if (color.isValid()) {
        object.insert(QStringLiteral("color"), color.name());
    }
    if (edge_color.isValid()) {
        object.insert(QStringLiteral("edge"), edge_color.name());
    }
    if (opacity >= 0) {
        object.insert(QStringLiteral("opacity"), opacity);
    }
    if (width > 0) {
        object.insert(QStringLiteral("width"), width);
    }
    if (line_type > 0) {
        object.insert(QStringLiteral("line"), line_type);
    }
    if (symbol > 0) {
        object.insert(QStringLiteral("symbol"), symbol);
    }
    return object;
}

NgGraphic NgGraphic::from_json(const QJsonObject &object) {
    NgGraphic graphic;
    if (object.contains(QStringLiteral("color"))) {
        graphic.color = QColor(object.value(QStringLiteral("color")).toString());
    }
    if (object.contains(QStringLiteral("edge"))) {
        graphic.edge_color = QColor(object.value(QStringLiteral("edge")).toString());
    }
    graphic.opacity = object.value(QStringLiteral("opacity")).toInt(-1);
    graphic.width = object.value(QStringLiteral("width")).toInt(0);
    graphic.line_type = object.value(QStringLiteral("line")).toInt(0);
    graphic.symbol = object.value(QStringLiteral("symbol")).toInt(0);
    return graphic;
}

QString body_key(const QString &body_uid) { return QStringLiteral("b:") + body_uid; }
QString face_key(const QString &body_uid, const QString &face_name) { return QStringLiteral("f:%1|%2").arg(body_uid, face_name); }
QString construction_key(const QString &feature_uid) { return QStringLiteral("c:") + feature_uid; }

QJsonObject graphics_to_json(const NgGraphics &graphics) {
    QJsonObject out;
    for (auto it = graphics.cbegin(); it != graphics.cend(); ++it) {
        if (!it.value().empty()) {
            out.insert(it.key(), it.value().to_json());
        }
    }
    return out;
}

NgGraphics graphics_from_json(const QJsonObject &object) {
    NgGraphics graphics;
    for (auto it = object.begin(); it != object.end(); ++it) {
        const NgGraphic graphic = NgGraphic::from_json(it.value().toObject());
        if (!graphic.empty()) {
            graphics.insert(it.key(), graphic);
        }
    }
    return graphics;
}

void set_graphic_field(NgGraphics &graphics, const QString &key, NgGraphicField field, const QVariant &value) {
    NgGraphic graphic = graphics.value(key);
    switch (field) {
    case NgGraphicField::Color:
        graphic.color = value.isValid() && !value.isNull() ? value.value<QColor>() : QColor();
        break;
    case NgGraphicField::EdgeColor:
        graphic.edge_color = value.isValid() && !value.isNull() ? value.value<QColor>() : QColor();
        break;
    case NgGraphicField::Opacity:
        graphic.opacity = value.isValid() && !value.isNull() ? qBound(0, value.toInt(), 100) : -1;
        break;
    case NgGraphicField::Width:
        graphic.width = value.isValid() && !value.isNull() ? qBound(0, value.toInt(), 8) : 0;
        break;
    case NgGraphicField::LineType:
        graphic.line_type = value.isValid() && !value.isNull() ? qBound(0, value.toInt(), 7) : 0;
        break;
    case NgGraphicField::Symbol:
        graphic.symbol = value.isValid() && !value.isNull() ? qBound(0, value.toInt(), 6) : 0;
        break;
    }
    if (graphic.empty()) {
        graphics.remove(key);
    } else {
        graphics.insert(key, graphic);
    }
}

void clear_graphic(NgGraphics &graphics, const QString &key) {
    graphics.remove(key);
}

} // namespace cadcat
