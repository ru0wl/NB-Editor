#pragma once

#include "../core/TruckDocument.h"
#include "../ror/RorAnalysis.hpp"
#include "../ror/RorEdit.hpp"
#include "PartsPanel.h"
#include "../view/Viewport3D.h"

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QSet>
#include <QStringList>
#include <QUndoStack>
#include <QVector>

#include <functional>
#include <vector>

class QAction;
class QCloseEvent;
class QCheckBox;
class QComboBox;
class QDockWidget;
class QDoubleSpinBox;
class QEvent;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QMoveEvent;
class QPushButton;
class QRadioButton;
class QResizeEvent;
class QSettings;
class QSlider;
class QStackedWidget;
class QTabWidget;
class QTreeWidget;
class QTimer;
class QWidget;

namespace nbeditor {

class AnalysisPanel;
class CodeEditor;
class DropdownButton;
class GroupsPanel;
class PartsPanel;
class RorHighlighter;
class Viewport3D;

class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(const QString &initialFile = {}, QWidget *parent = nullptr);

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // ---- commands and key bindings
    struct Command {
        QString id;
        QString label;
        QString group;
        QString defaultKey;
        bool viewport = false;
        std::function<void()> run;
        QAction *action = nullptr;
    };
    void registerCommand(const QString &id, const QString &label, const QString &group, const QString &defaultKey,
                         bool viewport, const std::function<void()> &run);
    QAction *commandAction(const QString &id) const;
    QString keyOf(const Command &command) const;
    void applyKeyBindings();
    void runCommand(const QString &id);
    void activateTool(const QString &sectionName);
    void showKeybindings();
    void showAppearance();
    void loadAppearance(QSettings &settings);
    void saveAppearance(QSettings &settings) const;
    void showLiveEditor();
    void switchTab(int direction);

    // ---- open files (tabs) and mods
    struct DocTab {
        CodeEditor *editor = nullptr;
        RorHighlighter *highlighter = nullptr; // RoR highlighting, vehicle files only
        QString path;          // file on disk (empty for a new file or a zip entry)
        QString archivePath;   // the .zip a file belongs to
        QString entryName;     // path inside the zip
        QString savedText;
        bool dirty = false;
        bool vehicle = false;  // truck, car, airplane, boat ...: parsed and shown in 3D
        bool crlf = false;
        bool latin1 = false;
        bool trailingNewline = false;
    };
    CodeEditor *createEditor(bool vehicle, RorHighlighter **highlighter);
    void setupEditor(CodeEditor *editor);
    CodeEditor *visibleEditor() const;
    int tabIndexOf(const QWidget *editor) const;
    int openTab(const DocTab &tab);
    void onTabChanged(int index);
    void makeLive(int index);
    bool saveTab(int index, bool saveAs);
    void saveAll();
    bool closeTab(int index);
    bool tabIsDirty(int index) const;
    void updateTabTitles();
    void openArchive(const QString &path);
    void openArchiveEntry(const QString &entryName);
    void fillProjectTree();
    void setAssetDirectory(const QString &directory);
    void setGeneratedDirectory(const QString &directory);
    void prepareGeneratedTextures(const QString &text);
    QString assetPathOf(const DocTab &tab) const;
    // ---- construction
    void buildUi();
    void buildMenus();
    void buildDisplayBar(QHBoxLayout *bar, QWidget *parent);
    QWidget *buildSourcePanel(QWidget *parent);
    void buildDocks();
    void connectViewport(Viewport3D *view);
    void configureViewport(Viewport3D *view);

    // ---- files
    void createNewDocument();
    void openDialog();
    void loadFile(const QString &path);
    void closeFile();
    void resetLiveDocument();
    bool maybeSave();
    void saveFile();
    void saveFileAs();
    bool writeEditorToFile(const QString &path);

    // ---- document state
    struct ParseResult {
        TruckDocument document;
        ror::Analysis analysis;
        QString text;
        double milliseconds = 0.0;
    };
    void parseEditorContents();
    void applyParseResult(ParseResult &&result);
    void refreshAnalysis(const QString &text);
    void applyAnalysisResults(const QString &text);
    void updateProblems();
    void updateWindowTitle();
    void refreshView(bool fitCamera = false);
    void clearUndoHistory();
    void updateEnabledState(bool enabled);
    void applySourceTextCommand(const QString &text, const QStringList &selectionToRestore);
    // Pushes an undoable change of the whole source text.
    void applyTextEdit(const QString &after, const QString &label);

    // ---- selection and transforms
    void selectNode(const QString &nodeId);
    void selectNodes(const QStringList &nodeIds, const QString &focusNodeId);
    void syncSelectionFrom(Viewport3D *source);
    void applyNodeTranslation();
    void applyNodeRotation();
    void deleteSelectedNodes(const QStringList &nodeIds);
    void commitNodeTransform(const QHash<QString, Vec3> &before,
                             const QHash<QString, Vec3> &after, const QString &label);
    void updateTransformControls();
    void goToSourceLine(int line, const QString &elementType, const QString &description);

    // ---- cameras
    Viewport3D *currentViewport() const;
    void forEachViewport(const std::function<void(Viewport3D *)> &function);
    void addCameraWindow(int preset);
    void applyViewPreset(int preset);
    void updateCameraControls();

    // ---- parts, groups, analysis
    void insertRows(const QVector<RowInsert> &rows, const QString &label);
    void commitGroups(const std::vector<ror::Group> &groups, const QString &label);
    ror::Group groupFromSelection(const QString &name) const;
    void updateGroupOverlays();
    void updateBreakMap();
    void pushAnalysisToViewports();

    // ---- misc
    void showCodeSearch();
    void openMeshManager();
    void hideCodeSearch();
    void findInCode(bool backwards = false);
    void updateSearchCounter(bool wrapped);
    void restoreSettings();
    void saveSettings();
    void scheduleSettingsSave();

    TruckDocument document_;
    ror::Analysis analysis_;
    std::vector<ror::Group> groups_;
    bool hasDocument_ = false;
    bool loadingEditor_ = false;
    bool editorDirty_ = false;
    bool editorHadTrailingNewline_ = false;
    bool suppressUndoRefresh_ = false;
    bool navigatingToSourceLine_ = false;
    bool settingsRestored_ = false;
    bool parseRunning_ = false;
    QString liveSnapshot_;                  // text of the live editor at the last parse
    bool parseAgain_ = false;
    QString currentPath_;
    QString savedEditorText_;
    QString selectedNode_;
    QStringList selectedNodes_;
    QSet<QString> selectedLinks_;      // beams selected in the 3D view (linkKey)
    QSet<QString> selectedTriangles_;  // triangles selected in the 3D view (triangleKey)
    QUndoStack undoStack_;
    QSet<QString> meshSettingsAppliedIds_;
    QVector<Command> commands_;
    Viewport3D::Appearance appearance_;
    QHash<QString, QString> keyOverrides_;

    // views
    Viewport3D *viewport_ = nullptr;        // primary view
    Viewport3D *activeViewport_ = nullptr;  // the view that was clicked last
    QList<Viewport3D *> extraViewports_;
    QHash<Viewport3D *, QDockWidget *> cameraDocks_;
    int cameraCounter_ = 0;
    int toolMode_ = 0;               // active placement tool (0 select, 1 place, 2 pick)
    QString toolPrompt_;
    double placementSnap_ = 0.05;
    double placementPlane_[3] = {0.0, 0.0, 0.0};

    // source panel
    CodeEditor *editor_ = nullptr;          // the vehicle editor that drives the 3D view
    CodeEditor *placeholderEditor_ = nullptr;
    QStackedWidget *editorStack_ = nullptr;
    QTabWidget *tabWidget_ = nullptr;
    QVector<DocTab> tabs_;
    int liveTab_ = -1;
    QString archivePath_;                   // the mod that is open
    QString assetDirectory_;                // its extracted files
    QString generatedDirectory_;            // textures drawn by the program (dashboards)
    QDockWidget *projectDock_ = nullptr;
    class AppearanceDialog *appearanceDialog_ = nullptr;
    QTreeWidget *projectTree_ = nullptr;
    RorHighlighter *highlighter_ = nullptr;
    QLabel *hintLabel_ = nullptr;
    QPushButton *guidButton_ = nullptr;
    QListWidget *problemsList_ = nullptr;
    QLabel *problemsLabel_ = nullptr;
    QWidget *searchBar_ = nullptr;
    QLineEdit *codeSearch_ = nullptr;
    QLabel *searchResultLabel_ = nullptr;
    QLabel *editorStatusLabel_ = nullptr;

    // docks and panels
    QDockWidget *sourceDock_ = nullptr;
    QDockWidget *partsDock_ = nullptr;
    QDockWidget *analysisDock_ = nullptr;
    QDockWidget *groupsDock_ = nullptr;
    PartsPanel *partsPanel_ = nullptr;
    AnalysisPanel *analysisPanel_ = nullptr;
    GroupsPanel *groupsPanel_ = nullptr;

    QTimer *parseTimer_ = nullptr;
    QTimer *settingsSaveTimer_ = nullptr;

    // top bar
    QPushButton *saveButton_ = nullptr;
    QPushButton *orthoButton_ = nullptr;
    QLabel *titleLabel_ = nullptr;
    QVector<QWidget *> documentWidgets_;     // enabled only while a file is open
    DropdownButton *camerasButton_ = nullptr;

    // actions (also provide the shortcuts)
    QAction *newAction_ = nullptr;
    QAction *openAction_ = nullptr;
    QAction *saveAction_ = nullptr;
    QAction *saveAsAction_ = nullptr;
    QAction *closeAction_ = nullptr;
    QAction *quitAction_ = nullptr;
    QAction *undoAction_ = nullptr;
    QAction *redoAction_ = nullptr;
    QAction *findAction_ = nullptr;
    QAction *fitAction_ = nullptr;
    QAction *meshesAction_ = nullptr;

    // display toggles
    QCheckBox *nodesCheck_ = nullptr;
    QCheckBox *beamsCheck_ = nullptr;
    QCheckBox *labelsCheck_ = nullptr;
    QCheckBox *weightsCheck_ = nullptr;
    QCheckBox *meshNamesCheck_ = nullptr;
    QCheckBox *modelsCheck_ = nullptr;
    QCheckBox *attachmentsCheck_ = nullptr;
    QCheckBox *invisibleCheck_ = nullptr;
    QCheckBox *wheelsCheck_ = nullptr;
    QCheckBox *cabTrianglesCheck_ = nullptr;
    QCheckBox *submeshTexturesCheck_ = nullptr;
    QCheckBox *submeshTwoSidedCheck_ = nullptr;
    QHash<QString, QCheckBox *> linkChecks_;     // beam type -> check
    QHash<QString, QCheckBox *> markerChecks_;   // node marker type -> check
    QVector<QRadioButton *> wheelModeButtons_;
    QSlider *labelSizeSlider_ = nullptr;

    // transform bar
    QComboBox *moveStepCombo_ = nullptr;
    QDoubleSpinBox *moveX_ = nullptr;
    QDoubleSpinBox *moveY_ = nullptr;
    QDoubleSpinBox *moveZ_ = nullptr;
    QDoubleSpinBox *rotateX_ = nullptr;
    QDoubleSpinBox *rotateY_ = nullptr;
    QDoubleSpinBox *rotateZ_ = nullptr;
    QPushButton *applyMoveButton_ = nullptr;
    QPushButton *applyRotateButton_ = nullptr;
};

} // namespace nbeditor
