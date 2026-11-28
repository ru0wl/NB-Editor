#include "DropdownPanel.h"

#include <QAction>
#include <QCheckBox>
#include <QKeySequence>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QVBoxLayout>

namespace nbeditor {

DropdownPanel::DropdownPanel(QWidget *anchor)
    : QFrame(anchor, Qt::Popup | Qt::FramelessWindowHint)
    , anchor_(anchor)
{
    setObjectName(QStringLiteral("dropPanel"));
    setAttribute(Qt::WA_NoMouseReplay);
    setFrameShape(QFrame::NoFrame);
    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(1, 1, 1, 1);
    layout_->setSpacing(0);
    setMinimumWidth(190);
}

QCheckBox *DropdownPanel::addCheck(const QString &text, bool checked, const QString &tooltip)
{
    auto *check = new QCheckBox(text, this);
    check->setObjectName(QStringLiteral("dropCheck"));
    check->setChecked(checked);
    if (!tooltip.isEmpty()) check->setToolTip(tooltip);
    layout_->addWidget(check);
    return check;
}

QPushButton *DropdownPanel::addButtonRow(const QString &text, const QString &tooltip)
{
    auto *button = new QPushButton(text, this);
    button->setObjectName(QStringLiteral("dropAction"));
    button->setFlat(true);
    button->setCursor(Qt::PointingHandCursor);
    if (!tooltip.isEmpty()) button->setToolTip(tooltip);
    layout_->addWidget(button);
    return button;
}

QPushButton *DropdownPanel::addActionRow(QAction *action, const QString &shortcutText)
{
    QString text = action->text();
    const QString shortcut = shortcutText.isEmpty() ? action->shortcut().toString(QKeySequence::NativeText) : shortcutText;
    if (!shortcut.isEmpty()) text += QStringLiteral("      ") + shortcut;
    QPushButton *button = addButtonRow(text);
    connect(button, &QPushButton::clicked, this, [this, action] {
        hide();
        action->trigger();
    });
    return button;
}

void DropdownPanel::addSeparator(const QString &title)
{
    auto *label = new QLabel(title, this);
    label->setObjectName(QStringLiteral("dropSeparator"));
    label->setFixedHeight(title.isEmpty() ? 7 : 22);
    layout_->addWidget(label);
}

void DropdownPanel::addWidget(QWidget *widget)
{
    layout_->addWidget(widget);
}

void DropdownPanel::clearRows()
{
    while (QLayoutItem *item = layout_->takeAt(0)) {
        if (QWidget *widget = item->widget()) widget->deleteLater();
        delete item;
    }
}

void DropdownPanel::popup()
{
    if (aboutToShow_) aboutToShow_();
    adjustSize();
    move(anchor_->mapToGlobal(QPoint(0, anchor_->height())));
    show();
}

DropdownButton::DropdownButton(const QString &text, QWidget *parent)
    : QToolButton(parent)
{
    setText(text);
    setObjectName(QStringLiteral("dropButton"));
    setToolButtonStyle(Qt::ToolButtonTextOnly);
    setCursor(Qt::PointingHandCursor);
    panel_ = new DropdownPanel(this);
}

void DropdownButton::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        if (panel_->isVisible()) panel_->hide();
        else panel_->popup();
        event->accept();
        return;
    }
    QToolButton::mousePressEvent(event);
}

} // namespace nbeditor
