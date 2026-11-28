#pragma once

#include <QDialog>
#include <QHash>
#include <QString>
#include <QVector>

class QKeySequenceEdit;
class QTableWidget;

namespace nbeditor {

// One rebindable action.
struct KeyBindingRow {
    QString id;
    QString label;
    QString group;
    QString defaultKey;   // portable key text, empty = unbound
    QString currentKey;
    bool viewport = false; // single keys that work while the 3D view has the focus
};

// Lets the user change the key of every action. Returns the new keys by id.
class KeybindDialog final : public QDialog {
public:
    KeybindDialog(const QVector<KeyBindingRow> &rows, QWidget *parent = nullptr);

    QHash<QString, QString> keys() const;

private:
    void resetAll();
    bool validate();

    QVector<KeyBindingRow> rows_;
    QTableWidget *table_ = nullptr;
    QVector<QKeySequenceEdit *> editors_;
};

} // namespace nbeditor
