// SPDX-License-Identifier: MIT
//
// The fonts of a drawing's texts (Modeleta): the model's names, the families Qt knows them by and what the editor shows. They
// are the fonts of the program (SIL OFL or Apache), the files in `fonts/` beside it, which the kernel embeds in a PDF.
#pragma once

#include <QString>

namespace mitcad {

struct TextFontDef {
  const char* id;     // the model's `font`
  const char* family; // the family Qt finds in the loaded files
  const char* label;  // what the editor shows
};

inline constexpr TextFontDef kTextFonts[] = {
    {"sans", "Liberation Sans", "Sans serif"},
    {"serif", "Liberation Serif", "Serif"},
    {"mono", "Liberation Mono", "Monospace"},
    {"droid", "Droid Sans", "Droid Sans"},
    {"noto", "Noto Sans", "Noto Sans"},
    {"noto_serif", "Noto Serif", "Noto Serif"},
    {"noto_mono", "Noto Sans Mono", "Noto Sans Mono"},
    {"roboto", "Roboto", "Roboto"},
    {"plex", "IBM Plex Sans", "IBM Plex Sans"},
    {"plex_mono", "IBM Plex Mono", "IBM Plex Mono"},
    {"stix", "STIX Two Math", "STIX Two Math"},
    {"stroke", "Modeleta Stroke", "Modeleta Stroke"},
};

inline QString textFontFamily(const QString& id) {
  for (const TextFontDef& font : kTextFonts) {
    if (id == QLatin1String(font.id)) {
      return QString::fromLatin1(font.family);
    }
  }
  return QStringLiteral("Liberation Sans");
}

inline QString textFontId(const QString& family) {
  for (const TextFontDef& font : kTextFonts) {
    if (family == QLatin1String(font.family)) {
      return QString::fromLatin1(font.id);
    }
  }
  return QStringLiteral("sans");
}

} // namespace mitcad
