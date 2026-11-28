#include "DashboardRenderer.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QHash>
#include <QPainter>
#include <QRect>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include <algorithm>

namespace nbeditor {
namespace {

struct DashWidget {
    QString type;
    QRect rect;
    QString texture;
    QString caption;
    QColor textColor = QColor(255, 255, 255);
    int fontHeight = 20;
    QString align;
    QString anim;
    double minAngle = 0.0;
    QVector<DashWidget> children;
};

QRect parseRect(const QString &text)
{
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts);
    if (parts.size() < 4) return QRect();
    return QRect(parts[0].toInt(), parts[1].toInt(), parts[2].toInt(), parts[3].toInt());
}

// Reads one <Widget> element (the start element has just been read).
DashWidget readWidget(QXmlStreamReader &xml)
{
    DashWidget widget;
    widget.type = xml.attributes().value(QStringLiteral("type")).toString();
    widget.rect = parseRect(xml.attributes().value(QStringLiteral("position")).toString());
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("Widget")) {
            widget.children.push_back(readWidget(xml));
        } else if (xml.name() == QLatin1String("Property") || xml.name() == QLatin1String("UserString")) {
            const QString key = xml.attributes().value(QStringLiteral("key")).toString();
            const QString value = xml.attributes().value(QStringLiteral("value")).toString();
            if (key == QLatin1String("ImageTexture")) widget.texture = value;
            else if (key == QLatin1String("Caption")) widget.caption = value;
            else if (key == QLatin1String("FontHeight")) widget.fontHeight = value.toInt();
            else if (key == QLatin1String("TextAlign")) widget.align = value;
            else if (key == QLatin1String("anim")) widget.anim = value;
            else if (key == QLatin1String("min")) widget.minAngle = value.toDouble();
            else if (key == QLatin1String("TextColour")) {
                const QStringList rgb = value.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
                if (rgb.size() >= 3) {
                    widget.textColor = QColor(static_cast<int>(rgb[0].toDouble() * 255.0), static_cast<int>(rgb[1].toDouble() * 255.0),
                                              static_cast<int>(rgb[2].toDouble() * 255.0));
                }
            }
            xml.skipCurrentElement();
        } else {
            xml.skipCurrentElement();
        }
    }
    return widget;
}

class ImageFinder {
public:
    ImageFinder(const QString &layoutDirectory, const QStringList &roots)
        : directories_(roots)
    {
        directories_.prepend(layoutDirectory);
    }

    QString find(const QString &name)
    {
        QString normalized = name;
        normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
        for (const QString &directory : directories_) {
            if (directory.isEmpty()) continue;
            const QString candidate = QDir(directory).filePath(normalized);
            if (QFileInfo(candidate).isFile()) return candidate;
        }
        // Otherwise by file name anywhere below the folders (the mod may keep them in a subfolder).
        if (!indexed_) {
            indexed_ = true;
            for (const QString &directory : directories_) {
                if (directory.isEmpty() || !QFileInfo(directory).isDir()) continue;
                QDirIterator it(directory, QDir::Files, QDirIterator::Subdirectories);
                while (it.hasNext()) {
                    const QString path = it.next();
                    const QString key = QFileInfo(path).fileName().toLower();
                    if (!byName_.contains(key)) byName_.insert(key, path);
                }
            }
        }
        return byName_.value(QFileInfo(normalized).fileName().toLower());
    }

private:
    QStringList directories_;
    bool indexed_ = false;
    QHash<QString, QString> byName_;
};

void drawWidget(QPainter &painter, const DashWidget &widget, const QPoint &origin, ImageFinder &finder,
                QHash<QString, QImage> &cache, int *drawn, int *missing)
{
    const QRect rect(origin + widget.rect.topLeft(), widget.rect.size());
    if (!widget.texture.isEmpty()) {
        QImage image = cache.value(widget.texture);
        if (image.isNull()) {
            const QString path = finder.find(widget.texture);
            if (!path.isEmpty()) image = QImage(path);
            cache.insert(widget.texture, image);
        }
        if (image.isNull()) {
            ++*missing;
        } else {
            painter.save();
            if (widget.anim == QLatin1String("rotate")) {
                // Needles turn around the middle of their widget; at rest they sit at their minimum angle.
                painter.translate(rect.center().x(), rect.center().y());
                painter.rotate(widget.minAngle);
                painter.translate(-rect.center().x(), -rect.center().y());
            }
            painter.drawImage(QRectF(rect), image);
            painter.restore();
            ++*drawn;
        }
    }
    if (widget.type == QLatin1String("TextBox") && !widget.caption.isEmpty()) {
        QFont font;
        font.setPixelSize(std::max(6, widget.fontHeight));
        painter.setFont(font);
        painter.setPen(widget.textColor);
        int flags = Qt::AlignVCenter | Qt::AlignHCenter;
        if (widget.align.contains(QStringLiteral("Left"))) flags = (flags & ~Qt::AlignHCenter) | Qt::AlignLeft;
        if (widget.align.contains(QStringLiteral("Right"))) flags = (flags & ~Qt::AlignHCenter) | Qt::AlignRight;
        painter.drawText(QRectF(rect), flags, widget.caption);
    }
    for (const DashWidget &child : widget.children) drawWidget(painter, child, rect.topLeft(), finder, cache, drawn, missing);
}

} // namespace

QImage renderDashboardLayout(const QString &layoutPath, const QStringList &searchRoots, QString *summary)
{
    QFile file(layoutPath);
    if (!file.open(QIODevice::ReadOnly)) return QImage();
    // MyGUI's own parser is forgiving: layouts in the wild miss the space between two
    // attributes (position="0 0 67 43"name="x"), which a strict XML reader refuses.
    QString text = QString::fromUtf8(file.readAll());
    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
    static const QRegularExpression missingSpace(QStringLiteral("\"(?=[A-Za-z_][\\w.:-]*=\")"));
    text.replace(missingSpace, QStringLiteral("\" "));
    QXmlStreamReader xml(text);
    DashWidget root;
    bool found = false;
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("MyGUI")) {
            while (xml.readNextStartElement()) {
                if (xml.name() == QLatin1String("Widget") && !found) {
                    root = readWidget(xml);
                    found = true;
                } else {
                    xml.skipCurrentElement();
                }
            }
        } else {
            xml.skipCurrentElement();
        }
    }
    if (!found || xml.hasError() || root.rect.width() <= 0 || root.rect.height() <= 0) return QImage();

    const QSize size = root.rect.size().boundedTo(QSize(4096, 4096));
    QImage canvas(size, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(QColor(0, 0, 0, 0));
    ImageFinder finder(QFileInfo(layoutPath).absolutePath(), searchRoots);
    QHash<QString, QImage> cache;
    int drawn = 0;
    int missing = 0;
    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::Antialiasing, true);
    DashWidget rootAtOrigin = root;
    rootAtOrigin.rect.moveTopLeft(QPoint(0, 0));
    drawWidget(painter, rootAtOrigin, QPoint(0, 0), finder, cache, &drawn, &missing);
    painter.end();
    if (summary) *summary = QStringLiteral("%1 images drawn, %2 not found").arg(drawn).arg(missing);
    return canvas;
}

} // namespace nbeditor
