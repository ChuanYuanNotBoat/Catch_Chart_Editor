#pragma once

#include "MainWindow.h"
#include "model/ChartStatistics.h"
#include "document/ChartSnapshot.h"
#include <QHash>
#include <QList>
#include <QPointer>
#include <QKeySequence>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QByteArray>
#include <QElapsedTimer>
#include <QVariantMap>
#include <QFutureWatcher>
#include <functional>
#include <limits>

class ChartController;
class SelectionController;
class PlaybackController;
class Skin;
class LeftPanel;
class DensityCurve;
class QWidget;
class QSplitter;
class QScrollArea;
class QVBoxLayout;
class QDialog;
class NoteEditPanel;
class BPMTimePanel;
class MetaEditPanel;
class QAction;
class QActionGroup;
class QMenu;
class ChartCanvas;
class QToolBar;
class QTimer;
class RealtimePreviewWidget;
class PluginActionPanel;
class ChartStatsPanel;
class DetailedStatsDialog;
namespace CatchAnalysis { class Service; }
class ChartMergeDialog;
class WorkbenchLayout;
class CommandRouter;
class AnalysisEditor;
namespace CceReview { class ReviewWorkspace; }

namespace ads
{
class CDockManager;
class CDockWidget;
}

class MainWindow::Private
{
public:
    CceReview::ReviewWorkspace *reviewWorkspace = nullptr;
    AnalysisEditor *analysisEditor = nullptr;
    ChartController *chartController = nullptr;
    SelectionController *selectionController = nullptr;
    PlaybackController *playbackController = nullptr;
    Skin *skin = nullptr;
    ChartCanvas *canvas = nullptr;
    RealtimePreviewWidget *previewWidget = nullptr;
    DensityCurve *rightDensityBar = nullptr;
    ads::CDockManager *dockManager = nullptr;
    ads::CDockWidget *workspaceDock = nullptr;
    ads::CDockWidget *leftPanelDock = nullptr;
    ads::CDockWidget *previewDock = nullptr;
    ads::CDockWidget *notePanelDock = nullptr;
    ads::CDockWidget *timingToolsDock = nullptr;
    ads::CDockWidget *playbackSpeedToolsDock = nullptr;
    ads::CDockWidget *rangeToolsDock = nullptr;
    ads::CDockWidget *mirrorToolsDock = nullptr;
    ads::CDockWidget *curveToolsDock = nullptr;
    ads::CDockWidget *pluginToolsDock = nullptr;
    ads::CDockWidget *bpmPanelDock = nullptr;
    ads::CDockWidget *metaPanelDock = nullptr;
    ads::CDockWidget *statsToolsDock = nullptr;
    QWidget *workspaceContainer = nullptr;
    WorkbenchLayout *workbenchLayout = nullptr;
    QSplitter *legacySplitter = nullptr;
    QScrollArea *legacyRightScrollArea = nullptr;
    QWidget *legacyRightPanelContainer = nullptr;
    QVBoxLayout *legacyRightPanelLayout = nullptr;
    QWidget *currentRightPanel = nullptr;
    QByteArray defaultDockLayoutState;
    NoteEditPanel *notePanel = nullptr;
    PluginActionPanel *pluginActionPanel = nullptr;
    BPMTimePanel *bpmPanel = nullptr;
    MetaEditPanel *metaPanel = nullptr;
    ChartStatsPanel *statsPanel = nullptr;
    DetailedStatsDialog *detailedStatsDialog = nullptr;
    CatchAnalysis::Service *catchAnalysis = nullptr;
    QPointer<ChartMergeDialog> chartMergeDialog;
    LeftPanel *leftPanel = nullptr;
    QAction *undoAction = nullptr;
    QAction *redoAction = nullptr;
    QAction *deleteAction = nullptr;
    QAction *paste288Action = nullptr;
    QAction *colorAction = nullptr;
    QAction *timelineDivisionColorAction = nullptr;
    QAction *timelineDivisionColorSettingsAction = nullptr;
    QAction *hyperfruitAction = nullptr;
    QAction *rainRewardPreviewAction = nullptr;
    QAction *verticalFlipAction = nullptr;
    QAction *playAction = nullptr;
    QActionGroup *speedActionGroup = nullptr;
    QMenu *skinMenu = nullptr;
    QMenu *noteSoundMenu = nullptr;
    QMenu *helpMenu = nullptr;
    QMenu *pluginsMenu = nullptr;
    QMenu *pluginToolsMenu = nullptr;
    QMenu *pluginPanelsMenu = nullptr;
    QMenu *panelsMenu = nullptr;
    QAction *pluginToolModeAction = nullptr;
    QAction *pluginToolModeToolbarAction = nullptr;
    QAction *pluginManagerToolbarAction = nullptr;
    QAction *noteSizeAction = nullptr;
    QAction *calibrateSkinAction = nullptr;
    QAction *outlineAction = nullptr;
    QAction *notePanelAction = nullptr;
    QAction *bpmPanelAction = nullptr;
    QAction *metaPanelAction = nullptr;
    QAction *curvePanelAction = nullptr;
    QAction *panelsToolbarAction = nullptr;
    QAction *floatingToolWindowsAction = nullptr;
    QAction *moveViewAction = nullptr;
    QAction *resetViewLocationAction = nullptr;
    QAction *checkUpdatesAction = nullptr;
    QAction *helpDocAction = nullptr;
    QAction *aboutAction = nullptr;
    QAction *versionAction = nullptr;
    QAction *logsAction = nullptr;
    QToolBar *mainToolBar = nullptr;
    QToolBar *pluginToolBar = nullptr;
    QTimer *autoSaveTimer = nullptr;
    QTimer *statsRefreshTimer = nullptr;
    QFutureWatcher<ChartStatistics> *statsWatcher = nullptr;
    QTimer *recoverySnapshotTimer = nullptr;
    QAction *reloadChartAction = nullptr;
    bool compactUiMode = false;
    bool settingsImportPendingRestart = false;
    bool floatingToolWindowsEnabled = true;
    bool floatingToolWindowsInitialized = false;
    bool timingToolsWereVisible = true;
    bool playbackSpeedToolsWereVisible = true;
    bool rangeToolsWereVisible = true;
    bool mirrorToolsWereVisible = true;
    bool pluginToolsWereVisible = false;
    bool statsToolsWereVisible = true;
    bool leftPanelWasVisible = true;
    bool previewWasVisible = true;
    bool notePanelWasVisible = true;
    bool bpmPanelWasVisible = false;
    bool metaPanelWasVisible = false;
    QMenu *languageMenu = nullptr;
    QActionGroup *languageActionGroup = nullptr;
    QList<QAction *> pluginToolbarActions;
    QHash<QString, QVariantMap> pluginActionMeta;
    QHash<QString, QPointer<ads::CDockWidget>> pluginPanelDocks;
    QHash<QString, QPointer<QDialog>> pluginPanelDialogs;
    QSet<QString> batchEditDisabledActions;
    QString pluginToolModePluginId;
    CommandRouter *commandRouter = nullptr;
    quint64 pendingPluginRequestId = 0;
    quint64 pluginActionGeneration = 0;

    QString currentChartPath;
    QString sourceChartPath;
    QString workingChartPath;
    QString importedPackDirectory;
    QString importedPackName;
    quint64 documentGeneration = 1;
    bool isModified = false;
    bool isLoadingChart = false;
    bool audioPlaybackReady = false;
    ChartStatistics editStatistics;
    QString editStatisticsChartPath;
    QElapsedTimer editSessionTimer;
    ChartReadVersion statsFutureVersion;
    bool statsRefreshPending = false;
    QQueue<std::function<void()>> documentTransactions;
    bool documentTransactionRunning = false;

    // Cached resource paths for detecting changes after undo/redo/plugin edits.
    QString lastLoadedAudioFile;
    QString lastLoadedBackgroundFile;

    // Density bar scrub state: preview updates canvas only; commit seeks audio once.
    bool densitySeekGestureActive = false;
    double densityPendingSeekMs = std::numeric_limits<double>::quiet_NaN();
};
