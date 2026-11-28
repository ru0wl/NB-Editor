#pragma once

#include "../ror/RorAnalysis.hpp"

#include <QSet>
#include <QString>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;

namespace nbeditor {

// Node weights, break analysis and engineering calculators.
class AnalysisPanel final : public QWidget {
    Q_OBJECT
public:
    explicit AnalysisPanel(QWidget *parent = nullptr);

    // Rebuilds the tables from a new analysis.
    void setAnalysis(const ror::Analysis *analysis);
    bool breakMapEnabled() const;
    // Node ids and link keys ("a|b") for the break map in the 3D view.
    QSet<QString> breakableLinkKeys() const { return breakableKeys_; }
    QSet<QString> detachableNodeIds() const { return detachableIds_; }

signals:
    void nodeActivated(const QString &nodeId);
    void lineActivated(int line);
    void breakMapChanged();

private:
    void rebuild();
    void buildCalculators(QWidget *page);

    const ror::Analysis *analysis_ = nullptr;
    ror::BreakReport breaks_;
    QSet<QString> breakableKeys_;
    QSet<QString> detachableIds_;

    QLabel *weightSummary_ = nullptr;
    QTableWidget *weightTable_ = nullptr;
    QLabel *breakSummary_ = nullptr;
    QCheckBox *breakMap_ = nullptr;
    QLineEdit *threshold_ = nullptr;
    QComboBox *breakView_ = nullptr;
    QTableWidget *breakTable_ = nullptr;
};

} // namespace nbeditor
