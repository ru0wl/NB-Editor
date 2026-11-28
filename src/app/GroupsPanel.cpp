#include "GroupsPanel.h"
#include "RorUi.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QIcon>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace nbeditor {

GroupsPanel::GroupsPanel(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    auto *intro = new QLabel(QStringLiteral(
        "Select nodes and beams in the 3D view (double click a node to take its beams, Ctrl adds, Shift+drag boxes), "
        "then make a group. Groups are stored in the truck file as ;@group comments, which RoR ignores. "
        "Untick a group to hide its nodes and beams in the 3D view."), this);
    intro->setObjectName(QStringLiteral("formHint"));
    intro->setWordWrap(true);
    layout->addWidget(intro);

    list_ = new QListWidget(this);
    layout->addWidget(list_, 1);

    triangles_ = new QCheckBox(QStringLiteral("Include cab triangles whose corners are all selected"), this);
    triangles_->setChecked(true);
    layout->addWidget(triangles_);
    highlight_ = new QCheckBox(QStringLiteral("Colour the members of visible groups"), this);
    highlight_->setChecked(true);
    layout->addWidget(highlight_);
    connect(highlight_, &QCheckBox::toggled, this, [this](bool) { emit visibilityChanged(); });

    const auto addButton = [&](const QString &text, const QString &tip, const std::function<void()> &action) {
        auto *button = new QPushButton(text, this);
        button->setToolTip(tip);
        connect(button, &QPushButton::clicked, this, [action] { action(); });
        return button;
    };
    auto *row1 = new QHBoxLayout;
    row1->addWidget(addButton(QStringLiteral("New from selection"), QStringLiteral("Create a group from the selected nodes, beams and triangles"), [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("New group"), QStringLiteral("Group name:"),
                                                   QLineEdit::Normal, QStringLiteral("Group %1").arg(groups_.size() + 1), &ok).trimmed();
        if (ok && !name.isEmpty()) emit newGroupRequested(name);
    }));
    row1->addWidget(addButton(QStringLiteral("Select"), QStringLiteral("Select everything in the group"), [this] {
        if (currentIndex() >= 0) emit selectRequested(currentIndex());
    }));
    layout->addLayout(row1);
    auto *row2 = new QHBoxLayout;
    row2->addWidget(addButton(QStringLiteral("Add selection"), QStringLiteral("Add the current selection to the group"), [this] {
        if (currentIndex() >= 0) emit addSelectionRequested(currentIndex());
    }));
    row2->addWidget(addButton(QStringLiteral("Remove selection"), QStringLiteral("Remove the current selection from the group"), [this] {
        if (currentIndex() >= 0) emit removeSelectionRequested(currentIndex());
    }));
    layout->addLayout(row2);
    auto *row3 = new QHBoxLayout;
    row3->addWidget(addButton(QStringLiteral("Rename"), QString(), [this] {
        const int index = currentIndex();
        if (index < 0) return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("Rename group"), QStringLiteral("Group name:"),
                                                   QLineEdit::Normal, qs(groups_[static_cast<size_t>(index)].name), &ok).trimmed();
        if (ok && !name.isEmpty()) emit renameRequested(index, name);
    }));
    row3->addWidget(addButton(QStringLiteral("Color…"), QString(), [this] {
        const int index = currentIndex();
        if (index < 0) return;
        const QColor current(qs(groups_[static_cast<size_t>(index)].color));
        const QColor color = QColorDialog::getColor(current.isValid() ? current : defaultColor(index), this, QStringLiteral("Group color"));
        if (color.isValid()) emit colorRequested(index, color);
    }));
    row3->addWidget(addButton(QStringLiteral("Delete"), QString(), [this] {
        if (currentIndex() >= 0) emit deleteRequested(currentIndex());
    }));
    layout->addLayout(row3);
    auto *row4 = new QHBoxLayout;
    row4->addWidget(addButton(QStringLiteral("Show all"), QStringLiteral("Show every group"), [this] {
        loading_ = true;
        for (int i = 0; i < list_->count(); ++i) list_->item(i)->setCheckState(Qt::Checked);
        loading_ = false;
        emit visibilityChanged();
    }));
    row4->addWidget(addButton(QStringLiteral("Hide others"), QStringLiteral("Show only the selected group"), [this] {
        const int keep = currentIndex();
        if (keep < 0) return;
        loading_ = true;
        for (int i = 0; i < list_->count(); ++i) list_->item(i)->setCheckState(i == keep ? Qt::Checked : Qt::Unchecked);
        loading_ = false;
        emit visibilityChanged();
    }));
    layout->addLayout(row4);

    connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem *) {
        if (!loading_) emit visibilityChanged();
    });
    connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        if (currentIndex() >= 0) emit selectRequested(currentIndex());
    });
}

QColor GroupsPanel::defaultColor(int index)
{
    static const QColor palette[] = {
        QColor(255, 160, 60), QColor(80, 210, 255), QColor(255, 90, 170), QColor(140, 230, 90),
        QColor(255, 225, 80), QColor(170, 130, 255), QColor(255, 100, 90), QColor(90, 160, 255)
    };
    return palette[static_cast<size_t>(std::max(0, index)) % (sizeof(palette) / sizeof(palette[0]))];
}

int GroupsPanel::currentIndex() const
{
    return list_->currentRow();
}

bool GroupsPanel::highlightEnabled() const
{
    return highlight_->isChecked();
}

bool GroupsPanel::includeTriangles() const
{
    return triangles_->isChecked();
}

bool GroupsPanel::isVisibleGroup(int index) const
{
    if (index < 0 || index >= list_->count()) return true;
    return list_->item(index)->checkState() == Qt::Checked;
}

void GroupsPanel::setGroups(const std::vector<ror::Group> &groups)
{
    loading_ = true;
    const int previous = list_->currentRow();
    QVector<bool> visibility;
    for (int i = 0; i < list_->count(); ++i) visibility.push_back(list_->item(i)->checkState() == Qt::Checked);
    groups_ = groups;
    list_->clear();
    for (size_t i = 0; i < groups_.size(); ++i) {
        const ror::Group &group = groups_[i];
        auto *item = new QListWidgetItem(QStringLiteral("%1  —  %2 nodes, %3 beams, %4 triangles")
                                             .arg(qs(group.name)).arg(group.nodes.size()).arg(group.beams.size())
                                             .arg(group.triangles.size()));
        QColor color(qs(group.color));
        if (!color.isValid()) color = defaultColor(static_cast<int>(i));
        QPixmap swatch(14, 14);
        swatch.fill(color);
        item->setIcon(QIcon(swatch));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool shown = static_cast<int>(i) < visibility.size() ? visibility[static_cast<int>(i)] : true;
        item->setCheckState(shown ? Qt::Checked : Qt::Unchecked);
        list_->addItem(item);
    }
    if (previous >= 0 && previous < list_->count()) list_->setCurrentRow(previous);
    loading_ = false;
}

} // namespace nbeditor
