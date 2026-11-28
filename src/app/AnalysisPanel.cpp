#include "AnalysisPanel.h"
#include "RorUi.h"

#include "../ror/RorCalc.hpp"
#include "../view/Viewport3D.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleValidator>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPair>
#include <QScrollArea>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace nbeditor {
namespace {

double numberFrom(const QLineEdit *edit, double fallback)
{
    bool ok = false;
    const double value = edit->text().trimmed().toDouble(&ok);
    return ok ? value : fallback;
}

// Table cell that sorts by its number, not by its text.
class NumericItem final : public QTableWidgetItem {
public:
    explicit NumericItem(const QString &text) : QTableWidgetItem(text) {}
    bool operator<(const QTableWidgetItem &other) const override
    {
        return data(Qt::UserRole).toDouble() < other.data(Qt::UserRole).toDouble();
    }
};

QTableWidgetItem *numericItem(double value, int decimals)
{
    auto *item = new NumericItem(QString::number(value, 'f', decimals));
    item->setData(Qt::UserRole, value);
    item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return item;
}

QTableWidget *makeTable(const QStringList &headers, QWidget *parent)
{
    auto *table = new QTableWidget(0, static_cast<int>(headers.size()), parent);
    table->setHorizontalHeaderLabels(headers);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    table->setSortingEnabled(false);
    return table;
}

// One calculator: labelled inputs, a result text that updates while typing.
QWidget *makeCalculator(QWidget *parent, const QString &title, const QString &note,
                        const QVector<QPair<QString, QString>> &inputs,
                        const std::function<QString(const QVector<double> &)> &compute)
{
    auto *box = new QGroupBox(title, parent);
    auto *grid = new QGridLayout(box);
    grid->setColumnStretch(1, 1);
    QVector<QLineEdit *> edits;
    int row = 0;
    for (const auto &input : inputs) {
        auto *edit = new QLineEdit(box);
        auto *validator = new QDoubleValidator(-1.0e15, 1.0e15, 8, edit);
        validator->setNotation(QDoubleValidator::ScientificNotation);
        validator->setLocale(QLocale::c());
        edit->setValidator(validator);
        edit->setText(input.second);
        grid->addWidget(new QLabel(input.first, box), row, 0);
        grid->addWidget(edit, row, 1);
        edits.push_back(edit);
        ++row;
    }
    auto *result = new QLabel(box);
    result->setObjectName(QStringLiteral("calcResult"));
    result->setWordWrap(true);
    result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    grid->addWidget(result, row++, 0, 1, 2);
    if (!note.isEmpty()) {
        auto *hint = new QLabel(note, box);
        hint->setObjectName(QStringLiteral("formHint"));
        hint->setWordWrap(true);
        grid->addWidget(hint, row, 0, 1, 2);
    }
    const auto update = [edits, compute, result] {
        QVector<double> values;
        for (const QLineEdit *edit : edits) values.push_back(numberFrom(edit, 0.0));
        result->setText(compute(values));
    };
    for (QLineEdit *edit : edits) QObject::connect(edit, &QLineEdit::textChanged, box, update);
    update();
    return box;
}

QString n(double value, int decimals = 2)
{
    return QString::number(value, 'f', decimals);
}

} // namespace

AnalysisPanel::AnalysisPanel(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    auto *tabs = new QTabWidget(this);
    layout->addWidget(tabs);

    // ---- weights
    auto *weightPage = new QWidget(tabs);
    auto *weightLayout = new QVBoxLayout(weightPage);
    weightSummary_ = new QLabel(weightPage);
    weightSummary_->setWordWrap(true);
    weightLayout->addWidget(weightSummary_);
    weightTable_ = makeTable({QStringLiteral("Node"), QStringLiteral("Mass kg"), QStringLiteral("Structure kg"),
                              QStringLiteral("Cargo kg"), QStringLiteral("Note")}, weightPage);
    weightLayout->addWidget(weightTable_, 1);
    auto *weightNote = new QLabel(QStringLiteral(
        "Follows RoR's mass distribution (calc_masses2): every beam gives half of its length to both nodes, the dry mass is "
        "spread in proportion to that, nodes with the l option share the cargo, load_weight fixes a node, rope ends weigh "
        "100 kg and no node is lighter than minimass. Wheels carry their mass on generated nodes that are not in the file."),
        weightPage);
    weightNote->setObjectName(QStringLiteral("formHint"));
    weightNote->setWordWrap(true);
    weightLayout->addWidget(weightNote);
    tabs->addTab(weightPage, QStringLiteral("Weights"));

    // ---- breaks
    auto *breakPage = new QWidget(tabs);
    auto *breakLayout = new QVBoxLayout(breakPage);
    breakSummary_ = new QLabel(breakPage);
    breakSummary_->setWordWrap(true);
    breakLayout->addWidget(breakSummary_);
    auto *breakControls = new QHBoxLayout;
    breakMap_ = new QCheckBox(QStringLiteral("Show break map in 3D"), breakPage);
    breakMap_->setToolTip(QStringLiteral("Breakable beams are drawn orange, unbreakable ones dim; nodes that can fly off get a red ring"));
    breakControls->addWidget(breakMap_);
    breakControls->addWidget(new QLabel(QStringLiteral("unbreakable above (N)"), breakPage));
    threshold_ = new QLineEdit(QStringLiteral("100000000"), breakPage);
    threshold_->setFixedWidth(100);
    threshold_->setToolTip(QStringLiteral("Beams with a break force above this value are treated as unbreakable"));
    breakControls->addWidget(threshold_);
    breakView_ = new QComboBox(breakPage);
    breakView_->addItem(QStringLiteral("Weakest beams"));
    breakView_->addItem(QStringLiteral("Nodes that can detach"));
    breakView_->addItem(QStringLiteral("Weakest nodes (holding force)"));
    breakControls->addWidget(breakView_);
    breakControls->addStretch(1);
    breakLayout->addLayout(breakControls);
    breakTable_ = makeTable({QStringLiteral("Where"), QStringLiteral("Section"), QStringLiteral("Break N"),
                             QStringLiteral("Deform N"), QStringLiteral("Stretch %"), QStringLiteral("Info")}, breakPage);
    breakLayout->addWidget(breakTable_, 1);
    tabs->addTab(breakPage, QStringLiteral("Breaks"));

    connect(breakMap_, &QCheckBox::toggled, this, [this](bool) { emit breakMapChanged(); });
    connect(threshold_, &QLineEdit::editingFinished, this, [this] { rebuild(); emit breakMapChanged(); });
    connect(breakView_, &QComboBox::currentIndexChanged, this, [this](int) { rebuild(); });
    connect(weightTable_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (const QTableWidgetItem *item = weightTable_->item(row, 0)) emit nodeActivated(item->text());
    });
    connect(breakTable_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        const QTableWidgetItem *item = breakTable_->item(row, 0);
        if (!item) return;
        const int line = item->data(Qt::UserRole + 1).toInt();
        if (line >= 0) emit lineActivated(line);
        else emit nodeActivated(item->data(Qt::UserRole + 2).toString());
    });

    // ---- calculators
    auto *scroll = new QScrollArea(tabs);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *calcPage = new QWidget(scroll);
    buildCalculators(calcPage);
    scroll->setWidget(calcPage);
    tabs->addTab(scroll, QStringLiteral("Calculators"));
    rebuild();
}

bool AnalysisPanel::breakMapEnabled() const
{
    return breakMap_->isChecked();
}

void AnalysisPanel::setAnalysis(const ror::Analysis *analysis)
{
    analysis_ = analysis;
    rebuild();
}

void AnalysisPanel::rebuild()
{
    weightTable_->setRowCount(0);
    breakTable_->setRowCount(0);
    breakableKeys_.clear();
    detachableIds_.clear();
    if (!analysis_ || analysis_->nodes.empty()) {
        weightSummary_->setText(QStringLiteral("No nodes."));
        breakSummary_->setText(QStringLiteral("No beams."));
        return;
    }
    const ror::Analysis &a = *analysis_;
    const ror::MassReport &mass = a.mass;
    if (!mass.valid) {
        weightSummary_->setText(QStringLiteral("There is no globals row, so the dry mass is unknown: add “globals” with the dry mass first. "
                                               "Nodes then get at least minimass (%1 kg).").arg(n(mass.minimass, 0)));
    } else {
        weightSummary_->setText(QStringLiteral("Total %1 kg = nodes %2 kg + wheels %3 kg.   Dry mass %4 kg, cargo %5 kg on %6 loaded nodes, "
                                               "minimass %7 kg (%8 nodes raised).")
                                    .arg(n(mass.total, 1), n(mass.nodesTotal, 1), n(mass.wheelsMass, 1), n(mass.dryMass, 1),
                                         n(mass.cargoMass, 1)).arg(mass.loadedNodes).arg(n(mass.minimass, 0)).arg(
                                    std::count_if(mass.nodes.begin(), mass.nodes.end(), [](const ror::MassNode &m) { return m.raisedToMinimass; })));
    }
    weightTable_->setRowCount(static_cast<int>(a.nodes.size()));
    for (size_t i = 0; i < a.nodes.size(); ++i) {
        const ror::MassNode empty;
        const ror::MassNode &m = i < mass.nodes.size() ? mass.nodes[i] : empty;
        QString note;
        if (m.overridden) note = QStringLiteral("load_weight");
        else if (m.raisedToMinimass) note = QStringLiteral("raised to minimass");
        else if (a.nodes[i].loaded) note = QStringLiteral("carries cargo");
        const int row = static_cast<int>(i);
        weightTable_->setItem(row, 0, new QTableWidgetItem(qs(a.nodes[i].id)));
        weightTable_->setItem(row, 1, numericItem(m.mass, 2));
        weightTable_->setItem(row, 2, numericItem(m.structural, 2));
        weightTable_->setItem(row, 3, numericItem(m.cargo, 2));
        weightTable_->setItem(row, 4, new QTableWidgetItem(note));
    }
    weightTable_->sortItems(1, Qt::DescendingOrder);

    ror::BreakOptions options;
    bool ok = false;
    const double limit = threshold_->text().trimmed().toDouble(&ok);
    if (ok && limit > 0.0) options.unbreakableAbove = limit;
    breaks_ = ror::analyzeBreaks(a, options);
    int unbreakable = 0;
    for (size_t i = 0; i < a.beams.size(); ++i) {
        if (!breaks_.beams[i].breakable) ++unbreakable;
        else if (a.beams[i].a >= 0 && a.beams[i].b >= 0) {
            breakableKeys_.insert(Viewport3D::linkKey(qs(a.nodes[static_cast<size_t>(a.beams[i].a)].id),
                                                       qs(a.nodes[static_cast<size_t>(a.beams[i].b)].id)));
        }
    }
    for (const ror::NodeBreak &node : breaks_.nodes) {
        if (node.hold == ror::NodeHold::CanDetach) detachableIds_.insert(qs(a.nodes[static_cast<size_t>(node.node)].id));
    }
    breakSummary_->setText(QStringLiteral("%1 beams can break, %2 never break (limit %3 N). %4 nodes are held only by breakable beams and can detach.")
                               .arg(breaks_.breakableBeams).arg(unbreakable).arg(n(options.unbreakableAbove, 0)).arg(breaks_.detachableNodes));

    const int view = breakView_->currentIndex();
    if (view == 0) {
        std::vector<size_t> order;
        for (size_t i = 0; i < a.beams.size(); ++i) if (breaks_.beams[i].breakable) order.push_back(i);
        std::sort(order.begin(), order.end(), [&](size_t l, size_t r) { return breaks_.beams[l].breakForce < breaks_.beams[r].breakForce; });
        if (order.size() > 400) order.resize(400);
        breakTable_->setRowCount(static_cast<int>(order.size()));
        for (size_t k = 0; k < order.size(); ++k) {
            const ror::BeamRec &beam = a.beams[order[k]];
            const ror::BeamBreak &info = breaks_.beams[order[k]];
            const QString where = beam.a >= 0 && beam.b >= 0
                ? qs(a.nodes[static_cast<size_t>(beam.a)].id) + QStringLiteral(" → ") + qs(a.nodes[static_cast<size_t>(beam.b)].id)
                : QStringLiteral("?");
            auto *first = new QTableWidgetItem(where);
            first->setData(Qt::UserRole + 1, beam.line);
            breakTable_->setItem(static_cast<int>(k), 0, first);
            breakTable_->setItem(static_cast<int>(k), 1, new QTableWidgetItem(qs(beam.section)));
            breakTable_->setItem(static_cast<int>(k), 2, numericItem(info.breakForce, 0));
            breakTable_->setItem(static_cast<int>(k), 3, numericItem(info.deform, 0));
            breakTable_->setItem(static_cast<int>(k), 4, numericItem(info.stretchAtBreak * 100.0, 1));
            QString extra = beam.detacherGroup > 0 ? QStringLiteral("detacher group %1").arg(beam.detacherGroup) : QString();
            if (beam.invisible) extra += (extra.isEmpty() ? QString() : QStringLiteral(", ")) + QStringLiteral("invisible");
            breakTable_->setItem(static_cast<int>(k), 5, new QTableWidgetItem(extra));
        }
    } else {
        std::vector<size_t> order;
        for (size_t i = 0; i < breaks_.nodes.size(); ++i) {
            const ror::NodeBreak &node = breaks_.nodes[i];
            if (view == 1 ? node.hold == ror::NodeHold::CanDetach : node.hold != ror::NodeHold::Isolated && node.sum > 0.0) order.push_back(i);
        }
        std::sort(order.begin(), order.end(), [&](size_t l, size_t r) { return breaks_.nodes[l].sum < breaks_.nodes[r].sum; });
        if (order.size() > 400) order.resize(400);
        breakTable_->setRowCount(static_cast<int>(order.size()));
        for (size_t k = 0; k < order.size(); ++k) {
            const ror::NodeBreak &node = breaks_.nodes[order[k]];
            auto *first = new QTableWidgetItem(qs(a.nodes[static_cast<size_t>(node.node)].id));
            first->setData(Qt::UserRole + 1, -1);
            first->setData(Qt::UserRole + 2, first->text());
            breakTable_->setItem(static_cast<int>(k), 0, first);
            breakTable_->setItem(static_cast<int>(k), 1, new QTableWidgetItem(QStringLiteral("%1 beams, %2 breakable").arg(node.beams).arg(node.breakableBeams)));
            breakTable_->setItem(static_cast<int>(k), 2, numericItem(node.sum, 0));
            breakTable_->setItem(static_cast<int>(k), 3, numericItem(node.weakest, 0));
            breakTable_->setItem(static_cast<int>(k), 4, numericItem(node.holdingG, 1));
            breakTable_->setItem(static_cast<int>(k), 5, new QTableWidgetItem(QString::fromLatin1(ror::holdName(node.hold))));
        }
    }
}

void AnalysisPanel::buildCalculators(QWidget *page)
{
    using namespace ror::calc;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 4, 4, 4);

    layout->addWidget(makeCalculator(page, QStringLiteral("Suspension (shocks)"),
        QStringLiteral("Cars 1.0-1.5 Hz, ratio 0.25-0.4. A motion ratio below 1 (shock moves less than the wheel) needs a stiffer shock."),
        {{QStringLiteral("sprung mass on this wheel (kg)"), QStringLiteral("400")},
         {QStringLiteral("frequency (Hz)"), QStringLiteral("1.3")},
         {QStringLiteral("damping ratio"), QStringLiteral("0.3")},
         {QStringLiteral("motion ratio"), QStringLiteral("1")}},
        [](const QVector<double> &v) {
            const ShockSuggestion s = suggestShock(v[0], v[1], v[2], v[3]);
            return QStringLiteral("spring %1 N/m, damping %2 Ns/m, wheel rate %3 N/m, static sag %4 cm")
                .arg(n(s.spring, 0), n(s.damping, 0), n(s.wheelRate, 0), n(s.staticSag * 100.0, 1));
        }));

    layout->addWidget(makeCalculator(page, QStringLiteral("Beam stiffness and strength from a real rod"),
        QStringLiteral("Steel E = 200 GPa, yield 250-350 MPa, tensile 400-550 MPa. Aluminium E = 70 GPa, yield 100-250 MPa. RoR beams are much stiffer than "
                       "real ones in practice, use this as a starting point."),
        {{QStringLiteral("Young's modulus E (GPa)"), QStringLiteral("200")},
         {QStringLiteral("diameter (mm)"), QStringLiteral("30")},
         {QStringLiteral("length (m)"), QStringLiteral("1")},
         {QStringLiteral("yield stress (MPa)"), QStringLiteral("300")},
         {QStringLiteral("tensile stress (MPa)"), QStringLiteral("450")}},
        [](const QVector<double> &v) {
            const double d = v[1] / 1000.0;
            return QStringLiteral("spring %1 N/m, deform threshold %2 N, break threshold %3 N")
                .arg(n(springFromMaterial(v[0] * 1.0e9, d, v[2]), 0), n(forceFromStress(v[3] * 1.0e6, d), 0),
                     n(forceFromStress(v[4] * 1.0e6, d), 0));
        }));

    layout->addWidget(makeCalculator(page, QStringLiteral("Break force for a load"),
        QStringLiteral("The beam has to hold the mass it carries at the highest acceleration you expect (a hard landing is 5-10 g)."),
        {{QStringLiteral("mass carried (kg)"), QStringLiteral("500")},
         {QStringLiteral("acceleration (g)"), QStringLiteral("6")},
         {QStringLiteral("safety factor"), QStringLiteral("2")}},
        [](const QVector<double> &v) {
            return QStringLiteral("break threshold about %1 N").arg(n(breakForceForLoad(v[0], v[1], v[2]), 0));
        }));

    layout->addWidget(makeCalculator(page, QStringLiteral("Speed in a gear"),
        QStringLiteral("Speed = rpm / (gear x differential) x wheel circumference."),
        {{QStringLiteral("engine rpm"), QStringLiteral("6000")},
         {QStringLiteral("gear ratio"), QStringLiteral("1")},
         {QStringLiteral("differential"), QStringLiteral("3.5")},
         {QStringLiteral("wheel radius (m)"), QStringLiteral("0.45")}},
        [](const QVector<double> &v) {
            return QStringLiteral("%1 km/h").arg(n(speedKmh(v[0], v[1], v[2], v[3]), 1));
        }));

    layout->addWidget(makeCalculator(page, QStringLiteral("Gear ratio for a speed"),
        QString(),
        {{QStringLiteral("engine rpm"), QStringLiteral("6000")},
         {QStringLiteral("speed (km/h)"), QStringLiteral("160")},
         {QStringLiteral("differential"), QStringLiteral("3.5")},
         {QStringLiteral("wheel radius (m)"), QStringLiteral("0.45")}},
        [](const QVector<double> &v) {
            return QStringLiteral("gear ratio %1").arg(n(gearRatioForSpeed(v[0], v[1], v[2], v[3]), 3));
        }));

    layout->addWidget(makeCalculator(page, QStringLiteral("Hydro / command stroke"),
        QStringLiteral("Hydro factor = stroke / rest length (negative reverses the direction)."),
        {{QStringLiteral("stroke (m)"), QStringLiteral("0.2")},
         {QStringLiteral("rest length (m)"), QStringLiteral("1")}},
        [](const QVector<double> &v) {
            return QStringLiteral("factor %1").arg(n(hydroFactorForStroke(v[0], v[1]), 4));
        }));
    layout->addStretch(1);
}

} // namespace nbeditor
