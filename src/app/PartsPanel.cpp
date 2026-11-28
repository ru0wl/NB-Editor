#include "PartsPanel.h"

#include <QDebug>
#include "RorUi.h"

#include "../ror/RorCalc.hpp"
#include "../ror/RorEdit.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleValidator>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace nbeditor {
namespace {

bool isNodeKind(ror::Kind kind)
{
    return kind == ror::Kind::Node || kind == ror::Kind::NodeOpt || kind == ror::Kind::NodeList;
}

QLineEdit *numberEdit(QWidget *parent, bool integer)
{
    auto *edit = new QLineEdit(parent);
    if (integer) {
        edit->setValidator(new QIntValidator(-1000000000, 1000000000, edit));
    } else {
        auto *validator = new QDoubleValidator(-1.0e12, 1.0e12, 8, edit);
        validator->setNotation(QDoubleValidator::ScientificNotation);
        validator->setLocale(QLocale::c());
        edit->setValidator(validator);
    }
    return edit;
}

double numberOf(const QLineEdit *edit, double fallback)
{
    bool ok = false;
    const double value = edit->text().trimmed().toDouble(&ok);
    return ok ? value : fallback;
}

QString numberText(double value, int decimals = 4)
{
    return qs(ror::formatNumber(value, decimals));
}

QLabel *hintLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("formHint"));
    label->setWordWrap(true);
    return label;
}

} // namespace

// ------------------------------------------------------------------ SectionForm
SectionForm::SectionForm(const ror::Section &section, QWidget *parent)
    : QWidget(parent)
    , section_(section)
{
    grid_ = new QGridLayout(this);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(8);
    grid_->setVerticalSpacing(1);
    grid_->setColumnStretch(1, 1);

    int row = 0;
    for (size_t i = 0; i < section_.cols.size(); ++i) {
        const ror::Column &column = section_.cols[i];
        Field field;
        field.column = static_cast<int>(i);
        field.kind = column.kind;
        field.required = !column.optional && column.kind != ror::Kind::NodeOpt && column.kind != ror::Kind::Id;
        QWidget *editor = createEditor(column, &field);

        QString labelText = qs(column.name);
        if (!column.unit.empty()) labelText += QStringLiteral("  (%1)").arg(qs(column.unit));
        auto *label = new QLabel(labelText, this);
        label->setObjectName(QStringLiteral("formLabel"));
        QString hintText = qs(column.hint);
        if (!column.rec.empty()) hintText += QStringLiteral("  ") + qs(column.rec);
        QLabel *hint = hintLabel(hintText, this);
        label->setToolTip(hintText);
        editor->setToolTip(hintText);

        grid_->addWidget(label, row, 0, Qt::AlignTop);
        grid_->addWidget(editor, row, 1);
        grid_->addWidget(hint, row + 1, 0, 1, 2);
        field.rowWidgets[0] = label;
        field.rowWidgets[1] = editor;
        field.rowWidgets[2] = hint;
        fields_.push_back(field);
        row += 2;
    }
    for (int i = 0; i < fields_.size(); ++i) {
        if (isNodeKind(fields_[i].kind)) slotFields_.push_back(i);
    }
    resetValues();
    refreshPickButtons();
}

QWidget *SectionForm::createEditor(const ror::Column &column, Field *field)
{
    const int columnIndex = field->column;
    switch (column.kind) {
    case ror::Kind::Node:
    case ror::Kind::NodeOpt:
    case ror::Kind::NodeList: {
        auto *container = new QWidget(this);
        auto *layout = new QHBoxLayout(container);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        field->edit = new QLineEdit(container);
        field->edit->setPlaceholderText(column.kind == ror::Kind::NodeList ? QStringLiteral("click nodes in the 3D view")
                                                                          : QStringLiteral("click a node in the 3D view"));
        field->pickButton = new QPushButton(QStringLiteral("pick"), container);
        field->pickButton->setCheckable(true);
        field->pickButton->setFixedWidth(42);
        field->pickButton->setToolTip(QStringLiteral("The next click in the 3D view fills this field"));
        layout->addWidget(field->edit, 1);
        layout->addWidget(field->pickButton);
        connect(field->edit, &QLineEdit::textChanged, this, [this] { emit valuesChanged(); });
        connect(field->pickButton, &QPushButton::clicked, this, [this, columnIndex] {
            for (int slot = 0; slot < slotFields_.size(); ++slot) {
                if (fields_[slotFields_[slot]].column == columnIndex) {
                    activeSlot_ = activeSlot_ == slot ? -1 : slot;
                    break;
                }
            }
            refreshPickButtons();
        });
        return container;
    }
    case ror::Kind::Num:
    case ror::Kind::Int: {
        if (column.kind == ror::Kind::Int && !column.opts.empty()) {
            field->combo = new QComboBox(this);
            field->combo->setEditable(true);
            field->combo->setInsertPolicy(QComboBox::NoInsert);
            field->combo->setCompleter(nullptr);
            for (const ror::Option &option : column.opts) {
                field->combo->addItem(qs(option.key) + QStringLiteral(" — ") + qs(option.text), qs(option.key));
            }
            connect(field->combo, &QComboBox::currentTextChanged, this, [this](const QString &) { emit valuesChanged(); });
            return field->combo;
        }
        field->edit = numberEdit(this, column.kind == ror::Kind::Int);
        connect(field->edit, &QLineEdit::textChanged, this, [this] { emit valuesChanged(); });
        return field->edit;
    }
    case ror::Kind::Flags: {
        auto *container = new QWidget(this);
        auto *layout = new QGridLayout(container);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setHorizontalSpacing(10);
        layout->setVerticalSpacing(0);
        int index = 0;
        for (const ror::Option &option : column.opts) {
            auto *check = new QCheckBox(qs(option.key) + QStringLiteral(" — ") + qs(option.text), container);
            connect(check, &QCheckBox::toggled, this, [this](bool) { emit valuesChanged(); });
            layout->addWidget(check, index / 2, index % 2);
            field->flags.push_back(check);
            ++index;
        }
        if (column.opts.empty()) {
            field->edit = new QLineEdit(container);
            layout->addWidget(field->edit, 0, 0);
        }
        return container;
    }
    case ror::Kind::Enum: {
        field->combo = new QComboBox(this);
        for (const ror::Option &option : column.opts) {
            field->combo->addItem(qs(option.key) + QStringLiteral(" — ") + qs(option.text), qs(option.key));
        }
        connect(field->combo, &QComboBox::currentIndexChanged, this, [this](int) { emit valuesChanged(); });
        return field->combo;
    }
    case ror::Kind::Material: {
        const bool wheelMaterial = column.name.find("face_material") != std::string::npos
            || column.name.find("band_material") != std::string::npos;
        if (wheelMaterial) {
            field->combo = new QComboBox(this);
            field->combo->setEditable(true);
            field->combo->setInsertPolicy(QComboBox::NoInsert);
            field->combo->setCompleter(nullptr);
            const bool face = column.name.find("face") != std::string::npos;
            for (const std::string &name : ror::standardWheelMaterials(face)) field->combo->addItem(qs(name), qs(name));
            connect(field->combo, &QComboBox::currentTextChanged, this, [this](const QString &) { emit valuesChanged(); });
            return field->combo;
        }
        field->edit = new QLineEdit(this);
        connect(field->edit, &QLineEdit::textChanged, this, [this] { emit valuesChanged(); });
        return field->edit;
    }
    case ror::Kind::Asset: {
        auto *container = new QWidget(this);
        auto *layout = new QHBoxLayout(container);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        field->edit = new QLineEdit(container);
        auto *browse = new QPushButton(QStringLiteral("…"), container);
        browse->setFixedWidth(34);
        browse->setToolTip(QStringLiteral("Choose a mesh file; only its file name is written"));
        layout->addWidget(field->edit, 1);
        layout->addWidget(browse);
        QLineEdit *edit = field->edit;
        connect(browse, &QPushButton::clicked, this, [this, edit] {
            const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Choose a mesh"), {},
                QStringLiteral("Meshes (*.mesh *.dae *.obj *.fbx *.3ds);;All files (*)"));
            if (!path.isEmpty()) edit->setText(QFileInfo(path).fileName());
        });
        connect(edit, &QLineEdit::textChanged, this, [this] { emit valuesChanged(); });
        return container;
    }
    case ror::Kind::Id:
    case ror::Kind::Text:
    case ror::Kind::Rest:
        break;
    }
    field->edit = new QLineEdit(this);
    if (column.kind == ror::Kind::Id) {
        field->edit->setPlaceholderText(QStringLiteral("assigned automatically"));
    }
    connect(field->edit, &QLineEdit::textChanged, this, [this] { emit valuesChanged(); });
    return field->edit;
}

QString SectionForm::valueOf(const Field &field) const
{
    if (!field.flags.isEmpty()) {
        const ror::Column &column = section_.cols[static_cast<size_t>(field.column)];
        QString letters;
        for (qsizetype i = 0; i < field.flags.size() && i < static_cast<qsizetype>(column.opts.size()); ++i) {
            if (field.flags[i]->isChecked()) letters += qs(column.opts[static_cast<size_t>(i)].key);
        }
        return letters;
    }
    if (field.combo) {
        const int index = field.combo->currentIndex();
        if (index >= 0 && field.combo->currentText() == field.combo->itemText(index)) {
            return field.combo->itemData(index).toString();
        }
        return field.combo->currentText().trimmed();
    }
    return field.edit ? field.edit->text().trimmed() : QString();
}

void SectionForm::setValue(Field &field, const QString &text)
{
    if (!field.flags.isEmpty()) {
        const ror::Column &column = section_.cols[static_cast<size_t>(field.column)];
        for (qsizetype i = 0; i < field.flags.size() && i < static_cast<qsizetype>(column.opts.size()); ++i) {
            field.flags[i]->setChecked(text.contains(qs(column.opts[static_cast<size_t>(i)].key)));
        }
        return;
    }
    if (field.combo) {
        const int index = field.combo->findData(text);
        if (index >= 0) field.combo->setCurrentIndex(index);
        else if (field.combo->isEditable()) field.combo->setCurrentText(text);
        else if (field.combo->count() > 0) field.combo->setCurrentIndex(0);
        return;
    }
    if (field.edit) field.edit->setText(text);
}

void SectionForm::resetValues()
{
    for (Field &field : fields_) {
        const ror::Column &column = section_.cols[static_cast<size_t>(field.column)];
        if (column.kind == ror::Kind::Node || column.kind == ror::Kind::NodeList) {
            if (field.edit) field.edit->clear();
        } else {
            setValue(field, qs(column.def));
        }
    }
    activeSlot_ = -1;
    refreshPickButtons();
}

QString SectionForm::rowText() const
{
    QStringList values;
    int last = -1;
    for (int i = 0; i < fields_.size(); ++i) {
        values << valueOf(fields_[i]);
        if (!values.last().isEmpty()) last = i;
    }
    QStringList parts;
    for (int i = 0; i <= last; ++i) {
        QString value = values[i];
        if (value.isEmpty()) {
            const ror::Column &column = section_.cols[static_cast<size_t>(fields_[i].column)];
            if (!column.def.empty()) value = qs(column.def);
            else value = column.kind == ror::Kind::Flags ? QStringLiteral("-") : QStringLiteral("0");
        }
        parts << value;
    }
    return parts.join(QStringLiteral(", "));
}

QString SectionForm::fieldText(const QString &columnName) const
{
    for (const Field &field : fields_) {
        if (qs(section_.cols[static_cast<size_t>(field.column)].name) == columnName) return valueOf(field);
    }
    return {};
}

void SectionForm::setFieldText(const QString &columnName, const QString &text)
{
    for (Field &field : fields_) {
        if (qs(section_.cols[static_cast<size_t>(field.column)].name) == columnName) {
            setValue(field, text);
            return;
        }
    }
}

void SectionForm::hideColumns(const QStringList &columnNames)
{
    for (Field &field : fields_) {
        if (!columnNames.contains(qs(section_.cols[static_cast<size_t>(field.column)].name))) continue;
        for (QWidget *widget : field.rowWidgets) {
            if (widget) widget->hide();
        }
    }
}

int SectionForm::pickSlotCount() const
{
    return static_cast<int>(slotFields_.size());
}

QStringList SectionForm::picks() const
{
    QStringList ids;
    for (int index : slotFields_) {
        const QString text = valueOf(fields_[index]);
        if (!text.isEmpty() && text != QStringLiteral("9999")) ids << text.split(QLatin1Char(','), Qt::SkipEmptyParts);
    }
    for (QString &id : ids) id = id.trimmed();
    return ids;
}

int SectionForm::firstEmptyRequiredSlot() const
{
    for (int slot = 0; slot < slotFields_.size(); ++slot) {
        const Field &field = fields_[slotFields_[slot]];
        if (field.required && valueOf(field).isEmpty()) return slot;
    }
    return -1;
}

bool SectionForm::allRequiredPicked() const
{
    for (int index : slotFields_) {
        if (fields_[index].kind == ror::Kind::NodeList) return false; // open ended, added by hand
    }
    return firstEmptyRequiredSlot() < 0;
}

bool SectionForm::applyPick(const QString &nodeId)
{
    int slot = activeSlot_ >= 0 ? activeSlot_ : firstEmptyRequiredSlot();
    if (slot < 0 || slot >= slotFields_.size()) return allRequiredPicked();
    Field &field = fields_[slotFields_[slot]];
    if (!field.edit) return allRequiredPicked();
    if (field.kind == ror::Kind::NodeList) {
        const QString current = field.edit->text().trimmed();
        field.edit->setText(current.isEmpty() ? nodeId : current + QStringLiteral(", ") + nodeId);
    } else {
        field.edit->setText(nodeId);
    }
    activeSlot_ = -1;
    refreshPickButtons();
    return allRequiredPicked();
}

QString SectionForm::lastPick() const
{
    for (int slot = static_cast<int>(slotFields_.size()) - 1; slot >= 0; --slot) {
        const QString text = valueOf(fields_[slotFields_[slot]]);
        if (!text.isEmpty() && text != QStringLiteral("9999")) return text;
    }
    return {};
}

void SectionForm::clearPicks(bool keepLastAsFirst)
{
    const QString last = keepLastAsFirst ? lastPick() : QString();
    for (int index : slotFields_) {
        Field &field = fields_[index];
        const ror::Column &column = section_.cols[static_cast<size_t>(field.column)];
        if (column.kind == ror::Kind::NodeOpt) setValue(field, qs(column.def));
        else if (field.edit) field.edit->clear();
    }
    if (!last.isEmpty() && !slotFields_.isEmpty() && fields_[slotFields_.first()].edit) {
        fields_[slotFields_.first()].edit->setText(last);
    }
    activeSlot_ = -1;
    refreshPickButtons();
}

void SectionForm::setPickCallbackActive(int slot)
{
    activeSlot_ = slot;
    refreshPickButtons();
}

void SectionForm::refreshPickButtons()
{
    for (int slot = 0; slot < slotFields_.size(); ++slot) {
        Field &field = fields_[slotFields_[slot]];
        if (!field.pickButton) continue;
        field.pickButton->setChecked(slot == activeSlot_);
    }
}

// ----------------------------------------------------------------- EngineWizard
class EngineWizard final : public QWidget {
public:
    explicit EngineWizard(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);

        auto *engineBox = new QGroupBox(QStringLiteral("Engine and gearbox"), this);
        auto *grid = new QGridLayout(engineBox);
        const ror::Section *engine = ror::findSection("engine");
        const auto addField = [&](int row, const QString &label, QLineEdit *&edit, const char *columnName, const QString &fallback) {
            edit = numberEdit(engineBox, false);
            QString text = fallback;
            QString hint;
            if (engine) {
                for (const ror::Column &column : engine->cols) {
                    if (column.name == columnName) {
                        if (!column.def.empty()) text = qs(column.def);
                        hint = qs(column.hint);
                    }
                }
            }
            edit->setText(text);
            edit->setToolTip(hint);
            grid->addWidget(new QLabel(label, engineBox), row, 0);
            grid->addWidget(edit, row, 1);
            grid->addWidget(hintLabel(hint, engineBox), row, 2);
            QObject::connect(edit, &QLineEdit::textChanged, this, [this] { refreshSummary(); });
        };
        addField(0, QStringLiteral("min rpm"), minRpm_, "min_rpm", QStringLiteral("900"));
        addField(1, QStringLiteral("max rpm"), maxRpm_, "max_rpm", QStringLiteral("6000"));
        addField(2, QStringLiteral("torque (Nm)"), torque_, "torque", QStringLiteral("500"));
        addField(3, QStringLiteral("differential"), diff_, "differential", QStringLiteral("3.5"));
        addField(4, QStringLiteral("reverse ratio"), reverse_, "reverse", QStringLiteral("3.2"));
        addField(5, QStringLiteral("neutral ratio"), neutral_, "neutral", QStringLiteral("0"));
        layout->addWidget(engineBox);

        auto *gearBox = new QGroupBox(QStringLiteral("Forward gears"), this);
        auto *gearLayout = new QVBoxLayout(gearBox);
        gears_ = new QTableWidget(5, 1, gearBox);
        gears_->setHorizontalHeaderLabels({QStringLiteral("ratio")});
        gears_->horizontalHeader()->setStretchLastSection(true);
        gears_->setMaximumHeight(150);
        const double defaults[] = {3.8, 2.2, 1.45, 1.0, 0.8};
        for (int i = 0; i < 5; ++i) gears_->setItem(i, 0, new QTableWidgetItem(numberText(defaults[i], 3)));
        relabelGears();
        QObject::connect(gears_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *) { refreshSummary(); });
        gearLayout->addWidget(gears_);
        auto *gearButtons = new QHBoxLayout;
        auto *addGear = new QPushButton(QStringLiteral("Add gear"), gearBox);
        auto *removeGear = new QPushButton(QStringLiteral("Remove last"), gearBox);
        gearButtons->addWidget(addGear);
        gearButtons->addWidget(removeGear);
        gearButtons->addStretch(1);
        gearLayout->addLayout(gearButtons);
        QObject::connect(addGear, &QPushButton::clicked, this, [this] {
            const int row = gears_->rowCount();
            gears_->insertRow(row);
            gears_->setItem(row, 0, new QTableWidgetItem(QStringLiteral("0.7")));
            relabelGears();
            refreshSummary();
        });
        QObject::connect(removeGear, &QPushButton::clicked, this, [this] {
            if (gears_->rowCount() > 1) gears_->removeRow(gears_->rowCount() - 1);
            relabelGears();
            refreshSummary();
        });

        auto *planGrid = new QGridLayout;
        autoCount_ = new QSpinBox(gearBox);
        autoCount_->setRange(1, 12);
        autoCount_->setValue(6);
        topSpeed_ = numberEdit(gearBox, false);
        topSpeed_->setText(QStringLiteral("160"));
        firstSpeed_ = numberEdit(gearBox, false);
        firstSpeed_->setText(QStringLiteral("30"));
        wheelRadius_ = numberEdit(gearBox, false);
        wheelRadius_->setText(QStringLiteral("0.45"));
        planGrid->addWidget(new QLabel(QStringLiteral("gears"), gearBox), 0, 0);
        planGrid->addWidget(autoCount_, 0, 1);
        planGrid->addWidget(new QLabel(QStringLiteral("top speed km/h"), gearBox), 0, 2);
        planGrid->addWidget(topSpeed_, 0, 3);
        planGrid->addWidget(new QLabel(QStringLiteral("1st gear km/h"), gearBox), 1, 0);
        planGrid->addWidget(firstSpeed_, 1, 1);
        planGrid->addWidget(new QLabel(QStringLiteral("wheel radius m"), gearBox), 1, 2);
        planGrid->addWidget(wheelRadius_, 1, 3);
        gearLayout->addLayout(planGrid);
        auto *plan = new QPushButton(QStringLiteral("Calculate gear ratios from speeds"), gearBox);
        plan->setToolTip(QStringLiteral("Spaces the gears geometrically between the speed of 1st gear and the top speed at max rpm"));
        gearLayout->addWidget(plan);
        QObject::connect(plan, &QPushButton::clicked, this, [this] { calculateGears(); });
        summary_ = hintLabel({}, gearBox);
        gearLayout->addWidget(summary_);
        layout->addWidget(gearBox);

        includeOptions_ = new QCheckBox(QStringLiteral("Also add engoption (inertia, clutch, idle ...)"), this);
        includeOptions_->setChecked(true);
        layout->addWidget(includeOptions_);
        if (const ror::Section *options = ror::findSection("engoption")) {
            engoption_ = new SectionForm(*options, this);
            layout->addWidget(engoption_);
        }

        includeSound_ = new QCheckBox(QStringLiteral("Also add an engine sound (soundsources)"), this);
        includeSound_->setChecked(true);
        layout->addWidget(includeSound_);
        auto *soundRow = new QHBoxLayout;
        soundNode_ = new QLineEdit(this);
        soundNode_->setText(QStringLiteral("0"));
        soundNode_->setFixedWidth(70);
        soundNode_->setToolTip(QStringLiteral("Node the sound comes from"));
        sound_ = new QComboBox(this);
        sound_->setEditable(true);
        sound_->setInsertPolicy(QComboBox::NoInsert);
        sound_->setCompleter(nullptr);
        for (const std::string &name : ror::standardSoundScripts()) sound_->addItem(qs(name));
        sound_->setToolTip(QStringLiteral("Sound script name. These are common RoR defaults; check the soundscripts of your install."));
        soundRow->addWidget(new QLabel(QStringLiteral("node"), this));
        soundRow->addWidget(soundNode_);
        soundRow->addWidget(new QLabel(QStringLiteral("sound"), this));
        soundRow->addWidget(sound_, 1);
        layout->addLayout(soundRow);
        refreshSummary();
    }

    QVector<RowInsert> rows(QString *error) const
    {
        QVector<RowInsert> out;
        ror::EngineSpec spec;
        spec.minRpm = numberOf(minRpm_, 900.0);
        spec.maxRpm = numberOf(maxRpm_, 6000.0);
        spec.torque = numberOf(torque_, 500.0);
        spec.differential = numberOf(diff_, 3.5);
        spec.reverse = numberOf(reverse_, 3.2);
        spec.neutral = numberOf(neutral_, 0.0);
        for (int i = 0; i < gears_->rowCount(); ++i) {
            const QTableWidgetItem *item = gears_->item(i, 0);
            bool ok = false;
            const double value = item ? item->text().trimmed().toDouble(&ok) : 0.0;
            if (ok && value > 0.0) spec.gears.push_back(value);
        }
        if (spec.gears.empty()) {
            if (error) *error = QStringLiteral("Add at least one forward gear.");
            return {};
        }
        if (spec.maxRpm <= spec.minRpm) {
            if (error) *error = QStringLiteral("max rpm must be greater than min rpm.");
            return {};
        }
        RowInsert engine;
        engine.section = QStringLiteral("engine");
        engine.row = qs(ror::engineRow(spec));
        out.push_back(engine);
        if (includeOptions_->isChecked() && engoption_) {
            RowInsert options;
            options.section = QStringLiteral("engoption");
            options.row = engoption_->rowText();
            out.push_back(options);
        }
        if (includeSound_->isChecked() && !soundNode_->text().trimmed().isEmpty() && !sound_->currentText().trimmed().isEmpty()) {
            RowInsert sound;
            sound.section = QStringLiteral("soundsources");
            sound.row = soundNode_->text().trimmed() + QStringLiteral(", ") + sound_->currentText().trimmed();
            out.push_back(sound);
        }
        return out;
    }

    void setPick(const QString &nodeId) { soundNode_->setText(nodeId); }
    void setWheelRadius(double radius)
    {
        if (radius > 0.0) wheelRadius_->setText(numberText(radius, 3));
    }

private:
    void relabelGears()
    {
        QStringList labels;
        for (int i = 0; i < gears_->rowCount(); ++i) labels << QStringLiteral("%1").arg(i + 1);
        gears_->setVerticalHeaderLabels(labels);
    }

    void calculateGears()
    {
        const int count = autoCount_->value();
        const ror::calc::GearPlan plan = ror::calc::planGears(count, numberOf(maxRpm_, 6000.0), numberOf(topSpeed_, 160.0),
                                                              numberOf(firstSpeed_, 30.0), numberOf(diff_, 3.5),
                                                              numberOf(wheelRadius_, 0.45));
        if (plan.ratios.empty()) return;
        gears_->blockSignals(true);
        gears_->setRowCount(static_cast<int>(plan.ratios.size()));
        for (size_t i = 0; i < plan.ratios.size(); ++i) {
            gears_->setItem(static_cast<int>(i), 0, new QTableWidgetItem(numberText(plan.ratios[i], 3)));
        }
        gears_->blockSignals(false);
        reverse_->setText(numberText(plan.reverse, 3));
        relabelGears();
        refreshSummary();
    }

    void refreshSummary()
    {
        const double maxRpm = numberOf(maxRpm_, 6000.0);
        const double torque = numberOf(torque_, 500.0);
        const double diff = numberOf(diff_, 3.5);
        const double radius = numberOf(wheelRadius_, 0.45);
        QStringList speeds;
        for (int i = 0; i < gears_->rowCount(); ++i) {
            const QTableWidgetItem *item = gears_->item(i, 0);
            bool ok = false;
            const double ratio = item ? item->text().trimmed().toDouble(&ok) : 0.0;
            if (ok && ratio > 0.0) {
                speeds << QStringLiteral("%1: %2 km/h").arg(i + 1).arg(ror::calc::speedKmh(maxRpm, ratio, diff, radius), 0, 'f', 0);
            }
        }
        summary_->setText(QStringLiteral("Top speed per gear at max rpm — %1. Power if the torque were held up to max rpm: %2 kW (%3 hp).")
                              .arg(speeds.join(QStringLiteral(",  ")))
                              .arg(ror::calc::powerKw(torque, maxRpm), 0, 'f', 0)
                              .arg(ror::calc::powerHp(torque, maxRpm), 0, 'f', 0));
    }

    QLineEdit *minRpm_ = nullptr;
    QLineEdit *maxRpm_ = nullptr;
    QLineEdit *torque_ = nullptr;
    QLineEdit *diff_ = nullptr;
    QLineEdit *reverse_ = nullptr;
    QLineEdit *neutral_ = nullptr;
    QTableWidget *gears_ = nullptr;
    QSpinBox *autoCount_ = nullptr;
    QLineEdit *topSpeed_ = nullptr;
    QLineEdit *firstSpeed_ = nullptr;
    QLineEdit *wheelRadius_ = nullptr;
    QLabel *summary_ = nullptr;
    QCheckBox *includeOptions_ = nullptr;
    SectionForm *engoption_ = nullptr;
    QCheckBox *includeSound_ = nullptr;
    QLineEdit *soundNode_ = nullptr;
    QComboBox *sound_ = nullptr;
};

// ------------------------------------------------------------------- PartsPanel
PartsPanel::PartsPanel(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    auto *intro = hintLabel(QStringLiteral("Pick a part, set its parameters, then click in the 3D view: empty space places nodes, "
                                           "clicks on nodes build beams, shocks, wheels, triangles and the rest. Right click or Esc cancels."),
                            this);
    layout->addWidget(intro);

    auto *quick = new QHBoxLayout;
    quick->setSpacing(4);
    const struct { const char *label; const char *section; } shortcuts[] = {
        {"Node", "nodes"}, {"Beam", "beams"}, {"Shock", "shocks"}, {"Hydro", "hydros"},
        {"Wheel", "wheels2"}, {"Triangle", "cab"}, {"Prop", "props"}, {"Engine", "engine"}
    };
    for (const auto &item : shortcuts) {
        auto *button = new QPushButton(QString::fromLatin1(item.label), this);
        button->setToolTip(QStringLiteral("Add: %1").arg(QString::fromLatin1(item.section)));
        const QString name = QString::fromLatin1(item.section);
        connect(button, &QPushButton::clicked, this, [this, name] { selectSection(name); });
        quick->addWidget(button);
    }
    layout->addLayout(quick);

    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(QStringLiteral("Filter all %1 RoR sections…").arg(ror::allSections().size()));
    filter_->setClearButtonEnabled(true);
    layout->addWidget(filter_);
    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    tree_->setMinimumHeight(140);
    tree_->setMaximumHeight(230);
    layout->addWidget(tree_);
    buildTree();
    connect(filter_, &QLineEdit::textChanged, this, [this](const QString &text) { filterTree(text); });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item, QTreeWidgetItem *) {
        if (building_ || !item) return;
        const QString name = item->data(0, Qt::UserRole).toString();
        showSection(name.isEmpty() ? nullptr : ror::findSection(stdString(name)));
    });

    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
        if (building_ || !item) return;
        const QString name = item->data(0, Qt::UserRole).toString();
        if (!name.isEmpty()) showSection(ror::findSection(stdString(name)));
    });

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    formContainer_ = new QWidget(scroll);
    formHost_ = new QVBoxLayout(formContainer_);
    formHost_->setContentsMargins(0, 0, 4, 0);
    formHost_->setSpacing(6);
    formHost_->addStretch(1);
    scroll->setWidget(formContainer_);
    layout->addWidget(scroll, 1);

    promptLabel_ = new QLabel(this);
    promptLabel_->setObjectName(QStringLiteral("toolPrompt"));
    promptLabel_->setWordWrap(true);
    layout->addWidget(promptLabel_);

    auto *options = new QHBoxLayout;
    autoAdd_ = new QCheckBox(QStringLiteral("Add when all nodes are picked"), this);
    autoAdd_->setChecked(true);
    chain_ = new QCheckBox(QStringLiteral("Chain"), this);
    chain_->setToolTip(QStringLiteral("The last picked node becomes the first node of the next row"));
    options->addWidget(autoAdd_);
    options->addWidget(chain_);
    options->addStretch(1);
    layout->addLayout(options);

    auto *buttons = new QHBoxLayout;
    addButton_ = new QPushButton(QStringLiteral("Add to file"), this);
    stopButton_ = new QPushButton(QStringLiteral("Stop tool"), this);
    stopButton_->setToolTip(QStringLiteral("Back to selecting (Esc)"));
    buttons->addWidget(addButton_, 1);
    buttons->addWidget(stopButton_);
    layout->addLayout(buttons);
    connect(addButton_, &QPushButton::clicked, this, [this] { commitFormRow(); });
    connect(stopButton_, &QPushButton::clicked, this, [this] { stopTool(); });
    setDocumentOpen(false);
}

void PartsPanel::buildTree()
{
    building_ = true;
    tree_->clear();
    const QStringList order = {QStringLiteral("Geometry"), QStringLiteral("Structure"), QStringLiteral("Wheels"),
                               QStringLiteral("Engine"), QStringLiteral("Body"), QStringLiteral("Camera"),
                               QStringLiteral("Sound"), QStringLiteral("Aero"), QStringLiteral("Defaults"),
                               QStringLiteral("File"), QStringLiteral("Config"), QStringLiteral("Misc")};
    for (const QString &category : order) {
        auto *top = new QTreeWidgetItem(tree_, QStringList(category));
        top->setFlags(Qt::ItemIsEnabled);
        top->setForeground(0, categoryColor(category));
        for (const ror::Section &section : ror::allSections()) {
            if (qs(section.category) != category) continue;
            if (section.name == "end" || section.name == "end_section" || section.name == "end_description"
                || section.name == "end_comment") continue;
            auto *item = new QTreeWidgetItem(top, QStringList(qs(section.display)));
            item->setData(0, Qt::UserRole, qs(section.name));
            item->setToolTip(0, qs(section.summary));
        }
        if (top->childCount() == 0) delete top;
    }
    tree_->expandItem(tree_->topLevelItem(0));
    tree_->expandItem(tree_->topLevelItem(1));
    building_ = false;
}

void PartsPanel::filterTree(const QString &text)
{
    const QString needle = text.trimmed().toLower();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *top = tree_->topLevelItem(i);
        int visible = 0;
        for (int j = 0; j < top->childCount(); ++j) {
            QTreeWidgetItem *child = top->child(j);
            const bool match = needle.isEmpty() || child->text(0).toLower().contains(needle)
                || child->toolTip(0).toLower().contains(needle);
            child->setHidden(!match);
            if (match) ++visible;
        }
        top->setHidden(visible == 0);
        top->setExpanded(!needle.isEmpty() && visible > 0);
    }
}

void PartsPanel::setAnalysis(const ror::Analysis *analysis)
{
    analysis_ = analysis;
}

void PartsPanel::setDocumentOpen(bool open)
{
    documentOpen_ = open;
    addButton_->setEnabled(open);
    stopButton_->setEnabled(open);
    if (!open) {
        stopTool();
        promptLabel_->setText(QStringLiteral("Open or create a truck file to add parts."));
    }
}

void PartsPanel::stopTool()
{
    if (form_) form_->clearPicks(false);
    emit pendingPicksChanged({});
    emit toolChanged(0, QString());
    promptLabel_->setText(QStringLiteral("Tool stopped. Choose a part to start again."));
}

void PartsPanel::selectSection(const QString &name)
{
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *top = tree_->topLevelItem(i);
        for (int j = 0; j < top->childCount(); ++j) {
            if (top->child(j)->data(0, Qt::UserRole).toString() == name) {
                filter_->clear();
                top->child(j)->setHidden(false);
                top->setHidden(false);
                top->setExpanded(true);
                const bool alreadyCurrent = tree_->currentItem() == top->child(j);
                tree_->setCurrentItem(top->child(j));
                // Selecting the current item again does not fire currentItemChanged,
                // so restart the tool by hand.
                if (alreadyCurrent) showSection(ror::findSection(stdString(name)));
                return;
            }
        }
    }
}

void PartsPanel::showSection(const ror::Section *section)
{
    // Remove the previous form.
    while (formHost_->count() > 0) {
        QLayoutItem *item = formHost_->takeAt(0);
        if (QWidget *widget = item->widget()) widget->deleteLater();
        delete item;
    }
    form_ = nullptr;
    engine_ = nullptr;
    placementBox_ = nullptr;
    current_ = section;
    emit pendingPicksChanged({});
    if (!section) {
        emit toolChanged(0, QString());
        return;
    }

    title_ = new QLabel(QStringLiteral("<b>%1</b>  <span style=\"color:#8e9bb3\">%2</span>")
                            .arg(qs(section->display).toHtmlEscaped(), qs(section->summary).toHtmlEscaped()), formContainer_);
    title_->setWordWrap(true);
    formHost_->addWidget(title_);

    const bool nodeSection = section->name == "nodes" || section->name == "nodes2";
    if (section->name == "engine") {
        engine_ = new EngineWizard(formContainer_);
        if (analysis_ && !analysis_->wheels.empty() && analysis_->wheels.front().radius > 0.0) {
            engine_->setWheelRadius(analysis_->wheels.front().radius);
        }
        formHost_->addWidget(engine_);
        const QString prompt = QStringLiteral("Set the engine, then press Add to file. Click a node to use it for the engine sound.");
        emit toolChanged(2, prompt);
        promptLabel_->setText(prompt);
    } else {
        form_ = new SectionForm(*section, formContainer_);
        if (nodeSection) form_->hideColumns({QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("x"),
                                             QStringLiteral("y"), QStringLiteral("z")});
        formHost_->addWidget(form_);
        if (section->name == "shocks" || section->name == "shocks2") buildShockHelper(form_);
        connect(form_, &SectionForm::valuesChanged, this, [this] { updatePrompt(); });
    }

    if (nodeSection) {
        placementBox_ = new QGroupBox(QStringLiteral("Placement"), formContainer_);
        auto *grid = new QGridLayout(placementBox_);
        snap_ = new QComboBox(placementBox_);
        for (double step : {0.0, 0.01, 0.05, 0.1, 0.25, 0.5, 1.0}) {
            snap_->addItem(step == 0.0 ? QStringLiteral("free") : numberText(step, 2), step);
        }
        snap_->setCurrentIndex(2);
        grid->addWidget(new QLabel(QStringLiteral("snap (m)"), placementBox_), 0, 0);
        grid->addWidget(snap_, 0, 1, 1, 3);
        const char *axisNames[] = {"X", "Y", "Z"};
        for (int i = 0; i < 3; ++i) {
            plane_[i] = numberEdit(placementBox_, false);
            plane_[i]->setText(QStringLiteral("0"));
            plane_[i]->setFixedWidth(64);
            grid->addWidget(new QLabel(QStringLiteral("plane %1").arg(QString::fromLatin1(axisNames[i])), placementBox_), 1, i);
            grid->addWidget(plane_[i], 2, i);
            connect(plane_[i], &QLineEdit::textChanged, this, [this](const QString &) { emitPlacement(); });
        }
        mirror_ = new QCheckBox(QStringLiteral("Mirror to −Z (symmetric vehicle)"), placementBox_);
        grid->addWidget(mirror_, 3, 0, 1, 4);
        planeHint_ = hintLabel(QStringLiteral("The click lands on the plane that faces the camera. Use the top, side or end view (keys 7, 1, 3) "
                                              "and set the plane value for the axis that is not visible."), placementBox_);
        grid->addWidget(planeHint_, 4, 0, 1, 4);
        connect(snap_, &QComboBox::currentIndexChanged, this, [this](int) { emitPlacement(); });
        formHost_->addWidget(placementBox_);
        setActivePlaneAxis(activeAxis_);
        emitPlacement();
    }
    formHost_->addStretch(1);

    // Tool selection.
    const bool picks = form_ && form_->pickSlotCount() > 0;
    autoAdd_->setEnabled(picks);
    chain_->setEnabled(picks && form_->pickSlotCount() >= 2);
    if (nodeSection) {
        const QString prompt = QStringLiteral("Click in the 3D view to place a node. Right click or Esc stops.");
        emit toolChanged(1, prompt);
        promptLabel_->setText(prompt);
    } else if (picks) {
        updatePrompt();
    } else if (!engine_) {
        emit toolChanged(0, QString());
        promptLabel_->setText(QStringLiteral("Fill in the values and press Add to file."));
    }
}

void PartsPanel::updatePrompt()
{
    if (!form_ || !current_) return;
    if (form_->pickSlotCount() == 0) return;
    const QStringList picked = form_->picks();
    QString next;
    for (const ror::Column &column : current_->cols) {
        if ((column.kind == ror::Kind::Node || column.kind == ror::Kind::NodeList) && !column.optional) {
            // Find the first column whose value is still empty.
            if (form_->fieldText(qs(column.name)).isEmpty()) {
                next = qs(column.name);
                break;
            }
        }
    }
    const QString prompt = next.isEmpty()
        ? QStringLiteral("All nodes picked. Press Add to file (or pick the nodes again).")
        : QStringLiteral("Click the node for “%1”  (%2 picked). Right click or Esc cancels.").arg(next).arg(picked.size());
    emit toolChanged(2, prompt);
    promptLabel_->setText(prompt);
}

void PartsPanel::handleNodePicked(const QString &nodeId)
{
    if (engine_) {
        engine_->setPick(nodeId);
        return;
    }
    if (!form_ || !documentOpen_ || form_->pickSlotCount() == 0) return;
    qDebug().noquote() << QStringLiteral("[NB Editor] palette: node %1 picked for %2").arg(nodeId, current_ ? qs(current_->name) : QString());
    const bool complete = form_->applyPick(nodeId);
    emit pendingPicksChanged(form_->picks());
    if (complete && autoAdd_->isChecked()) commitFormRow();
    else updatePrompt();
}

void PartsPanel::handleNodePlaced(double x, double y, double z)
{
    if (!current_ || !documentOpen_ || (current_->name != "nodes" && current_->name != "nodes2")) return;
    ror::Analysis empty;
    const ror::Analysis &analysis = analysis_ ? *analysis_ : empty;
    const QString sectionName = qs(ror::nodeSectionName(analysis));
    const QString firstId = qs(ror::nextNodeId(analysis));
    QString secondId;
    if (sectionName == QLatin1String("nodes")) secondId = QString::number(firstId.toLongLong() + 1);
    else secondId = firstId + QStringLiteral("m");

    const QString options = form_ ? form_->fieldText(QStringLiteral("options")) : QString();
    const QString weight = form_ ? form_->fieldText(QStringLiteral("load_weight")) : QString();
    const auto makeRow = [&](const QString &id, double px, double py, double pz) {
        QString row = id + QStringLiteral(", ") + numberText(px) + QStringLiteral(", ") + numberText(py)
                    + QStringLiteral(", ") + numberText(pz);
        if (!options.isEmpty() || !weight.isEmpty()) row += QStringLiteral(", ") + (options.isEmpty() ? QStringLiteral("n") : options);
        if (!weight.isEmpty()) row += QStringLiteral(", ") + weight;
        return row;
    };

    QVector<RowInsert> rows;
    RowInsert first;
    first.section = sectionName;
    first.row = makeRow(firstId, x, y, z);
    rows.push_back(first);
    if (mirror_ && mirror_->isChecked() && std::abs(z) > 1.0e-9) {
        RowInsert second;
        second.section = sectionName;
        second.row = makeRow(secondId, x, y, -z);
        rows.push_back(second);
    }
    emit insertRequested(rows, rows.size() > 1 ? QStringLiteral("Place mirrored nodes") : QStringLiteral("Place node"));
}

void PartsPanel::handleCancel()
{
    if (form_ && !form_->picks().isEmpty()) {
        form_->clearPicks(false);
        emit pendingPicksChanged({});
        updatePrompt();
        return;
    }
    emit toolChanged(0, QString());
    promptLabel_->setText(QStringLiteral("Tool stopped. Choose a part to start again."));
}

void PartsPanel::commitFormRow()
{
    if (!documentOpen_ || !current_) return;
    if (engine_) {
        QString error;
        const QVector<RowInsert> rows = engine_->rows(&error);
        if (rows.isEmpty()) {
            promptLabel_->setText(error);
            return;
        }
        emit insertRequested(rows, QStringLiteral("Add engine"));
        return;
    }
    if (!form_) return;
    // Required values (the fields that are not optional) must be filled in.
    for (const ror::Column &column : current_->cols) {
        if (column.optional || column.kind == ror::Kind::Flags || column.kind == ror::Kind::Id || column.kind == ror::Kind::NodeOpt) continue;
        if (form_->fieldText(qs(column.name)).isEmpty() && current_->mode == ror::Mode::Rows
            && (current_->name != "nodes" && current_->name != "nodes2")) {
            promptLabel_->setText(QStringLiteral("Fill in “%1” first.").arg(qs(column.name)));
            return;
        }
    }
    RowInsert insert;
    insert.section = qs(current_->display);
    insert.row = current_->mode == ror::Mode::None ? QString() : form_->rowText();
    insert.parentSection = current_->name == "cab" ? QStringLiteral("submesh") : QString();
    insert.atCursor = current_->mode == ror::Mode::Inline;
    emit insertRequested({insert}, QStringLiteral("Add %1").arg(qs(current_->display)));
    if (form_->pickSlotCount() > 0) {
        form_->clearPicks(chain_->isChecked());
        emit pendingPicksChanged(form_->picks());
        updatePrompt();
    }
}

void PartsPanel::emitPlacement()
{
    if (!snap_) return;
    emit placementChanged(snap_->currentData().toDouble(), numberOf(plane_[0], 0.0), numberOf(plane_[1], 0.0),
                          numberOf(plane_[2], 0.0));
}

void PartsPanel::setActivePlaneAxis(int axis)
{
    activeAxis_ = axis;
    if (!planeHint_) return;
    const char *names[] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; ++i) {
        if (plane_[i]) plane_[i]->setStyleSheet(i == axis ? QStringLiteral("border: 1px solid #ffd479;") : QString());
    }
    planeHint_->setText(QStringLiteral("The click lands on the plane %1 = value (highlighted). Use the top, side or end view "
                                       "(keys 7, 1, 3) and set the value for the axis you cannot see.")
                            .arg(QString::fromLatin1(names[std::clamp(axis, 0, 2)])));
}

void PartsPanel::buildShockHelper(SectionForm *form)
{
    auto *box = new QGroupBox(QStringLiteral("Recommend spring and damping"), formContainer_);
    auto *grid = new QGridLayout(box);
    auto *mass = numberEdit(box, false);
    double corner = 400.0;
    if (analysis_ && analysis_->mass.valid && analysis_->mass.total > 0.0) corner = analysis_->mass.total / 4.0;
    mass->setText(numberText(corner, 0));
    auto *frequency = numberEdit(box, false);
    frequency->setText(QStringLiteral("1.3"));
    auto *ratio = numberEdit(box, false);
    ratio->setText(QStringLiteral("0.3"));
    auto *motion = numberEdit(box, false);
    motion->setText(QStringLiteral("1"));
    grid->addWidget(new QLabel(QStringLiteral("sprung mass per corner (kg)"), box), 0, 0);
    grid->addWidget(mass, 0, 1);
    grid->addWidget(new QLabel(QStringLiteral("frequency (Hz)"), box), 1, 0);
    grid->addWidget(frequency, 1, 1);
    grid->addWidget(new QLabel(QStringLiteral("damping ratio"), box), 2, 0);
    grid->addWidget(ratio, 2, 1);
    grid->addWidget(new QLabel(QStringLiteral("motion ratio (shock / wheel travel)"), box), 3, 0);
    grid->addWidget(motion, 3, 1);
    auto *apply = new QPushButton(QStringLiteral("Calculate and fill in"), box);
    grid->addWidget(apply, 4, 0, 1, 2);
    auto *result = hintLabel(QStringLiteral("Comfortable road cars: 1.0-1.5 Hz and ratio 0.25-0.4; sporty: 1.6-2.2 Hz and 0.5-0.7; "
                                            "heavy trucks: 1.5-2 Hz."), box);
    grid->addWidget(result, 5, 0, 1, 2);
    formHost_->addWidget(box);
    connect(apply, &QPushButton::clicked, this, [=] {
        const ror::calc::ShockSuggestion s = ror::calc::suggestShock(numberOf(mass, 400.0), numberOf(frequency, 1.3),
                                                                     numberOf(ratio, 0.3), numberOf(motion, 1.0));
        const QString spring = numberText(std::round(s.spring), 0);
        const QString damping = numberText(std::round(s.damping), 0);
        if (form->section().name == "shocks") {
            form->setFieldText(QStringLiteral("spring"), spring);
            form->setFieldText(QStringLiteral("damping"), damping);
        } else {
            for (const char *name : {"spring_in", "spring_out"}) form->setFieldText(QString::fromLatin1(name), spring);
            for (const char *name : {"damping_in", "damping_out"}) form->setFieldText(QString::fromLatin1(name), damping);
        }
        result->setText(QStringLiteral("Wheel rate %1 N/m, static sag %2 cm. Spring %3 N/m, damping %4 Ns/m written to the fields.")
                            .arg(s.wheelRate, 0, 'f', 0).arg(s.staticSag * 100.0, 0, 'f', 1).arg(spring, damping));
    });
}

} // namespace nbeditor
