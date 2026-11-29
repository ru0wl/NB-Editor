#include "MainWindow.h"
#include "AnalysisPanel.h"
#include "CodeEditor.h"
#include "AppearanceDialog.h"
#include "DropdownPanel.h"
#include "GroupsPanel.h"
#include "KeybindDialog.h"
#include "PartsPanel.h"
#include "RorHighlighter.h"
#include "RorUi.h"
#include "../core/TruckParser.h"
#include "../core/ZipArchive.h"
#include "../view/DashboardRenderer.h"
#include "../editor/NodePositionCommand.h"
#include "../editor/NodePositionsCommand.h"
#include "../editor/NodeDeletion.h"
#include "../editor/SourceTextCommand.h"
#include "../view/Viewport3D.h"

#include <QAction>
#include <QApplication>
#include <QColor>
#include <QDateTime>
#include <QInputDialog>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QCryptographicHash>
#include <QDialog>
#include <QElapsedTimer>
#include <QFont>
#include <QFutureWatcher>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QSlider>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QDebug>
#include <QSettings>
#include <QStatusBar>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QTextFormat>
#include <QTableWidget>
#include <QHeaderView>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QtConcurrent/QtConcurrentRun>
#include <QtMath>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QMoveEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <utility>

namespace nbeditor {
namespace {

void addToolbarSeparator(QHBoxLayout *layout, QWidget *parent)
{
    auto *separator = new QFrame(parent);
    separator->setFrameShape(QFrame::VLine);
    separator->setFrameShadow(QFrame::Plain);
    separator->setStyleSheet(QStringLiteral("color: #394454; margin: 3px 2px;"));
    layout->addWidget(separator);
}

QString meshSettingsKey(const QString &id)
{
    return QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex());
}

// Dock window of an extra camera. It removes its view from the main window when closed.
class CameraDock final : public QDockWidget {
public:
    CameraDock(const QString &title, QWidget *parent)
        : QDockWidget(title, parent)
    {
    }
    std::function<void()> onClose;

protected:
    void closeEvent(QCloseEvent *event) override
    {
        if (onClose) onClose();
        QDockWidget::closeEvent(event);
        deleteLater();
    }
};

QString appStyleSheet()
{
    return QStringLiteral(R"STYLE(
        QMainWindow, QWidget { background: #11151d; color: #dce3ef; }
        QLabel { color: #cbd5e1; background: transparent; }
        QPushButton, QComboBox, QLineEdit, QSpinBox, QDoubleSpinBox {
            background: #202733; border: 1px solid #394454; border-radius: 5px;
            padding: 5px 7px; color: #e6edf7;
        }
        QPushButton:hover { background: #2b3544; border-color: #6b8ab5; }
        QPushButton:disabled { color: #6b7584; }
        QPushButton:checked { background: #244e49; border-color: #55d6a4; }
        QCheckBox { spacing: 5px; padding: 2px 0; }
        QCheckBox::indicator { width: 13px; height: 13px; }
        QCheckBox::indicator:unchecked { border: 1px solid #637086; background: #171c25; border-radius: 3px; }
        QCheckBox::indicator:checked { border: 1px solid #55d6a4; background: #258563; border-radius: 3px; }
        QFrame#panel { background: #191f29; border: 1px solid #2e3745; border-radius: 8px; }
        QLabel#fileTitle { font-size: 13px; font-weight: 600; padding-left: 5px; }
        QLabel#editorStatus, QLabel#searchResult { color: #9eacc0; }
        QPlainTextEdit#truckSourceEditor {
            background: #10151d; color: #d9e2f0; border: 1px solid #303a49;
            border-radius: 5px; padding: 7px; selection-background-color: #275d59;
        }
        QStatusBar { max-height: 0px; border: 0px; padding: 0px; margin: 0px; }
        QToolTip { background: #1b2230; color: #e6edf7; border: 1px solid #3a475b; padding: 5px; }

        QToolButton#dropButton, QToolButton#panelToggle {
            background: #202733; border: 1px solid #394454; border-radius: 5px;
            padding: 5px 9px; color: #e6edf7;
        }
        QToolButton#dropButton:hover, QToolButton#panelToggle:hover { background: #2b3544; border-color: #6b8ab5; }
        QToolButton#dropButton:disabled { color: #6b7584; }
        QToolButton#panelToggle:checked { background: #244e49; border-color: #55d6a4; }
        QFrame#dropPanel { background: #171c25; border: 1px solid #394454; }
        QCheckBox#dropCheck { padding: 5px 14px; spacing: 8px; background: transparent; }
        QCheckBox#dropCheck:hover { background: #244e49; }
        QRadioButton { spacing: 7px; padding: 4px 14px; background: transparent; }
        QRadioButton:hover { background: #244e49; }
        QPushButton#dropAction {
            text-align: left; border: none; background: transparent; padding: 6px 14px; border-radius: 0px;
        }
        QPushButton#dropAction:hover { background: #244e49; }
        QLabel#dropSeparator {
            color: #7f8da3; font-size: 10px; padding: 3px 12px 1px 12px; border-top: 1px solid #2c3544;
        }
        QLabel#formLabel { color: #aebbd0; font-weight: 600; }
        QLabel#formHint { color: #8190a6; font-size: 11px; }
        QLabel#toolPrompt {
            color: #ffd9a0; background: #2a2010; border: 1px solid #6b5326; border-radius: 5px; padding: 5px 8px;
        }
        QLabel#calcResult { color: #9de6c8; background: #14201d; border-radius: 4px; padding: 4px 6px; }
        QLabel#hintBar {
            background: #151b25; border: 1px solid #2c3544; border-radius: 5px; padding: 5px 8px; color: #cbd5e1;
        }
        QDockWidget { color: #dce3ef; }
        QDockWidget::title { background: #1a212c; padding: 6px 8px; border: 1px solid #2e3745; }
        QTabWidget::pane { border: 1px solid #2e3745; border-radius: 5px; }
        QTabBar::tab { background: #1a212c; border: 1px solid #2e3745; padding: 5px 12px; color: #aebbd0; }
        QTabBar::tab:selected { background: #244e49; color: #ffffff; }
        QGroupBox { border: 1px solid #2e3745; border-radius: 6px; margin-top: 10px; padding-top: 8px; }
        QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: #9eacc0; }
        QTreeWidget, QTableWidget, QListWidget {
            background: #10151d; border: 1px solid #303a49; border-radius: 5px; alternate-background-color: #141a24;
        }
        QTreeWidget::item:selected, QListWidget::item:selected, QTableWidget::item:selected { background: #275d59; color: #ffffff; }
        QHeaderView::section {
            background: #1a212c; color: #aebbd0; border: 0px; border-right: 1px solid #2e3745; padding: 4px 6px;
        }
        QScrollArea { border: none; }
        QScrollBar:vertical { background: #10151d; width: 11px; margin: 0px; }
        QScrollBar::handle:vertical { background: #36445a; border-radius: 5px; min-height: 24px; }
        QScrollBar:horizontal { background: #10151d; height: 11px; margin: 0px; }
        QScrollBar::handle:horizontal { background: #36445a; border-radius: 5px; min-width: 24px; }
        QScrollBar::add-line, QScrollBar::sub-line { height: 0px; width: 0px; }
        QSlider::groove:horizontal { height: 4px; background: #36445a; border-radius: 2px; }
        QSlider::handle:horizontal { width: 12px; margin: -5px 0px; background: #55d6a4; border-radius: 6px; }
    )STYLE");
}

} // namespace

MainWindow::MainWindow(const QString &initialFile, QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("NB Editor[*]"));
    resize(1780, 980);
    setDockOptions(QMainWindow::AllowTabbedDocks | QMainWindow::AllowNestedDocks | QMainWindow::AnimatedDocks);
    buildMenus();
    buildDocks();
    buildUi();

    settingsSaveTimer_ = new QTimer(this);
    settingsSaveTimer_->setSingleShot(true);
    settingsSaveTimer_->setInterval(350);
    connect(settingsSaveTimer_, &QTimer::timeout, this, [this] { saveSettings(); });
    restoreSettings();

    parseTimer_ = new QTimer(this);
    parseTimer_->setSingleShot(true);
    parseTimer_->setInterval(130);
    connect(parseTimer_, &QTimer::timeout, this, [this] { parseEditorContents(); });

    activeViewport_ = viewport_;
    connectViewport(viewport_);
    applyKeyBindings();

    // Parts palette -> every view and the source.
    connect(partsPanel_, &PartsPanel::toolChanged, this, [this](int tool, const QString &prompt) {
        toolMode_ = tool;
        toolPrompt_ = prompt;
        forEachViewport([&](Viewport3D *view) { view->setTool(static_cast<Viewport3D::Tool>(tool), prompt); });
    });
    connect(partsDock_, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (!visible) partsPanel_->stopTool();
    });
    connect(partsPanel_, &PartsPanel::pendingPicksChanged, this, [this](const QStringList &ids) {
        forEachViewport([&](Viewport3D *view) { view->setPendingPicks(ids); });
    });
    connect(partsPanel_, &PartsPanel::placementChanged, this, [this](double snap, double x, double y, double z) {
        placementSnap_ = snap;
        placementPlane_[0] = x;
        placementPlane_[1] = y;
        placementPlane_[2] = z;
        forEachViewport([&](Viewport3D *view) { view->setPlacement(snap, x, y, z); });
    });
    connect(partsPanel_, &PartsPanel::insertRequested, this, [this](const QVector<RowInsert> &rows, const QString &label) {
        insertRows(rows, label);
    });
    partsPanel_->setAnalysis(&analysis_);

    // Analysis panel.
    connect(analysisPanel_, &AnalysisPanel::nodeActivated, this, [this](const QString &id) {
        selectNode(id);
        if (Viewport3D *view = currentViewport()) view->focusNode(id);
    });
    connect(analysisPanel_, &AnalysisPanel::lineActivated, this, [this](int line) { editor_->goToLine(line); });
    connect(analysisPanel_, &AnalysisPanel::breakMapChanged, this, [this] { updateBreakMap(); });
    connect(analysisDock_, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible && hasDocument_) analysisPanel_->setAnalysis(&analysis_);
    });

    // Groups panel.
    connect(groupsPanel_, &GroupsPanel::newGroupRequested, this, [this](const QString &name) {
        std::vector<ror::Group> next = groups_;
        next.push_back(groupFromSelection(name));
        commitGroups(next, QStringLiteral("New group %1").arg(name));
    });
    connect(groupsPanel_, &GroupsPanel::addSelectionRequested, this, [this](int index) {
        if (index < 0 || index >= static_cast<int>(groups_.size())) return;
        std::vector<ror::Group> next = groups_;
        const ror::Group extra = groupFromSelection(qs(next[static_cast<size_t>(index)].name));
        ror::Group &target = next[static_cast<size_t>(index)];
        for (const std::string &id : extra.nodes) {
            if (std::find(target.nodes.begin(), target.nodes.end(), id) == target.nodes.end()) target.nodes.push_back(id);
        }
        for (const auto &beam : extra.beams) {
            bool known = false;
            for (const auto &have : target.beams) known = known || ror::sameBeam(have, beam.first, beam.second);
            if (!known) target.beams.push_back(beam);
        }
        for (const auto &triangle : extra.triangles) {
            bool known = false;
            for (const auto &have : target.triangles) known = known || ror::sameTriangle(have, triangle[0], triangle[1], triangle[2]);
            if (!known) target.triangles.push_back(triangle);
        }
        commitGroups(next, QStringLiteral("Add selection to group"));
    });
    connect(groupsPanel_, &GroupsPanel::removeSelectionRequested, this, [this](int index) {
        if (index < 0 || index >= static_cast<int>(groups_.size())) return;
        std::vector<ror::Group> next = groups_;
        ror::Group &target = next[static_cast<size_t>(index)];
        const ror::Group removal = groupFromSelection(qs(target.name));
        for (const std::string &id : removal.nodes) {
            target.nodes.erase(std::remove(target.nodes.begin(), target.nodes.end(), id), target.nodes.end());
        }
        for (const auto &beam : removal.beams) {
            target.beams.erase(std::remove_if(target.beams.begin(), target.beams.end(), [&](const auto &have) {
                return ror::sameBeam(have, beam.first, beam.second);
            }), target.beams.end());
        }
        for (const auto &triangle : removal.triangles) {
            target.triangles.erase(std::remove_if(target.triangles.begin(), target.triangles.end(), [&](const auto &have) {
                return ror::sameTriangle(have, triangle[0], triangle[1], triangle[2]);
            }), target.triangles.end());
        }
        commitGroups(next, QStringLiteral("Remove selection from group"));
    });
    connect(groupsPanel_, &GroupsPanel::selectRequested, this, [this](int index) {
        if (index < 0 || index >= static_cast<int>(groups_.size())) return;
        const ror::Group &group = groups_[static_cast<size_t>(index)];
        QStringList nodes;
        for (const std::string &id : group.nodes) nodes.push_back(qs(id));
        selectedLinks_.clear();
        selectedTriangles_.clear();
        for (const auto &beam : group.beams) selectedLinks_.insert(Viewport3D::linkKey(qs(beam.first), qs(beam.second)));
        for (const auto &t : group.triangles) {
            selectedTriangles_.insert(Viewport3D::triangleKey(qs(t[0]), qs(t[1]), qs(t[2])));
        }
        selectedNodes_.clear();
        for (const QString &id : nodes) {
            if (document_.findNode(id) && !selectedNodes_.contains(id)) selectedNodes_.push_back(id);
        }
        selectedNode_ = selectedNodes_.isEmpty() ? QString() : selectedNodes_.last();
        forEachViewport([&](Viewport3D *view) {
            view->setSelectionSet(selectedNodes_, selectedLinks_, selectedTriangles_, selectedNode_);
        });
        updateTransformControls();
    });
    connect(groupsPanel_, &GroupsPanel::renameRequested, this, [this](int index, const QString &name) {
        if (index < 0 || index >= static_cast<int>(groups_.size())) return;
        std::vector<ror::Group> next = groups_;
        next[static_cast<size_t>(index)].name = stdString(name);
        commitGroups(next, QStringLiteral("Rename group"));
    });
    connect(groupsPanel_, &GroupsPanel::colorRequested, this, [this](int index, const QColor &color) {
        if (index < 0 || index >= static_cast<int>(groups_.size())) return;
        std::vector<ror::Group> next = groups_;
        next[static_cast<size_t>(index)].color = stdString(color.name());
        commitGroups(next, QStringLiteral("Change group color"));
    });
    connect(groupsPanel_, &GroupsPanel::deleteRequested, this, [this](int index) {
        if (index < 0 || index >= static_cast<int>(groups_.size())) return;
        std::vector<ror::Group> next = groups_;
        next.erase(next.begin() + index);
        commitGroups(next, QStringLiteral("Delete group"));
    });
    connect(groupsPanel_, &GroupsPanel::visibilityChanged, this, [this] { updateGroupOverlays(); });

    connect(&undoStack_, &QUndoStack::indexChanged, this, [this] {
        if (suppressUndoRefresh_ || !hasDocument_) return;
        const QString text = document_.serialize();
        {
            const QSignalBlocker blocker(editor_);
            editor_->setPlainText(text);
        }
        liveSnapshot_ = editor_->toPlainText();
        editorDirty_ = editor_->toPlainText() != savedEditorText_;
        editorHadTrailingNewline_ = editor_->toPlainText().endsWith(QLatin1Char('\n'));
        refreshAnalysis(text);
        refreshView();
        updateWindowTitle();
    });

    updateEnabledState(false);
    statusBar()->setSizeGripEnabled(false);
    statusBar()->hide();
    if (!initialFile.isEmpty()) {
        loadFile(initialFile);
    } else {
        editorStatusLabel_->setText(QStringLiteral("Create a new .truck file or open an existing one"));
    }
}

void MainWindow::restoreSettings()
{
    QSettings settings;

    const QByteArray geometry = settings.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geometry.isEmpty() && !restoreGeometry(geometry)) {
        resize(1780, 980);
    }
    const QByteArray windowState = settings.value(QStringLiteral("window/dockState")).toByteArray();
    if (!windowState.isEmpty()) restoreState(windowState);

    const auto flag = [&settings](QCheckBox *check, const char *key, bool fallback) {
        check->setChecked(settings.value(QString::fromLatin1(key), fallback).toBool());
    };
    flag(nodesCheck_, "display/nodes", true);
    flag(beamsCheck_, "display/beams", true);
    flag(labelsCheck_, "display/ids", false);
    flag(weightsCheck_, "display/weights", false);
    flag(meshNamesCheck_, "display/meshNames", false);
    flag(modelsCheck_, "display/models", true);
    flag(attachmentsCheck_, "display/attachments", true);
    flag(invisibleCheck_, "display/invisibleBeams", false);
    flag(wheelsCheck_, "display/wheels", true);
    flag(cabTrianglesCheck_, "display/cabTriangles", true);
    flag(submeshTexturesCheck_, "display/submeshTextures", true);
    flag(submeshTwoSidedCheck_, "display/submeshTwoSided", true);
    for (auto it = linkChecks_.cbegin(); it != linkChecks_.cend(); ++it) {
        it.value()->setChecked(settings.value(QStringLiteral("display/link/%1").arg(it.key()), true).toBool());
    }
    for (auto it = markerChecks_.cbegin(); it != markerChecks_.cend(); ++it) {
        it.value()->setChecked(settings.value(QStringLiteral("display/marker/%1").arg(it.key()), true).toBool());
    }
    labelSizeSlider_->setValue(settings.value(QStringLiteral("display/labelSize"), 100).toInt());
    const int wheelMode = std::clamp(settings.value(QStringLiteral("display/wheelMode"), 0).toInt(), 0, 1);
    if (wheelMode < wheelModeButtons_.size()) wheelModeButtons_[wheelMode]->setChecked(true);

    const double savedMoveStep = settings.value(QStringLiteral("editor/moveStep"), 0.1).toDouble();
    int stepIndex = moveStepCombo_->findData(savedMoveStep);
    if (stepIndex < 0) stepIndex = moveStepCombo_->findData(0.1);
    if (stepIndex >= 0) moveStepCombo_->setCurrentIndex(stepIndex);

    viewport_->setMeshSearchPaths(settings.value(QStringLiteral("meshes/searchPaths")).toStringList());
    viewport_->setGlobalMeshOpacity(settings.value(QStringLiteral("meshes/globalOpacity"), 100).toInt());

    loadAppearance(settings);
    // Re-apply visual preferences after the controls have restored their values.
    configureViewport(viewport_);
    settingsRestored_ = true;
}

void MainWindow::saveSettings()
{
    QSettings settings;
    settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
    settings.setValue(QStringLiteral("window/dockState"), saveState());

    settings.setValue(QStringLiteral("display/nodes"), nodesCheck_->isChecked());
    settings.setValue(QStringLiteral("display/beams"), beamsCheck_->isChecked());
    settings.setValue(QStringLiteral("display/ids"), labelsCheck_->isChecked());
    settings.setValue(QStringLiteral("display/weights"), weightsCheck_->isChecked());
    settings.setValue(QStringLiteral("display/meshNames"), meshNamesCheck_->isChecked());
    settings.setValue(QStringLiteral("display/models"), modelsCheck_->isChecked());
    settings.setValue(QStringLiteral("display/attachments"), attachmentsCheck_->isChecked());
    settings.setValue(QStringLiteral("display/invisibleBeams"), invisibleCheck_->isChecked());
    settings.setValue(QStringLiteral("display/wheels"), wheelsCheck_->isChecked());
    settings.setValue(QStringLiteral("display/cabTriangles"), cabTrianglesCheck_->isChecked());
    settings.setValue(QStringLiteral("display/submeshTextures"), submeshTexturesCheck_->isChecked());
    settings.setValue(QStringLiteral("display/submeshTwoSided"), submeshTwoSidedCheck_->isChecked());
    for (auto it = linkChecks_.cbegin(); it != linkChecks_.cend(); ++it) {
        settings.setValue(QStringLiteral("display/link/%1").arg(it.key()), it.value()->isChecked());
    }
    for (auto it = markerChecks_.cbegin(); it != markerChecks_.cend(); ++it) {
        settings.setValue(QStringLiteral("display/marker/%1").arg(it.key()), it.value()->isChecked());
    }
    settings.setValue(QStringLiteral("display/labelSize"), labelSizeSlider_->value());
    for (int i = 0; i < wheelModeButtons_.size(); ++i) {
        if (wheelModeButtons_[i]->isChecked()) settings.setValue(QStringLiteral("display/wheelMode"), i);
    }
    saveAppearance(settings);
    settings.setValue(QStringLiteral("editor/moveStep"), moveStepCombo_->currentData());
    settings.setValue(QStringLiteral("meshes/searchPaths"), viewport_->meshSearchPaths());
    settings.setValue(QStringLiteral("meshes/globalOpacity"), viewport_->globalMeshOpacity());
    for (const MeshDisplayInfo &item : viewport_->meshDisplayItems()) {
        const QString key = QStringLiteral("meshes/instances/%1").arg(meshSettingsKey(item.id));
        settings.setValue(key + QStringLiteral("/id"), item.id);
        settings.setValue(key + QStringLiteral("/visible"), item.visible);
        settings.setValue(key + QStringLiteral("/opacity"), item.opacity);
    }
    settings.sync();
}

void MainWindow::showAppearance()
{
    if (appearanceDialog_) {
        appearanceDialog_->show();
        appearanceDialog_->raise();
        return;
    }
    auto *dialog = new AppearanceDialog(appearance_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->onChanged = [this](const Viewport3D::Appearance &value) {
        appearance_ = value;
        forEachViewport([&](Viewport3D *view) { view->setAppearance(value); });
        scheduleSettingsSave();
    };
    appearanceDialog_ = dialog;
    connect(dialog, &QObject::destroyed, this, [this] { appearanceDialog_ = nullptr; });
    dialog->show();
}

void MainWindow::loadAppearance(QSettings &settings)
{
    appearance_ = Viewport3D::defaultAppearance();
    appearance_.beamOpacity = std::clamp(settings.value(QStringLiteral("appearance/beamOpacity"), 1.0).toDouble(), 0.05, 1.0);
    appearance_.beamWidth = std::clamp(settings.value(QStringLiteral("appearance/beamWidth"), 1.0).toDouble(), 0.4, 4.0);
    appearance_.nodeSize = std::clamp(settings.value(QStringLiteral("appearance/nodeSize"), 1.0).toDouble(), 0.4, 4.0);
    appearance_.nodeOpacity = std::clamp(settings.value(QStringLiteral("appearance/nodeOpacity"), 1.0).toDouble(), 0.05, 1.0);
    const auto loadColor = [&settings](QHash<QString, QColor> &colors, const QString &group, const QString &name) {
        const QString key = QStringLiteral("appearance/%1/%2").arg(group, name);
        if (!settings.contains(key)) return;
        const QColor color(settings.value(key).toString());
        if (color.isValid()) colors.insert(name, color);
    };
    for (const QString &type : Viewport3D::beamTypeNames()) {
        loadColor(appearance_.beamColors, QStringLiteral("beamColor"), type);
        const QString widthKey = QStringLiteral("appearance/beamWidthOf/") + type;
        if (settings.contains(widthKey)) appearance_.beamWidths.insert(type, settings.value(widthKey).toDouble());
    }
    for (const QString &kind : Viewport3D::nodeKindNames()) loadColor(appearance_.nodeColors, QStringLiteral("nodeColor"), kind);
    for (const QString &section : Viewport3D::markerTypeNames()) loadColor(appearance_.markerColors, QStringLiteral("markerColor"), section);
}

void MainWindow::saveAppearance(QSettings &settings) const
{
    settings.setValue(QStringLiteral("appearance/beamOpacity"), appearance_.beamOpacity);
    settings.setValue(QStringLiteral("appearance/beamWidth"), appearance_.beamWidth);
    settings.setValue(QStringLiteral("appearance/nodeSize"), appearance_.nodeSize);
    settings.setValue(QStringLiteral("appearance/nodeOpacity"), appearance_.nodeOpacity);
    for (const QString &type : Viewport3D::beamTypeNames()) {
        settings.setValue(QStringLiteral("appearance/beamColor/") + type, appearance_.beamColors.value(type).name(QColor::HexArgb));
        const QString widthKey = QStringLiteral("appearance/beamWidthOf/") + type;
        if (appearance_.beamWidths.contains(type)) settings.setValue(widthKey, appearance_.beamWidths.value(type));
        else settings.remove(widthKey);
    }
    for (const QString &kind : Viewport3D::nodeKindNames()) {
        settings.setValue(QStringLiteral("appearance/nodeColor/") + kind, appearance_.nodeColors.value(kind).name(QColor::HexArgb));
    }
    for (const QString &section : Viewport3D::markerTypeNames()) {
        settings.setValue(QStringLiteral("appearance/markerColor/") + section, appearance_.markerColors.value(section).name(QColor::HexArgb));
    }
}

void MainWindow::scheduleSettingsSave()
{
    if (settingsRestored_ && settingsSaveTimer_) settingsSaveTimer_->start();
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    scheduleSettingsSave();
}

void MainWindow::moveEvent(QMoveEvent *event)
{
    QMainWindow::moveEvent(event);
    scheduleSettingsSave();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (maybeSave()) {
        if (settingsSaveTimer_) settingsSaveTimer_->stop();
        saveSettings();
        for (Viewport3D *view : extraViewports_) view->shutdownMeshLoader();
        if (viewport_) viewport_->shutdownMeshLoader();
        event->accept();
    } else {
        event->ignore();
    }
}

// Every action of the program is a command with an id, a label and a default key, so the
// shortcuts can be changed in Settings. Commands marked viewport are single keys that are
// handled while the 3D view has the focus; all others are application shortcuts.
void MainWindow::registerCommand(const QString &id, const QString &label, const QString &group,
                                 const QString &defaultKey, bool viewport, const std::function<void()> &run)
{
    Command command;
    command.id = id;
    command.label = label;
    command.group = group;
    command.defaultKey = defaultKey;
    command.viewport = viewport;
    command.run = run;
    command.action = new QAction(label, this);
    connect(command.action, &QAction::triggered, this, [run] { run(); });
    if (!viewport) {
        command.action->setShortcutContext(Qt::ApplicationShortcut);
        addAction(command.action);
    }
    commands_.push_back(command);
}

QAction *MainWindow::commandAction(const QString &id) const
{
    for (const Command &command : commands_) {
        if (command.id == id) return command.action;
    }
    return nullptr;
}

QString MainWindow::keyOf(const Command &command) const
{
    const auto it = keyOverrides_.constFind(command.id);
    return it != keyOverrides_.constEnd() ? it.value() : command.defaultKey;
}

void MainWindow::applyKeyBindings()
{
    QHash<QString, QString> viewportKeys;
    for (const Command &command : commands_) {
        const QString key = keyOf(command);
        if (command.viewport) {
            if (!key.isEmpty()) viewportKeys.insert(key, command.id);
        } else {
            command.action->setShortcut(QKeySequence(key, QKeySequence::PortableText));
        }
    }
    forEachViewport([&](Viewport3D *view) { view->setKeyBindings(viewportKeys); });
}

void MainWindow::runCommand(const QString &id)
{
    for (const Command &command : commands_) {
        if (command.id == id) {
            command.run();
            return;
        }
    }
}

void MainWindow::activateTool(const QString &sectionName)
{
    if (!hasDocument_) return;
    partsDock_->show();
    partsDock_->raise();
    partsPanel_->selectSection(sectionName);
}

void MainWindow::showKeybindings()
{
    QVector<KeyBindingRow> rows;
    for (const Command &command : commands_) {
        KeyBindingRow row;
        row.id = command.id;
        row.label = command.label;
        row.group = command.group;
        row.defaultKey = command.defaultKey;
        row.currentKey = keyOf(command);
        row.viewport = command.viewport;
        rows.push_back(row);
    }
    KeybindDialog dialog(rows, this);
    if (dialog.exec() != QDialog::Accepted) return;
    const QHash<QString, QString> keys = dialog.keys();
    keyOverrides_.clear();
    QSettings settings;
    settings.remove(QStringLiteral("keys"));
    for (const Command &command : commands_) {
        const QString key = keys.value(command.id, command.defaultKey);
        if (key != command.defaultKey) {
            keyOverrides_.insert(command.id, key);
            settings.setValue(QStringLiteral("keys/") + command.id, key);
        }
    }
    settings.sync();
    applyKeyBindings();
    editorStatusLabel_->setText(QStringLiteral("Keyboard shortcuts saved"));
}

void MainWindow::buildMenus()
{
    const auto toggle = [this](QCheckBox *MainWindow::*member) {
        return [this, member] {
            if (QCheckBox *check = this->*member) check->setChecked(!check->isChecked());
        };
    };
    // ---- file
    registerCommand(QStringLiteral("file.new"), QStringLiteral("New .truck"), QStringLiteral("File"), QString(), false, [this] { createNewDocument(); });
    registerCommand(QStringLiteral("file.open"), QStringLiteral("Open file or mod…"), QStringLiteral("File"), QStringLiteral("Ctrl+O"), false, [this] { openDialog(); });
    registerCommand(QStringLiteral("file.save"), QStringLiteral("Save"), QStringLiteral("File"), QStringLiteral("Ctrl+S"), false, [this] { saveFile(); });
    registerCommand(QStringLiteral("file.saveas"), QStringLiteral("Save As…"), QStringLiteral("File"), QStringLiteral("Ctrl+Shift+S"), false, [this] { saveFileAs(); });
    registerCommand(QStringLiteral("file.saveall"), QStringLiteral("Save all"), QStringLiteral("File"), QStringLiteral("Ctrl+Alt+S"), false, [this] { saveAll(); });
    registerCommand(QStringLiteral("file.close"), QStringLiteral("Close tab"), QStringLiteral("File"), QStringLiteral("Ctrl+W"), false, [this] { closeTab(tabWidget_->currentIndex()); });
    registerCommand(QStringLiteral("file.quit"), QStringLiteral("Quit"), QStringLiteral("File"), QStringLiteral("Ctrl+Q"), false, [this] { close(); });
    // ---- edit
    registerCommand(QStringLiteral("edit.undo"), QStringLiteral("Undo"), QStringLiteral("Edit"), QStringLiteral("Ctrl+Z"), false, [this] {
        CodeEditor *shown = visibleEditor();
        if (shown->hasFocus() && shown->document()->isUndoAvailable()) shown->undo();
        else undoStack_.undo();
    });
    registerCommand(QStringLiteral("edit.redo"), QStringLiteral("Redo"), QStringLiteral("Edit"), QStringLiteral("Ctrl+Shift+Z"), false, [this] {
        CodeEditor *shown = visibleEditor();
        if (shown->hasFocus() && shown->document()->isRedoAvailable()) shown->redo();
        else undoStack_.redo();
    });
    registerCommand(QStringLiteral("edit.find"), QStringLiteral("Find in code…"), QStringLiteral("Edit"), QStringLiteral("Ctrl+F"), false, [this] { showCodeSearch(); });
    // ---- display (application shortcuts)
    registerCommand(QStringLiteral("display.ids"), QStringLiteral("Node IDs → IDs and weights → off"), QStringLiteral("Display"), QStringLiteral("Ctrl+N"), false, [this] {
        const bool ids = labelsCheck_->isChecked();
        const bool weights = weightsCheck_->isChecked();
        if (!ids && !weights) labelsCheck_->setChecked(true);
        else if (ids && !weights) weightsCheck_->setChecked(true);
        else {
            labelsCheck_->setChecked(false);
            weightsCheck_->setChecked(false);
        }
    });
    registerCommand(QStringLiteral("display.beams"), QStringLiteral("Show beams"), QStringLiteral("Display"), QStringLiteral("Ctrl+B"), false, toggle(&MainWindow::beamsCheck_));
    registerCommand(QStringLiteral("display.nodes"), QStringLiteral("Show nodes"), QStringLiteral("Display"), QStringLiteral("Ctrl+M"), false, toggle(&MainWindow::nodesCheck_));
    registerCommand(QStringLiteral("display.invisible"), QStringLiteral("Show invisible beams"), QStringLiteral("Display"), QStringLiteral("Ctrl+I"), false, toggle(&MainWindow::invisibleCheck_));
    registerCommand(QStringLiteral("display.wheels"), QStringLiteral("Show wheels"), QStringLiteral("Display"), QStringLiteral("Ctrl+Shift+W"), false, toggle(&MainWindow::wheelsCheck_));
    registerCommand(QStringLiteral("display.cab"), QStringLiteral("Show cab triangles"), QStringLiteral("Display"), QStringLiteral("Ctrl+Shift+B"), false, toggle(&MainWindow::cabTrianglesCheck_));
    registerCommand(QStringLiteral("display.submesh"), QStringLiteral("Show textured submesh"), QStringLiteral("Display"), QStringLiteral("Ctrl+Shift+M"), false, toggle(&MainWindow::submeshTexturesCheck_));
    registerCommand(QStringLiteral("display.mesh"), QStringLiteral("Show models"), QStringLiteral("Display"), QStringLiteral("Ctrl+Shift+L"), false, toggle(&MainWindow::modelsCheck_));
    registerCommand(QStringLiteral("display.attachments"), QStringLiteral("Show attachment frames"), QStringLiteral("Display"), QStringLiteral("Ctrl+Shift+A"), false, toggle(&MainWindow::attachmentsCheck_));
    // ---- windows
    registerCommand(QStringLiteral("window.source"), QStringLiteral("Source window"), QStringLiteral("Windows"), QStringLiteral("F1"), false, [this] { sourceDock_->toggleViewAction()->trigger(); });
    registerCommand(QStringLiteral("window.parts"), QStringLiteral("Parts window"), QStringLiteral("Windows"), QStringLiteral("F2"), false, [this] { partsDock_->toggleViewAction()->trigger(); });
    registerCommand(QStringLiteral("window.analysis"), QStringLiteral("Analysis window"), QStringLiteral("Windows"), QStringLiteral("F4"), false, [this] { analysisDock_->toggleViewAction()->trigger(); });
    registerCommand(QStringLiteral("window.groups"), QStringLiteral("Groups window"), QStringLiteral("Windows"), QStringLiteral("F5"), false, [this] { groupsDock_->toggleViewAction()->trigger(); });
    registerCommand(QStringLiteral("tab.next"), QStringLiteral("Next file tab"), QStringLiteral("Windows"), QStringLiteral("Ctrl+Tab"), false, [this] { switchTab(1); });
    registerCommand(QStringLiteral("tab.previous"), QStringLiteral("Previous file tab"), QStringLiteral("Windows"), QStringLiteral("Ctrl+Shift+Tab"), false, [this] { switchTab(-1); });
    // ---- settings
    registerCommand(QStringLiteral("view.meshes"), QStringLiteral("Manage meshes…"), QStringLiteral("Settings"), QString(), false, [this] { openMeshManager(); });
    registerCommand(QStringLiteral("settings.appearance"), QStringLiteral("Appearance (colours, widths, opacity)…"), QStringLiteral("Settings"), QString(), false, [this] { showAppearance(); });
    registerCommand(QStringLiteral("settings.keys"), QStringLiteral("Keyboard shortcuts…"), QStringLiteral("Settings"), QString(), false, [this] { showKeybindings(); });
    // ---- 3D view: standard views (RoR vehicles face -X, their left side is +Z)
    const struct { const char *id; const char *label; const char *key; int preset; } views[] = {
        {"view.right", "Right side view", "1", 1}, {"view.left", "Left side view", "2", 2}, {"view.front", "Front view", "3", 3},
        {"view.back", "Back view", "4", 4}, {"view.top", "Top view", "5", 5}, {"view.bottom", "Bottom view", "6", 6},
        {"view.default", "Default perspective view", "0", 0}
    };
    for (const auto &view : views) {
        const int preset = view.preset;
        registerCommand(QString::fromLatin1(view.id), QString::fromLatin1(view.label), QStringLiteral("3D view"), QString::fromLatin1(view.key), true,
                        [this, preset] { applyViewPreset(preset); });
    }
    registerCommand(QStringLiteral("camera.ortho"), QStringLiteral("Orthographic / perspective"), QStringLiteral("3D view"), QStringLiteral("C"), true, [this] {
        if (Viewport3D *view = currentViewport()) {
            view->setOrthographic(!view->isOrthographic());
            updateCameraControls();
        }
    });
    registerCommand(QStringLiteral("camera.fit"), QStringLiteral("Fit the vehicle in the view"), QStringLiteral("3D view"), QStringLiteral("R"), true, [this] {
        if (Viewport3D *view = currentViewport()) view->fitCamera();
    });
    registerCommand(QStringLiteral("camera.focus"), QStringLiteral("Centre on the selection"), QStringLiteral("3D view"), QStringLiteral("F"), true, [this] {
        if (Viewport3D *view = currentViewport()) view->focusSelection();
    });
    // ---- 3D view: placement tools
    const struct { const char *id; const char *label; const char *key; const char *section; } tools[] = {
        {"tool.node", "Place nodes", "N", ""}, {"tool.beam", "Place beams", "B", "beams"}, {"tool.shock", "Place shocks", "S", "shocks"},
        {"tool.hydro", "Place hydros", "H", "hydros"}, {"tool.wheel", "Place wheels", "W", "wheels2"},
        {"tool.triangle", "Place cab triangles", "T", "cab"}, {"tool.prop", "Place props", "P", "props"}
    };
    for (const auto &tool : tools) {
        const QString section = QString::fromLatin1(tool.section);
        registerCommand(QString::fromLatin1(tool.id), QString::fromLatin1(tool.label), QStringLiteral("Tools"), QString::fromLatin1(tool.key), true,
                        [this, section] { activateTool(section.isEmpty() ? qs(ror::nodeSectionName(analysis_)) : section); });
    }

    // Saved changes of the default keys.
    QSettings keySettings;
    for (const Command &command : commands_) {
        const QString key = QStringLiteral("keys/") + command.id;
        if (keySettings.contains(key)) keyOverrides_.insert(command.id, keySettings.value(key).toString());
    }
    newAction_ = commandAction(QStringLiteral("file.new"));
    openAction_ = commandAction(QStringLiteral("file.open"));
    saveAction_ = commandAction(QStringLiteral("file.save"));
    saveAsAction_ = commandAction(QStringLiteral("file.saveas"));
    closeAction_ = commandAction(QStringLiteral("file.close"));
    quitAction_ = commandAction(QStringLiteral("file.quit"));
    undoAction_ = commandAction(QStringLiteral("edit.undo"));
    redoAction_ = commandAction(QStringLiteral("edit.redo"));
    findAction_ = commandAction(QStringLiteral("edit.find"));
    fitAction_ = commandAction(QStringLiteral("camera.fit"));
    meshesAction_ = commandAction(QStringLiteral("view.meshes"));
    applyKeyBindings();
}

void MainWindow::buildDocks()
{
    const QDockWidget::DockWidgetFeatures features = QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable
                                                   | QDockWidget::DockWidgetFloatable;
    sourceDock_ = new QDockWidget(QStringLiteral("Source"), this);
    sourceDock_->setObjectName(QStringLiteral("sourceDock"));
    sourceDock_->setFeatures(features);
    sourceDock_->setWidget(buildSourcePanel(sourceDock_));
    addDockWidget(Qt::LeftDockWidgetArea, sourceDock_);

    partsPanel_ = new PartsPanel;
    partsDock_ = new QDockWidget(QStringLiteral("Parts"), this);
    partsDock_->setObjectName(QStringLiteral("partsDock"));
    partsDock_->setFeatures(features);
    partsDock_->setWidget(partsPanel_);
    addDockWidget(Qt::RightDockWidgetArea, partsDock_);

    analysisPanel_ = new AnalysisPanel;
    analysisDock_ = new QDockWidget(QStringLiteral("Analysis"), this);
    analysisDock_->setObjectName(QStringLiteral("analysisDock"));
    analysisDock_->setFeatures(features);
    analysisDock_->setWidget(analysisPanel_);
    addDockWidget(Qt::RightDockWidgetArea, analysisDock_);

    groupsPanel_ = new GroupsPanel;
    groupsDock_ = new QDockWidget(QStringLiteral("Groups"), this);
    groupsDock_->setObjectName(QStringLiteral("groupsDock"));
    groupsDock_->setFeatures(features);
    groupsDock_->setWidget(groupsPanel_);
    addDockWidget(Qt::RightDockWidgetArea, groupsDock_);

    // The files of an opened mod.
    projectTree_ = new QTreeWidget;
    projectTree_->setHeaderHidden(true);
    projectDock_ = new QDockWidget(QStringLiteral("Project"), this);
    projectDock_->setObjectName(QStringLiteral("projectDock"));
    projectDock_->setFeatures(features);
    projectDock_->setWidget(projectTree_);
    addDockWidget(Qt::RightDockWidgetArea, projectDock_);
    connect(projectTree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
        const QString entry = item->data(0, Qt::UserRole).toString();
        if (!entry.isEmpty()) openArchiveEntry(entry);
    });

    tabifyDockWidget(partsDock_, analysisDock_);
    tabifyDockWidget(analysisDock_, groupsDock_);
    tabifyDockWidget(groupsDock_, projectDock_);
    projectDock_->hide();
    partsDock_->raise();
    resizeDocks({sourceDock_, partsDock_}, {640, 430}, Qt::Horizontal);
}

QWidget *MainWindow::buildSourcePanel(QWidget *parent)
{
    auto *editorPanel = new QFrame(parent);
    editorPanel->setObjectName(QStringLiteral("panel"));
    editorPanel->setMinimumWidth(350);
    auto *layout = new QVBoxLayout(editorPanel);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(6);

    auto *header = new QHBoxLayout;
    auto *title = new QLabel(QStringLiteral("Source · live 3D preview"), editorPanel);
    title->setStyleSheet(QStringLiteral("font-weight: 600; font-size: 13px;"));
    editorStatusLabel_ = new QLabel(QStringLiteral("Open a file or create a new document"), editorPanel);
    editorStatusLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    editorStatusLabel_->setObjectName(QStringLiteral("editorStatus"));
    header->addWidget(title);
    header->addWidget(editorStatusLabel_, 1);
    layout->addLayout(header);

    // While no file is open a disabled editor fills the space; open files live in tabs.
    editorStack_ = new QStackedWidget(editorPanel);
    placeholderEditor_ = new CodeEditor(editorStack_);
    placeholderEditor_->setObjectName(QStringLiteral("truckSourceEditor"));
    placeholderEditor_->setLineWrapMode(QPlainTextEdit::NoWrap);
    placeholderEditor_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    placeholderEditor_->setPlaceholderText(QStringLiteral("Open a .truck file or a mod (.zip) with File → Open. Changes update the 3D view automatically."));
    editor_ = placeholderEditor_;
    highlighter_ = nullptr;
    editorStack_->addWidget(placeholderEditor_);
    tabWidget_ = new QTabWidget(editorStack_);
    tabWidget_->setTabsClosable(true);
    tabWidget_->setMovable(true);
    tabWidget_->setDocumentMode(true);
    editorStack_->addWidget(tabWidget_);
    connect(tabWidget_, &QTabWidget::currentChanged, this, [this](int index) { onTabChanged(index); });
    connect(tabWidget_, &QTabWidget::tabCloseRequested, this, [this](int index) { closeTab(index); });

    // Tools: insert a section from the full list of RoR sections, generate a GUID.
    auto *tools = new QHBoxLayout;
    tools->setSpacing(5);
    auto *sectionsButton = new DropdownButton(QStringLiteral("Insert section ▾"), editorPanel);
    sectionsButton->setToolTip(QStringLiteral("Insert any Rigs of Rods section with a commented signature and an example row"));
    auto *picker = new QWidget(sectionsButton->panel());
    auto *pickerLayout = new QVBoxLayout(picker);
    pickerLayout->setContentsMargins(6, 6, 6, 6);
    auto *filter = new QLineEdit(picker);
    filter->setPlaceholderText(QStringLiteral("Filter sections…"));
    auto *sectionList = new QListWidget(picker);
    sectionList->setMinimumSize(380, 320);
    for (const ror::Section &section : ror::allSections()) {
        if (section.name.rfind("end", 0) == 0) continue;
        auto *item = new QListWidgetItem(qs(section.display) + QStringLiteral("   —   ") + qs(section.summary), sectionList);
        item->setData(Qt::UserRole, qs(section.name));
        item->setToolTip(qs(section.summary));
        item->setForeground(categoryColor(qs(section.category)));
    }
    pickerLayout->addWidget(filter);
    pickerLayout->addWidget(sectionList);
    sectionsButton->panel()->addWidget(picker);
    connect(filter, &QLineEdit::textChanged, sectionList, [sectionList](const QString &text) {
        const QString needle = text.trimmed().toLower();
        for (int i = 0; i < sectionList->count(); ++i) {
            sectionList->item(i)->setHidden(!needle.isEmpty() && !sectionList->item(i)->text().toLower().contains(needle));
        }
    });
    connect(sectionList, &QListWidget::itemActivated, this, [this, sectionsButton](QListWidgetItem *item) {
        sectionsButton->panel()->hide();
        editor_->insertSectionTemplate(item->data(Qt::UserRole).toString());
        editor_->setFocus();
    });
    tools->addWidget(sectionsButton);
    documentWidgets_.push_back(sectionsButton);

    guidButton_ = new QPushButton(QStringLiteral("New GUID"), editorPanel);
    guidButton_->setToolTip(QStringLiteral("Insert a new GUID (Ctrl+Shift+G). Typing “guid” and pressing Enter does it automatically."));
    connect(guidButton_, &QPushButton::clicked, this, [this] {
        editor_->insertGuid();
        editor_->setFocus();
    });
    tools->addWidget(guidButton_);
    documentWidgets_.push_back(guidButton_);
    tools->addStretch(1);
    layout->addLayout(tools);

    searchBar_ = new QWidget(editorPanel);
    auto *searchLayout = new QHBoxLayout(searchBar_);
    searchLayout->setContentsMargins(0, 0, 0, 0);
    searchLayout->setSpacing(5);
    auto *searchLabel = new QLabel(QStringLiteral("Find:"), searchBar_);
    codeSearch_ = new QLineEdit(searchBar_);
    codeSearch_->setPlaceholderText(QStringLiteral("Search source code…"));
    codeSearch_->setClearButtonEnabled(true);
    searchResultLabel_ = new QLabel(searchBar_);
    searchResultLabel_->setObjectName(QStringLiteral("searchResult"));
    searchResultLabel_->setMinimumWidth(90);
    auto *closeSearchButton = new QPushButton(QStringLiteral("×"), searchBar_);
    closeSearchButton->setFixedWidth(30);
    closeSearchButton->setToolTip(QStringLiteral("Close search (Esc)"));
    searchLayout->addWidget(searchLabel);
    searchLayout->addWidget(codeSearch_, 1);
    searchLayout->addWidget(searchResultLabel_);
    searchLayout->addWidget(closeSearchButton);
    searchBar_->hide();
    layout->addWidget(searchBar_);

    layout->addWidget(editorStack_, 1);

    hintLabel_ = new QLabel(editorPanel);
    hintLabel_->setObjectName(QStringLiteral("hintBar"));
    hintLabel_->setTextFormat(Qt::RichText);
    hintLabel_->setWordWrap(true);
    hintLabel_->setMinimumHeight(46);
    hintLabel_->setText(QStringLiteral("Put the cursor in a row to see its columns. Hover a value for help."));
    layout->addWidget(hintLabel_);

    problemsLabel_ = new QLabel(QStringLiteral("Problems"), editorPanel);
    problemsLabel_->setObjectName(QStringLiteral("editorStatus"));
    layout->addWidget(problemsLabel_);
    problemsList_ = new QListWidget(editorPanel);
    problemsList_->setMaximumHeight(118);
    problemsList_->setToolTip(QStringLiteral("Click a problem to jump to its line"));
    layout->addWidget(problemsList_);

    connect(problemsList_, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        editor_->goToLine(item->data(Qt::UserRole).toInt());
    });
    connect(codeSearch_, &QLineEdit::textChanged, this, [this](const QString &text) {
        if (text.isEmpty()) {
            searchResultLabel_->clear();
            return;
        }
        CodeEditor *target = visibleEditor();
        QTextCursor cursor(target->document());
        cursor.movePosition(QTextCursor::Start);
        target->setTextCursor(cursor);
        findInCode(false);
    });
    connect(codeSearch_, &QLineEdit::returnPressed, this, [this] { findInCode(false); });
    connect(closeSearchButton, &QPushButton::clicked, this, [this] { hideCodeSearch(); });
    codeSearch_->installEventFilter(this);
    return editorPanel;
}

void MainWindow::buildUi()
{
    auto *central = new QWidget(this);
    auto *outer = new QVBoxLayout(central);
    outer->setContentsMargins(6, 6, 6, 6);
    outer->setSpacing(6);

    // ---- row 1: menus, panels, title
    auto *top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(5);
    // The rows are rebuilt each time the list opens, so changed shortcuts show up at once.
    const auto makeMenuButton = [&](const QString &text, const QStringList &ids) {
        auto *button = new DropdownButton(text + QStringLiteral(" ▾"), central);
        const auto fill = [this, button, ids] {
            DropdownPanel *panel = button->panel();
            panel->clearRows();
            for (const QString &id : ids) {
                if (id.isEmpty()) {
                    panel->addSeparator();
                    continue;
                }
                QAction *action = commandAction(id);
                if (!action) continue;
                QString keyText;
                for (const Command &command : commands_) {
                    if (command.id == id) keyText = QKeySequence(keyOf(command), QKeySequence::PortableText).toString(QKeySequence::NativeText);
                }
                panel->addActionRow(action, keyText);
            }
        };
        button->panel()->setAboutToShow(fill);
        fill();
        top->addWidget(button);
        return button;
    };
    makeMenuButton(QStringLiteral("File"), {QStringLiteral("file.new"), QStringLiteral("file.open"), QStringLiteral("file.save"),
                                            QStringLiteral("file.saveas"), QStringLiteral("file.saveall"), QString(), QStringLiteral("file.close"), QString(),
                                            QStringLiteral("file.quit")});
    makeMenuButton(QStringLiteral("Edit"), {QStringLiteral("edit.undo"), QStringLiteral("edit.redo"), QString(), QStringLiteral("edit.find")});
    makeMenuButton(QStringLiteral("View"), {QStringLiteral("camera.fit"), QStringLiteral("view.meshes")});
    makeMenuButton(QStringLiteral("Settings"), {QStringLiteral("settings.appearance"), QStringLiteral("settings.keys")});
    saveButton_ = new QPushButton(QStringLiteral("Save"), central);
    saveButton_->setToolTip(QStringLiteral("Save current document (Ctrl+S)"));
    top->addWidget(saveButton_);
    addToolbarSeparator(top, central);
    for (QDockWidget *dock : {sourceDock_, partsDock_, analysisDock_, groupsDock_, projectDock_}) {
        auto *toggle = new QToolButton(central);
        toggle->setObjectName(QStringLiteral("panelToggle"));
        toggle->setDefaultAction(dock->toggleViewAction());
        toggle->setToolTip(QStringLiteral("Show or hide the %1 window").arg(dock->windowTitle()));
        top->addWidget(toggle);
    }
    titleLabel_ = new QLabel(QStringLiteral("No file loaded"), central);
    titleLabel_->setObjectName(QStringLiteral("fileTitle"));
    titleLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    titleLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    top->addWidget(titleLabel_, 1);
    outer->addLayout(top);

    // ---- row 2: display toggles and camera
    auto *display = new QHBoxLayout;
    display->setContentsMargins(0, 0, 0, 0);
    display->setSpacing(5);
    buildDisplayBar(display, central);
    outer->addLayout(display);

    // ---- row 3: move / rotate
    auto *transformBar = new QHBoxLayout;
    transformBar->setContentsMargins(2, 0, 2, 0);
    transformBar->setSpacing(5);
    auto *stepLabel = new QLabel(QStringLiteral("Move step"), central);
    stepLabel->setStyleSheet(QStringLiteral("color: #9eacc0; font-weight: 600;"));
    moveStepCombo_ = new QComboBox(central);
    moveStepCombo_->setToolTip(QStringLiteral("Grid step used by the 3D move arrows and translation fields"));
    for (double step : {0.01, 0.05, 0.1, 0.25, 0.5, 1.0, 5.0, 10.0}) {
        moveStepCombo_->addItem(QString::number(step, 'g', 3), step);
    }
    moveStepCombo_->setCurrentIndex(2);
    transformBar->addWidget(stepLabel);
    transformBar->addWidget(moveStepCombo_);
    addToolbarSeparator(transformBar, central);

    auto makeCoordinateField = [central, transformBar](const QString &labelText, QDoubleSpinBox *&field,
                                         const QString &tooltip) {
        auto *label = new QLabel(labelText, central);
        label->setStyleSheet(QStringLiteral("color: #aebbd0;"));
        field = new QDoubleSpinBox(central);
        field->setRange(-1000000.0, 1000000.0);
        field->setDecimals(4);
        field->setSingleStep(0.1);
        field->setButtonSymbols(QAbstractSpinBox::NoButtons);
        field->setKeyboardTracking(false);
        field->setFixedWidth(78);
        field->setToolTip(tooltip);
        transformBar->addWidget(label);
        transformBar->addWidget(field);
    };

    auto *moveLabel = new QLabel(QStringLiteral("Move Δ"), central);
    moveLabel->setStyleSheet(QStringLiteral("color: #9eacc0; font-weight: 600;"));
    transformBar->addWidget(moveLabel);
    makeCoordinateField(QStringLiteral("X"), moveX_, QStringLiteral("Translate selected nodes along X"));
    makeCoordinateField(QStringLiteral("Y"), moveY_, QStringLiteral("Translate selected nodes along Y"));
    makeCoordinateField(QStringLiteral("Z"), moveZ_, QStringLiteral("Translate selected nodes along Z"));
    applyMoveButton_ = new QPushButton(QStringLiteral("Move"), central);
    applyMoveButton_->setToolTip(QStringLiteral("Apply translation to all selected nodes"));
    transformBar->addWidget(applyMoveButton_);
    addToolbarSeparator(transformBar, central);

    auto *rotateLabel = new QLabel(QStringLiteral("Rotate °"), central);
    rotateLabel->setStyleSheet(QStringLiteral("color: #9eacc0; font-weight: 600;"));
    transformBar->addWidget(rotateLabel);
    makeCoordinateField(QStringLiteral("X"), rotateX_, QStringLiteral("Rotation around X axis, in degrees"));
    makeCoordinateField(QStringLiteral("Y"), rotateY_, QStringLiteral("Rotation around Y axis, in degrees"));
    makeCoordinateField(QStringLiteral("Z"), rotateZ_, QStringLiteral("Rotation around Z axis, in degrees"));
    applyRotateButton_ = new QPushButton(QStringLiteral("Rotate"), central);
    applyRotateButton_->setToolTip(QStringLiteral("Rotate selected nodes around their collective center"));
    transformBar->addWidget(applyRotateButton_);
    transformBar->addStretch(1);
    outer->addLayout(transformBar);

    viewport_ = new Viewport3D(central);
    viewport_->setMinimumSize(380, 260);
    outer->addWidget(viewport_, 1);
    setCentralWidget(central);
    setStyleSheet(appStyleSheet());

    connect(saveButton_, &QPushButton::clicked, this, [this] { saveFile(); });
    connect(applyMoveButton_, &QPushButton::clicked, this, [this] { applyNodeTranslation(); });
    connect(applyRotateButton_, &QPushButton::clicked, this, [this] { applyNodeRotation(); });
    connect(moveStepCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const double step = moveStepCombo_->currentData().toDouble();
        forEachViewport([step](Viewport3D *view) { view->setMoveStep(step); });
        for (QDoubleSpinBox *field : {moveX_, moveY_, moveZ_}) field->setSingleStep(step);
        scheduleSettingsSave();
    });
    viewport_->setMoveStep(moveStepCombo_->currentData().toDouble());
}

void MainWindow::buildDisplayBar(QHBoxLayout *bar, QWidget *parent)
{
    auto *displayLabel = new QLabel(QStringLiteral("Display"), parent);
    displayLabel->setStyleSheet(QStringLiteral("font-weight: 600; color: #9eacc0; padding: 0 2px;"));
    bar->addWidget(displayLabel);

    const auto addDropdown = [&](const QString &text, const QString &tooltip) {
        auto *button = new DropdownButton(text + QStringLiteral(" ▾"), parent);
        button->setToolTip(tooltip);
        bar->addWidget(button);
        documentWidgets_.push_back(button);
        return button;
    };
    const auto allNone = [this](DropdownPanel *panel, const QStringList &sections, bool markers) {
        QPushButton *all = panel->addButtonRow(QStringLiteral("Show all"));
        connect(all, &QPushButton::clicked, this, [this, sections, markers] {
            for (const QString &section : sections) {
                if (QCheckBox *check = (markers ? markerChecks_ : linkChecks_).value(section)) check->setChecked(true);
            }
        });
        QPushButton *none = panel->addButtonRow(QStringLiteral("Hide all"));
        connect(none, &QPushButton::clicked, this, [this, sections, markers] {
            for (const QString &section : sections) {
                if (QCheckBox *check = (markers ? markerChecks_ : linkChecks_).value(section)) check->setChecked(false);
            }
        });
    };

    // ---- Nodes
    {
        DropdownButton *button = addDropdown(QStringLiteral("Nodes"), QStringLiteral("Node points and special node types"));
        DropdownPanel *panel = button->panel();
        nodesCheck_ = panel->addCheck(QStringLiteral("Nodes"), true, QStringLiteral("Show node points"));
        panel->addSeparator(QStringLiteral("Special nodes"));
        const struct { const char *section; const char *label; const char *tip; } markers[] = {
            {"slidenodes", "Slidenodes", "Nodes that slide along a rail"},
            {"exhausts", "Exhausts", "Exhaust origin and direction nodes"},
            {"fixes", "Fixes", "Nodes that are fixed in space"},
            {"contacters", "Contacters", "Nodes that collide with other vehicles"}
        };
        QStringList sections;
        for (const auto &marker : markers) {
            const QString section = QString::fromLatin1(marker.section);
            markerChecks_.insert(section, panel->addCheck(QString::fromLatin1(marker.label), true, QString::fromLatin1(marker.tip)));
            sections << section;
        }
        panel->addSeparator();
        allNone(panel, sections, true);
    }

    // ---- Beams
    {
        DropdownButton *button = addDropdown(QStringLiteral("Beams"), QStringLiteral("Beams and the types of beams that are drawn"));
        DropdownPanel *panel = button->panel();
        beamsCheck_ = panel->addCheck(QStringLiteral("Beams"), true, QStringLiteral("Show or hide all beam/link connections"));
        invisibleCheck_ = panel->addCheck(QStringLiteral("Invisible beams"), false, QStringLiteral("Show beams marked as invisible (i)"));
        panel->addSeparator(QStringLiteral("Beam types"));
        const struct { const char *section; const char *label; } types[] = {
            {"beams", "Beams"}, {"shocks", "Shocks"}, {"shocks2", "Shocks 2"}, {"shocks3", "Shocks 3"},
            {"hydros", "Hydros"}, {"commands", "Commands"}, {"commands2", "Commands 2"}, {"ropes", "Ropes"},
            {"animators", "Animators"}, {"triggers", "Triggers"}, {"exhausts", "Exhaust lines"}
        };
        QStringList sections;
        for (const auto &type : types) {
            const QString section = QString::fromLatin1(type.section);
            linkChecks_.insert(section, panel->addCheck(QString::fromLatin1(type.label), true));
            sections << section;
        }
        panel->addSeparator();
        allNone(panel, sections, false);
    }

    // ---- Labels
    {
        DropdownButton *button = addDropdown(QStringLiteral("Labels"), QStringLiteral("Node IDs and node weights"));
        DropdownPanel *panel = button->panel();
        labelsCheck_ = panel->addCheck(QStringLiteral("Node IDs  (L)"), false, QStringLiteral("Show node IDs"));
        weightsCheck_ = panel->addCheck(QStringLiteral("Node weights (kg)"), false,
            QStringLiteral("Show the mass of every node, calculated like RoR does from the dry mass, cargo, load_weight and minimass"));
        panel->addSeparator(QStringLiteral("Label size"));
        auto *sizeRow = new QWidget(panel);
        auto *sizeLayout = new QHBoxLayout(sizeRow);
        sizeLayout->setContentsMargins(14, 2, 14, 6);
        labelSizeSlider_ = new QSlider(Qt::Horizontal, sizeRow);
        labelSizeSlider_->setRange(70, 250);
        labelSizeSlider_->setValue(100);
        sizeLayout->addWidget(labelSizeSlider_);
        panel->addWidget(sizeRow);
    }

    // ---- Wheels
    {
        DropdownButton *button = addDropdown(QStringLiteral("Wheels"), QStringLiteral("Wheel display"));
        DropdownPanel *panel = button->panel();
        wheelsCheck_ = panel->addCheck(QStringLiteral("Wheels"), true, QStringLiteral("Show wheels"));
        panel->addSeparator(QStringLiteral("Wheel style"));
        const char *labels[] = {"As in the game", "Nodes and beams only"};
        const char *tips[] = {
            "Wheel meshes, or the face and band textures of the wheel (from the vehicle, its materials or the game); a wheel without any of those is shown as nodes and beams",
            "Only the wheel nodes and beams, never surfaces"
        };
        for (int i = 0; i < 2; ++i) {
            auto *radio = new QRadioButton(QString::fromLatin1(labels[i]), panel);
            radio->setToolTip(QString::fromLatin1(tips[i]));
            radio->setChecked(i == 0);
            panel->addWidget(radio);
            wheelModeButtons_.push_back(radio);
        }
    }

    // ---- Cab (simple toggle)
    cabTrianglesCheck_ = new QCheckBox(QStringLiteral("Cab"), parent);
    cabTrianglesCheck_->setChecked(true);
    cabTrianglesCheck_->setToolTip(QStringLiteral("Show the cab triangles as an overlay"));
    bar->addWidget(cabTrianglesCheck_);
    documentWidgets_.push_back(cabTrianglesCheck_);

    // ---- Submesh
    {
        DropdownButton *button = addDropdown(QStringLiteral("Submesh"), QStringLiteral("Textured cab surface"));
        DropdownPanel *panel = button->panel();
        submeshTexturesCheck_ = panel->addCheck(QStringLiteral("Textured submesh"), true,
            QStringLiteral("Show or hide textured submesh triangles independently of the Cab overlay"));
        submeshTwoSidedCheck_ = panel->addCheck(QStringLiteral("Two-sided surface"), true,
            QStringLiteral("Show both sides of the surface so it does not vanish when seen from behind or inside. "
                           "Switch off to draw it single-sided like RoR."));
    }

    // ---- Mesh
    {
        DropdownButton *button = addDropdown(QStringLiteral("Mesh"), QStringLiteral("Imported 3D models"));
        DropdownPanel *panel = button->panel();
        modelsCheck_ = panel->addCheck(QStringLiteral("Models"), true, QStringLiteral("Show or hide all imported 3D mesh models"));
        meshNamesCheck_ = panel->addCheck(QStringLiteral("Mesh names"), false, QStringLiteral("Show labels for imported mesh models"));
        panel->addSeparator();
        QPushButton *manage = panel->addButtonRow(QStringLiteral("Manage meshes…"),
            QStringLiteral("Show or hide individual mesh assets and adjust their opacity"));
        connect(manage, &QPushButton::clicked, this, [this, panel] {
            panel->hide();
            openMeshManager();
        });
    }

    // ---- Attachments: everything that attaches to something else
    {
        DropdownButton *button = addDropdown(QStringLiteral("Attachments"),
            QStringLiteral("Mesh frames, hooks, ties, ropables, slide rails: everything that attaches to something else"));
        DropdownPanel *panel = button->panel();
        attachmentsCheck_ = panel->addCheck(QStringLiteral("Mesh attachment frames"), true,
            QStringLiteral("Show dashed mesh attachment frames and anchor points"));
        panel->addSeparator(QStringLiteral("Attachment nodes"));
        QStringList markerSections;
        const struct { const char *section; const char *label; const char *tip; } markers[] = {
            {"hooks", "Hooks", "Nodes that hook onto other hooks or ropables"},
            {"ties", "Ties", "Tie hooks that latch onto ropables"},
            {"ropables", "Ropables", "Nodes that ropes and ties may attach to"}
        };
        for (const auto &marker : markers) {
            const QString section = QString::fromLatin1(marker.section);
            markerChecks_.insert(section, panel->addCheck(QString::fromLatin1(marker.label), true, QString::fromLatin1(marker.tip)));
            markerSections << section;
        }
        panel->addSeparator(QStringLiteral("Rails"));
        QStringList linkSections;
        const struct { const char *section; const char *label; const char *tip; } rails[] = {
            {"slidenodes", "Slide rails", "Rails the slidenodes run on"},
            {"railgroups", "Rail groups", "Named rails (railgroups section)"}
        };
        for (const auto &rail : rails) {
            const QString section = QString::fromLatin1(rail.section);
            linkChecks_.insert(section, panel->addCheck(QString::fromLatin1(rail.label), true, QString::fromLatin1(rail.tip)));
            linkSections << section;
        }
        panel->addSeparator();
        QPushButton *all = panel->addButtonRow(QStringLiteral("Show all"));
        connect(all, &QPushButton::clicked, this, [this, markerSections, linkSections] {
            attachmentsCheck_->setChecked(true);
            for (const QString &s : markerSections) if (QCheckBox *c = markerChecks_.value(s)) c->setChecked(true);
            for (const QString &s : linkSections) if (QCheckBox *c = linkChecks_.value(s)) c->setChecked(true);
        });
        QPushButton *none = panel->addButtonRow(QStringLiteral("Hide all"));
        connect(none, &QPushButton::clicked, this, [this, markerSections, linkSections] {
            attachmentsCheck_->setChecked(false);
            for (const QString &s : markerSections) if (QCheckBox *c = markerChecks_.value(s)) c->setChecked(false);
            for (const QString &s : linkSections) if (QCheckBox *c = linkChecks_.value(s)) c->setChecked(false);
        });
    }

    addToolbarSeparator(bar, parent);

    // ---- Camera
    auto *cameraLabel = new QLabel(QStringLiteral("Camera"), parent);
    cameraLabel->setStyleSheet(QStringLiteral("font-weight: 600; color: #9eacc0; padding: 0 2px;"));
    bar->addWidget(cameraLabel);
    orthoButton_ = new QPushButton(QStringLiteral("Ortho"), parent);
    orthoButton_->setCheckable(true);
    orthoButton_->setToolTip(QStringLiteral("Orthographic / perspective projection (key C, changeable in Settings)"));
    bar->addWidget(orthoButton_);
    connect(orthoButton_, &QPushButton::clicked, this, [this](bool on) {
        if (Viewport3D *view = currentViewport()) view->setOrthographic(on);
    });

    auto *viewsButton = new DropdownButton(QStringLiteral("Views ▾"), parent);
    viewsButton->setToolTip(QStringLiteral("Standard views. Keys 1-6: right, left, front, back, top, bottom; 0 default (changeable in Settings)"));
    {
        const struct { const char *label; int preset; } views[] = {
            {"Right side", 1}, {"Left side", 2}, {"Front", 3}, {"Back", 4}, {"Top", 5}, {"Bottom", 6}, {"Default perspective", 0}
        };
        DropdownPanel *panel = viewsButton->panel();
        for (const auto &view : views) {
            QPushButton *row = panel->addButtonRow(QString::fromUtf8(view.label));
            const int preset = view.preset;
            connect(row, &QPushButton::clicked, this, [this, panel, preset] {
                panel->hide();
                applyViewPreset(preset);
            });
        }
    }
    bar->addWidget(viewsButton);
    documentWidgets_.push_back(viewsButton);

    camerasButton_ = new DropdownButton(QStringLiteral("Cameras ▾"), parent);
    camerasButton_->setToolTip(QStringLiteral("Open extra camera windows (top, side, ...) that can be moved around"));
    camerasButton_->panel()->setAboutToShow([this] {
        DropdownPanel *panel = camerasButton_->panel();
        panel->clearRows();
        panel->addSeparator(QStringLiteral("Add a camera window"));
        const struct { const char *label; int preset; } presets[] = {
            {"+ Perspective", 0}, {"+ Top", 5}, {"+ Right side", 1}, {"+ Front", 3}
        };
        for (const auto &preset : presets) {
            QPushButton *row = panel->addButtonRow(QString::fromLatin1(preset.label));
            const int value = preset.preset;
            connect(row, &QPushButton::clicked, this, [this, panel, value] {
                panel->hide();
                addCameraWindow(value);
            });
        }
        if (!cameraDocks_.isEmpty()) {
            panel->addSeparator(QStringLiteral("Open camera windows"));
            for (auto it = cameraDocks_.cbegin(); it != cameraDocks_.cend(); ++it) {
                QDockWidget *dock = it.value();
                QPushButton *row = panel->addButtonRow(QStringLiteral("Remove ") + dock->windowTitle());
                connect(row, &QPushButton::clicked, this, [panel, dock] {
                    panel->hide();
                    dock->close();
                });
            }
        }
    });
    bar->addWidget(camerasButton_);
    documentWidgets_.push_back(camerasButton_);
    documentWidgets_.push_back(orthoButton_);
    bar->addStretch(1);

    // ---- connect the toggles to every view
    const auto bind = [this](QCheckBox *check, void (Viewport3D::*setter)(bool)) {
        connect(check, &QCheckBox::toggled, this, [this, setter](bool on) {
            forEachViewport([&](Viewport3D *view) { (view->*setter)(on); });
            scheduleSettingsSave();
        });
    };
    bind(nodesCheck_, &Viewport3D::setShowNodes);
    bind(beamsCheck_, &Viewport3D::setShowBeams);
    bind(labelsCheck_, &Viewport3D::setShowLabels);
    bind(weightsCheck_, &Viewport3D::setShowWeights);
    bind(meshNamesCheck_, &Viewport3D::setShowMeshLabels);
    bind(modelsCheck_, &Viewport3D::setShowMeshes);
    bind(attachmentsCheck_, &Viewport3D::setShowAttachments);
    bind(invisibleCheck_, &Viewport3D::setShowInvisible);
    bind(wheelsCheck_, &Viewport3D::setShowWheels);
    bind(cabTrianglesCheck_, &Viewport3D::setShowCabTriangles);
    bind(submeshTexturesCheck_, &Viewport3D::setShowSubmeshTextures);
    bind(submeshTwoSidedCheck_, &Viewport3D::setSubmeshDoubleSided);
    for (auto it = linkChecks_.cbegin(); it != linkChecks_.cend(); ++it) {
        const QString section = it.key();
        connect(it.value(), &QCheckBox::toggled, this, [this, section](bool on) {
            forEachViewport([&](Viewport3D *view) { view->setLinkSectionVisible(section, on); });
            scheduleSettingsSave();
        });
    }
    for (auto it = markerChecks_.cbegin(); it != markerChecks_.cend(); ++it) {
        const QString section = it.key();
        connect(it.value(), &QCheckBox::toggled, this, [this, section](bool on) {
            forEachViewport([&](Viewport3D *view) { view->setMarkerSectionVisible(section, on); });
            scheduleSettingsSave();
        });
    }
    for (int i = 0; i < wheelModeButtons_.size(); ++i) {
        connect(wheelModeButtons_[i], &QRadioButton::toggled, this, [this, i](bool on) {
            if (!on) return;
            forEachViewport([i](Viewport3D *view) { view->setWheelMode(i); });
            scheduleSettingsSave();
        });
    }
    connect(labelSizeSlider_, &QSlider::valueChanged, this, [this](int value) {
        forEachViewport([value](Viewport3D *view) { view->setLabelScale(value / 100.0); });
        scheduleSettingsSave();
    });
}

void MainWindow::configureViewport(Viewport3D *view)
{
    view->setShowNodes(nodesCheck_->isChecked());
    view->setShowBeams(beamsCheck_->isChecked());
    view->setShowLabels(labelsCheck_->isChecked());
    view->setShowWeights(weightsCheck_->isChecked());
    view->setShowMeshLabels(meshNamesCheck_->isChecked());
    view->setShowMeshes(modelsCheck_->isChecked());
    view->setShowAttachments(attachmentsCheck_->isChecked());
    view->setShowInvisible(invisibleCheck_->isChecked());
    view->setShowWheels(wheelsCheck_->isChecked());
    view->setShowCabTriangles(cabTrianglesCheck_->isChecked());
    view->setShowSubmeshTextures(submeshTexturesCheck_->isChecked());
    view->setSubmeshDoubleSided(submeshTwoSidedCheck_->isChecked());
    view->setLabelScale(labelSizeSlider_->value() / 100.0);
    for (int i = 0; i < wheelModeButtons_.size(); ++i) {
        if (wheelModeButtons_[i]->isChecked()) view->setWheelMode(i);
    }
    for (auto it = linkChecks_.cbegin(); it != linkChecks_.cend(); ++it) {
        view->setLinkSectionVisible(it.key(), it.value()->isChecked());
    }
    for (auto it = markerChecks_.cbegin(); it != markerChecks_.cend(); ++it) {
        view->setMarkerSectionVisible(it.key(), it.value()->isChecked());
    }
    view->setMoveStep(moveStepCombo_->currentData().toDouble());
    view->setAppearance(appearance_);
    {
        QHash<QString, QString> viewportKeys;
        for (const Command &command : commands_) {
            const QString key = keyOf(command);
            if (command.viewport && !key.isEmpty()) viewportKeys.insert(key, command.id);
        }
        view->setKeyBindings(viewportKeys);
    }
    if (view != viewport_) {
        view->setMeshSearchPaths(viewport_->meshSearchPaths());
        view->setMeshLoadingEnabled(false);
    }
}

void MainWindow::connectViewport(Viewport3D *view)
{
    connect(view, &Viewport3D::nodeSelectionChanged, this,
            [this](const QStringList &ids, const QString &focusNodeId) { selectNodes(ids, focusNodeId); });
    connect(view, &Viewport3D::selectionSetChanged, this, [this, view] { syncSelectionFrom(view); });
    connect(view, &Viewport3D::nodeTransformCommitted, this, [this, view] {
        const QHash<QString, Vec3> before = view->takeTransformBeforePositions();
        QHash<QString, Vec3> after;
        for (auto it = before.cbegin(); it != before.cend(); ++it) {
            if (const Node *node = document_.findNode(it.key())) after.insert(it.key(), node->position);
        }
        commitNodeTransform(before, after, QStringLiteral("Move selected nodes"));
    });
    connect(view, &Viewport3D::toggleLabelsRequested, this, [this] {
        labelsCheck_->setChecked(!labelsCheck_->isChecked());
    });
    connect(view, &Viewport3D::beamSelected, this,
            [this](int line, const QString &section, const QString &nodeA, const QString &nodeB) {
        selectedNode_.clear();
        selectedNodes_.clear();
        updateTransformControls();
        goToSourceLine(line, QStringLiteral("beam"), section + QStringLiteral(": ") + nodeA + QStringLiteral(" → ") + nodeB);
    });
    connect(view, &Viewport3D::selectionCleared, this, [this] {
        selectedNode_.clear();
        selectedNodes_.clear();
        selectedLinks_.clear();
        selectedTriangles_.clear();
        forEachViewport([](Viewport3D *other) { other->clearSelection(); });
        editor_->setExtraSelections({});
        updateTransformControls();
        editorStatusLabel_->setText(QStringLiteral("Selection cleared"));
    });
    connect(view, &Viewport3D::deleteSelectedNodesRequested,
            this, [this](const QStringList &nodeIds) { deleteSelectedNodes(nodeIds); });
    // The parts palette changes the document, which must not happen while the 3D view is
    // still inside its mouse handler, so the request is handled right after it returns.
    connect(view, &Viewport3D::nodePlaceRequested, this, [this](double x, double y, double z) {
        QTimer::singleShot(0, this, [this, x, y, z] { partsPanel_->handleNodePlaced(x, y, z); });
    });
    connect(view, &Viewport3D::nodePickRequested, this, [this](const QString &id) {
        const QString nodeId = id;
        QTimer::singleShot(0, this, [this, nodeId] { partsPanel_->handleNodePicked(nodeId); });
    });
    connect(view, &Viewport3D::toolCancelRequested, this, [this] { partsPanel_->handleCancel(); });
    connect(view, &Viewport3D::commandRequested, this, [this](const QString &id) { runCommand(id); });
    connect(view, &Viewport3D::activated, this, [this, view] {
        activeViewport_ = view;
        updateCameraControls();
    });
    connect(view, &Viewport3D::cameraChanged, this, [this, view] {
        if (view == activeViewport_) updateCameraControls();
    });
}

namespace {

bool hasSuffix(const QString &name, const QStringList &extensions)
{
    return extensions.contains(QFileInfo(name).suffix().toLower());
}

bool isVehicleName(const QString &name)
{
    static const QStringList vehicles = {QStringLiteral("truck"), QStringLiteral("car"), QStringLiteral("airplane"),
                                         QStringLiteral("boat"), QStringLiteral("train"), QStringLiteral("load"),
                                         QStringLiteral("trailer"), QStringLiteral("fixed"), QStringLiteral("machine")};
    return hasSuffix(name, vehicles);
}

bool isTextName(const QString &name)
{
    static const QStringList text = {QStringLiteral("truck"), QStringLiteral("car"), QStringLiteral("airplane"),
        QStringLiteral("boat"), QStringLiteral("train"), QStringLiteral("load"), QStringLiteral("trailer"),
        QStringLiteral("fixed"), QStringLiteral("machine"), QStringLiteral("material"), QStringLiteral("skin"),
        QStringLiteral("txt"), QStringLiteral("md"), QStringLiteral("cfg"), QStringLiteral("ini"), QStringLiteral("json"),
        QStringLiteral("xml"), QStringLiteral("layout"), QStringLiteral("odef"), QStringLiteral("tobj"),
        QStringLiteral("terrn2"), QStringLiteral("soundscript"), QStringLiteral("particle"), QStringLiteral("program"),
        QStringLiteral("compositor"), QStringLiteral("overlay"), QStringLiteral("fontdef"), QStringLiteral("lua"),
        QStringLiteral("as"), QStringLiteral("mtl"), QStringLiteral("readme"), QStringLiteral("log"), QStringLiteral("dashboard")};
    return hasSuffix(name, text);
}

// Reads a text file the way RoR does: UTF-8, or Latin-1 when the bytes are not valid UTF-8.
QString decodeText(const QByteArray &bytes, bool *latin1, bool *crlf)
{
    *crlf = bytes.contains("\r\n");
    QByteArray body = bytes;
    if (body.startsWith("\xEF\xBB\xBF")) body = body.mid(3);
    QString text = QString::fromUtf8(body);
    *latin1 = text.contains(QChar(0xFFFD));
    if (*latin1) text = QString::fromLatin1(body);
    return text;
}

bool writeBytes(const QString &path, const QByteArray &bytes, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

} // namespace

// ============================================================================ files and tabs
CodeEditor *MainWindow::createEditor(bool vehicle, RorHighlighter **highlighter)
{
    auto *editor = new CodeEditor(tabWidget_);
    editor->setObjectName(QStringLiteral("truckSourceEditor"));
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    editor->setTabStopDistance(QFontMetricsF(editor->font()).horizontalAdvance(QLatin1Char(' ')) * 4.0);
    editor->setUndoRedoEnabled(true);
    *highlighter = vehicle ? new RorHighlighter(editor->document()) : nullptr;
    setupEditor(editor);
    return editor;
}

void MainWindow::setupEditor(CodeEditor *editor)
{
    connect(editor, &CodeEditor::hintChanged, this, [this, editor](const QString &html, const QString &section) {
        if (editor != visibleEditor()) return;
        hintLabel_->setText(html.isEmpty()
            ? QStringLiteral("Put the cursor in a row to see its columns. Hover a value for help.") : html);
        guidButton_->setStyleSheet(section == QLatin1String("guid")
            ? QStringLiteral("border-color: #ffd479; color: #ffd479;") : QString());
    });
    connect(editor, &QPlainTextEdit::textChanged, this, [this, editor] {
        if (loadingEditor_) return;
        const int index = tabIndexOf(editor);
        if (index < 0) return;
        if (index == liveTab_ && editor == editor_ && hasDocument_) {
            // Re-highlighting a line (error underlines) makes Qt emit textChanged although the
            // text is the same; that must not start a parse or wipe the undo history.
            const QString currentText = editor_->toPlainText();
            if (currentText == liveSnapshot_) return;
            liveSnapshot_ = currentText;
            editor_->setExtraSelections({});
            editorDirty_ = currentText != savedEditorText_;
            editorHadTrailingNewline_ = currentText.endsWith(QLatin1Char('\n'));
            updateWindowTitle();
            editorStatusLabel_->setText(QStringLiteral("Parsing source…"));
            parseTimer_->start();
        } else {
            tabs_[index].dirty = editor->toPlainText() != tabs_[index].savedText;
            updateTabTitles();
        }
    });
    connect(editor, &QPlainTextEdit::cursorPositionChanged, this, [this, editor] {
        // Navigating to a node/beam in the source intentionally sets the highlight.
        // Any later user-driven cursor movement clears that temporary highlight.
        if (editor == editor_ && !navigatingToSourceLine_) editor_->setExtraSelections({});
    });
    editor->installEventFilter(this);
    editor->viewport()->installEventFilter(this);
}

CodeEditor *MainWindow::visibleEditor() const
{
    if (tabs_.isEmpty()) return placeholderEditor_;
    if (auto *editor = qobject_cast<CodeEditor *>(tabWidget_->currentWidget())) return editor;
    return editor_;
}

int MainWindow::tabIndexOf(const QWidget *editor) const
{
    for (int i = 0; i < tabs_.size(); ++i) {
        if (tabs_[i].editor == editor) return i;
    }
    return -1;
}

QString MainWindow::assetPathOf(const DocTab &tab) const
{
    if (!tab.archivePath.isEmpty() && !assetDirectory_.isEmpty()) return assetDirectory_ + QLatin1Char('/') + tab.entryName;
    return tab.path;
}

bool MainWindow::tabIsDirty(int index) const
{
    if (index < 0 || index >= tabs_.size()) return false;
    if (index == liveTab_) return editorDirty_ || !undoStack_.isClean();
    return tabs_[index].dirty;
}

void MainWindow::updateTabTitles()
{
    for (int i = 0; i < tabs_.size(); ++i) {
        const DocTab &tab = tabs_[i];
        QString name = !tab.entryName.isEmpty() ? QFileInfo(tab.entryName).fileName()
                     : (!tab.path.isEmpty() ? QFileInfo(tab.path).fileName() : QStringLiteral("Untitled.truck"));
        if (tabIsDirty(i)) name = QStringLiteral("● ") + name;
        tabWidget_->setTabText(i, name);
        tabWidget_->setTabToolTip(i, !tab.archivePath.isEmpty() ? tab.archivePath + QStringLiteral(" › ") + tab.entryName : tab.path);
    }
}

int MainWindow::openTab(const DocTab &tab)
{
    tabs_.push_back(tab);
    const int index = tabWidget_->addTab(tab.editor, QString());
    updateTabTitles();
    editorStack_->setCurrentIndex(1);
    tabWidget_->setCurrentIndex(index);
    updateTabTitles();
    return index;
}

void MainWindow::onTabChanged(int index)
{
    editorStack_->setCurrentIndex(tabs_.isEmpty() ? 0 : 1);
    if (index < 0 || index >= tabs_.size()) return;
    if (tabs_[index].vehicle && index != liveTab_) makeLive(index);
    tabs_[index].editor->refreshAfterReload(); // refreshes the hint bar
    if (!codeSearch_->text().isEmpty()) updateSearchCounter(false);
    updateWindowTitle();
}

// The vehicle tab that is shown in 3D. Opening another vehicle tab switches the 3D view to it.
void MainWindow::makeLive(int index)
{
    if (liveTab_ >= 0 && liveTab_ < tabs_.size()) tabs_[liveTab_].dirty = tabIsDirty(liveTab_);
    parseTimer_->stop();
    liveTab_ = index;
    DocTab &tab = tabs_[index];
    editor_ = tab.editor;
    highlighter_ = tab.highlighter;
    currentPath_ = assetPathOf(tab);
    savedEditorText_ = tab.savedText;
    editorDirty_ = tab.dirty;
    const QString text = editor_->toPlainText();
    liveSnapshot_ = text;
    editorHadTrailingNewline_ = text.endsWith(QLatin1Char('\n'));
    selectedNode_.clear();
    selectedNodes_.clear();
    selectedLinks_.clear();
    selectedTriangles_.clear();
    forEachViewport([](Viewport3D *view) { view->clearSelection(); });
    hasDocument_ = true;
    clearUndoHistory();
    QElapsedTimer timer;
    timer.start();
    document_ = TruckParser::parse(text, currentPath_);
    refreshAnalysis(text);
    updateEnabledState(true);
    prepareGeneratedTextures(text);
    refreshView(true);
    updateWindowTitle();
    editorStatusLabel_->setText(QStringLiteral("Live preview ready · %1 nodes · %2 beams · %3 wheels")
        .arg(document_.nodes.size()).arg(document_.links.size()).arg(document_.wheels.size()));
    qInfo().noquote() << QStringLiteral("[NB Editor] showing %1: %2 nodes, %3 beams, %4 wheels, %5 meshes; %6 errors, %7 warnings (%8 ms)")
        .arg(tab.entryName.isEmpty() ? QFileInfo(tab.path).fileName() : tab.entryName)
        .arg(document_.nodes.size()).arg(document_.links.size()).arg(document_.wheels.size()).arg(document_.meshes.size())
        .arg(analysis_.count(ror::Severity::Error)).arg(analysis_.count(ror::Severity::Warning)).arg(timer.elapsed());
}

void MainWindow::createNewDocument()
{
    const QString starter = QStringLiteral(
        "; Rigs of Rods vehicle file created with NB Editor\n"
        "; Add node rows under nodes, then connect them under beams.\n"
        "\n"
        "nodes\n"
        "; id, x, y, z, options\n"
        "\n"
        "beams\n"
        "; node A, node B, options\n");
    DocTab tab;
    tab.vehicle = true;
    tab.trailingNewline = true;
    tab.editor = createEditor(true, &tab.highlighter);
    loadingEditor_ = true;
    {
        const QSignalBlocker blocker(tab.editor);
        tab.editor->setPlainText(starter);
    }
    tab.editor->refreshAfterReload();
    loadingEditor_ = false;
    tab.savedText = tab.editor->toPlainText();
    openTab(tab);
    editor_->setFocus(Qt::OtherFocusReason);
}

void MainWindow::openDialog()
{
    QString startPath = QDir::homePath();
    const int index = tabWidget_->currentIndex();
    if (index >= 0 && index < tabs_.size()) {
        const QString known = !tabs_[index].archivePath.isEmpty() ? tabs_[index].archivePath : tabs_[index].path;
        if (!known.isEmpty()) startPath = QFileInfo(known).absolutePath();
    }
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Open a vehicle file or a mod"), startPath,
        QStringLiteral("Rigs of Rods files and mods (*.truck *.car *.boat *.airplane *.train *.machine *.trailer *.load *.fixed *.zip);;All files (*)"));
    if (!path.isEmpty()) loadFile(path);
}

void MainWindow::loadFile(const QString &path)
{
    const QString absolute = QFileInfo(path).absoluteFilePath();
    if (absolute.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
        openArchive(absolute);
        return;
    }
    for (int i = 0; i < tabs_.size(); ++i) {
        if (tabs_[i].archivePath.isEmpty() && tabs_[i].path == absolute) {
            tabWidget_->setCurrentIndex(i);
            return;
        }
    }
    QFile file(absolute);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::critical(this, QStringLiteral("Open failed"), QStringLiteral("Cannot open %1:\n%2").arg(absolute, file.errorString()));
        return;
    }
    DocTab tab;
    const QString text = decodeText(file.readAll(), &tab.latin1, &tab.crlf);
    // Files with an unknown extension are treated as vehicles, like before.
    tab.vehicle = isVehicleName(absolute) || !isTextName(absolute);
    tab.path = absolute;
    tab.trailingNewline = text.endsWith(QLatin1Char('\n'));
    tab.editor = createEditor(tab.vehicle, &tab.highlighter);
    loadingEditor_ = true;
    {
        const QSignalBlocker blocker(tab.editor);
        tab.editor->setPlainText(text);
    }
    tab.editor->refreshAfterReload();
    loadingEditor_ = false;
    tab.savedText = tab.editor->toPlainText();
    qInfo().noquote() << QStringLiteral("[NB Editor] opened %1 (%2 lines%3)").arg(absolute).arg(tab.editor->blockCount())
        .arg(tab.latin1 ? QStringLiteral(", Latin-1 text") : QString());
    openTab(tab);
}

bool MainWindow::saveTab(int index, bool saveAs)
{
    if (index < 0 || index >= tabs_.size()) return false;
    if (index == liveTab_ && parseTimer_->isActive()) parseTimer_->stop();
    DocTab &tab = tabs_[index];
    QString text = tab.editor->toPlainText();
    if (tab.trailingNewline && !text.endsWith(QLatin1Char('\n'))) text += QLatin1Char('\n');
    QByteArray bytes = tab.latin1 ? text.toLatin1() : text.toUtf8();
    if (tab.crlf) bytes.replace("\n", "\r\n");

    if (!tab.archivePath.isEmpty() && !saveAs) {
        std::string error;
        const std::map<std::string, std::string> change = {{tab.entryName.toStdString(), std::string(bytes.constData(), static_cast<size_t>(bytes.size()))}};
        if (!ZipArchive::update(tab.archivePath.toStdString(), change, &error, true)) {
            QMessageBox::critical(this, QStringLiteral("Save failed"),
                QStringLiteral("Cannot update %1:\n%2").arg(tab.archivePath, QString::fromStdString(error)));
            return false;
        }
        QString ignored;
        if (!assetDirectory_.isEmpty()) writeBytes(assetDirectory_ + QLatin1Char('/') + tab.entryName, bytes, &ignored);
        qInfo().noquote() << QStringLiteral("[NB Editor] saved %1 into %2").arg(tab.entryName, QFileInfo(tab.archivePath).fileName());
    } else {
        QString path = tab.path;
        if (path.isEmpty() || saveAs) {
            const QString suggestion = path.isEmpty() ? QDir::homePath() + QStringLiteral("/Untitled.truck") : path;
            path = QFileDialog::getSaveFileName(this, QStringLiteral("Save Rigs of Rods file"), suggestion,
                QStringLiteral("Rigs of Rods files (*.truck *.car *.boat *.airplane *.train *.machine *.trailer *.load *.fixed);;All files (*)"));
            if (path.isEmpty()) return false;
            if (QFileInfo(path).suffix().isEmpty()) path += QStringLiteral(".truck");
        }
        QString error;
        if (!writeBytes(path, bytes, &error)) {
            QMessageBox::critical(this, QStringLiteral("Save failed"), QStringLiteral("Cannot save %1:\n%2").arg(path, error));
            return false;
        }
        tab.path = QFileInfo(path).absoluteFilePath();
        tab.archivePath.clear();
        tab.entryName.clear();
        qInfo().noquote() << QStringLiteral("[NB Editor] saved %1").arg(tab.path);
    }
    tab.savedText = tab.editor->toPlainText();
    tab.dirty = false;
    if (index == liveTab_) {
        savedEditorText_ = tab.savedText;
        editorDirty_ = false;
        currentPath_ = assetPathOf(tab);
        editorHadTrailingNewline_ = tab.trailingNewline;
        clearUndoHistory();
        document_ = TruckParser::parse(tab.editor->toPlainText(), currentPath_);
        refreshAnalysis(tab.editor->toPlainText());
        refreshView();
        editorStatusLabel_->setText(QStringLiteral("Saved · %1 nodes · %2 beams").arg(document_.nodes.size()).arg(document_.links.size()));
    }
    updateWindowTitle();
    return true;
}

void MainWindow::saveFile()
{
    saveTab(tabWidget_->currentIndex(), false);
}

void MainWindow::saveFileAs()
{
    saveTab(tabWidget_->currentIndex(), true);
}

void MainWindow::saveAll()
{
    for (int i = 0; i < tabs_.size(); ++i) {
        if (tabIsDirty(i) && !saveTab(i, false)) return;
    }
}

bool MainWindow::maybeSave()
{
    QStringList names;
    for (int i = 0; i < tabs_.size(); ++i) {
        if (tabIsDirty(i)) names << QFileInfo(!tabs_[i].entryName.isEmpty() ? tabs_[i].entryName : tabs_[i].path).fileName();
    }
    if (names.isEmpty()) return true;
    for (QString &name : names) if (name.isEmpty()) name = QStringLiteral("Untitled.truck");
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, QStringLiteral("Unsaved changes"),
        QStringLiteral("Save the changes to %1?").arg(names.join(QStringLiteral(", "))),
        QMessageBox::SaveAll | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::SaveAll);
    if (answer == QMessageBox::Cancel) return false;
    if (answer == QMessageBox::SaveAll) {
        saveAll();
        for (int i = 0; i < tabs_.size(); ++i) {
            if (tabIsDirty(i)) return false; // a save failed or was cancelled
        }
    }
    return true;
}

bool MainWindow::closeTab(int index)
{
    if (index < 0 || index >= tabs_.size()) return true;
    if (tabIsDirty(index)) {
        const QString name = QFileInfo(!tabs_[index].entryName.isEmpty() ? tabs_[index].entryName : tabs_[index].path).fileName();
        const QMessageBox::StandardButton answer = QMessageBox::question(
            this, QStringLiteral("Unsaved changes"),
            QStringLiteral("Save the changes to %1?").arg(name.isEmpty() ? QStringLiteral("Untitled.truck") : name),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (answer == QMessageBox::Cancel) return false;
        if (answer == QMessageBox::Save && !saveTab(index, false)) return false;
    }
    const bool wasLive = index == liveTab_;
    CodeEditor *editor = tabs_[index].editor;
    tabs_.removeAt(index);
    if (wasLive) liveTab_ = -1;
    else if (index < liveTab_) --liveTab_;
    tabWidget_->removeTab(index);
    editor->deleteLater();
    if (tabs_.isEmpty()) {
        closeFile();
        return true;
    }
    if (wasLive) {
        int next = -1;
        for (int i = 0; i < tabs_.size(); ++i) {
            if (tabs_[i].vehicle) { next = i; break; }
        }
        if (next >= 0) {
            tabWidget_->setCurrentIndex(next);
            if (liveTab_ != next) makeLive(next);
        } else {
            resetLiveDocument();
        }
    }
    updateWindowTitle();
    return true;
}

// Leaves the 3D view empty and points editor_ at the placeholder again.
void MainWindow::resetLiveDocument()
{
    parseTimer_->stop();
    hasDocument_ = false;
    liveTab_ = -1;
    editor_ = placeholderEditor_;
    highlighter_ = nullptr;
    liveSnapshot_.clear();
    currentPath_.clear();
    savedEditorText_.clear();
    selectedNode_.clear();
    selectedNodes_.clear();
    selectedLinks_.clear();
    selectedTriangles_.clear();
    forEachViewport([](Viewport3D *view) { view->clearSelection(); });
    editorDirty_ = false;
    editorHadTrailingNewline_ = false;
    clearUndoHistory();
    document_ = TruckDocument{};
    analysis_ = ror::Analysis{};
    groups_.clear();
    groupsPanel_->setGroups(groups_);
    updateProblems();
    analysisPanel_->setAnalysis(nullptr);
    forEachViewport([](Viewport3D *view) { view->setDocument(nullptr); });
    nodesCheck_->setChecked(true);
    labelsCheck_->setChecked(false);
    invisibleCheck_->setChecked(false);
    wheelsCheck_->setChecked(true);
    cabTrianglesCheck_->setChecked(true);
    submeshTexturesCheck_->setChecked(true);
    titleLabel_->setText(QStringLiteral("No file loaded"));
    editorStatusLabel_->setText(tabs_.isEmpty() ? QStringLiteral("Open a file or create a new document")
                                                : QStringLiteral("No vehicle file is open; open a .truck to see it in 3D"));
    setWindowTitle(QStringLiteral("NB Editor[*]"));
    setWindowModified(false);
    updateEnabledState(false);
}

void MainWindow::closeFile()
{
    resetLiveDocument();
    editorStack_->setCurrentIndex(0);
}

void MainWindow::showLiveEditor()
{
    if (liveTab_ >= 0 && liveTab_ < tabs_.size() && tabWidget_->currentIndex() != liveTab_) tabWidget_->setCurrentIndex(liveTab_);
}

void MainWindow::switchTab(int direction)
{
    const int count = static_cast<int>(tabs_.size());
    if (count < 2) return;
    tabWidget_->setCurrentIndex((tabWidget_->currentIndex() + direction + count) % count);
}

void MainWindow::updateWindowTitle()
{
    QString name = QStringLiteral("Untitled.truck");
    const int index = liveTab_ >= 0 ? liveTab_ : tabWidget_->currentIndex();
    if (index >= 0 && index < tabs_.size()) {
        const DocTab &tab = tabs_[index];
        if (!tab.archivePath.isEmpty()) name = QFileInfo(tab.archivePath).fileName() + QStringLiteral(" › ") + tab.entryName;
        else if (!tab.path.isEmpty()) name = QFileInfo(tab.path).fileName();
    }
    bool dirty = false;
    for (int i = 0; i < tabs_.size(); ++i) dirty = dirty || tabIsDirty(i);
    titleLabel_->setText(tabs_.isEmpty() ? QStringLiteral("No file loaded") : name + (dirty ? QStringLiteral("  ●") : QString()));
    setWindowTitle(QStringLiteral("NB Editor — %1[*]").arg(name));
    setWindowModified(dirty);
    saveButton_->setEnabled(!tabs_.isEmpty());
    updateTabTitles();
}

// ================================================================================== mods (.zip)
void MainWindow::setAssetDirectory(const QString &directory)
{
    QStringList paths = viewport_->meshSearchPaths();
    paths.removeAll(assetDirectory_);
    assetDirectory_ = directory;
    if (!directory.isEmpty()) paths.append(directory);
    forEachViewport([&](Viewport3D *view) { view->setMeshSearchPaths(paths); });
}

void MainWindow::setGeneratedDirectory(const QString &directory)
{
    QStringList paths = viewport_->meshSearchPaths();
    paths.removeAll(generatedDirectory_);
    generatedDirectory_ = directory;
    if (!directory.isEmpty()) paths.append(directory);
    forEachViewport([&](Viewport3D *view) { view->setMeshSearchPaths(paths); });
}

// RoR draws the layout named by "texturedashboard" into the texture RTTTexture1, which the
// meshes of the dashboard use. Without it those meshes would stay empty, so the layout is
// drawn once into an image that the mesh loader finds like any other texture.
void MainWindow::prepareGeneratedTextures(const QString &text)
{
    QString layoutName;
    static const QRegularExpression separators(QStringLiteral("[,\\s]+"));
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QStringLiteral("texturedashboard"), Qt::CaseInsensitive)) {
            layoutName = trimmed.mid(16).trimmed().split(separators, Qt::SkipEmptyParts).value(0);
            break;
        }
    }
    if (layoutName.isEmpty()) {
        if (!generatedDirectory_.isEmpty()) setGeneratedDirectory(QString());
        return;
    }
    QStringList roots;
    if (!currentPath_.isEmpty()) roots << QFileInfo(currentPath_).absolutePath();
    if (!assetDirectory_.isEmpty()) roots << assetDirectory_;
    roots << viewport_->meshSearchPaths();
    QString layoutPath;
    for (const QString &root : roots) {
        const QString candidate = QDir(root).filePath(layoutName);
        if (QFileInfo(candidate).isFile()) {
            layoutPath = candidate;
            break;
        }
    }
    if (layoutPath.isEmpty()) {
        qWarning().noquote() << QStringLiteral("[NB Editor] dashboard layout %1 was not found next to the vehicle").arg(layoutName);
        return;
    }
    QString summary;
    const QImage image = renderDashboardLayout(layoutPath, roots, &summary);
    if (image.isNull()) {
        qWarning().noquote() << QStringLiteral("[NB Editor] cannot read the dashboard layout %1").arg(layoutPath);
        return;
    }
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
        + QStringLiteral("/nb-editor/generated/")
        + QString::fromLatin1(QCryptographicHash::hash(layoutPath.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
    QDir().mkpath(directory);
    const QString png = directory + QStringLiteral("/RTTTexture1.png");
    if (!image.save(png, "PNG")) return;
    QFile::remove(directory + QStringLiteral("/RTTTexture1"));
    QFile::copy(png, directory + QStringLiteral("/RTTTexture1")); // some scripts name the texture without an extension
    setGeneratedDirectory(directory);
    qInfo().noquote() << QStringLiteral("[NB Editor] dashboard: drew %1 into RTTTexture1 (%2x%3, %4)")
        .arg(QFileInfo(layoutPath).fileName()).arg(image.width()).arg(image.height()).arg(summary);
}

void MainWindow::openArchive(const QString &path)
{
    if (!maybeSave()) return;
    ZipArchive zip;
    std::string error;
    if (!zip.open(path.toStdString(), &error)) {
        QMessageBox::critical(this, QStringLiteral("Open failed"),
            QStringLiteral("Cannot open %1:\n%2").arg(path, QString::fromStdString(error)));
        return;
    }
    // Close the files of the previous mod (without switching the 3D view for every tab).
    {
        const QSignalBlocker blocker(tabWidget_);
        while (!tabs_.isEmpty()) {
            const int last = static_cast<int>(tabs_.size()) - 1;
            CodeEditor *editor = tabs_[last].editor;
            tabs_.removeAt(last);
            tabWidget_->removeTab(last);
            editor->deleteLater();
        }
    }
    resetLiveDocument();
    editorStack_->setCurrentIndex(0);

    QElapsedTimer timer;
    timer.start();
    // The meshes and textures of the mod are unpacked once into the cache; the viewer reads
    // them from there. Edited text files are written back into the zip.
    const QFileInfo info(path);
    const QByteArray identity = (info.absoluteFilePath() + QString::number(info.size())
                                 + info.lastModified().toString(Qt::ISODate)).toUtf8();
    const QString key = QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha1).toHex().left(12));
    const QString modsDirectory = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/nb-editor/mods");
    const QString cacheDirectory = modsDirectory + QLatin1Char('/') + info.completeBaseName() + QLatin1Char('-') + key;
    const QString marker = cacheDirectory + QStringLiteral("/.nb-extracted");
    if (!QFileInfo(marker).exists()) {
        editorStatusLabel_->setText(QStringLiteral("Unpacking %1 …").arg(info.fileName()));
        QApplication::processEvents();
        // Older unpacked versions of the same mod are not needed any more.
        const QStringList stale = QDir(modsDirectory).entryList(QStringList(info.completeBaseName() + QStringLiteral("-*")), QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &name : stale) QDir(modsDirectory + QLatin1Char('/') + name).removeRecursively();
        std::string extractError;
        if (zip.extractAll(cacheDirectory.toStdString(), &extractError)) {
            QFile done(marker);
            if (done.open(QIODevice::WriteOnly)) done.write("ok");
        } else {
            qWarning().noquote() << QStringLiteral("[NB Editor] unpacking %1 failed: %2").arg(path, QString::fromStdString(extractError));
        }
    }
    archivePath_ = path;
    setAssetDirectory(cacheDirectory);

    QStringList vehicles;
    int files = 0;
    for (const ZipEntry &entry : zip.entries()) {
        if (entry.directory) continue;
        ++files;
        const QString name = QString::fromStdString(entry.name);
        if (isVehicleName(name)) vehicles << name;
    }
    qInfo().noquote() << QStringLiteral("[NB Editor] opened mod %1: %2 files, %3 vehicle file(s), unpacked to %4 (%5 ms)")
        .arg(path).arg(files).arg(vehicles.size()).arg(cacheDirectory).arg(timer.elapsed());
    fillProjectTree();
    projectDock_->show();
    projectDock_->raise();
    QString main = vehicles.value(0);
    if (vehicles.size() > 1) {
        bool accepted = false;
        const QString chosen = QInputDialog::getItem(this, QStringLiteral("Open mod"),
            QStringLiteral("This mod contains several vehicle files. Open:"), vehicles, 0, false, &accepted);
        if (accepted && !chosen.isEmpty()) main = chosen;
    }
    if (!main.isEmpty()) openArchiveEntry(main);
    else editorStatusLabel_->setText(QStringLiteral("No vehicle file in this mod; double click a text file in the Project window"));
}

void MainWindow::openArchiveEntry(const QString &entryName)
{
    if (archivePath_.isEmpty()) return;
    for (int i = 0; i < tabs_.size(); ++i) {
        if (tabs_[i].archivePath == archivePath_ && tabs_[i].entryName == entryName) {
            tabWidget_->setCurrentIndex(i);
            return;
        }
    }
    if (!isTextName(entryName) && !isVehicleName(entryName)) {
        QMessageBox::information(this, QStringLiteral("Open"), QStringLiteral("%1 is not a text file.").arg(entryName));
        return;
    }
    ZipArchive zip;
    std::string error;
    std::string content;
    if (!zip.open(archivePath_.toStdString(), &error) || !zip.read(entryName.toStdString(), &content, &error)) {
        QMessageBox::critical(this, QStringLiteral("Open failed"), QString::fromStdString(error));
        return;
    }
    if (content.size() > 12u * 1024u * 1024u) {
        QMessageBox::information(this, QStringLiteral("Open"), QStringLiteral("%1 is too large to edit as text.").arg(entryName));
        return;
    }
    DocTab tab;
    const QString text = decodeText(QByteArray(content.data(), static_cast<qsizetype>(content.size())), &tab.latin1, &tab.crlf);
    tab.vehicle = isVehicleName(entryName);
    tab.archivePath = archivePath_;
    tab.entryName = entryName;
    tab.trailingNewline = text.endsWith(QLatin1Char('\n'));
    tab.editor = createEditor(tab.vehicle, &tab.highlighter);
    loadingEditor_ = true;
    {
        const QSignalBlocker blocker(tab.editor);
        tab.editor->setPlainText(text);
    }
    tab.editor->refreshAfterReload();
    loadingEditor_ = false;
    tab.savedText = tab.editor->toPlainText();
    openTab(tab);
}

void MainWindow::fillProjectTree()
{
    projectTree_->clear();
    if (archivePath_.isEmpty()) return;
    ZipArchive zip;
    if (!zip.open(archivePath_.toStdString())) return;
    auto *root = new QTreeWidgetItem(projectTree_, QStringList(QFileInfo(archivePath_).fileName()));
    QHash<QString, QTreeWidgetItem *> folders;
    folders.insert(QString(), root);
    const auto folderItem = [&](const QString &folder) {
        QString built;
        QTreeWidgetItem *parent = root;
        for (const QString &part : folder.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
            built += (built.isEmpty() ? QString() : QStringLiteral("/")) + part;
            QTreeWidgetItem *item = folders.value(built);
            if (!item) {
                item = new QTreeWidgetItem(parent, QStringList(part));
                folders.insert(built, item);
            }
            parent = item;
        }
        return parent;
    };
    for (const ZipEntry &entry : zip.entries()) {
        if (entry.directory) continue;
        const QString name = QString::fromStdString(entry.name);
        const int slash = static_cast<int>(name.lastIndexOf(QLatin1Char('/')));
        QTreeWidgetItem *parent = folderItem(slash > 0 ? name.left(slash) : QString());
        auto *item = new QTreeWidgetItem(parent, QStringList(name.mid(slash + 1)));
        item->setToolTip(0, QStringLiteral("%1 (%2 KB)").arg(name).arg(entry.size / 1024));
        if (isVehicleName(name)) {
            item->setData(0, Qt::UserRole, name);
            item->setForeground(0, QColor(95, 215, 167));
        } else if (isTextName(name)) {
            item->setData(0, Qt::UserRole, name);
        } else {
            item->setForeground(0, QColor(110, 120, 138));
        }
    }
    projectTree_->expandItem(root);
}


void MainWindow::parseEditorContents()
{
    if (!hasDocument_) return;
    if (parseRunning_) {
        parseAgain_ = true;
        return;
    }
    parseRunning_ = true;
    parseAgain_ = false;
    const QString text = editor_->toPlainText();
    const QString path = currentPath_;
    auto *watcher = new QFutureWatcher<ParseResult>(this);
    connect(watcher, &QFutureWatcher<ParseResult>::finished, this, [this, watcher] {
        ParseResult result = watcher->result();
        watcher->deleteLater();
        parseRunning_ = false;
        if (hasDocument_ && editor_->toPlainText() == result.text) applyParseResult(std::move(result));
        else if (hasDocument_) parseAgain_ = true; // the text changed while the worker was busy
        if (parseAgain_) {
            parseAgain_ = false;
            parseTimer_->start();
        }
    });
    watcher->setFuture(QtConcurrent::run([text, path]() {
        QElapsedTimer timer;
        timer.start();
        ParseResult result;
        result.text = text;
        result.document = TruckParser::parse(text, path);
        result.analysis = ror::analyze(stdString(text));
        result.milliseconds = static_cast<double>(timer.elapsed());
        return result;
    }));
}

void MainWindow::applyParseResult(ParseResult &&result)
{
    QElapsedTimer timer;
    timer.start();
    clearUndoHistory();
    document_ = std::move(result.document);
    analysis_ = std::move(result.analysis);
    applyAnalysisResults(result.text);
    for (int i = selectedNodes_.size() - 1; i >= 0; --i) {
        if (!document_.findNode(selectedNodes_.at(i))) selectedNodes_.removeAt(i);
    }
    if (!selectedNodes_.contains(selectedNode_)) {
        selectedNode_ = selectedNodes_.isEmpty() ? QString() : selectedNodes_.last();
    }
    refreshView();
    const int errors = analysis_.count(ror::Severity::Error);
    const int warnings = analysis_.count(ror::Severity::Warning);
    editorStatusLabel_->setText(errors + warnings == 0
        ? QStringLiteral("Live preview ready · %1 nodes · %2 beams · %3 wheels")
              .arg(document_.nodes.size()).arg(document_.links.size()).arg(document_.wheels.size())
        : QStringLiteral("%1 error(s), %2 warning(s) · %3 nodes · %4 beams")
              .arg(errors).arg(warnings).arg(document_.nodes.size()).arg(document_.links.size()));
    updateWindowTitle();

    // Big files: wait longer after the last key press before updating the 3D view.
    const int work = static_cast<int>(result.milliseconds) + static_cast<int>(timer.elapsed());
    parseTimer_->setInterval(std::clamp(work * 2, 130, 1500));
    if (work > 300) {
        qInfo().noquote() << QStringLiteral("[NB Editor] slow update: parsing %1 ms, applying %2 ms; the delay before the 3D view updates is now %3 ms")
            .arg(static_cast<int>(result.milliseconds)).arg(static_cast<int>(timer.elapsed())).arg(parseTimer_->interval());
    }
}

void MainWindow::refreshAnalysis(const QString &text)
{
    analysis_ = ror::analyze(stdString(text));
    applyAnalysisResults(text);
}

void MainWindow::applyAnalysisResults(const QString &text)
{
    if (text.trimmed().isEmpty()) analysis_.diagnostics.clear(); // nothing to report for an empty editor
    {
        const bool wasLoading = loadingEditor_;
        loadingEditor_ = true; // underlines are formatting only, not a change of the text
        if (highlighter_) highlighter_->setDiagnostics(analysis_.diagnostics);
        editor_->setDiagnostics(analysis_.diagnostics);
        loadingEditor_ = wasLoading;
    }
    updateProblems();
    groups_ = ror::parseGroups(stdString(text));
    groupsPanel_->setGroups(groups_);
    if (analysisDock_->isVisible()) analysisPanel_->setAnalysis(&analysis_);
    pushAnalysisToViewports();
}

void MainWindow::pushAnalysisToViewports()
{
    QHash<QString, double> weights;
    const size_t count = std::min(analysis_.nodes.size(), analysis_.mass.nodes.size());
    for (size_t i = 0; i < count; ++i) weights.insert(qs(analysis_.nodes[i].id), analysis_.mass.nodes[i].mass);
    forEachViewport([&](Viewport3D *view) { view->setNodeWeights(weights); });
    updateGroupOverlays();
    updateBreakMap();
}

void MainWindow::updateProblems()
{
    problemsList_->clear();
    const int errors = analysis_.count(ror::Severity::Error);
    const int warnings = analysis_.count(ror::Severity::Warning);
    const int hints = analysis_.count(ror::Severity::Info);
    problemsLabel_->setText(QStringLiteral("Problems: %1 errors, %2 warnings, %3 hints").arg(errors).arg(warnings).arg(hints));
    int shown = 0;
    for (const ror::Severity level : {ror::Severity::Error, ror::Severity::Warning, ror::Severity::Info}) {
        for (const ror::Diagnostic &d : analysis_.diagnostics) {
            if (d.severity != level) continue;
            if (shown >= 400) return;
            auto *item = new QListWidgetItem(QStringLiteral("%1:  %2").arg(d.line + 1).arg(qs(d.message)), problemsList_);
            item->setData(Qt::UserRole, d.line);
            item->setForeground(severityColor(d.severity));
            ++shown;
        }
    }
}

void MainWindow::updateGroupOverlays()
{
    QVector<Viewport3D::GroupOverlay> overlays;
    for (size_t i = 0; i < groups_.size(); ++i) {
        const ror::Group &group = groups_[i];
        Viewport3D::GroupOverlay overlay;
        overlay.name = qs(group.name);
        QColor color(qs(group.color));
        if (!color.isValid()) color = GroupsPanel::defaultColor(static_cast<int>(i));
        overlay.color = color;
        const bool shown = groupsPanel_->isVisibleGroup(static_cast<int>(i));
        overlay.visible = shown && groupsPanel_->highlightEnabled();
        overlay.hidden = !shown;
        for (const std::string &id : group.nodes) overlay.nodes.insert(qs(id));
        for (const auto &beam : group.beams) overlay.links.insert(Viewport3D::linkKey(qs(beam.first), qs(beam.second)));
        for (const auto &triangle : group.triangles) {
            overlay.triangles.insert(Viewport3D::triangleKey(qs(triangle[0]), qs(triangle[1]), qs(triangle[2])));
        }
        overlays.push_back(overlay);
    }
    forEachViewport([&](Viewport3D *view) { view->setGroupOverlays(overlays); });
}

void MainWindow::updateBreakMap()
{
    const bool enabled = analysisPanel_->breakMapEnabled();
    if (enabled) analysisPanel_->setAnalysis(&analysis_);
    const QSet<QString> breakable = enabled ? analysisPanel_->breakableLinkKeys() : QSet<QString>();
    const QSet<QString> detachable = enabled ? analysisPanel_->detachableNodeIds() : QSet<QString>();
    forEachViewport([&](Viewport3D *view) { view->setBreakMap(enabled, breakable, detachable); });
}

void MainWindow::refreshView(bool fitCamera)
{
    forEachViewport([&](Viewport3D *view) { view->setDocument(hasDocument_ ? &document_ : nullptr, fitCamera); });
    if (hasDocument_) {
        QSettings settings;
        for (const MeshDisplayInfo &item : viewport_->meshDisplayItems()) {
            if (meshSettingsAppliedIds_.contains(item.id)) continue;
            const QString key = QStringLiteral("meshes/instances/%1").arg(meshSettingsKey(item.id));
            if (settings.value(key + QStringLiteral("/id")).toString() == item.id) {
                viewport_->setMeshVisible(item.id, settings.value(key + QStringLiteral("/visible"), true).toBool());
                viewport_->setMeshOpacity(item.id, settings.value(key + QStringLiteral("/opacity"), 100).toInt());
            }
            meshSettingsAppliedIds_.insert(item.id);
        }
    }
    forEachViewport([&](Viewport3D *view) {
        view->setSelectionSet(selectedNodes_, selectedLinks_, selectedTriangles_, selectedNode_);
        view->update();
    });
    updateTransformControls();
}

void MainWindow::updateEnabledState(bool enabled)
{
    saveButton_->setEnabled(enabled);
    for (QWidget *widget : documentWidgets_) widget->setEnabled(enabled);
    editor_->setEnabled(enabled);
    partsPanel_->setDocumentOpen(enabled);
    updateTransformControls();
}

void MainWindow::selectNode(const QString &nodeId)
{
    selectedLinks_.clear();
    selectedTriangles_.clear();
    selectNodes(QStringList{nodeId}, nodeId);
    forEachViewport([&](Viewport3D *view) {
        view->setSelectionSet(selectedNodes_, selectedLinks_, selectedTriangles_, selectedNode_);
    });
}

void MainWindow::selectNodes(const QStringList &nodeIds, const QString &focusNodeId)
{
    if (!hasDocument_) return;
    selectedNodes_.clear();
    for (const QString &id : nodeIds) {
        if (document_.findNode(id) && !selectedNodes_.contains(id)) selectedNodes_.push_back(id);
    }
    selectedNode_ = selectedNodes_.contains(focusNodeId)
        ? focusNodeId
        : (selectedNodes_.isEmpty() ? QString() : selectedNodes_.last());
    updateTransformControls();
    if (!selectedNode_.isEmpty()) {
        if (const Node *node = document_.findNode(selectedNode_)) {
            goToSourceLine(node->sourceLine, selectedNodes_.size() > 1 ? QStringLiteral("selected node") : QStringLiteral("node"),
                           selectedNodes_.size() > 1
                               ? QStringLiteral("%1 (%2 selected)").arg(selectedNode_).arg(selectedNodes_.size())
                               : selectedNode_);
        }
    }
}

void MainWindow::goToSourceLine(int line, const QString &elementType, const QString &description)
{
    showLiveEditor();
    if (!hasDocument_ || line < 0) return;
    const QTextBlock block = editor_->document()->findBlockByNumber(line);
    if (!block.isValid()) return;

    QTextCursor cursor(block);
    cursor.movePosition(QTextCursor::StartOfBlock);
    navigatingToSourceLine_ = true;
    editor_->setTextCursor(cursor);
    editor_->centerCursor();

    QTextEdit::ExtraSelection highlight;
    highlight.cursor = QTextCursor(block);
    highlight.cursor.select(QTextCursor::LineUnderCursor);
    highlight.format.setBackground(QColor(42, 73, 94));
    highlight.format.setForeground(QColor(240, 248, 255));
    highlight.format.setProperty(QTextFormat::FullWidthSelection, true);
    editor_->setExtraSelections({highlight});
    navigatingToSourceLine_ = false;
    editorStatusLabel_->setText(QStringLiteral("Selected %1: %2 · line %3")
                                    .arg(elementType, description).arg(line + 1));
}

void MainWindow::deleteSelectedNodes(const QStringList &nodeIds)
{
    if (!hasDocument_ || nodeIds.isEmpty()) return;

    if (parseTimer_->isActive()) {
        parseTimer_->stop();
        parseEditorContents();
    }

    QStringList existingIds;
    for (const QString &id : nodeIds) {
        if (document_.findNode(id) && !existingIds.contains(id)) existingIds.push_back(id);
    }
    if (existingIds.isEmpty()) return;

    const QString beforeText = editor_->toPlainText();
    const QString afterText = removeNodesFromSource(beforeText, existingIds, currentPath_);
    if (afterText == beforeText) return;

    undoStack_.push(new SourceTextCommand(
        beforeText,
        afterText,
        [this, restoreIds = existingIds](const QString &text, bool restoreSelection) {
            applySourceTextCommand(text, restoreSelection ? restoreIds : QStringList{});
        },
        existingIds,
        existingIds.size() == 1
            ? QStringLiteral("Delete node %1").arg(existingIds.first())
            : QStringLiteral("Delete %1 nodes").arg(existingIds.size())));
}

void MainWindow::applySourceTextCommand(const QString &text, const QStringList &selectionToRestore)
{
    if (!hasDocument_) return;
    parseTimer_->stop();
    {
        const QSignalBlocker blocker(editor_);
        editor_->setPlainText(text);
        editor_->setExtraSelections({});
    }
    liveSnapshot_ = editor_->toPlainText();
    editor_->refreshAfterReload();
    editorHadTrailingNewline_ = text.endsWith(QLatin1Char('\n'));
    editorDirty_ = text != savedEditorText_;

    document_ = TruckParser::parse(text, currentPath_);
    refreshAnalysis(text);
    selectedNodes_.clear();
    for (const QString &id : selectionToRestore) {
        if (document_.findNode(id) && !selectedNodes_.contains(id)) selectedNodes_.push_back(id);
    }
    selectedNode_ = selectedNodes_.isEmpty() ? QString() : selectedNodes_.last();
    refreshView();
    const int errors = analysis_.count(ror::Severity::Error);
    const int warnings = analysis_.count(ror::Severity::Warning);
    editorStatusLabel_->setText(errors + warnings == 0
        ? QStringLiteral("Live preview ready · %1 nodes · %2 beams · %3 wheels")
              .arg(document_.nodes.size()).arg(document_.links.size()).arg(document_.wheels.size())
        : QStringLiteral("%1 error(s), %2 warning(s) · %3 nodes · %4 beams")
              .arg(errors).arg(warnings).arg(document_.nodes.size()).arg(document_.links.size()));
    updateWindowTitle();
}

void MainWindow::commitNodeTransform(const QHash<QString, Vec3> &before,
                                     const QHash<QString, Vec3> &after,
                                     const QString &label)
{
    if (!hasDocument_ || before.isEmpty() || before.size() != after.size()) return;
    bool changed = false;
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        const auto next = after.constFind(it.key());
        if (next == after.cend()) return;
        if (it.value().x != next->x || it.value().y != next->y || it.value().z != next->z) {
            changed = true;
            break;
        }
    }
    if (!changed) return;
    undoStack_.push(new NodePositionsCommand(document_, before, after, label));
    editorStatusLabel_->setText(QStringLiteral("%1 · %2 node(s)").arg(label).arg(after.size()));
}

void MainWindow::applyNodeTranslation()
{
    if (!hasDocument_ || selectedNodes_.isEmpty()) return;
    const Vec3 delta{moveX_->value(), moveY_->value(), moveZ_->value()};
    QHash<QString, Vec3> before;
    QHash<QString, Vec3> after;
    for (const QString &id : selectedNodes_) {
        const Node *node = document_.findNode(id);
        if (!node) continue;
        before.insert(id, node->position);
        after.insert(id, Vec3{node->position.x + delta.x,
                              node->position.y + delta.y,
                              node->position.z + delta.z});
    }
    commitNodeTransform(before, after, QStringLiteral("Translate selected nodes"));
}

void MainWindow::applyNodeRotation()
{
    if (!hasDocument_ || selectedNodes_.isEmpty()) return;
    const double rx = qDegreesToRadians(rotateX_->value());
    const double ry = qDegreesToRadians(rotateY_->value());
    const double rz = qDegreesToRadians(rotateZ_->value());
    if (qFuzzyIsNull(rx) && qFuzzyIsNull(ry) && qFuzzyIsNull(rz)) return;

    Vec3 center{};
    int count = 0;
    for (const QString &id : selectedNodes_) {
        if (const Node *node = document_.findNode(id)) {
            center.x += node->position.x;
            center.y += node->position.y;
            center.z += node->position.z;
            ++count;
        }
    }
    if (count == 0) return;
    center.x /= count;
    center.y /= count;
    center.z /= count;

    const double cx = std::cos(rx), sx = std::sin(rx);
    const double cy = std::cos(ry), sy = std::sin(ry);
    const double cz = std::cos(rz), sz = std::sin(rz);
    QHash<QString, Vec3> before;
    QHash<QString, Vec3> after;
    for (const QString &id : selectedNodes_) {
        const Node *node = document_.findNode(id);
        if (!node) continue;
        before.insert(id, node->position);

        double x = node->position.x - center.x;
        double y = node->position.y - center.y;
        double z = node->position.z - center.z;
        const double yX = y * cx - z * sx;
        const double zX = y * sx + z * cx;
        y = yX;
        z = zX;
        const double xY = x * cy + z * sy;
        const double zY = -x * sy + z * cy;
        x = xY;
        z = zY;
        const double xZ = x * cz - y * sz;
        const double yZ = x * sz + y * cz;
        x = xZ;
        y = yZ;
        after.insert(id, Vec3{center.x + x, center.y + y, center.z + z});
    }
    commitNodeTransform(before, after, QStringLiteral("Rotate selected nodes"));
}

void MainWindow::updateTransformControls()
{
    const bool enabled = hasDocument_ && !selectedNodes_.isEmpty();
    for (QWidget *widget : {static_cast<QWidget *>(moveX_), static_cast<QWidget *>(moveY_),
                            static_cast<QWidget *>(moveZ_), static_cast<QWidget *>(rotateX_),
                            static_cast<QWidget *>(rotateY_), static_cast<QWidget *>(rotateZ_),
                            static_cast<QWidget *>(applyMoveButton_), static_cast<QWidget *>(applyRotateButton_)}) {
        if (widget) widget->setEnabled(enabled);
    }
}

Viewport3D *MainWindow::currentViewport() const
{
    return activeViewport_ ? activeViewport_ : viewport_;
}

void MainWindow::forEachViewport(const std::function<void(Viewport3D *)> &function)
{
    if (viewport_) function(viewport_);
    const QList<Viewport3D *> copy = extraViewports_;
    for (Viewport3D *view : copy) function(view);
}

void MainWindow::applyViewPreset(int preset)
{
    if (Viewport3D *view = currentViewport()) {
        view->applyViewPreset(preset);
        updateCameraControls();
    }
}

void MainWindow::updateCameraControls()
{
    Viewport3D *view = currentViewport();
    if (!view || !orthoButton_) return;
    {
        const QSignalBlocker blocker(orthoButton_);
        orthoButton_->setChecked(view->isOrthographic());
    }
    if (partsPanel_) partsPanel_->setActivePlaneAxis(view->placementAxis());
}

void MainWindow::addCameraWindow(int preset)
{
    auto *dock = new CameraDock(QStringLiteral("Camera %1").arg(++cameraCounter_), this);
    dock->setObjectName(QStringLiteral("cameraDock%1").arg(cameraCounter_));
    dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);

    auto *content = new QWidget(dock);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);
    auto *bar = new QHBoxLayout;
    auto *views = new QComboBox(content);
    const char *names[] = {"Perspective", "Right", "Left", "Front", "Back", "Top", "Bottom"};
    for (int i = 0; i < 7; ++i) views->addItem(QString::fromLatin1(names[i]), i);
    auto *ortho = new QCheckBox(QStringLiteral("Ortho"), content);
    auto *meshes = new QCheckBox(QStringLiteral("Meshes"), content);
    meshes->setToolTip(QStringLiteral("Load and draw the external meshes in this window (uses more memory)"));
    auto *fit = new QPushButton(QStringLiteral("Fit"), content);
    bar->addWidget(views);
    bar->addWidget(ortho);
    bar->addWidget(meshes);
    bar->addStretch(1);
    bar->addWidget(fit);
    layout->addLayout(bar);

    auto *view = new Viewport3D(content);
    view->setMinimumSize(260, 200);
    layout->addWidget(view, 1);
    dock->setWidget(content);

    configureViewport(view);
    connectViewport(view);
    extraViewports_.push_back(view);
    cameraDocks_.insert(view, dock);
    dock->onClose = [this, view] {
        view->shutdownMeshLoader();
        extraViewports_.removeAll(view);
        cameraDocks_.remove(view);
        if (activeViewport_ == view) {
            activeViewport_ = viewport_;
            updateCameraControls();
        }
    };

    connect(views, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [view, ortho](int index) {
        view->applyViewPreset(index);
        const QSignalBlocker blocker(ortho);
        ortho->setChecked(view->isOrthographic());
    });
    connect(ortho, &QCheckBox::toggled, view, &Viewport3D::setOrthographic);
    connect(view, &Viewport3D::cameraChanged, ortho, [view, ortho] {
        const QSignalBlocker blocker(ortho);
        ortho->setChecked(view->isOrthographic());
    });
    connect(fit, &QPushButton::clicked, view, &Viewport3D::fitCamera);
    connect(meshes, &QCheckBox::toggled, view, &Viewport3D::setMeshLoadingEnabled);

    addDockWidget(Qt::BottomDockWidgetArea, dock);
    view->setPlacement(placementSnap_, placementPlane_[0], placementPlane_[1], placementPlane_[2]);
    view->setTool(static_cast<Viewport3D::Tool>(toolMode_), toolPrompt_);
    view->setDocument(hasDocument_ ? &document_ : nullptr, true);
    view->setSelectionSet(selectedNodes_, selectedLinks_, selectedTriangles_, selectedNode_);
    pushAnalysisToViewports();
    views->setCurrentIndex(preset);
    if (preset == 0) view->applyViewPreset(0);
    activeViewport_ = view;
    updateCameraControls();
}

void MainWindow::applyTextEdit(const QString &after, const QString &label)
{
    if (!hasDocument_) return;
    const QString before = editor_->toPlainText();
    if (after == before) return;
    const QStringList keep = selectedNodes_;
    undoStack_.push(new SourceTextCommand(
        before,
        after,
        [this, keep](const QString &text, bool) { applySourceTextCommand(text, keep); },
        keep,
        label));
}

void MainWindow::insertRows(const QVector<RowInsert> &rows, const QString &label)
{
    showLiveEditor();
    if (!hasDocument_ || rows.isEmpty()) return;
    if (parseTimer_->isActive()) {
        parseTimer_->stop();
        parseEditorContents();
    }
    const QString before = editor_->toPlainText();
    std::string text = stdString(before);
    int firstLine = -1;
    for (const RowInsert &row : rows) {
        const ror::Analysis current = ror::analyze(text);
        ror::InsertResult result;
        if (row.atCursor) {
            const int line = editor_->textCursor().blockNumber();
            result = ror::insertLineBelow(text, line, stdString(row.section) + " " + stdString(row.row));
        } else if (row.row.isEmpty()) {
            result = ror::insertKeyword(text, current, stdString(row.section));
        } else {
            result = ror::insertRow(text, current, stdString(row.section), stdString(row.row), stdString(row.parentSection));
        }
        text = result.text;
        if (firstLine < 0) firstLine = result.line;
    }
    qDebug().noquote() << QStringLiteral("[NB Editor] inserting %1 row(s): %2").arg(rows.size()).arg(label);
    applyTextEdit(qs(text), label);
    if (firstLine >= 0) {
        const QTextBlock block = editor_->document()->findBlockByNumber(firstLine);
        if (block.isValid()) {
            QTextCursor cursor(block);
            editor_->setTextCursor(cursor);
            editor_->centerCursor();
        }
    }
    editorStatusLabel_->setText(QStringLiteral("%1 · line %2").arg(label).arg(firstLine + 1));
}

void MainWindow::commitGroups(const std::vector<ror::Group> &groups, const QString &label)
{
    if (!hasDocument_) return;
    applyTextEdit(qs(ror::replaceGroups(stdString(editor_->toPlainText()), groups)), label);
}

ror::Group MainWindow::groupFromSelection(const QString &name) const
{
    ror::Group group;
    group.name = stdString(name);
    group.color = stdString(GroupsPanel::defaultColor(static_cast<int>(groups_.size())).name());
    for (const QString &id : selectedNodes_) group.nodes.push_back(stdString(id));
    for (const QString &key : selectedLinks_) {
        const QStringList ids = key.split(QLatin1Char('|'));
        if (ids.size() == 2) group.beams.emplace_back(stdString(ids[0]), stdString(ids[1]));
    }
    QSet<QString> triangleKeys = selectedTriangles_;
    if (groupsPanel_->includeTriangles()) {
        const QSet<QString> nodeSet(selectedNodes_.cbegin(), selectedNodes_.cend());
        for (const Triangle &triangle : document_.triangles) {
            if (nodeSet.contains(triangle.nodeA) && nodeSet.contains(triangle.nodeB) && nodeSet.contains(triangle.nodeC)) {
                triangleKeys.insert(Viewport3D::triangleKey(triangle.nodeA, triangle.nodeB, triangle.nodeC));
            }
        }
    }
    for (const QString &key : triangleKeys) {
        const QStringList ids = key.split(QLatin1Char('|'));
        if (ids.size() == 3) group.triangles.push_back({stdString(ids[0]), stdString(ids[1]), stdString(ids[2])});
    }
    return group;
}

void MainWindow::syncSelectionFrom(Viewport3D *source)
{
    selectedLinks_ = source->selectedLinkKeys();
    selectedTriangles_ = source->selectedTriangleKeys();
    forEachViewport([&](Viewport3D *view) {
        if (view == source) return;
        view->setSelectionSet(selectedNodes_, selectedLinks_, selectedTriangles_, selectedNode_);
    });
}

void MainWindow::showCodeSearch()
{
    searchBar_->show();
    codeSearch_->setFocus(Qt::ShortcutFocusReason);
    codeSearch_->selectAll();
}

void MainWindow::openMeshManager()
{
    if (!hasDocument_) return;

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Mesh models"));
    dialog.setMinimumSize(980, 650);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    auto *description = new QLabel(
        QStringLiteral("Mesh assets referenced by props, flexbodies and mesh wheels. Missing assets can be found by adding an unpacked resource directory."),
        &dialog);
    description->setWordWrap(true);
    layout->addWidget(description);

    auto *globalOpacityLayout = new QHBoxLayout;
    auto *globalOpacityLabel = new QLabel(QStringLiteral("Global opacity"), &dialog);
    auto *globalOpacity = new QSlider(Qt::Horizontal, &dialog);
    globalOpacity->setRange(0, 100);
    globalOpacity->setValue(viewport_->globalMeshOpacity());
    globalOpacity->setMinimumWidth(220);
    auto *globalOpacityValue = new QLabel(QStringLiteral("%1%").arg(globalOpacity->value()), &dialog);
    globalOpacityValue->setMinimumWidth(42);
    globalOpacityLayout->addWidget(globalOpacityLabel);
    globalOpacityLayout->addWidget(globalOpacity, 1);
    globalOpacityLayout->addWidget(globalOpacityValue);
    layout->addLayout(globalOpacityLayout);
    connect(globalOpacity, &QSlider::valueChanged, this, [this, globalOpacityValue](int value) {
        viewport_->setGlobalMeshOpacity(value);
        globalOpacityValue->setText(QStringLiteral("%1%").arg(value));
        scheduleSettingsSave();
    });

    auto *table = new QTableWidget(&dialog);
    table->setColumnCount(5);
    table->setHorizontalHeaderLabels({QStringLiteral("Visible"), QStringLiteral("Section"),
                                      QStringLiteral("Model"), QStringLiteral("Asset status"),
                                      QStringLiteral("Opacity")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
    table->setColumnWidth(4, 210);
    layout->addWidget(table, 1);

    auto *pathsLabel = new QLabel(QStringLiteral("Additional mesh search directories (searched recursively)"), &dialog);
    pathsLabel->setStyleSheet(QStringLiteral("font-weight: 600; color: #9eacc0;"));
    layout->addWidget(pathsLabel);
    auto *pathsList = new QListWidget(&dialog);
    pathsList->setMaximumHeight(95);
    pathsList->addItems(viewport_->meshSearchPaths());
    layout->addWidget(pathsList);

    auto *buttons = new QHBoxLayout;
    auto *addPathButton = new QPushButton(QStringLiteral("Add asset directory…"), &dialog);
    auto *removePathButton = new QPushButton(QStringLiteral("Remove directory"), &dialog);
    auto *rescanButton = new QPushButton(QStringLiteral("Rescan"), &dialog);
    auto *closeButton = new QPushButton(QStringLiteral("Close"), &dialog);
    buttons->addWidget(addPathButton);
    buttons->addWidget(removePathButton);
    buttons->addWidget(rescanButton);
    buttons->addStretch(1);
    buttons->addWidget(closeButton);
    layout->addLayout(buttons);

    std::function<void()> refreshRows;
    refreshRows = [this, table]() {
        const QVector<MeshDisplayInfo> items = viewport_->meshDisplayItems();
        table->setRowCount(items.size());
        for (int row = 0; row < items.size(); ++row) {
            const MeshDisplayInfo item = items.at(row);
            auto *visible = new QCheckBox(table);
            visible->setChecked(item.visible);
            visible->setToolTip(QStringLiteral("Show or hide this individual model"));
            auto *visibleCell = new QWidget(table);
            auto *visibleLayout = new QHBoxLayout(visibleCell);
            visibleLayout->setContentsMargins(8, 0, 0, 0);
            visibleLayout->addWidget(visible);
            visibleLayout->addStretch(1);
            table->setCellWidget(row, 0, visibleCell);
            connect(visible, &QCheckBox::toggled, this, [this, id = item.id](bool checked) {
                viewport_->setMeshVisible(id, checked);
                scheduleSettingsSave();
            });

            table->setItem(row, 1, new QTableWidgetItem(item.section));
            table->setItem(row, 2, new QTableWidgetItem(item.assetName));
            auto *status = new QTableWidgetItem(item.status);
            status->setToolTip(item.resolvedPath.isEmpty() ? item.status : item.resolvedPath);
            if (!item.loaded) status->setForeground(QColor(236, 166, 103));
            table->setItem(row, 3, status);

            auto *opacityCell = new QWidget(table);
            auto *opacityLayout = new QHBoxLayout(opacityCell);
            opacityLayout->setContentsMargins(4, 0, 4, 0);
            opacityLayout->setSpacing(5);
            auto *opacitySlider = new QSlider(Qt::Horizontal, opacityCell);
            opacitySlider->setRange(0, 100);
            opacitySlider->setValue(item.opacity);
            auto *opacityValue = new QLabel(QStringLiteral("%1%").arg(item.opacity), opacityCell);
            opacityValue->setMinimumWidth(38);
            opacityLayout->addWidget(opacitySlider, 1);
            opacityLayout->addWidget(opacityValue);
            table->setCellWidget(row, 4, opacityCell);
            connect(opacitySlider, &QSlider::valueChanged, this,
                    [this, id = item.id, opacityValue](int value) {
                viewport_->setMeshOpacity(id, value);
                opacityValue->setText(QStringLiteral("%1%").arg(value));
                scheduleSettingsSave();
            });
            table->setRowHeight(row, 32);
        }
    };
    refreshRows();

    // The import queue is asynchronous. Refresh only the status cells while the
    // manager is open so entries change from Loading to Loaded/Import failed
    // without rebuilding checkboxes and sliders every timer tick.
    auto *statusTimer = new QTimer(&dialog);
    statusTimer->setInterval(350);
    auto refreshStatuses = [this, table]() {
        const QVector<MeshDisplayInfo> items = viewport_->meshDisplayItems();
        for (int row = 0; row < items.size() && row < table->rowCount(); ++row) {
            const MeshDisplayInfo &item = items.at(row);
            QTableWidgetItem *status = table->item(row, 3);
            if (!status) continue;
            status->setText(item.status);
            status->setToolTip(item.resolvedPath.isEmpty() ? item.status : item.resolvedPath);
            status->setForeground(item.loaded ? palette().color(QPalette::Text)
                                              : QColor(236, 166, 103));
        }
    };
    connect(statusTimer, &QTimer::timeout, &dialog, refreshStatuses);
    statusTimer->start();

    connect(addPathButton, &QPushButton::clicked, &dialog, [this, &dialog, pathsList, &refreshRows] {
        const QString path = QFileDialog::getExistingDirectory(
            &dialog, QStringLiteral("Select an asset directory"), QDir::homePath());
        if (path.isEmpty()) return;
        QStringList paths = viewport_->meshSearchPaths();
        const QString absolute = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
        if (!paths.contains(absolute)) paths.push_back(absolute);
        viewport_->setMeshSearchPaths(paths);
        pathsList->clear();
        pathsList->addItems(paths);
        refreshRows();
        scheduleSettingsSave();
    });
    connect(removePathButton, &QPushButton::clicked, &dialog, [this, pathsList, &refreshRows] {
        const int row = pathsList->currentRow();
        if (row < 0) return;
        QStringList paths = viewport_->meshSearchPaths();
        paths.removeAll(pathsList->item(row)->text());
        viewport_->setMeshSearchPaths(paths);
        pathsList->clear();
        pathsList->addItems(paths);
        refreshRows();
        scheduleSettingsSave();
    });
    connect(rescanButton, &QPushButton::clicked, this, [this, &refreshRows] {
        viewport_->setMeshSearchPaths(viewport_->meshSearchPaths());
        refreshRows();
    });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
    scheduleSettingsSave();
}

void MainWindow::hideCodeSearch()
{
    searchBar_->hide();
    visibleEditor()->setFocus(Qt::ShortcutFocusReason);
}

void MainWindow::findInCode(bool backwards)
{
    const QString query = codeSearch_->text();
    if (query.isEmpty()) {
        searchResultLabel_->clear();
        return;
    }

    QTextDocument::FindFlags flags;
    if (backwards) flags |= QTextDocument::FindBackward;
    bool wrapped = false;
    if (!visibleEditor()->find(query, flags)) {
        QTextCursor cursor(visibleEditor()->document());
        cursor.movePosition(backwards ? QTextCursor::End : QTextCursor::Start);
        visibleEditor()->setTextCursor(cursor);
        if (!visibleEditor()->find(query, flags)) {
            searchResultLabel_->setText(QStringLiteral("0 matches"));
            return;
        }
        wrapped = true;
    }
    updateSearchCounter(wrapped);
}

// Shows "3 / 15": the number of the selected match and how many there are.
void MainWindow::updateSearchCounter(bool wrapped)
{
    const QString query = codeSearch_->text();
    if (query.isEmpty()) {
        searchResultLabel_->clear();
        return;
    }
    const QString text = visibleEditor()->toPlainText();
    const int selectionStart = visibleEditor()->textCursor().selectionStart();
    int total = 0;
    int current = 0;
    qsizetype from = 0;
    while ((from = text.indexOf(query, from, Qt::CaseInsensitive)) >= 0) {
        ++total;
        if (from == selectionStart) current = total;
        from += std::max<qsizetype>(1, query.size());
    }
    QString label = current > 0 ? QStringLiteral("%1 / %2").arg(current).arg(total)
                                : QStringLiteral("%1 matches").arg(total);
    if (wrapped) label += QStringLiteral(" (wrapped)");
    searchResultLabel_->setText(label);
}

void MainWindow::clearUndoHistory()
{
    const bool wasSuppressed = suppressUndoRefresh_;
    suppressUndoRefresh_ = true;
    undoStack_.clear();
    undoStack_.setClean();
    suppressUndoRefresh_ = wasSuppressed;
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // The editor of a tab or its viewport.
    CodeEditor *source = qobject_cast<CodeEditor *>(watched);
    if (!source) {
        if (auto *widget = qobject_cast<QWidget *>(watched)) source = qobject_cast<CodeEditor *>(widget->parentWidget());
    }
    const bool isEditor = source && tabIndexOf(source) >= 0;
    // Source-line highlighting is only a navigation aid. Clear it immediately
    // when the user clicks into the editor or moves the text cursor with keys.
    if (isEditor && event->type() == QEvent::MouseButtonPress) {
        source->setExtraSelections({});
    }
    if (isEditor && watched == source && event->type() == QEvent::KeyPress) {
        const auto *keyEvent = static_cast<QKeyEvent *>(event);
        switch (keyEvent->key()) {
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_Home:
        case Qt::Key_End:
        case Qt::Key_PageUp:
        case Qt::Key_PageDown:
            source->setExtraSelections({});
            break;
        default:
            break;
        }
        if (keyEvent->key() == Qt::Key_F3 && !codeSearch_->text().isEmpty()) {
            findInCode(keyEvent->modifiers().testFlag(Qt::ShiftModifier));
            return true;
        }
        // Undo and redo of the vehicle text also covers the changes made in the 3D view.
        if (source == editor_) {
            if (keyEvent->matches(QKeySequence::Undo) && !editor_->document()->isUndoAvailable() && undoStack_.canUndo()) {
                undoStack_.undo();
                return true;
            }
            if (keyEvent->matches(QKeySequence::Redo) && !editor_->document()->isRedoAvailable() && undoStack_.canRedo()) {
                undoStack_.redo();
                return true;
            }
        }
    }
    if (isEditor && watched == source && source == editor_ && event->type() == QEvent::FocusOut
        && parseTimer_ && parseTimer_->isActive()) {
        parseTimer_->stop();
        parseEditorContents();
    }
    if (watched == codeSearch_ && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent->key() == Qt::Key_Escape) {
            hideCodeSearch();
            return true;
        }
        if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
            findInCode(keyEvent->modifiers().testFlag(Qt::ShiftModifier));
            return true;
        }
        if (keyEvent->key() == Qt::Key_Down || keyEvent->key() == Qt::Key_Up) {
            findInCode(keyEvent->key() == Qt::Key_Up);
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

} // namespace nbeditor
