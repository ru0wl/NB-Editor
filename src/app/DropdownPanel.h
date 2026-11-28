#pragma once

#include <QFrame>
#include <QToolButton>

#include <functional>

class QAction;
class QCheckBox;
class QPushButton;
class QVBoxLayout;

namespace nbeditor {

// A drop-down list that opens exactly below its button. It is a plain popup
// widget instead of a QMenu, so it has no style dependent margins or shadows
// (the gap that menus showed below the File/Edit/View buttons) and it stays open
// while check boxes are toggled.
class DropdownPanel final : public QFrame {
public:
    explicit DropdownPanel(QWidget *anchor);

    QCheckBox *addCheck(const QString &text, bool checked, const QString &tooltip = {});
    // Row that runs the action and closes the panel. Shows the shortcut, if any.
    QPushButton *addActionRow(QAction *action, const QString &shortcutText = QString());
    QPushButton *addButtonRow(const QString &text, const QString &tooltip = {});
    void addSeparator(const QString &title = {});
    void addWidget(QWidget *widget);
    // Removes all rows (used by lists that are rebuilt from the document).
    void clearRows();

    // Called right before the panel opens, so lists can be rebuilt.
    void setAboutToShow(const std::function<void()> &callback) { aboutToShow_ = callback; }
    void popup();

private:
    std::function<void()> aboutToShow_;
    QWidget *anchor_ = nullptr;
    QVBoxLayout *layout_ = nullptr;
};

// Tool button that shows a DropdownPanel when pressed.
class DropdownButton final : public QToolButton {
public:
    explicit DropdownButton(const QString &text, QWidget *parent = nullptr);
    DropdownPanel *panel() const { return panel_; }

protected:
    void mousePressEvent(QMouseEvent *event) override;

private:
    DropdownPanel *panel_ = nullptr;
};

} // namespace nbeditor
