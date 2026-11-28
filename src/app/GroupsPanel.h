#pragma once

#include "../ror/RorEdit.hpp"

#include <QColor>
#include <QVector>
#include <QWidget>

#include <vector>

class QListWidget;
class QListWidgetItem;
class QPushButton;
class QCheckBox;

namespace nbeditor {

// List of selection groups. The groups themselves live in comments of the truck
// file; this panel only edits the list and asks the main window to apply the
// operations that need the 3D selection.
class GroupsPanel final : public QWidget {
    Q_OBJECT
public:
    explicit GroupsPanel(QWidget *parent = nullptr);

    // Replaces the list (after the file was parsed). Does not emit signals.
    void setGroups(const std::vector<ror::Group> &groups);
    // True while the group is shown. An unchecked group is hidden in the 3D view
    // together with its nodes and beams.
    bool isVisibleGroup(int index) const;
    bool highlightEnabled() const;
    bool includeTriangles() const;
    static QColor defaultColor(int index);

signals:
    void newGroupRequested(const QString &name);
    void addSelectionRequested(int index);
    void removeSelectionRequested(int index);
    void selectRequested(int index);
    void renameRequested(int index, const QString &name);
    void colorRequested(int index, const QColor &color);
    void deleteRequested(int index);
    void visibilityChanged();

private:
    int currentIndex() const;

    QListWidget *list_ = nullptr;
    QCheckBox *triangles_ = nullptr;
    QCheckBox *highlight_ = nullptr;
    std::vector<ror::Group> groups_;
    bool loading_ = false;
};

} // namespace nbeditor
