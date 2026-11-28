#pragma once

#include "../ror/RorAnalysis.hpp"
#include "../ror/RorSchema.hpp"

#include <QColor>
#include <QString>

#include <string>

namespace nbeditor {

inline QString qs(const std::string &text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }
inline std::string stdString(const QString &text) { return text.toUtf8().toStdString(); }

// Converts a byte offset in the UTF-8 form of `line` to an index into the QString.
int charIndexFromByte(const QString &line, int byteOffset);
// Converts an index into the QString to a byte offset in its UTF-8 form.
int byteFromCharIndex(const QString &line, int charIndex);

QColor categoryColor(const QString &category);
QColor kindColor(ror::Kind kind);
QColor severityColor(ror::Severity severity);
// Colour of the X, Y and Z axes (same as the move arrows in the 3D view); invalid for other names.
QColor axisColor(const QString &name);
QString severityName(ror::Severity severity);

// Rich text for the hint bar: the signature of the section with the active
// column emphasised.
QString signatureHtml(const ror::Section &section, int activeColumn);
// Rich text describing one column (hint, unit, default, option letters).
QString columnHtml(const ror::Section &section, int columnIndex, const QString &token);
// Rich text with the section summary.
QString sectionHtml(const ror::Section &section);

// A syntactically valid example row built from the defaults of a section.
QString exampleRow(const ror::Section &section);

} // namespace nbeditor
