// SPDX-License-Identifier: MIT
#include "NgStepNames.hpp"

#include <QFile>
#include <QRegularExpression>
#include <QVector>

namespace cadcat {
namespace {

struct Entity {
    QString type;
    QString args;
};

// The ids written as #12 in the text, in order.
QVector<int> refs_of(const QString &text) {
    QVector<int> ids;
    static const QRegularExpression ref(QStringLiteral("#(\\d+)"));
    auto it = ref.globalMatch(text);
    while (it.hasNext()) {
        ids.append(it.next().captured(1).toInt());
    }
    return ids;
}

// The first quoted string of the arguments ('' inside is a quote).
QString first_string(const QString &args) {
    const int open = args.indexOf(QLatin1Char('\''));
    if (open < 0) {
        return QString();
    }
    QString value;
    for (int i = open + 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1Char('\'')) {
            if (i + 1 < args.size() && args.at(i + 1) == QLatin1Char('\'')) {
                value += QLatin1Char('\'');
                ++i;
                continue;
            }
            break;
        }
        value += args.at(i);
    }
    return value;
}

} // namespace

QHash<QString, QStringList> step_solid_names_of(const QString &text) {
    // Entities: `#12=TYPE(args);`, over several lines. Complex entities (`#5=(A() B())`) carry nothing here.
    QHash<int, Entity> entities;
    static const QRegularExpression head(QStringLiteral("^#(\\d+)\\s*=\\s*([A-Za-z_0-9]+)\\s*\\((.*)\\)\\s*$"),
                                         QRegularExpression::DotMatchesEverythingOption);
    const int data = text.indexOf(QStringLiteral("DATA;"));
    const QStringList statements = text.mid(data < 0 ? 0 : data).split(QLatin1Char(';'));
    for (const QString &statement : statements) {
        const auto match = head.match(statement.trimmed());
        if (match.hasMatch()) {
            entities.insert(match.captured(1).toInt(), {match.captured(2).toUpper(), match.captured(3)});
        }
    }

    // The solids a representation lists as items: `('NONE',(#30),#23)`.
    const auto solids_of = [&entities](int representation) {
        QStringList names;
        const Entity entity = entities.value(representation);
        const int open = entity.args.indexOf(QLatin1Char('('));
        if (open < 0) {
            return names;
        }
        const int close = entity.args.indexOf(QLatin1Char(')'), open);
        for (const int id : refs_of(entity.args.mid(open, close - open))) {
            const Entity item = entities.value(id);
            if (item.type == QLatin1String("MANIFOLD_SOLID_BREP") || item.type == QLatin1String("BREP_WITH_VOIDS")) {
                names.append(first_string(item.args));
            }
        }
        return names;
    };

    // Which representations are one shape: the relationships name two of them.
    QHash<int, QVector<int>> partners;
    for (auto it = entities.cbegin(); it != entities.cend(); ++it) {
        if (it->type == QLatin1String("SHAPE_REPRESENTATION_RELATIONSHIP")) {
            const QVector<int> ids = refs_of(it->args);
            if (ids.size() >= 2) {
                partners[ids.at(0)].append(ids.at(1));
                partners[ids.at(1)].append(ids.at(0));
            }
        }
    }

    QHash<QString, QStringList> result;
    for (auto it = entities.cbegin(); it != entities.cend(); ++it) {
        if (it->type != QLatin1String("SHAPE_DEFINITION_REPRESENTATION")) {
            continue;
        }
        const QVector<int> ids = refs_of(it->args);   // the product definition's shape, the representation
        if (ids.size() < 2) {
            continue;
        }
        // shape -> product definition -> formation -> product
        const QVector<int> definition = refs_of(entities.value(ids.at(0)).args);
        if (definition.isEmpty()) {
            continue;
        }
        const QVector<int> formation = refs_of(entities.value(definition.first()).args);
        if (formation.isEmpty()) {
            continue;
        }
        const QVector<int> product = refs_of(entities.value(formation.first()).args);
        if (product.isEmpty()) {
            continue;
        }
        const QString product_name = first_string(entities.value(product.first()).args);
        QStringList names = solids_of(ids.at(1));
        for (const int other : partners.value(ids.at(1))) {
            names += solids_of(other);
        }
        names.removeAll(QString());
        if (!product_name.isEmpty() && !names.isEmpty()) {
            result.insert(product_name, names);
        }
    }
    return result;
}

QHash<QString, QStringList> step_solid_names(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return step_solid_names_of(QString::fromLatin1(file.readAll()));
}

} // namespace cadcat
