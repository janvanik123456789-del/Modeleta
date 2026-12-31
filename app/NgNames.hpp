#pragma once

// SPDX-License-Identifier: MIT
//
// Short display forms of persistent topological names. The kernel keeps the full name (V{F2:end(r{...})|F2:side(c2[c5,c3])|...},
// E{faceA|faceB}#k): it grows with every feature that renames a face. What the user reads in a field or a list is the same name
// without the neighbour lists and the nested closures - `F2:end & F2:side(c2) & F2:side(c5)` - and the full name stays in the
// document. Display only: never parse the short form back.

#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace cadcat {

namespace names_detail {

// The text of one face token without its bracketed neighbour lists `[...]` and its braced closures (`r{...}`, `b{...}`);
// a face of an imported body (`F1:import(26)`) is its number alone (`F1:26`).
inline QString trim_face(const QString &token) {
    QString out;
    int i = 0;
    const int n = static_cast<int>(token.size());
    const auto skip = [&token, n](int from, QChar open, QChar close) {
        int depth = 0;
        int j = from;
        for (; j < n; ++j) {
            if (token[j] == open) {
                ++depth;
            } else if (token[j] == close && --depth == 0) {
                return j + 1;
            }
        }
        return n;
    };
    while (i < n) {
        const QChar c = token[i];
        if (c == QLatin1Char('[')) {
            i = skip(i, QLatin1Char('['), QLatin1Char(']'));
        } else if (c == QLatin1Char('{') && !out.isEmpty()) {
            out.chop(1);   // the letter that named the closure (r, b)
            i = skip(i, QLatin1Char('{'), QLatin1Char('}'));
        } else {
            out += c;
            ++i;
        }
    }
    out.replace(QStringLiteral("()"), QString());   // a closure that held only lists
    static const QRegularExpression imported(QStringLiteral(":import\\((\\d+)\\)"));
    out.replace(imported, QStringLiteral(":\\1"));
    return out;
}

// Splits `text` at the `|` that stand outside any bracket.
inline QStringList split_top(const QString &text) {
    QStringList parts;
    QString current;
    int depth = 0;
    for (const QChar c : text) {
        if (c == QLatin1Char('(') || c == QLatin1Char('[') || c == QLatin1Char('{')) {
            ++depth;
        } else if (c == QLatin1Char(')') || c == QLatin1Char(']') || c == QLatin1Char('}')) {
            --depth;
        }
        if (c == QLatin1Char('|') && depth == 0) {
            parts.append(current);
            current.clear();
        } else {
            current += c;
        }
    }
    parts.append(current);
    return parts;
}

} // namespace names_detail

// `V{a|b|c}` -> `a & b & c`, `E{a|b}#2` -> `a & b #2`, a face name loses its bracketed lists; any other text is left as it is.
inline QString short_name(const QString &name) {
    const bool vertex = name.startsWith(QLatin1String("V{")) && name.endsWith(QLatin1Char('}'));
    const bool edge = name.startsWith(QLatin1String("E{"));
    if (!vertex && !edge) {
        return name.contains(QLatin1Char('[')) || name.contains(QLatin1Char('{')) || name.contains(QLatin1String(":import(")) ? names_detail::trim_face(name) : name;
    }
    const int close = static_cast<int>(name.lastIndexOf(QLatin1Char('}')));
    if (close < 2) {
        return name;
    }
    QStringList faces;
    for (const QString &part : names_detail::split_top(name.mid(2, close - 2))) {
        faces.append(names_detail::trim_face(part));
    }
    QString out = faces.join(QStringLiteral(" & "));
    const QString rest = name.mid(close + 1);   // `#k` of a split edge
    return rest.isEmpty() ? out : out + QLatin1Char(' ') + rest;
}


// A message with the long names in it (`... V{...} is gone`): every vertex or edge name in the text is shortened, the rest stays.
inline QString short_text(const QString &text) {
    if (!text.contains(QLatin1String("V{")) && !text.contains(QLatin1String("E{"))) {
        return text;
    }
    QString out;
    const int n = static_cast<int>(text.size());
    int i = 0;
    while (i < n) {
        const bool starts = (text[i] == QLatin1Char('V') || text[i] == QLatin1Char('E')) && i + 1 < n && text[i + 1] == QLatin1Char('{')
                            && (i == 0 || !text[i - 1].isLetterOrNumber());
        if (!starts) {
            out += text[i++];
            continue;
        }
        int depth = 0;
        int j = i + 1;
        for (; j < n; ++j) {
            if (text[j] == QLatin1Char('{')) {
                ++depth;
            } else if (text[j] == QLatin1Char('}') && --depth == 0) {
                ++j;
                break;
            }
        }
        if (depth != 0) {   // not closed: leave the rest as it is
            out += text.mid(i);
            break;
        }
        if (j < n && text[j] == QLatin1Char('#')) {
            ++j;
            while (j < n && text[j].isDigit()) {
                ++j;
            }
        }
        out += short_name(text.mid(i, j - i));
        i = j;
    }
    return out;
}

} // namespace cadcat
