#include "KeybindDialog.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QKeySequence>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace nbeditor {

KeybindDialog::KeybindDialog(const QVector<KeyBindingRow> &rows, QWidget *parent)
    : QDialog(parent)
    , rows_(rows)
{
    setWindowTitle(QStringLiteral("Keyboard shortcuts"));
    resize(680, 660);
    auto *layout = new QVBoxLayout(this);
    auto *hint = new QLabel(QStringLiteral(
        "Click a shortcut and press the new keys. Single keys marked (3D view) work while the 3D view has the focus; "
        "the other shortcuts work everywhere. Clear a field to remove the shortcut."), this);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    table_ = new QTableWidget(static_cast<int>(rows_.size()), 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Group"), QStringLiteral("Action"), QStringLiteral("Shortcut"), QString()});
    table_->horizontalHeader()->setStretchLastSection(false);
    table_->setColumnWidth(0, 110);
    table_->setColumnWidth(1, 250);
    table_->setColumnWidth(2, 170);
    table_->setColumnWidth(3, 70);
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    for (int i = 0; i < rows_.size(); ++i) {
        const KeyBindingRow &row = rows_[i];
        table_->setItem(i, 0, new QTableWidgetItem(row.group + (row.viewport ? QStringLiteral(" (3D view)") : QString())));
        table_->setItem(i, 1, new QTableWidgetItem(row.label));
        auto *editor = new QKeySequenceEdit(QKeySequence(row.currentKey, QKeySequence::PortableText), table_);
        connect(editor, &QKeySequenceEdit::keySequenceChanged, this, [editor](const QKeySequence &sequence) {
            // One key or key combination per action.
            if (sequence.count() > 1) editor->setKeySequence(QKeySequence(sequence[0]));
        });
        table_->setCellWidget(i, 2, editor);
        editors_.push_back(editor);
        auto *reset = new QPushButton(QStringLiteral("Default"), table_);
        reset->setToolTip(QStringLiteral("Restore the default shortcut"));
        connect(reset, &QPushButton::clicked, this, [editor, row] {
            editor->setKeySequence(QKeySequence(row.defaultKey, QKeySequence::PortableText));
        });
        table_->setCellWidget(i, 3, reset);
    }
    layout->addWidget(table_, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    QPushButton *resetAllButton = buttons->addButton(QStringLiteral("Reset all"), QDialogButtonBox::ResetRole);
    connect(resetAllButton, &QPushButton::clicked, this, [this] { resetAll(); });
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (validate()) accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, [this] { reject(); });
    layout->addWidget(buttons);
}

void KeybindDialog::resetAll()
{
    for (int i = 0; i < rows_.size(); ++i) {
        editors_[i]->setKeySequence(QKeySequence(rows_[i].defaultKey, QKeySequence::PortableText));
    }
}

QHash<QString, QString> KeybindDialog::keys() const
{
    QHash<QString, QString> result;
    for (int i = 0; i < rows_.size(); ++i) {
        result.insert(rows_[i].id, editors_[i]->keySequence().toString(QKeySequence::PortableText));
    }
    return result;
}

bool KeybindDialog::validate()
{
    // Two actions of the same kind must not share a key.
    QHash<QString, QString> seen; // scope + key -> label
    for (int i = 0; i < rows_.size(); ++i) {
        const QString key = editors_[i]->keySequence().toString(QKeySequence::PortableText);
        if (key.isEmpty()) continue;
        const QString scope = rows_[i].viewport ? QStringLiteral("v:") : QStringLiteral("a:");
        const auto it = seen.constFind(scope + key);
        if (it != seen.constEnd()) {
            QMessageBox::warning(this, QStringLiteral("Keyboard shortcuts"),
                QStringLiteral("“%1” is used by both “%2” and “%3”.").arg(key, it.value(), rows_[i].label));
            return false;
        }
        seen.insert(scope + key, rows_[i].label);
    }
    return true;
}

} // namespace nbeditor
