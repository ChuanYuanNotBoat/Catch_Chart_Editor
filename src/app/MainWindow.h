#pragma once

#include <QMainWindow>
#include <QVariantMap>
#include <functional>

class ChartController;
class SelectionController;
class PlaybackController;
class Skin;
class LeftPanel;
class QMenu;
class QKeySequence;
class QCloseEvent;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class ChartCanvas;
class NoteEditPanel;
class BPMTimePanel;
class MetaEditPanel;
class QToolBar;
class QAction;
class QWidget;
class QTabWidget;

namespace ads
{
class CDockWidget;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(ChartController *chartCtrl,
                        SelectionController *selCtrl,
                        PlaybackController *playCtrl,
                        Skin *skin,
                        QWidget *parent = nullptr);
    ~MainWindow();

    void setSkin(Skin *skin);
    bool loadChartForAutomation(const QString &filePath, QString *errorMessage = nullptr);

protected:
    bool event(QEvent *event) override;
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private slots:
    void newChart();
    void openChart();
    void openFolder();
    void openImportedLibrary();
    void saveChart();
    void saveChartAs();
    void exportMcz();
    void exportMczPure();
    void mergeCharts();
    void undo();
    void redo();
    void toggleColorMode(bool on);
    void toggleTimelineDivisionColorMode(bool on);
    void openTimelineDivisionColorSettings();
    void toggleHyperfruitMode(bool on);
    void configureHyperfruitJudge();
    void toggleRainRewardPreview(bool on);
    void toggleVerticalFlip(bool flipped);
    void togglePlayback();
    void changeSkin(const QString &skinName);
    void switchDifficulty();
    void adjustNoteSize();
    void adjustAudioVolumes();
    void adjustReferenceLineHeight();
    void calibrateSkin();
    void configureOutline();
    void openSessionSettings();
    void openSettingsTransfer();
    void openLogSettings();
    void openPluginManager();
    void triggerPluginToolAction();
    void triggerPluginQuickAction(const QString &pluginId, const QString &actionId);
    void triggerPluginPanelAction();
    void togglePluginEnhancedToolMode(bool enabled);
    void exportDiagnosticsReport();
    void togglePaste288Division(bool enabled);
    void changeNoteSound(const QString &soundPath);
    void changeLanguage();
    void configureShortcuts();
    void checkForUpdates();
    void showHelpPage();
    void showAboutPage();
    void showVersionPage();
    void showLogsPage();
    void moveView();
    void resetViewLocation();

private:
    void setupUi();
    void createMenus();
    void createFileMenu();
    void createEditMenu();
    void createViewMenu();
    void createSettingsMenu();
    void createPlaybackMenu();
    void createToolsAndPluginsMenus();
    void createHelpMenu();
    void registerCanvasCommands();
    void createCentralArea();
    void retranslateUi();
    void populateSkinMenu();
    void populateNoteSoundMenu();
    void populatePluginToolsMenu();
    void populatePluginPanelsMenu();
    void refreshPluginUiExtensions();
    void cycleNoteEditMode(int direction, QMenu *allowedPopup = nullptr,
                           bool fromCanvasWheel = false);
    bool runPluginActionWithMeta(const QVariantMap &meta);
    void closePluginPanels(const QString &reasonText = QString());
    bool confirmSaveIfModified(const QString &reasonText);
    using DocumentTransaction = std::function<void()>;
    using DocumentSaveCompletion = std::function<void(bool success,
                                                      const QString &workingPath,
                                                      const QString &error)>;
    void enqueueDocumentTransaction(DocumentTransaction transaction);
    void finishDocumentTransaction();
    void saveDocumentAsync(const QString &path,
                           const QString &workingPath,
                           bool syncResources,
                           bool showProgress,
                           DocumentSaveCompletion completion);
    using ChartLoadCompletion = std::function<void(bool success, const QString &error)>;
    void loadChartFile(const QString &filePath,
                       bool confirmUnsaved = true,
                       ChartLoadCompletion completion = {});
    void reloadChart();
    void persistRecoveryState();
    void scheduleRecoverySnapshot();
    void flushRecoverySnapshot();
    void tryRecoverPreviousSession();
    void clearWorkingCopySession(bool removeWorkingFile);
    void setupAutoSaveTimer();
    void performAutoSaveTick();
    QString selectChartFromList(const QList<QPair<QString, QString>> &charts, const QString &title);
    QString selectChartFromFolder(const QString &rootDir,
                                  const QList<QPair<QString, QString>> &charts,
                                  const QString &title);
    QString selectChartFromLibrary(const QString &libraryRoot, const QString &preferredSong = QString());
    void registerShortcutAction(QAction *action, const QString &actionId, const QKeySequence &defaultShortcut);
    void updatePlaybackAvailability(bool canPlay);
    QString beatmapRootPath() const; // Return beatmap root directory.
    QString chartPackName(const QString &sourceChartPath) const;
    void exportMczInternal(bool pureMode);
    void showInfoCenter(int initialTab);
    void applySidebarTheme();
    void showEditorPanel(QWidget *panel);
    void showDockPanel(ads::CDockWidget *dock);
    void setFloatingToolWindowsEnabled(bool enabled);
    void updateToolDockActionVisibility();
    void configureNotePanelScrollArea();
    void configureCompactToolDock(ads::CDockWidget *dock);
    void updateCompactToolDockHandle(ads::CDockWidget *dock);
    void ensurePlaybackSpeedDockAssigned();
    void ensureStatsDockAssigned();
    void ensureWorkspaceDockVisible();
    void saveClassicLayoutState();
    void restoreClassicLayoutState();
    void configureClassicSidebars();
    void saveDockLayout();
    bool restoreDockLayout();
    void resetDockLayout();
    void updateDockTitles();
    void refreshChartStatistics();
    void openDetailedStatsDialog();

    class Private;
    Private *d;
};
