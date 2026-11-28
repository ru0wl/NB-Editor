#pragma once

#include "../ror/RorAnalysis.hpp"
#include "../ror/RorSchema.hpp"

#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace nbeditor {

// A line to add to the truck file.
struct RowInsert {
    QString section;          // section keyword, for example "beams"
    QString row;              // text after the keyword (empty for keyword-only sections)
    QString parentSection;    // block to create first when the section is missing (cab -> submesh)
    bool atCursor = false;    // directives are placed at the caret instead of a section
};

// Editor widgets for the columns of one section. The node columns are filled by
// clicking nodes in the 3D view; everything else has a field, a hint and, where
// RoR defines them, option letters or presets.
class SectionForm final : public QWidget {
    Q_OBJECT
public:
    explicit SectionForm(const ror::Section &section, QWidget *parent = nullptr);

    const ror::Section &section() const { return section_; }
    // Row text built from the fields (without the section keyword).
    QString rowText() const;
    QString fieldText(const QString &columnName) const;
    void setFieldText(const QString &columnName, const QString &text);
    void hideColumns(const QStringList &columnNames);
    void resetValues();

    // Node slots (node columns that have to be picked).
    int pickSlotCount() const;
    QStringList picks() const;
    // Fills the active or the first empty required slot. Returns true once every
    // required slot holds a node.
    bool applyPick(const QString &nodeId);
    bool allRequiredPicked() const;
    void clearPicks(bool keepFirst);
    QString lastPick() const;
    void setPickCallbackActive(int slot);

signals:
    void valuesChanged();

private:
    struct Field {
        int column = 0;
        ror::Kind kind = ror::Kind::Text;
        bool required = false;
        QLineEdit *edit = nullptr;
        QComboBox *combo = nullptr;
        QVector<QCheckBox *> flags;
        QPushButton *pickButton = nullptr;
        QWidget *rowWidgets[3] = {nullptr, nullptr, nullptr}; // label, editor, hint
    };

    QWidget *createEditor(const ror::Column &column, Field *field);
    QString valueOf(const Field &field) const;
    void setValue(Field &field, const QString &text);
    int firstEmptyRequiredSlot() const;
    void refreshPickButtons();

    const ror::Section &section_;
    QGridLayout *grid_ = nullptr;
    QVector<Field> fields_;
    QVector<int> slotFields_;   // indices into fields_ of node columns
    int activeSlot_ = -1;
};

class EngineWizard;

// Palette for adding parts: choose a section, set its parameters, then click
// nodes (beams, shocks, wheels, triangles, props ...) or empty space (nodes) in
// the 3D view. Rows are handed to the main window, which inserts them into the
// source as one undo step.
class PartsPanel final : public QWidget {
    Q_OBJECT
public:
    explicit PartsPanel(QWidget *parent = nullptr);

    void setAnalysis(const ror::Analysis *analysis);
    void setDocumentOpen(bool open);
    void selectSection(const QString &name);

    // From the 3D view.
    void handleNodePicked(const QString &nodeId);
    void handleNodePlaced(double x, double y, double z);
    void handleCancel();
    void stopTool();
    void setActivePlaneAxis(int axis);

signals:
    // tool: 0 = select, 1 = place nodes, 2 = pick nodes
    void toolChanged(int tool, const QString &prompt);
    void pendingPicksChanged(const QStringList &nodeIds);
    void insertRequested(const QVector<RowInsert> &rows, const QString &label);
    void placementChanged(double snap, double planeX, double planeY, double planeZ);

private:
    void buildTree();
    void showSection(const ror::Section *section);
    void buildShockHelper(SectionForm *form);
    void commitFormRow();
    void updatePrompt();
    void emitPlacement();
    void filterTree(const QString &text);

    const ror::Analysis *analysis_ = nullptr;
    bool documentOpen_ = false;
    const ror::Section *current_ = nullptr;

    QLineEdit *filter_ = nullptr;
    QTreeWidget *tree_ = nullptr;
    QVBoxLayout *formHost_ = nullptr;
    QWidget *formContainer_ = nullptr;
    SectionForm *form_ = nullptr;
    EngineWizard *engine_ = nullptr;
    QLabel *title_ = nullptr;
    QLabel *summary_ = nullptr;
    QLabel *promptLabel_ = nullptr;
    QCheckBox *autoAdd_ = nullptr;
    QCheckBox *chain_ = nullptr;
    QCheckBox *mirror_ = nullptr;
    QPushButton *addButton_ = nullptr;
    QPushButton *stopButton_ = nullptr;
    QWidget *placementBox_ = nullptr;
    QComboBox *snap_ = nullptr;
    QLineEdit *plane_[3] = {nullptr, nullptr, nullptr};
    QLabel *planeHint_ = nullptr;
    int activeAxis_ = 2;
    bool building_ = false;
};

} // namespace nbeditor
