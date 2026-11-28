#include "RorUi.h"

#include <QByteArray>
#include <QHash>
#include <QStringList>

#include <algorithm>

namespace nbeditor {

int charIndexFromByte(const QString &line, int byteOffset)
{
    if (byteOffset <= 0) return 0;
    const QByteArray utf8 = line.toUtf8();
    if (utf8.size() == line.size()) return std::min<int>(byteOffset, static_cast<int>(line.size()));
    return static_cast<int>(QString::fromUtf8(utf8.constData(), std::min<qsizetype>(byteOffset, utf8.size())).size());
}

int byteFromCharIndex(const QString &line, int charIndex)
{
    if (charIndex <= 0) return 0;
    return static_cast<int>(line.left(charIndex).toUtf8().size());
}

QColor categoryColor(const QString &category)
{
    static const QHash<QString, QColor> colors = {
        {QStringLiteral("Geometry"), QColor(95, 215, 167)},
        {QStringLiteral("Structure"), QColor(127, 179, 255)},
        {QStringLiteral("Wheels"), QColor(242, 166, 90)},
        {QStringLiteral("Engine"), QColor(239, 125, 125)},
        {QStringLiteral("Body"), QColor(199, 146, 234)},
        {QStringLiteral("Defaults"), QColor(154, 165, 184)},
        {QStringLiteral("File"), QColor(139, 213, 202)},
        {QStringLiteral("Camera"), QColor(230, 192, 123)},
        {QStringLiteral("Sound"), QColor(163, 190, 140)},
        {QStringLiteral("Aero"), QColor(136, 192, 208)},
        {QStringLiteral("Config"), QColor(208, 135, 112)},
        {QStringLiteral("Misc"), QColor(143, 155, 179)}
    };
    return colors.value(category, QColor(143, 155, 179));
}

QColor kindColor(ror::Kind kind)
{
    switch (kind) {
    case ror::Kind::Id: return QColor(95, 215, 167);
    case ror::Kind::Node:
    case ror::Kind::NodeOpt:
    case ror::Kind::NodeList: return QColor(125, 211, 168);
    case ror::Kind::Int: return QColor(122, 162, 247);
    case ror::Kind::Num: return QColor(142, 199, 255);
    case ror::Kind::Flags: return QColor(245, 184, 106);
    case ror::Kind::Enum: return QColor(196, 167, 231);
    case ror::Kind::Asset: return QColor(122, 212, 212);
    case ror::Kind::Material: return QColor(239, 159, 188);
    case ror::Kind::Text:
    case ror::Kind::Rest: return QColor(220, 227, 239);
    }
    return QColor(220, 227, 239);
}

QColor severityColor(ror::Severity severity)
{
    switch (severity) {
    case ror::Severity::Error: return QColor(255, 99, 99);
    case ror::Severity::Warning: return QColor(255, 190, 85);
    case ror::Severity::Info: return QColor(110, 170, 255);
    }
    return QColor(255, 255, 255);
}

QColor axisColor(const QString &name)
{
    const QString key = name.trimmed().toLower();
    if (key == QLatin1String("x")) return QColor(240, 98, 98);
    if (key == QLatin1String("y")) return QColor(112, 214, 112);
    if (key == QLatin1String("z")) return QColor(104, 156, 255);
    return QColor();
}

QString severityName(ror::Severity severity)
{
    switch (severity) {
    case ror::Severity::Error: return QStringLiteral("Error");
    case ror::Severity::Warning: return QStringLiteral("Warning");
    case ror::Severity::Info: return QStringLiteral("Hint");
    }
    return {};
}

QString signatureHtml(const ror::Section &section, int activeColumn)
{
    QString html = qs(section.display).toHtmlEscaped();
    if (section.cols.empty()) return html;
    html += QStringLiteral(": ");
    for (size_t i = 0; i < section.cols.size(); ++i) {
        const ror::Column &column = section.cols[i];
        const QString name = qs(column.name);
        QString piece = name.toHtmlEscaped();
        const QColor axis = axisColor(name);
        if (static_cast<int>(i) == activeColumn) piece = QStringLiteral("<b style=\"color:#ffd479\">%1</b>").arg(piece);
        else if (axis.isValid()) piece = QStringLiteral("<span style=\"color:%1\">%2</span>").arg(axis.name(), piece);
        if (column.optional) piece = QStringLiteral("[%1]").arg(piece);
        if (i) html += QStringLiteral(", ");
        html += piece;
    }
    return html;
}

QString sectionHtml(const ror::Section &section)
{
    return QStringLiteral("<b>%1</b> <span style=\"color:#8e9bb3\">(%2)</span><br>%3")
        .arg(qs(section.display).toHtmlEscaped(), qs(section.category).toHtmlEscaped(),
             qs(section.summary).toHtmlEscaped());
}

QString columnHtml(const ror::Section &section, int columnIndex, const QString &token)
{
    if (columnIndex < 0 || columnIndex >= static_cast<int>(section.cols.size())) return sectionHtml(section);
    const ror::Column &column = section.cols[static_cast<size_t>(columnIndex)];
    const QColor axis = axisColor(qs(column.name));
    const QString columnName = axis.isValid()
        ? QStringLiteral("<span style=\"color:%1\">%2</span>").arg(axis.name(), qs(column.name).toHtmlEscaped())
        : qs(column.name).toHtmlEscaped();
    QString html = QStringLiteral("<b>%1 › %2</b>").arg(qs(section.display).toHtmlEscaped(), columnName);
    QStringList facts;
    if (!column.unit.empty()) facts << qs(column.unit).toHtmlEscaped();
    if (column.optional) facts << QStringLiteral("optional");
    if (!column.def.empty()) facts << QStringLiteral("default %1").arg(qs(column.def).toHtmlEscaped());
    if (!facts.isEmpty()) html += QStringLiteral(" <span style=\"color:#8e9bb3\">(%1)</span>").arg(facts.join(QStringLiteral(", ")));
    html += QStringLiteral("<br>") + qs(column.hint).toHtmlEscaped();
    if (!column.rec.empty()) html += QStringLiteral("<br><i>%1</i>").arg(qs(column.rec).toHtmlEscaped());
    if (!column.opts.empty()) {
        html += QStringLiteral("<br>");
        for (const ror::Option &option : column.opts) {
            const bool used = column.kind == ror::Kind::Flags ? token.contains(qs(option.key)) : token == qs(option.key);
            const QString line = QStringLiteral("<b>%1</b> = %2").arg(qs(option.key).toHtmlEscaped(), qs(option.text).toHtmlEscaped());
            html += used ? QStringLiteral("<span style=\"color:#ffd479\">%1</span><br>").arg(line)
                         : QStringLiteral("%1<br>").arg(line);
        }
    }
    return html;
}

QString exampleRow(const ror::Section &section)
{
    QStringList values;
    for (const ror::Column &column : section.cols) {
        if (column.optional) break;
        QString value = qs(column.def);
        if (value.isEmpty()) {
            switch (column.kind) {
            case ror::Kind::Id: value = QStringLiteral("0"); break;
            case ror::Kind::Node:
            case ror::Kind::NodeOpt: value = QStringLiteral("0"); break;
            case ror::Kind::NodeList: value = QStringLiteral("0, 1"); break;
            case ror::Kind::Int:
            case ror::Kind::Num: value = QStringLiteral("0"); break;
            case ror::Kind::Enum: value = column.opts.empty() ? QStringLiteral("0") : qs(column.opts.front().key); break;
            case ror::Kind::Flags: value = QStringLiteral("-"); break;
            case ror::Kind::Asset: value = QStringLiteral("name.mesh"); break;
            case ror::Kind::Material: value = QStringLiteral("tracks/semi"); break;
            case ror::Kind::Text: value = qs(column.name); break;
            case ror::Kind::Rest: value = QStringLiteral("0"); break;
            }
        }
        values << value;
    }
    return values.join(QStringLiteral(", "));
}

} // namespace nbeditor
