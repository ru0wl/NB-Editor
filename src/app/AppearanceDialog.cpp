#include "AppearanceDialog.h"

#include <QColorDialog>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTabWidget>
#include <QVBoxLayout>

namespace nbeditor {
namespace {

QString swatchStyle(const QColor &color)
{
    return QStringLiteral("background-color: rgba(%1, %2, %3, %4); border: 1px solid #6b7584; min-width: 54px; min-height: 18px;")
        .arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha());
}

QString beamTypeLabel(const QString &type)
{
    if (type == QLatin1String("invisible")) return QStringLiteral("invisible beams (i)");
    if (type == QLatin1String("selected")) return QStringLiteral("selected beams");
    return type;
}

QString nodeKindLabel(const QString &kind)
{
    if (kind == QLatin1String("node")) return QStringLiteral("normal node");
    if (kind == QLatin1String("selected")) return QStringLiteral("selected node");
    if (kind == QLatin1String("loaded")) return QStringLiteral("loaded node (l)");
    if (kind == QLatin1String("hook")) return QStringLiteral("hook node (h)");
    if (kind == QLatin1String("exhaust")) return QStringLiteral("exhaust node (x, y)");
    if (kind == QLatin1String("nocontact")) return QStringLiteral("no ground contact (c)");
    if (kind == QLatin1String("buoyancy")) return QStringLiteral("extra buoyancy (b)");
    if (kind == QLatin1String("terrain")) return QStringLiteral("terrain edit (e)");
    return kind;
}

QSlider *percentSlider(QWidget *parent, int minimum, int maximum, int value)
{
    auto *slider = new QSlider(Qt::Horizontal, parent);
    slider->setRange(minimum, maximum);
    slider->setValue(value);
    return slider;
}

} // namespace

AppearanceDialog::AppearanceDialog(const Viewport3D::Appearance &initial, QWidget *parent)
    : QDialog(parent)
    , appearance_(initial)
{
    setWindowTitle(QStringLiteral("Appearance"));
    resize(520, 620);
    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    tabs->addTab(buildBeamsTab(), QStringLiteral("Beams"));
    tabs->addTab(buildNodesTab(), QStringLiteral("Nodes"));
    tabs->addTab(buildMarkersTab(), QStringLiteral("Node markers"));
    layout->addWidget(tabs, 1);

    auto *buttons = new QHBoxLayout;
    auto *resetButton = new QPushButton(QStringLiteral("Reset to defaults"), this);
    auto *closeButton = new QPushButton(QStringLiteral("Close"), this);
    buttons->addWidget(resetButton);
    buttons->addStretch(1);
    buttons->addWidget(closeButton);
    layout->addLayout(buttons);
    connect(resetButton, &QPushButton::clicked, this, [this] { reset(); });
    connect(closeButton, &QPushButton::clicked, this, [this] { close(); });
}

QPushButton *AppearanceDialog::colorButton(const QColor &color, const std::function<void(const QColor &)> &assign, const QString &title)
{
    auto *button = new QPushButton(this);
    button->setStyleSheet(swatchStyle(color));
    button->setToolTip(QStringLiteral("Click to choose a colour (the alpha channel sets transparency)"));
    connect(button, &QPushButton::clicked, this, [this, button, assign, title] {
        const QColor current = QColor(button->property("nbColor").toString());
        const QColor chosen = QColorDialog::getColor(current.isValid() ? current : QColor(255, 255, 255), this, title,
                                                     QColorDialog::ShowAlphaChannel);
        if (!chosen.isValid()) return;
        button->setProperty("nbColor", chosen.name(QColor::HexArgb));
        button->setStyleSheet(swatchStyle(chosen));
        assign(chosen);
        changed();
    });
    button->setProperty("nbColor", color.name(QColor::HexArgb));
    return button;
}

QWidget *AppearanceDialog::buildBeamsTab()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    auto *top = new QGridLayout;
    beamOpacity_ = percentSlider(page, 5, 100, static_cast<int>(appearance_.beamOpacity * 100.0));
    beamWidth_ = percentSlider(page, 40, 400, static_cast<int>(appearance_.beamWidth * 100.0));
    top->addWidget(new QLabel(QStringLiteral("Opacity of all beams"), page), 0, 0);
    top->addWidget(beamOpacity_, 0, 1);
    top->addWidget(new QLabel(QStringLiteral("Thickness of all beams"), page), 1, 0);
    top->addWidget(beamWidth_, 1, 1);
    top->setColumnStretch(1, 1);
    layout->addLayout(top);
    connect(beamOpacity_, &QSlider::valueChanged, this, [this](int value) { appearance_.beamOpacity = value / 100.0; changed(); });
    connect(beamWidth_, &QSlider::valueChanged, this, [this](int value) { appearance_.beamWidth = value / 100.0; changed(); });

    auto *hint = new QLabel(QStringLiteral("Per type: colour and an exact width in pixels (0 = use the thickness above)."), page);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    auto *inner = new QWidget(scroll);
    auto *grid = new QGridLayout(inner);
    int row = 0;
    for (const QString &type : Viewport3D::beamTypeNames()) {
        grid->addWidget(new QLabel(beamTypeLabel(type), inner), row, 0);
        QPushButton *button = colorButton(appearance_.beamColors.value(type), [this, type](const QColor &color) {
            appearance_.beamColors.insert(type, color);
        }, beamTypeLabel(type));
        beamColorButtons_.insert(type, button);
        grid->addWidget(button, row, 1);
        auto *width = new QDoubleSpinBox(inner);
        width->setRange(0.0, 14.0);
        width->setSingleStep(0.5);
        width->setDecimals(1);
        width->setSpecialValueText(QStringLiteral("global"));
        width->setValue(appearance_.beamWidths.value(type, 0.0));
        connect(width, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, type](double value) {
            if (value <= 0.0) appearance_.beamWidths.remove(type);
            else appearance_.beamWidths.insert(type, value);
            changed();
        });
        beamWidthSpins_.insert(type, width);
        grid->addWidget(width, row, 2);
        ++row;
    }
    grid->setRowStretch(row, 1);
    scroll->setWidget(inner);
    layout->addWidget(scroll, 1);
    return page;
}

QWidget *AppearanceDialog::buildNodesTab()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    auto *top = new QGridLayout;
    nodeSize_ = percentSlider(page, 40, 400, static_cast<int>(appearance_.nodeSize * 100.0));
    nodeOpacity_ = percentSlider(page, 5, 100, static_cast<int>(appearance_.nodeOpacity * 100.0));
    top->addWidget(new QLabel(QStringLiteral("Size of nodes and markers"), page), 0, 0);
    top->addWidget(nodeSize_, 0, 1);
    top->addWidget(new QLabel(QStringLiteral("Opacity of nodes and markers"), page), 1, 0);
    top->addWidget(nodeOpacity_, 1, 1);
    top->setColumnStretch(1, 1);
    layout->addLayout(top);
    connect(nodeSize_, &QSlider::valueChanged, this, [this](int value) { appearance_.nodeSize = value / 100.0; changed(); });
    connect(nodeOpacity_, &QSlider::valueChanged, this, [this](int value) { appearance_.nodeOpacity = value / 100.0; changed(); });

    auto *grid = new QGridLayout;
    int row = 0;
    for (const QString &kind : Viewport3D::nodeKindNames()) {
        grid->addWidget(new QLabel(nodeKindLabel(kind), page), row, 0);
        QPushButton *button = colorButton(appearance_.nodeColors.value(kind), [this, kind](const QColor &color) {
            appearance_.nodeColors.insert(kind, color);
        }, nodeKindLabel(kind));
        nodeColorButtons_.insert(kind, button);
        grid->addWidget(button, row, 1);
        ++row;
    }
    layout->addLayout(grid);
    layout->addStretch(1);
    return page;
}

QWidget *AppearanceDialog::buildMarkersTab()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    auto *grid = new QGridLayout;
    int row = 0;
    for (const QString &section : Viewport3D::markerTypeNames()) {
        grid->addWidget(new QLabel(section, page), row, 0);
        QPushButton *button = colorButton(appearance_.markerColors.value(section), [this, section](const QColor &color) {
            appearance_.markerColors.insert(section, color);
        }, section);
        markerColorButtons_.insert(section, button);
        grid->addWidget(button, row, 1);
        ++row;
    }
    layout->addLayout(grid);
    layout->addStretch(1);
    return page;
}

void AppearanceDialog::changed()
{
    if (onChanged) onChanged(appearance_);
}

void AppearanceDialog::refreshControls()
{
    beamOpacity_->setValue(static_cast<int>(appearance_.beamOpacity * 100.0));
    beamWidth_->setValue(static_cast<int>(appearance_.beamWidth * 100.0));
    nodeSize_->setValue(static_cast<int>(appearance_.nodeSize * 100.0));
    nodeOpacity_->setValue(static_cast<int>(appearance_.nodeOpacity * 100.0));
    const auto paint = [](QPushButton *button, const QColor &color) {
        button->setProperty("nbColor", color.name(QColor::HexArgb));
        button->setStyleSheet(swatchStyle(color));
    };
    for (auto it = beamColorButtons_.cbegin(); it != beamColorButtons_.cend(); ++it) paint(it.value(), appearance_.beamColors.value(it.key()));
    for (auto it = nodeColorButtons_.cbegin(); it != nodeColorButtons_.cend(); ++it) paint(it.value(), appearance_.nodeColors.value(it.key()));
    for (auto it = markerColorButtons_.cbegin(); it != markerColorButtons_.cend(); ++it) paint(it.value(), appearance_.markerColors.value(it.key()));
    for (auto it = beamWidthSpins_.cbegin(); it != beamWidthSpins_.cend(); ++it) it.value()->setValue(appearance_.beamWidths.value(it.key(), 0.0));
}

void AppearanceDialog::reset()
{
    appearance_ = Viewport3D::defaultAppearance();
    refreshControls();
    changed();
}

} // namespace nbeditor
