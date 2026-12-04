#include "MainWindow.h"
#include "MainWindowPrivate.h"
#include "app/Application.h"
#include "controller/ChartController.h"
#include "controller/SelectionController.h"
#include "controller/PlaybackController.h"
#include "plugin/PluginManager.h"
#include "review/ReviewWorkspace.h"
#include "ui/dialogs/LogSettingsDialog.h"
#include "ui/dialogs/PluginManagerDialog.h"
#include "ui/dialogs/SettingsTransferDialog.h"
#include "ui/CustomWidgets/ChartCanvas/ChartCanvas.h"
#include "ui/CustomWidgets/RealtimePreviewWidget.h"
#include "ui/LeftPanel.h"
#include "ui/NoteEditPanel.h"
#include "ui/LongRangeSelector.h"
#include "ui/PluginActionPanel.h"
#include "file/ChartIO.h"
#include "utils/Settings.h"
#include "utils/Logger.h"
#include "utils/FileUtils.h"
#include "utils/DiagnosticCollector.h"
#include "utils/NativeWindowTheme.h"
#include "model/Skin.h"
#include "model/Note.h"
#include <DockManager.h>
#include <DockWidget.h>
#include <DockAreaWidget.h>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMenu>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QDesktopServices>
#include <QEventLoop>
#include <QUrl>
#include <QFileDialog>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QFile>
#include <QTextStream>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSpinBox>
#include <QColorDialog>
#include <QPainter>
#include <QTabWidget>
#include <QComboBox>
#include <QListWidget>
#include <QStackedWidget>
#include <QDoubleSpinBox>
#include <QVariant>
#include <QSlider>
#include <QCoreApplication>
#include <QMap>
#include <QStandardPaths>
#include <QAction>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QToolBar>
#include <QDialog>
#include <QGroupBox>
#include <QStandardPaths>
#include <QTimer>
#include <QTemporaryDir>
#include <algorithm>

namespace
{
    struct PreviewColors
    {
        QColor bg;
        QColor border;
        QColor lineColor;
        QColor textColor;
    };

    // Unified theme colors getter - always uses NativeWindowTheme for consistency
    PreviewColors previewColorsFor(const QColor &baseBg)
    {
        const auto theme = NativeWindowTheme::themeColorsFor(baseBg);
        PreviewColors result;
        result.bg = baseBg;
        result.border = theme.border;
        result.lineColor = theme.dark ? QColor(150, 150, 150) : QColor(100, 100, 100);
        result.textColor = theme.dark ? QColor(200, 200, 200) : QColor(40, 40, 40);
        return result;
    }

    QString themedDialogCss(const QColor &baseBg)
    {
        // Shared with all top-level dialogs (BPM measure, log settings,
        // plugin manager, inline MainWindow dialogs) via NativeWindowTheme.
        return NativeWindowTheme::dialogStyleSheet(baseBg);
    }

    struct CtbDifficulty
    {
        QString key;
        QString label;
        MetaData metadata;
    };

    QList<CtbDifficulty> ctbFileDifficulties(const QString &sourcePath, const QString &workingPath,
                                             const MetaData &current)
    {
        const QFileInfo source(sourcePath);
        const QString currentLabel = current.difficulty.isEmpty() ? source.completeBaseName() : current.difficulty;
        QList<CtbDifficulty> difficulties{{workingPath, currentLabel, current}};
        if (sourcePath.isEmpty())
            return difficulties;

        const QDir folder(source.absolutePath());
        const QString canonicalSource = source.canonicalFilePath();
        QDirIterator charts(folder.absolutePath(), {"*.mc"}, QDir::Files | QDir::NoSymLinks,
                            QDirIterator::Subdirectories);
        while (charts.hasNext())
        {
            const QString path = charts.next();
            if (path == source.absoluteFilePath() || QFileInfo(path).canonicalFilePath() == canonicalSource)
                continue;
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly))
                continue;
            const auto meta = QJsonDocument::fromJson(file.readAll()).object().value("meta").toObject();
            if (meta.value("mode").toDouble(-1) != 3)
                continue;
            const auto song = meta.value("song").toObject();
            MetaData difficulty;
            difficulty.title = song.value("title").toString();
            difficulty.artist = song.value("artist").toString();
            difficulty.chartAuthor = meta.value("creator").toString();
            difficulty.difficulty = meta.value("version").toString();
            difficulty.speed = meta.value("mode_ext").toObject().value("speed").toInt(5);
            const QString relativePath = folder.relativeFilePath(path);
            const QString label = difficulty.difficulty.isEmpty()
                                      ? relativePath
                                      : QStringLiteral("%1 (%2)").arg(difficulty.difficulty, relativePath);
            difficulties.append({path, label, difficulty});
        }
        std::sort(difficulties.begin() + 1, difficulties.end(), [](const auto &a, const auto &b) {
            return a.label < b.label;
        });
        return difficulties;
    }

    struct CtbExportForm
    {
        QMap<QString, QLineEdit *> textFields;
        QMap<QString, QDoubleSpinBox *> numberFields;
        QCheckBox *autoAr = nullptr;

        QVariantMap fields() const
        {
            QVariantMap fields;
            for (auto it = textFields.cbegin(); it != textFields.cend(); ++it)
            {
                const QString value = it.value()->text().trimmed();
                if (!value.isEmpty())
                    fields.insert(it.key(), value);
            }
            for (auto it = numberFields.cbegin(); it != numberFields.cend(); ++it)
            {
                it.value()->interpretText();
                if (it.key() != QLatin1String("ApproachRate") || !autoAr->isChecked())
                    fields.insert(it.key(), it.value()->value());
            }
            return fields;
        }
    };

    CtbExportForm createCtbExportForm(QTabWidget *tabs, const MetaData &chart)
    {
        CtbExportForm form;

        auto *metadataPage = new QWidget(tabs);
        auto *metadataForm = new QFormLayout(metadataPage);
        tabs->addTab(metadataPage, QObject::tr("Metadata"));
        auto *hint = new QLabel(QObject::tr("Leave a field blank to use its default."), metadataPage);
        hint->setWordWrap(true);
        metadataForm->addRow(hint);

        const auto addText = [&](const QString &key, const QString &label, const QString &placeholder) {
            auto *edit = new QLineEdit(metadataPage);
            edit->setPlaceholderText(placeholder);
            metadataForm->addRow(label, edit);
            form.textFields.insert(key, edit);
        };
        addText("Title", QObject::tr("Title"), chart.title);
        addText("TitleUnicode", QObject::tr("Unicode title"), QObject::tr("Same as title"));
        addText("Artist", QObject::tr("Artist"), chart.artist);
        addText("ArtistUnicode", QObject::tr("Unicode artist"), QObject::tr("Same as artist"));
        addText("Creator", QObject::tr("Creator"), chart.chartAuthor);
        addText("Version", QObject::tr("Difficulty name"), chart.difficulty);
        addText("Source", QObject::tr("Source"), QStringLiteral("Malody catch"));
        addText("Tags", QObject::tr("Tags"), QStringLiteral("malody catch"));

        auto *difficultyPage = new QWidget(tabs);
        auto *difficultyForm = new QFormLayout(difficultyPage);
        tabs->addTab(difficultyPage, QObject::tr("Difficulty"));

        auto *judge = new QComboBox(difficultyPage);
        judge->addItems({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C"),
                         QStringLiteral("D"), QStringLiteral("E"), QObject::tr("Custom CS")});
        judge->setCurrentIndex(Settings::instance().hyperfruitJudgeLevel());
        auto *pro = new QCheckBox(QObject::tr("Pro judge"), difficultyPage);
        pro->setChecked(Settings::instance().hyperfruitProJudge());
        auto *preset = new QHBoxLayout;
        preset->addWidget(judge, 1);
        preset->addWidget(pro);
        difficultyForm->addRow(QObject::tr("Malody judge"), preset);

        const auto addNumber = [&](const QString &key, const QString &label, double min, double max,
                                   double value, int decimals = 2) {
            auto *spin = new QDoubleSpinBox(difficultyPage);
            spin->setDecimals(decimals);
            spin->setRange(min, max);
            spin->setSingleStep(0.1);
            spin->setValue(value);
            difficultyForm->addRow(label, spin);
            form.numberFields.insert(key, spin);
            return spin;
        };
        auto *cs = addNumber("CircleSize", QObject::tr("Circle size (CS)"), 0, 10, 0, 4);
        const auto applyJudgePreset = [judge, pro, cs]() {
            // A–E values from the converter's catch-width equivalence table.
            constexpr double circleSizes[2][5] = {
                {2.1061, 3.3105, 4.1134, 4.7558, 5.3981},
                {2.6079, 3.7521, 4.5149, 5.1251, 5.7354},
            };
            const int index = judge->currentIndex();
            const bool isPreset = index >= 0 && index < 5;
            pro->setEnabled(isPreset);
            cs->setReadOnly(isPreset);
            if (isPreset)
                cs->setValue(circleSizes[pro->isChecked()][index]);
        };
        QObject::connect(judge, &QComboBox::currentIndexChanged, tabs, applyJudgePreset);
        QObject::connect(pro, &QCheckBox::toggled, tabs, applyJudgePreset);
        applyJudgePreset();

        addNumber("HPDrainRate", QObject::tr("HP drain rate"), 0, 10, 5);
        addNumber("OverallDifficulty", QObject::tr("Overall difficulty (OD)"), 0, 10, 5);
        auto *autoAr = form.autoAr = new QCheckBox(QObject::tr("Derive AR from chart speed"), difficultyPage);
        autoAr->setChecked(true);
        difficultyForm->addRow(autoAr);
        auto *ar = addNumber("ApproachRate", QObject::tr("Approach rate (AR)"), 0, 10, chart.speed - 0.5);
        ar->setEnabled(false);
        QObject::connect(autoAr, &QCheckBox::toggled, ar, [ar](bool automatic) { ar->setEnabled(!automatic); });
        addNumber("SliderMultiplier", QObject::tr("Slider multiplier"), 0.4, 3.6, 1.8);
        addNumber("SliderTickRate", QObject::tr("Slider tick rate"), 0.5, 8, 1);
        return form;
    }

    bool promptCtbExportSettings(QWidget *parent, const QList<CtbDifficulty> &difficulties,
                                 QVariantMap &context, bool &openOutputFolder)
    {
        QDialog dialog(parent);
        dialog.setWindowTitle(QObject::tr("osu! Catch Export Settings"));
        dialog.setStyleSheet(themedDialogCss(Settings::instance().backgroundColor()));
        auto *layout = new QVBoxLayout(&dialog);
        auto *all = new QCheckBox(QObject::tr("Export all difficulties"), &dialog);
        auto *choose = new QPushButton(&dialog);
        auto *edit = new QComboBox(&dialog);
        auto *pages = new QStackedWidget(&dialog);
        QList<CtbExportForm> forms;
        for (const auto &difficulty : difficulties)
        {
            edit->addItem(difficulty.label);
            auto *tabs = new QTabWidget(pages);
            forms.append(createCtbExportForm(tabs, difficulty.metadata));
            pages->addWidget(tabs);
        }
        if (difficulties.size() > 1)
        {
            auto *selection = new QHBoxLayout;
            selection->addWidget(all);
            selection->addWidget(choose);
            layout->addLayout(selection);
            auto *editForm = new QFormLayout;
            editForm->addRow(QObject::tr("Editing difficulty"), edit);
            layout->addLayout(editForm);
        }
        else
        {
            all->hide();
            choose->hide();
            edit->hide();
        }
        layout->addWidget(pages);
        QObject::connect(edit, &QComboBox::currentIndexChanged, pages, &QStackedWidget::setCurrentIndex);

        auto *outputForm = new QFormLayout;
        auto *directoryRow = new QHBoxLayout;
        auto *directory = new QLineEdit(&dialog);
        directory->setReadOnly(true);
        directory->setPlaceholderText(QObject::tr("Choose a folder for the .osz file"));
        directoryRow->addWidget(directory, 1);
        auto *browse = new QPushButton(QObject::tr("Browse..."), &dialog);
        directoryRow->addWidget(browse);
        outputForm->addRow(QObject::tr("Export folder"), directoryRow);
        layout->addLayout(outputForm);

        auto *openFolder = new QCheckBox(QObject::tr("Open export folder when finished"), &dialog);
        openFolder->setChecked(true);
        layout->addWidget(openFolder);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        auto *exportButton = buttons->button(QDialogButtonBox::Ok);
        exportButton->setText(QObject::tr("Export"));
        exportButton->setEnabled(false);
        layout->addWidget(buttons);

        QString outputDirectory;
        QList<bool> selected(difficulties.size(), false);
        selected[0] = true;
        const auto refreshSelection = [&] {
            choose->setEnabled(!all->isChecked());
            const auto count = all->isChecked() ? difficulties.size()
                                                : std::count(selected.cbegin(), selected.cend(), true);
            exportButton->setEnabled(count > 0 && !outputDirectory.isEmpty());
            choose->setText(QObject::tr("Select difficulties… (%1)").arg(count));
        };
        QObject::connect(all, &QCheckBox::toggled, &dialog, refreshSelection);
        QObject::connect(choose, &QPushButton::clicked, &dialog, [&] {
            QDialog picker(&dialog);
            picker.setWindowTitle(QObject::tr("Select difficulties"));
            auto *pickerLayout = new QVBoxLayout(&picker);
            auto *list = new QListWidget(&picker);
            for (qsizetype i = 0; i < difficulties.size(); ++i)
            {
                auto *item = new QListWidgetItem(difficulties[i].label, list);
                item->setCheckState(selected[i] ? Qt::Checked : Qt::Unchecked);
            }
            list->setCurrentRow(edit->currentIndex());
            pickerLayout->addWidget(list);
            auto *confirm = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &picker);
            QObject::connect(confirm, &QDialogButtonBox::accepted, &picker, &QDialog::accept);
            QObject::connect(confirm, &QDialogButtonBox::rejected, &picker, &QDialog::reject);
            pickerLayout->addWidget(confirm);
            if (picker.exec() != QDialog::Accepted)
                return;
            for (int i = 0; i < list->count(); ++i)
                selected[i] = list->item(i)->checkState() == Qt::Checked;
            edit->setCurrentIndex(list->currentRow());
            refreshSelection();
        });
        QObject::connect(browse, &QPushButton::clicked, &dialog, [&]() {
            const QString initial = outputDirectory.isEmpty()
                                        ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                        : outputDirectory;
            const QString selected = QFileDialog::getExistingDirectory(
                &dialog, QObject::tr("Choose Export Folder"), initial);
            if (selected.isEmpty())
                return;
            outputDirectory = QDir(selected).absolutePath();
            directory->setText(QDir::toNativeSeparators(outputDirectory));
            refreshSelection();
        });
        refreshSelection();
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted || outputDirectory.isEmpty())
            return false;

        QVariantList entries;
        for (qsizetype i = 0; i < difficulties.size(); ++i)
            if (all->isChecked() || selected[i])
                entries.append(QVariantMap{{"chart_path", difficulties[i].key},
                                           {"export_fields", forms[i].fields()}});
        context.insert(QStringLiteral("export_difficulties"), entries);
        context.insert(QStringLiteral("output_directory"), outputDirectory);
        openOutputFolder = openFolder->isChecked();
        return true;
    }

    QString humanizeActionId(const QString &actionId)
    {
        QStringList parts = actionId.split('_', Qt::SkipEmptyParts);
        for (QString &p : parts)
        {
            if (p.isEmpty())
                continue;
            p[0] = p[0].toUpper();
        }
        return parts.join(' ');
    }

    bool hasReadableGlyph(const QString &text)
    {
        for (const QChar ch : text)
        {
            if (ch.isLetterOrNumber())
                return true;
        }
        return false;
    }

    QString safeActionTitle(const PluginInterface::ToolAction &action)
    {
        const QString raw = action.title.trimmed();
        if (!raw.isEmpty() && raw != "?" && hasReadableGlyph(raw))
            return raw;

        const QString fallback = humanizeActionId(action.actionId.trimmed());
        if (!fallback.isEmpty())
            return fallback;
        return QObject::tr("Plugin Action");
    }

    QString firstCanvasInteractionPluginId(PluginManager *pm)
    {
        if (!pm)
            return QString();
        const QVector<PluginInterface *> plugins = pm->plugins();
        for (PluginInterface *p : plugins)
        {
            if (!p)
                continue;
            if (p->pluginId().trimmed() == "builtin.note_chain_assist" &&
                p->hasCapability(PluginInterface::kCapabilityCanvasInteraction))
            {
                return p->pluginId();
            }
        }
        for (PluginInterface *p : plugins)
        {
            if (!p)
                continue;
            if (!p->hasCapability(PluginInterface::kCapabilityCanvasInteraction))
                continue;
            return p->pluginId();
        }
        return QString();
    }

    void seedCurveSidecarFromSourceIfMissing(const QString &workingChartPath, const QString &sourceChartPath)
    {
        if (workingChartPath.trimmed().isEmpty() || sourceChartPath.trimmed().isEmpty())
            return;

        const QFileInfo workingInfo(workingChartPath);
        const QFileInfo sourceInfo(sourceChartPath);
        if (!workingInfo.exists() || !sourceInfo.exists())
            return;

        const QString workingCurve = QDir(workingInfo.absoluteDir().filePath(".mcce-plugin"))
                                         .filePath(workingInfo.completeBaseName() + ".curve_tbd.json");
        if (QFileInfo::exists(workingCurve))
            return;

        const QString sourceCurve = QDir(sourceInfo.absoluteDir().filePath(".mcce-plugin"))
                                        .filePath(sourceInfo.completeBaseName() + ".curve_tbd.json");
        if (!QFileInfo::exists(sourceCurve))
            return;

        QDir().mkpath(QFileInfo(workingCurve).absolutePath());
        QString copyError;
        if (!FileUtils::copyFileSafely(sourceCurve, workingCurve, &copyError))
            Logger::warn(QString("Failed to seed curve sidecar: %1").arg(copyError));
    }

    void enrichContextWithSidecarPaths(QVariantMap *context, const QString &chartPath, const QString &sourceChartPath = QString())
    {
        if (!context)
            return;
        if (chartPath.trimmed().isEmpty())
            return;

        const QFileInfo fi(chartPath);
        if (!fi.exists())
            return;

        seedCurveSidecarFromSourceIfMissing(chartPath, sourceChartPath);

        const QString sidecarDir = fi.absoluteDir().filePath(".mcce-plugin");
        const QString chartStem = fi.completeBaseName();
        context->insert("sidecar_dir", sidecarDir);
        context->insert("curve_project_path", QDir(sidecarDir).filePath(chartStem + ".curve_tbd.json"));

        QVariantList styleLibraryPaths;
        styleLibraryPaths.append(QDir(sidecarDir).filePath("styles"));
        const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (!appData.isEmpty())
            styleLibraryPaths.append(QDir(appData).filePath("plugin_styles"));
        context->insert("style_library_paths", styleLibraryPaths);
    }
}

void MainWindow::populatePluginToolsMenu()
{
    if (!d->pluginToolsMenu)
        return;

    d->pluginToolsMenu->clear();
    auto *app = qobject_cast<Application *>(QCoreApplication::instance());
    if (!app || !app->pluginManager())
    {
        QAction *none = d->pluginToolsMenu->addAction(tr("(Plugin manager unavailable)"));
        none->setEnabled(false);
        return;
    }

    const QList<PluginManager::ToolActionEntry> entries = app->pluginManager()->toolActions();
    if (entries.isEmpty())
    {
        QAction *none = d->pluginToolsMenu->addAction(tr("(No plugin actions)"));
        none->setEnabled(false);
        return;
    }

    bool added = false;
    for (const PluginManager::ToolActionEntry &entry : entries)
    {
        if (entry.pluginId.trimmed() == "tool.note_chain_assist.cpp" &&
            entry.action.actionId.trimmed() == "open_note_chain_assist")
        {
            continue;
        }

        const QString title = safeActionTitle(entry.action);
        const QString text = QString("%1  [%2]").arg(title, entry.pluginDisplayName);
        QAction *act = d->pluginToolsMenu->addAction(text);
        if (!entry.action.description.isEmpty())
            act->setToolTip(entry.action.description);

        QVariantMap payload;
        payload.insert("plugin_id", entry.pluginId);
        payload.insert("action_id", entry.action.actionId);
        payload.insert("title", title);
        payload.insert("confirm_message", entry.action.confirmMessage);
        payload.insert("host_action", entry.action.hostAction);
        payload.insert("scope_selector", entry.action.scopeSelector);
        payload.insert("requires_undo_snapshot", entry.action.requiresUndoSnapshot);
        payload.insert("placement", entry.action.placement);
        payload.insert("checkable", entry.action.checkable);
        payload.insert("checked", entry.action.checked);
        payload.insert("sync_plugin_tool_mode_with_checked", entry.action.syncPluginToolModeWithChecked);
        act->setData(payload);
        connect(act, &QAction::triggered, this, &MainWindow::triggerPluginToolAction);
        added = true;
    }

    if (!added)
    {
        QAction *none = d->pluginToolsMenu->addAction(tr("(No menu actions)"));
        none->setEnabled(false);
    }
}

void MainWindow::populatePluginPanelsMenu()
{
    if (!d->pluginPanelsMenu)
        return;

    d->pluginPanelsMenu->clear();
    auto *app = qobject_cast<Application *>(QCoreApplication::instance());
    if (!app || !app->pluginManager())
    {
        QAction *none = d->pluginPanelsMenu->addAction(tr("(Plugin manager unavailable)"));
        none->setEnabled(false);
        return;
    }

    const QList<PluginManager::FloatingPanelEntry> entries = app->pluginManager()->floatingPanels();
    QAction *toolPanelAction = d->pluginPanelsMenu->addAction(tr("Plugin Tools"));
    connect(toolPanelAction, &QAction::triggered, this, [this]()
            { showDockPanel(d->pluginToolsDock); });
    if (!entries.isEmpty())
        d->pluginPanelsMenu->addSeparator();

    for (const PluginManager::FloatingPanelEntry &entry : entries)
    {
        const QString text = QString("%1  [%2]").arg(entry.panel.title, entry.pluginDisplayName);
        QAction *act = d->pluginPanelsMenu->addAction(text);
        if (!entry.panel.description.isEmpty())
            act->setToolTip(entry.panel.description);

        QVariantMap payload;
        payload.insert("plugin_id", entry.pluginId);
        payload.insert("panel_id", entry.panel.panelId);
        payload.insert("title", entry.panel.title);
        act->setData(payload);
        connect(act, &QAction::triggered, this, &MainWindow::triggerPluginPanelAction);
    }
}

void MainWindow::refreshPluginUiExtensions()
{
    auto *app = qobject_cast<Application *>(QCoreApplication::instance());
    if (!app || !app->pluginManager())
    {
        Logger::warn("refreshPluginUiExtensions skipped: plugin manager unavailable.");
        return;
    }

    d->pluginActionMeta.clear();
    d->batchEditDisabledActions.clear();
    for (QAction *a : d->pluginToolbarActions)
    {
        if (d->pluginToolBar && a)
            d->pluginToolBar->removeAction(a);
        delete a;
    }
    d->pluginToolbarActions.clear();

    QList<LeftPanel::PluginQuickAction> sidebarActions;
    QList<NoteEditPanel::PluginPlacementAction> notePanelActions;
    QList<PluginActionPanel::Action> panelActions;
    const QList<PluginManager::ToolActionEntry> entries = app->pluginManager()->toolActions();
    Logger::info(QString("refreshPluginUiExtensions: discovered %1 plugin tool actions.").arg(entries.size()));
    for (const PluginManager::ToolActionEntry &entry : entries)
    {
        // Hide legacy note-chain bootstrap action when old plugin variants coexist.
        if (entry.pluginId.trimmed() == "tool.note_chain_assist.cpp" &&
            entry.action.actionId.trimmed() == "open_note_chain_assist")
        {
            Logger::info("Skipping legacy action tool.note_chain_assist.cpp::open_note_chain_assist");
            continue;
        }

        QVariantMap meta;
        meta.insert("plugin_id", entry.pluginId);
        meta.insert("action_id", entry.action.actionId);
        const QString title = safeActionTitle(entry.action);
        meta.insert("title", title);
        meta.insert("confirm_message", entry.action.confirmMessage);
        meta.insert("host_action", entry.action.hostAction);
        meta.insert("scope_selector", entry.action.scopeSelector);
        meta.insert("requires_undo_snapshot", entry.action.requiresUndoSnapshot);
        meta.insert("placement", entry.action.placement);
        meta.insert("checkable", entry.action.checkable);
        meta.insert("checked", entry.action.checked);
        meta.insert("sync_plugin_tool_mode_with_checked", entry.action.syncPluginToolModeWithChecked);

        const QString key = entry.pluginId + "::" + entry.action.actionId;
        d->pluginActionMeta.insert(key, meta);

        PluginActionPanel::Action panelAction;
        panelAction.pluginDisplayName = entry.pluginDisplayName;
        panelAction.description = entry.action.description;
        panelAction.meta = meta;
        panelActions.append(panelAction);

        const QString placement = entry.action.placement.trimmed().toLower();
        if (placement == QString(PluginInterface::kPlacementTopToolbar) && d->pluginToolBar)
        {
            QAction *act = d->pluginToolBar->addAction(title);
            if (entry.action.scopeSelector.trimmed().compare(QStringLiteral("note_range"), Qt::CaseInsensitive) == 0)
                act->setToolTip(tr("Open dockable controls for %1").arg(title));
            else if (!entry.action.description.isEmpty())
                act->setToolTip(entry.action.description);
            act->setCheckable(entry.action.checkable);
            if (entry.action.checkable)
                act->setChecked(entry.action.checked);
            act->setData(meta);
            if (entry.action.scopeSelector.trimmed().compare(QStringLiteral("note_range"), Qt::CaseInsensitive) == 0)
            {
                connect(act, &QAction::triggered, this,
                        [this, pluginId = entry.pluginId, actionId = entry.action.actionId]()
                        {
                            showDockPanel(d->pluginToolsDock);
                            if (d->pluginActionPanel)
                                d->pluginActionPanel->focusAction(pluginId, actionId);
                        });
            }
            else
            {
                connect(act, &QAction::triggered, this, &MainWindow::triggerPluginToolAction);
            }
            d->pluginToolbarActions.append(act);
        }
        else if (placement == QString(PluginInterface::kPlacementLeftSidebar))
        {
            LeftPanel::PluginQuickAction qa;
            qa.pluginId = entry.pluginId;
            qa.pluginDisplayName = entry.pluginDisplayName;
            qa.actionId = entry.action.actionId;
            qa.title = title;
            qa.tooltip = entry.action.description;
            qa.checkable = entry.action.checkable;
            qa.checked = entry.action.checked;
            sidebarActions.append(qa);
        }
        else if (placement == QString(PluginInterface::kPlacementRightNotePanel))
        {
            if (entry.action.actionId.trimmed() == "toggle_anchor_placement")
                continue;
            NoteEditPanel::PluginPlacementAction qa;
            qa.pluginId = entry.pluginId;
            qa.actionId = entry.action.actionId;
            qa.title = title;
            qa.tooltip = entry.action.description;
            qa.checkable = entry.action.checkable;
            qa.checked = entry.action.checked;
            notePanelActions.append(qa);
        }
    }

    if (d->leftPanel)
        d->leftPanel->setPluginQuickActions(sidebarActions);
    if (d->notePanel)
        d->notePanel->setPluginPlacementActions(notePanelActions);
    if (d->pluginActionPanel)
    {
        d->pluginActionPanel->setActions(panelActions);
        if (d->floatingToolWindowsEnabled)
            configureCompactToolDock(d->pluginToolsDock);
    }

    const QString interactionPluginId = firstCanvasInteractionPluginId(app->pluginManager());
    const bool hasInteractionPlugin = !interactionPluginId.isEmpty();
    if (d->pluginToolModeAction)
    {
        d->pluginToolModeAction->setEnabled(hasInteractionPlugin);
        if (!hasInteractionPlugin && d->pluginToolModeAction->isChecked())
            d->pluginToolModeAction->setChecked(false);
        else if (hasInteractionPlugin && d->canvas)
        {
            const bool checked = d->canvas->isPluginToolModeActive();
            if (d->pluginToolModeAction->isChecked() != checked)
            {
                const QSignalBlocker blocker(d->pluginToolModeAction);
                d->pluginToolModeAction->setChecked(checked);
            }
        }
    }
    if (d->pluginToolModeToolbarAction)
    {
        d->pluginToolModeToolbarAction->setEnabled(hasInteractionPlugin);
        if (!hasInteractionPlugin && d->pluginToolModeToolbarAction->isChecked())
            d->pluginToolModeToolbarAction->setChecked(false);
        else if (hasInteractionPlugin && d->canvas)
        {
            const bool checked = d->canvas->isPluginToolModeActive();
            if (d->pluginToolModeToolbarAction->isChecked() != checked)
            {
                const QSignalBlocker blocker(d->pluginToolModeToolbarAction);
                d->pluginToolModeToolbarAction->setChecked(checked);
            }
        }
    }
    if (!interactionPluginId.isEmpty())
        d->pluginToolModePluginId = interactionPluginId;
    else
        d->pluginToolModePluginId.clear();
}

void MainWindow::triggerPluginToolAction()
{
    QAction *action = qobject_cast<QAction *>(sender());
    if (!action)
        return;
    runPluginActionWithMeta(action->data().toMap());
}

void MainWindow::triggerPluginQuickAction(const QString &pluginId, const QString &actionId)
{
    const QString key = pluginId + "::" + actionId;
    if (!d->pluginActionMeta.contains(key))
        return;
    runPluginActionWithMeta(d->pluginActionMeta.value(key));
}

void MainWindow::togglePluginEnhancedToolMode(bool enabled)
{
    if (!d->canvas)
        return;

    // Keep menu toggle and toolbar toggle in sync without recursion.
    if (auto *act = d->pluginToolModeAction)
    {
        if (act->isChecked() != enabled)
        {
            const QSignalBlocker blocker(act);
            act->setChecked(enabled);
        }
    }
    if (auto *act = d->pluginToolModeToolbarAction)
    {
        if (act->isChecked() != enabled)
        {
            const QSignalBlocker blocker(act);
            act->setChecked(enabled);
        }
    }

    auto *app = qobject_cast<Application *>(QCoreApplication::instance());
    if (!app || !app->pluginManager())
    {
        if (d->pluginToolModeAction)
            d->pluginToolModeAction->setChecked(false);
        if (d->pluginToolModeToolbarAction)
            d->pluginToolModeToolbarAction->setChecked(false);
        return;
    }

    QString pluginId = d->pluginToolModePluginId.trimmed();
    if (pluginId.isEmpty())
        pluginId = firstCanvasInteractionPluginId(app->pluginManager());
    if (enabled && pluginId.isEmpty())
    {
        statusBar()->showMessage(tr("No plugin supports canvas interaction."), 2500);
        if (d->pluginToolModeAction)
            d->pluginToolModeAction->setChecked(false);
        if (d->pluginToolModeToolbarAction)
            d->pluginToolModeToolbarAction->setChecked(false);
        return;
    }

    d->pluginToolModePluginId = pluginId;
    d->canvas->setPluginToolMode(enabled, pluginId);
    if (d->notePanel)
    {
        if (enabled)
        {
            d->notePanel->setModeFromHost(NoteEditPanel::PlaceAnchorMode);
            d->canvas->setMode(ChartCanvas::AnchorPlace);
        }
        else if (d->notePanel->currentMode() == NoteEditPanel::PlaceAnchorMode)
        {
            d->notePanel->setModeFromHost(NoteEditPanel::PlaceNoteMode);
            d->canvas->setMode(ChartCanvas::PlaceNote);
        }
    }
    statusBar()->showMessage(
        enabled ? tr("Plugin enhanced tool mode ON")
                : tr("Plugin enhanced tool mode OFF"),
        2500);
}

bool MainWindow::runPluginActionWithMeta(const QVariantMap &meta)
{
    const QString pluginId = meta.value("plugin_id").toString();
    const QString actionId = meta.value("action_id").toString();
    const QString actionTitle = meta.value("title").toString();
    const QString confirmMessage = meta.value("confirm_message").toString();
    const QString hostAction = meta.value("host_action").toString().trimmed().toLower();
    const QString scopeSelector = meta.value("scope_selector").toString().trimmed().toLower();
    const bool requiresUndo = meta.value("requires_undo_snapshot", true).toBool();
    const bool syncToolModeWithChecked = meta.value("sync_plugin_tool_mode_with_checked", false).toBool();
    if (pluginId.isEmpty() || actionId.isEmpty())
        return false;

    const auto applyPostActionPluginModeSync = [this, pluginId, actionId, syncToolModeWithChecked, meta]()
    {
        if (!syncToolModeWithChecked)
            return;
        if (!d->canvas)
            return;
        const QString key = pluginId + "::" + actionId;
        const QVariantMap refreshedMeta = d->pluginActionMeta.value(key, meta);
        if (!refreshedMeta.value("checkable", false).toBool())
            return;
        const bool checked = refreshedMeta.value("checked", false).toBool();
        d->pluginToolModePluginId = pluginId;
        togglePluginEnhancedToolMode(checked);
    };

    if (!confirmMessage.isEmpty())
    {
        QMessageBox::StandardButton confirm = QMessageBox::warning(
            this,
            tr("Confirm Plugin Action"),
            confirmMessage,
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);
        if (confirm != QMessageBox::Yes)
            return false;
    }

    auto *app = qobject_cast<Application *>(QCoreApplication::instance());
    if (!app || !app->pluginManager() || !d->chartController)
        return false;

    if (hostAction == "undo")
    {
        undo();
        statusBar()->showMessage(tr("Plugin action completed: %1").arg(actionTitle), 2500);
        refreshPluginUiExtensions();
        applyPostActionPluginModeSync();
        return true;
    }
    if (hostAction == "redo")
    {
        redo();
        statusBar()->showMessage(tr("Plugin action completed: %1").arg(actionTitle), 2500);
        refreshPluginUiExtensions();
        applyPostActionPluginModeSync();
        return true;
    }

    const bool isCtbExport = scopeSelector == QLatin1String("ctb_export");
    const bool exportProject = isCtbExport && d->reviewWorkspace && d->reviewWorkspace->projectMode();
    const QString chartPath = d->workingChartPath.isEmpty() ? d->chartController->chartFilePath() : d->workingChartPath;
    const QString sourceChartPath = d->sourceChartPath.isEmpty() ? d->currentChartPath : d->sourceChartPath;
    if (chartPath.isEmpty() && !exportProject)
    {
        QMessageBox::information(this, tr("No Chart"), tr("Please open a chart first."));
        return false;
    }

    const bool hasProvidedActionContext = meta.contains(QStringLiteral("action_context"));
    QVariantMap actionContext = meta.value(QStringLiteral("action_context")).toMap();
    bool openOutputFolder = false;
    bool syncCurrentChart = !d->workingChartPath.isEmpty();
    std::shared_ptr<QTemporaryDir> stagedCharts;
    const auto documentGeneration = d->documentGeneration;
    if (isCtbExport)
    {
        QList<CtbDifficulty> difficulties;
        if (exportProject)
        {
            const auto &project = d->reviewWorkspace->project();
            for (const auto &difficulty : project.difficulties)
            {
                const CtbDifficulty entry{difficulty.difficultyId, difficulty.name, difficulty.metadata};
                if (difficulty.difficultyId == project.activeDifficultyId)
                    difficulties.prepend(entry);
                else
                    difficulties.append(entry);
            }
        }
        else
        {
            const QString source = sourceChartPath.isEmpty() ? chartPath : sourceChartPath;
            difficulties = ctbFileDifficulties(source, chartPath, d->chartController->chart()->meta());
        }
        if (difficulties.isEmpty()
            || !promptCtbExportSettings(this, difficulties, actionContext, openOutputFolder)
            || d->documentGeneration != documentGeneration)
            return false;

        auto entries = actionContext.value("export_difficulties").toList();
        if (entries.size() > 1)
        {
            QString packName;
            if (exportProject)
                packName = QFileInfo(d->reviewWorkspace->projectPath()).completeBaseName();
            if (packName.isEmpty())
                packName = chartPackName(sourceChartPath);
            if (packName.isEmpty() && exportProject)
                packName = QStringLiteral("project");
            actionContext.insert(QStringLiteral("pack_name"), packName);
        }
        if (exportProject)
        {
            stagedCharts = std::make_shared<QTemporaryDir>();
            if (!stagedCharts->isValid())
            {
                QMessageBox::warning(this, tr("Plugin Action"), tr("Could not prepare temporary charts for export."));
                return false;
            }
            for (qsizetype i = 0; i < entries.size(); ++i)
            {
                auto entry = entries[i].toMap();
                const auto difficultyId = entry.value("chart_path").toString();
                const auto path = stagedCharts->filePath(QStringLiteral("%1.mc").arg(i));
                QString error;
                if (!d->reviewWorkspace->exportChart(path, {}, &error, difficultyId))
                {
                    QMessageBox::warning(this, tr("Plugin Action"), error);
                    return false;
                }
                entry.insert("chart_path", path);
                entries[i] = entry;
            }
            actionContext.insert("export_difficulties", entries);
            syncCurrentChart = false;
        }
        else
        {
            const auto includesCurrent = [chartPath](const QVariant &entry) {
                return entry.toMap().value("chart_path").toString() == chartPath;
            };
            syncCurrentChart = syncCurrentChart && std::any_of(entries.cbegin(), entries.cend(), includesCurrent);
            if (entries.size() == 1 && includesCurrent(entries.first()))
            {
                actionContext.insert("export_fields", entries.first().toMap().value("export_fields"));
                actionContext.remove("export_difficulties");
            }
        }
    }
    else if (scopeSelector == QLatin1String("note_range") && !hasProvidedActionContext)
    {
        QDialog scopeDialog(this);
        scopeDialog.setWindowTitle(tr("Format Note Colors"));
        scopeDialog.setStyleSheet(themedDialogCss(Settings::instance().backgroundColor()));

        QVBoxLayout *scopeLayout = new QVBoxLayout(&scopeDialog);
        QFormLayout *scopeForm = new QFormLayout;
        QComboBox *scopeCombo = new QComboBox(&scopeDialog);
        const int selectedCount = d->selectionController
                                      ? d->selectionController->selectedIndices().size()
                                      : 0;
        if (selectedCount > 0)
            scopeCombo->addItem(tr("Selected Notes (%1)").arg(selectedCount), QStringLiteral("selected"));
        scopeCombo->addItem(tr("Beat Range"), QStringLiteral("range"));
        scopeCombo->addItem(tr("Entire Chart"), QStringLiteral("all"));
        scopeForm->addRow(tr("Format Scope:"), scopeCombo);
        scopeLayout->addLayout(scopeForm);

        LongRangeSelector *rangeEditor = new LongRangeSelector(&scopeDialog);
        rangeEditor->setInputOnlyMode(tr("Beat Range"));
        rangeEditor->setChartController(d->chartController);
        rangeEditor->setPlaybackController(d->playbackController);
        if (d->canvas)
        {
            rangeEditor->setTimeDivision(d->canvas->timeDivision());
            rangeEditor->setStartBeat(d->canvas->scrollBeat());
            rangeEditor->setEndBeat(d->canvas->scrollBeat() + d->canvas->visibleBeatRange());
        }
        scopeLayout->addWidget(rangeEditor);

        QLabel *scopeHint = new QLabel(
            tr("Only Normal and Rain note start colors are formatted. Sound notes are not changed."),
            &scopeDialog);
        scopeHint->setWordWrap(true);
        scopeLayout->addWidget(scopeHint);

        QDialogButtonBox *scopeButtons = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &scopeDialog);
        if (QPushButton *okButton = scopeButtons->button(QDialogButtonBox::Ok))
            okButton->setText(tr("Format"));
        connect(scopeButtons, &QDialogButtonBox::accepted, &scopeDialog, &QDialog::accept);
        connect(scopeButtons, &QDialogButtonBox::rejected, &scopeDialog, &QDialog::reject);
        scopeLayout->addWidget(scopeButtons);

        const auto updateRangeVisibility = [scopeCombo, rangeEditor]() {
            rangeEditor->setVisible(scopeCombo->currentData().toString() == QLatin1String("range"));
        };
        connect(scopeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                &scopeDialog, [updateRangeVisibility](int) { updateRangeVisibility(); });
        updateRangeVisibility();

        if (scopeDialog.exec() != QDialog::Accepted)
            return false;

        const QString selectedScope = scopeCombo->currentData().toString();
        actionContext.insert(QStringLiteral("format_scope"), selectedScope);
        if (selectedScope == QLatin1String("range"))
        {
            if (!rangeEditor->hasValidRange())
            {
                QMessageBox::warning(this, tr("Format Note Colors"), tr("Enter a valid beat range."));
                return false;
            }
            double startBeat = rangeEditor->currentStartBeat();
            double endBeat = rangeEditor->currentEndBeat();
            if (startBeat > endBeat)
                std::swap(startBeat, endBeat);
            actionContext.insert(QStringLiteral("range_start_beat"), startBeat);
            actionContext.insert(QStringLiteral("range_end_beat"), endBeat);
        }
    }

    QVariantMap context;
    if (syncCurrentChart)
    {
        bool completed = false;
        bool synced = false;
        QString syncError;
        QEventLoop syncLoop;
        saveDocumentAsync(
            d->workingChartPath,
            d->workingChartPath,
            false,
            true,
            [&completed, &synced, &syncError, &syncLoop](bool success,
                                                         const QString &,
                                                         const QString &error)
            {
                completed = true;
                synced = success;
                syncError = error;
                syncLoop.quit();
            });
        if (!completed)
            syncLoop.exec();
        if (!synced)
        {
            QMessageBox::warning(
                this,
                tr("Plugin Action"),
                syncError.isEmpty() ? tr("Failed to sync working copy before plugin action.")
                                    : syncError);
            return false;
        }
    }
    if (isCtbExport && d->documentGeneration != documentGeneration)
        return false;
    if (!actionContext.contains("export_difficulties") || !isCtbExport)
    {
        context.insert("chart_path", chartPath);
        context.insert("chart_path_native", QDir::toNativeSeparators(chartPath));
        context.insert("chart_path_canonical", QFileInfo(chartPath).canonicalFilePath());
    }
    if (!sourceChartPath.isEmpty())
        context.insert("chart_path_source", sourceChartPath);
    enrichContextWithSidecarPaths(&context, chartPath, sourceChartPath);
    if (d->canvas)
    {
        const QVariantMap canvasContext = d->canvas->pluginCanvasActionContext();
        for (auto it = canvasContext.constBegin(); it != canvasContext.constEnd(); ++it)
            context.insert(it.key(), it.value());
    }
    for (auto it = actionContext.constBegin(); it != actionContext.constEnd(); ++it)
        context.insert(it.key(), it.value());
    context.insert("action_title", actionTitle);
    Logger::info(QString("Running plugin action: plugin=%1 action=%2 path=%3")
                     .arg(pluginId)
                     .arg(actionId)
                     .arg(chartPath));

    if (d->pendingPluginRequestId != 0)
    {
        app->pluginManager()->cancelAsyncRequest(d->pendingPluginRequestId);
        d->pendingPluginRequestId = 0;
    }
    const quint64 actionGeneration = ++d->pluginActionGeneration;

    const QString outputDirectory = actionContext.value(QStringLiteral("output_directory")).toString();
    const auto finishToolAction = [this,
                                   pluginId,
                                   actionId,
                                   actionTitle,
                                   chartPath,
                                   requiresUndo,
                                   actionGeneration,
                                   applyPostActionPluginModeSync,
                                   isCtbExport,
                                   outputDirectory,
                                   openOutputFolder,
                                   stagedCharts](bool ok) { // Keep staged project charts alive until conversion finishes.
        if (d->pluginActionGeneration != actionGeneration)
            return;
        d->pendingPluginRequestId = 0;
        if (!ok)
        {
            Logger::warn(QString("Plugin action returned false: plugin=%1 action=%2 path=%3")
                             .arg(pluginId)
                             .arg(actionId)
                             .arg(chartPath));
            QMessageBox::warning(this, tr("Plugin Action"), tr("Plugin action failed: %1").arg(actionTitle));
            return;
        }

        if (isCtbExport)
        {
            statusBar()->showMessage(tr("Exported to %1").arg(QDir::toNativeSeparators(outputDirectory)), 5000);
            if (openOutputFolder && !QDesktopServices::openUrl(QUrl::fromLocalFile(outputDirectory)))
            {
                QMessageBox::warning(this, tr("Plugin Action"),
                                     tr("Could not open the export folder.\n%1")
                                         .arg(QDir::toNativeSeparators(outputDirectory)));
            }
            return;
        }

        Chart mutated;
        if (!ChartIO::load(chartPath, mutated, false))
        {
            QMessageBox::warning(this,
                                 tr("Plugin Action"),
                                 tr("Plugin action finished, but failed to reload chart."));
            return;
        }

        if (requiresUndo)
        {
            if (!d->chartController->applyExternalChartMutation(
                    tr("Plugin Action: %1").arg(actionTitle), mutated))
            {
                QMessageBox::warning(
                    this,
                    tr("Plugin Action"),
                    tr("Plugin action result is too large to keep as an undo snapshot: %1")
                        .arg(actionTitle));
                return;
            }
        }
        else
        {
            d->chartController->loadChart(chartPath);
        }

        statusBar()->showMessage(tr("Plugin action completed: %1").arg(actionTitle), 2500);

        refreshPluginUiExtensions();
        applyPostActionPluginModeSync();
    };

    const QString actionKey = pluginId + "::" + actionId;
    const bool batchEditAvailable =
        app->pluginManager()->supportsHostBatchEdit(pluginId)
        && !d->batchEditDisabledActions.contains(actionKey);

    const auto startRunToolAction = [this,
                                     app,
                                     pluginId,
                                     actionId,
                                     context,
                                     actionGeneration,
                                     finishToolAction]() {
        if (d->pluginActionGeneration != actionGeneration)
            return;
        d->pendingPluginRequestId = app->pluginManager()->runToolActionAsync(
            pluginId,
            actionId,
            context,
            this,
            finishToolAction);
    };

    if (batchEditAvailable)
    {
        d->pendingPluginRequestId = app->pluginManager()->buildToolActionBatchEditAsync(
            pluginId,
            actionId,
            context,
            this,
            [this,
             actionKey,
             actionTitle,
             actionGeneration,
             startRunToolAction,
             applyPostActionPluginModeSync](bool ok, PluginInterface::BatchEdit batchEdit) {
                if (d->pluginActionGeneration != actionGeneration)
                    return;
                d->pendingPluginRequestId = 0;
                if (ok)
                {
                    const bool applied = d->chartController->applyBatchEdit(
                        tr("Plugin Action: %1").arg(actionTitle),
                        batchEdit.notesToAdd,
                        batchEdit.notesToRemove,
                        batchEdit.notesToMove);
                    if (!applied)
                    {
                        QMessageBox::warning(
                            this,
                            tr("Plugin Action"),
                            tr("Plugin batch edit is empty or invalid: %1").arg(actionTitle));
                        return;
                    }
                    statusBar()->showMessage(tr("Plugin action completed: %1").arg(actionTitle), 2500);
                    refreshPluginUiExtensions();
                    applyPostActionPluginModeSync();
                    return;
                }

                d->batchEditDisabledActions.insert(actionKey);
                Logger::warn(QString("Plugin action batch-edit disabled for this session after failure: %1")
                                 .arg(actionKey));
                startRunToolAction();
            });
        statusBar()->showMessage(tr("Plugin action running: %1").arg(actionTitle), 1500);
        return true;
    }

    startRunToolAction();
    statusBar()->showMessage(tr("Plugin action running: %1").arg(actionTitle), 1500);
    return true;
}

void MainWindow::closePluginPanels(const QString &reasonText)
{
    if (d->pluginPanelDocks.isEmpty() && d->pluginPanelDialogs.isEmpty())
        return;

    const auto docks = d->pluginPanelDocks;
    for (auto it = docks.constBegin(); it != docks.constEnd(); ++it)
    {
        if (it.value())
            it.value()->closeDockWidget();
    }
    d->pluginPanelDocks.clear();

    const auto dialogs = d->pluginPanelDialogs;
    for (auto it = dialogs.constBegin(); it != dialogs.constEnd(); ++it)
    {
        if (it.value())
        {
            QObject::disconnect(it.value(), nullptr, this, nullptr);
            it.value()->close();
        }
    }
    d->pluginPanelDialogs.clear();

    if (!reasonText.isEmpty())
        statusBar()->showMessage(reasonText, 2000);
}

void MainWindow::triggerPluginPanelAction()
{
    QAction *action = qobject_cast<QAction *>(sender());
    if (!action)
        return;

    const QVariantMap meta = action->data().toMap();
    const QString pluginId = meta.value("plugin_id").toString();
    const QString panelId = meta.value("panel_id").toString();
    const QString title = meta.value("title").toString();
    if (pluginId.isEmpty() || panelId.isEmpty())
        return;

    const QString key = pluginId + "::" + panelId;
    if (d->pluginPanelDialogs.contains(key) && d->pluginPanelDialogs[key])
    {
        QDialog *existing = d->pluginPanelDialogs[key];
        existing->show();
        existing->raise();
        existing->activateWindow();
        return;
    }
    if (d->pluginPanelDocks.contains(key) && d->pluginPanelDocks[key])
    {
        ads::CDockWidget *existing = d->pluginPanelDocks[key];
        existing->toggleView(true);
        existing->setAsCurrentTab();
        existing->raise();
        existing->activateWindow();
        return;
    }

    auto *app = qobject_cast<Application *>(QCoreApplication::instance());
    if (!app || !app->pluginManager())
        return;

    QVariantMap context;
    const QString chartPath = d->workingChartPath.isEmpty() ? (d->chartController ? d->chartController->chartFilePath() : QString())
                                                            : d->workingChartPath;
    if (!chartPath.isEmpty())
    {
        context.insert("chart_path", chartPath);
        context.insert("chart_path_native", QDir::toNativeSeparators(chartPath));
        context.insert("chart_path_canonical", QFileInfo(chartPath).canonicalFilePath());
    }
    if (!d->sourceChartPath.isEmpty())
        context.insert("chart_path_source", d->sourceChartPath);
    enrichContextWithSidecarPaths(&context, chartPath, d->sourceChartPath);
    const QVariantMap workspaceConfig = app->pluginManager()->panelWorkspaceConfig(pluginId, context);
    if (!workspaceConfig.isEmpty())
        context.insert("workspace", workspaceConfig);

    if (!d->floatingToolWindowsEnabled)
    {
        // Preserve the pre-ADS plugin contract in legacy layout mode: native
        // plugin panels are ordinary tool dialogs and never enter a hidden
        // docking container.
        QDialog *dialog = new QDialog(this, Qt::Tool);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(title.isEmpty() ? tr("Plugin Panel") : title);
        dialog->setStyleSheet(themedDialogCss(Settings::instance().backgroundColor()));
        if (workspaceConfig.value("default_layout").toString().toLower() == "advanced")
            dialog->resize(680, 520);
        else if (workspaceConfig.value("default_layout").toString().toLower() == "dual")
            dialog->resize(580, 460);
        QVBoxLayout *layout = new QVBoxLayout(dialog);
        layout->setContentsMargins(0, 0, 0, 0);

        QWidget *panel = app->pluginManager()->createFloatingPanel(
            pluginId, panelId, dialog, context);
        if (!panel)
        {
            delete dialog;
            QMessageBox::warning(this, tr("Plugin Panel"), tr("Failed to create plugin panel."));
            return;
        }

        layout->addWidget(panel);
        if (dialog->size().isEmpty())
            dialog->resize(520, 420);
        d->pluginPanelDialogs.insert(key, dialog);
        connect(dialog, &QDialog::destroyed, this, [this, key]()
                { d->pluginPanelDialogs.remove(key); });
        dialog->show();
        return;
    }

    if (!d->dockManager)
        return;

    const QString panelTitle = title.isEmpty() ? tr("Plugin Panel") : title;
    ads::CDockWidget *dock = new ads::CDockWidget(d->dockManager, panelTitle);
    dock->setObjectName(QStringLiteral("dock.plugin.%1.%2").arg(pluginId, panelId));
    dock->setFeature(ads::CDockWidget::DockWidgetDeleteOnClose, true);
    dock->setFeature(ads::CDockWidget::DockWidgetForceCloseWithArea, true);
    if (workspaceConfig.value("default_layout").toString().toLower() == "advanced")
        dock->resize(680, 520);
    else if (workspaceConfig.value("default_layout").toString().toLower() == "dual")
        dock->resize(580, 460);

    QWidget *panel = app->pluginManager()->createFloatingPanel(pluginId, panelId, dock, context);
    if (!panel)
    {
        delete dock;
        QMessageBox::warning(this, tr("Plugin Panel"), tr("Failed to create plugin panel."));
        return;
    }

    panel->setStyleSheet(themedDialogCss(Settings::instance().backgroundColor()));
    dock->setWidget(panel, ads::CDockWidget::AutoScrollArea);
    if (d->floatingToolWindowsEnabled
        && d->pluginToolsDock && d->pluginToolsDock->dockAreaWidget())
    {
        ads::CDockAreaWidget *panelArea = d->dockManager->addDockWidget(
            ads::BottomDockWidgetArea, dock, d->pluginToolsDock->dockAreaWidget());
        panelArea->setAllowedAreas(ads::OuterDockAreas);
    }
    else if (d->notePanelDock && d->notePanelDock->dockAreaWidget())
    {
        ads::CDockAreaWidget *panelArea = d->dockManager->addDockWidget(
            ads::BottomDockWidgetArea, dock, d->notePanelDock->dockAreaWidget());
        panelArea->setAllowedAreas(ads::OuterDockAreas);
    }
    else
        d->dockManager->addDockWidget(ads::RightDockWidgetArea, dock);

    configureCompactToolDock(dock);
    d->pluginPanelDocks.insert(key, dock);
    connect(dock, &QObject::destroyed, this, [this, key]()
            { d->pluginPanelDocks.remove(key); });
    dock->setAsCurrentTab();
}

void MainWindow::openPluginManager()
{
    auto *app = qobject_cast<Application *>(QCoreApplication::instance());
    if (!app || !app->pluginManager())
    {
        QMessageBox::warning(this, tr("Plugin Manager"), tr("Plugin manager is not available."));
        return;
    }

    PluginManagerDialog dialog(app->pluginManager(), this);
    connect(&dialog, &PluginManagerDialog::pluginsReloading, this, [this]()
            {
                closePluginPanels(tr("Plugin panels were closed after plugin reload."));
                if (d->leftPanel)
                    d->leftPanel->setPluginQuickActions({});
                if (d->notePanel)
                    d->notePanel->setPluginPlacementActions({}); });
    connect(&dialog, &PluginManagerDialog::pluginsReloaded, this, [this, app]()
            {
                QString chartPath = d->workingChartPath;
                if (chartPath.trimmed().isEmpty() && d->chartController)
                    chartPath = d->chartController->chartFilePath();

                chartPath = chartPath.trimmed();
                if (!chartPath.isEmpty())
                {
                    app->pluginManager()->notifyChartLoaded(chartPath);
                    app->pluginManager()->notifyChartChanged();
                }
                refreshPluginUiExtensions(); });
    dialog.exec();
    refreshPluginUiExtensions();
}
void MainWindow::openLogSettings()
{
    Logger::info("Log settings dialog opened");
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Log Settings"));
    dialog.setMinimumSize(400, 300);
    dialog.setStyleSheet(themedDialogCss(Settings::instance().backgroundColor()));
    QVBoxLayout *layout = new QVBoxLayout(&dialog);

    QCheckBox *jsonLoggingCheck = new QCheckBox(tr("Enable JSON Logging"));
    jsonLoggingCheck->setChecked(Logger::isJsonLoggingEnabled());
    layout->addWidget(jsonLoggingCheck);

    QCheckBox *verboseCheck = new QCheckBox(tr("Enable Verbose Logging"));
    verboseCheck->setChecked(Logger::isVerbose());
    layout->addWidget(verboseCheck);

    QCheckBox *qtFilterCheck = new QCheckBox(tr("Enable Qt Noise Filter"));
    qtFilterCheck->setChecked(Settings::instance().qtMessageFilterEnabled());
    layout->addWidget(qtFilterCheck);

    QLabel *categoryLabel = new QLabel(tr("Qt Categories (comma-separated):"));
    QLineEdit *categoryEdit = new QLineEdit;
    categoryEdit->setText(Settings::instance().qtMessageFilterCategories().join(","));
    categoryEdit->setPlaceholderText("qt.multimedia.ffmpeg,qt.qpa.fonts");
    layout->addWidget(categoryLabel);
    layout->addWidget(categoryEdit);

    QLabel *prefixLabel = new QLabel(tr("Message Prefixes (comma-separated):"));
    QLineEdit *prefixEdit = new QLineEdit;
    prefixEdit->setText(Settings::instance().qtMessageFilterPrefixes().join(","));
    prefixEdit->setPlaceholderText("QFont::setPixelSize,QWindowsWindow::setGeometry");
    layout->addWidget(prefixLabel);
    layout->addWidget(prefixEdit);

    QHBoxLayout *logPathLayout = new QHBoxLayout;
    QLabel *pathLabel = new QLabel(tr("Log File:"));
    QLineEdit *pathEdit = new QLineEdit;
    pathEdit->setText(Logger::logFilePath());
    pathEdit->setReadOnly(true);
    QPushButton *openLogBtn = new QPushButton(tr("Open Log Folder"));
    connect(openLogBtn, &QPushButton::clicked, [this]()
            {
        QString logDir = QFileInfo(Logger::logFilePath()).absolutePath();
        QDesktopServices::openUrl(QUrl::fromLocalFile(logDir));
        Logger::debug("Opened log folder"); });
    logPathLayout->addWidget(pathLabel);
    logPathLayout->addWidget(pathEdit);
    logPathLayout->addWidget(openLogBtn);
    layout->addLayout(logPathLayout);

    QHBoxLayout *jsonPathLayout = new QHBoxLayout;
    QLabel *jsonPathLabel = new QLabel(tr("JSON Log File:"));
    QLineEdit *jsonPathEdit = new QLineEdit;
    jsonPathEdit->setText(Logger::jsonLogFilePath());
    jsonPathEdit->setReadOnly(true);
    jsonPathLayout->addWidget(jsonPathLabel);
    jsonPathLayout->addWidget(jsonPathEdit);
    layout->addLayout(jsonPathLayout);

    layout->addStretch();

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]()
            {
        const auto parseCsv = [](const QString &text) -> QStringList
        {
            QStringList out;
            const QStringList parts = text.split(',', Qt::SkipEmptyParts);
            for (const QString &part : parts)
            {
                const QString trimmed = part.trimmed();
                if (!trimmed.isEmpty() && !out.contains(trimmed))
                    out.append(trimmed);
            }
            return out;
        };

        const QStringList categories = parseCsv(categoryEdit->text());
        const QStringList prefixes = parseCsv(prefixEdit->text());
        Logger::setJsonLoggingEnabled(jsonLoggingCheck->isChecked());
        Logger::setVerbose(verboseCheck->isChecked());
        Logger::setQtMessageFilterEnabled(qtFilterCheck->isChecked());
        Logger::setQtMessageFilterCategories(categories);
        Logger::setQtMessageFilterPrefixes(prefixes);
        Settings::instance().setQtMessageFilterEnabled(qtFilterCheck->isChecked());
        Settings::instance().setQtMessageFilterCategories(categories);
        Settings::instance().setQtMessageFilterPrefixes(prefixes);
        Logger::info(QString("Log settings changed - JSON: %1, Verbose: %2, Qt filter: %3")
                     .arg(jsonLoggingCheck->isChecked() ? "enabled" : "disabled")
                     .arg(verboseCheck->isChecked() ? "enabled" : "disabled")
                     .arg(qtFilterCheck->isChecked() ? "enabled" : "disabled"));
        dialog.accept(); });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    dialog.exec();
}

void MainWindow::openSessionSettings()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Session Settings"));
    dialog.setMinimumSize(460, 260);
    dialog.setStyleSheet(themedDialogCss(Settings::instance().backgroundColor()));

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QGroupBox *sessionGroup = new QGroupBox(tr("Editing Session"), &dialog);
    QFormLayout *sessionLayout = new QFormLayout(sessionGroup);

    QCheckBox *autoSaveCheck = new QCheckBox(tr("Enable Auto Save"), sessionGroup);
    autoSaveCheck->setChecked(Settings::instance().autoSaveEnabled());
    QSpinBox *autoSaveIntervalSpin = new QSpinBox(sessionGroup);
    autoSaveIntervalSpin->setRange(15, 3600);
    autoSaveIntervalSpin->setSuffix(tr(" s"));
    autoSaveIntervalSpin->setValue(Settings::instance().autoSaveIntervalSec());
    autoSaveIntervalSpin->setEnabled(autoSaveCheck->isChecked());
    connect(autoSaveCheck, &QCheckBox::toggled, autoSaveIntervalSpin, &QWidget::setEnabled);
    QCheckBox *audioCorrectionCheck = new QCheckBox(tr("Enable Audio Correction (Testing)"), sessionGroup);
    audioCorrectionCheck->setChecked(Settings::instance().audioCorrectionEnabled());
    QComboBox *fpsCapCombo = new QComboBox(sessionGroup);
    fpsCapCombo->addItem(tr("Lock 60 FPS"), 60);
    fpsCapCombo->addItem(tr("Lock 90 FPS"), 90);
    fpsCapCombo->addItem(tr("Lock 120 FPS"), 120);
    fpsCapCombo->addItem(tr("Match Display Refresh Rate"), 0);
    {
        const int currentCap = Settings::instance().playbackFrameRateCap();
        const int idx = fpsCapCombo->findData(currentCap);
        fpsCapCombo->setCurrentIndex(idx >= 0 ? idx : 2);
    }

    sessionLayout->addRow(autoSaveCheck);
    sessionLayout->addRow(tr("Auto Save Interval:"), autoSaveIntervalSpin);
    sessionLayout->addRow(audioCorrectionCheck);
    sessionLayout->addRow(tr("Playback FPS Cap:"), fpsCapCombo);
    layout->addWidget(sessionGroup);

    QGroupBox *viewGroup = new QGroupBox(tr("Grid Beat Number"), &dialog);
    QVBoxLayout *viewGroupLayout = new QVBoxLayout(viewGroup);

    QLabel *previewLabel = new QLabel(viewGroup);
    previewLabel->setFixedHeight(60);
    previewLabel->setMinimumWidth(200);
    previewLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    const PreviewColors prevColorsGridBeat = previewColorsFor(Settings::instance().backgroundColor());
    previewLabel->setStyleSheet(QString("background-color: %1; border: 1px solid %2;")
                                    .arg(prevColorsGridBeat.bg.name(), prevColorsGridBeat.border.name()));

    QSpinBox *beatFontSizeSpin = new QSpinBox(viewGroup);
    beatFontSizeSpin->setRange(6, 24);
    beatFontSizeSpin->setValue(Settings::instance().beatNumberFontSize());
    beatFontSizeSpin->setSuffix(tr(" pt"));
    beatFontSizeSpin->setToolTip(tr("Font size for beat numbers on the left side of the grid"));

    auto updatePreviewPixmap = [previewLabel, beatFontSizeSpin]()
    {
        const int w = previewLabel->width();
        const int h = previewLabel->height();
        if (w <= 0 || h <= 0)
            return;
        QPixmap pix(w, h);
        const PreviewColors prevColors = previewColorsFor(Settings::instance().backgroundColor());
        pix.fill(prevColors.bg);
        QPainter p(&pix);
        const int midY = h / 2;
        const QColor lineColor = prevColors.lineColor;
        const QColor textColor = prevColors.textColor;

        QFont font;
        font.setPointSize(beatFontSizeSpin->value());
        QFontMetrics fm(font);
        const QString sampleText = "221";
        const int textW = fm.horizontalAdvance(sampleText);
        const int padding = 2;

        p.setPen(QPen(lineColor, 2));
        p.drawLine(textW + padding, midY, w, midY);

        p.setPen(textColor);
        p.setFont(font);
        const int textY = midY + fm.ascent() / 2;
        p.drawText(0, textY, sampleText);
        p.end();
        previewLabel->setPixmap(pix);
    };

    QHBoxLayout *previewRow = new QHBoxLayout;
    previewRow->addWidget(new QLabel(tr("Size:"), viewGroup));
    previewRow->addWidget(beatFontSizeSpin);
    previewRow->addStretch();
    viewGroupLayout->addLayout(previewRow);
    viewGroupLayout->addWidget(previewLabel);
    layout->addWidget(viewGroup);

    QObject::connect(beatFontSizeSpin, QOverload<int>::of(&QSpinBox::valueChanged),
                     [updatePreviewPixmap](int /*value*/) { updatePreviewPixmap(); });
    // Delay preview init until after dialog layout
    QTimer::singleShot(0, &dialog, [updatePreviewPixmap]() { updatePreviewPixmap(); });
    layout->addStretch();

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]()
            {
        Settings::instance().setAutoSaveEnabled(autoSaveCheck->isChecked());
        Settings::instance().setAutoSaveIntervalSec(autoSaveIntervalSpin->value());
        Settings::instance().setAudioCorrectionEnabled(audioCorrectionCheck->isChecked());
        const int fpsCap = fpsCapCombo->currentData().toInt();
        Settings::instance().setPlaybackFrameRateCap(fpsCap);
        Settings::instance().setBeatNumberFontSize(beatFontSizeSpin->value());
        if (d->playbackController && d->playbackController->audioPlayer())
            d->playbackController->audioPlayer()->setAudioCorrectionEnabled(audioCorrectionCheck->isChecked());
        if (d->playbackController)
            d->playbackController->setFrameRateCap(fpsCap);
        setupAutoSaveTimer();
        if (d->canvas)
            d->canvas->refreshRenderSettings();
        statusBar()->showMessage(tr("Session settings updated"), 2000);
        dialog.accept(); });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

void MainWindow::openSettingsTransfer()
{
    SettingsTransferDialog dialog(this);
    if (dialog.exec() == QDialog::Accepted && dialog.settingsImported())
    {
        d->settingsImportPendingRestart = true;
        statusBar()->showMessage(
            tr("Settings imported. Restart the editor to apply all changes."), 8000);
    }
}

void MainWindow::exportDiagnosticsReport()
{
    Logger::info("Diagnostics report export requested");
    QString fileName = QFileDialog::getSaveFileName(this, tr("Export Diagnostics Report"),
                                                    Settings::instance().lastOpenPath(),
                                                    tr("Text Files (*.txt);;JSON Files (*.json);;All Files (*.*)"));
    if (fileName.isEmpty())
    {
        Logger::debug("Export diagnostics cancelled");
        return;
    }

    try
    {
        DiagnosticCollector &collector = DiagnosticCollector::instance();
        const DiagnosticCollector::ReportFormat format =
            fileName.endsWith(".json", Qt::CaseInsensitive)
                ? DiagnosticCollector::ReportFormat::Json
                : DiagnosticCollector::ReportFormat::Text;
        QString error;
        if (collector.exportReport(fileName, format, &error))
        {
            Logger::info(QString("Diagnostics report exported to %1: %2")
                             .arg(format == DiagnosticCollector::ReportFormat::Json ? "JSON" : "text",
                                  fileName));
            QMessageBox::information(this, tr("Export Successful"),
                                     tr("Diagnostics report exported to:\n%1").arg(fileName));
        }
        else
        {
            Logger::error("Failed to export diagnostics report: " + fileName + " (" + error + ")");
            QMessageBox::warning(this,
                                 tr("Export Failed"),
                                 error.isEmpty() ? tr("Failed to write diagnostics report.") : error);
        }
    }
    catch (const std::exception &e)
    {
        Logger::error(QString("Exception during diagnostics export: %1").arg(e.what()));
        QMessageBox::critical(this, tr("Error"), tr("Exception during export:\n%1").arg(e.what()));
    }
}

void MainWindow::configureHyperfruitJudge()
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("hyperfruitJudgeDialog"));
    dialog.setWindowTitle(tr("Hyperfruit Judge"));
    dialog.setStyleSheet(NativeWindowTheme::dialogStyleSheet(Settings::instance().backgroundColor()));
    auto *layout = new QVBoxLayout(&dialog);
    auto *description = new QLabel(tr("Choose the Malody judge used for hyperfruit outlines in the canvas and preview. Default: E."), &dialog);
    description->setWordWrap(true);
    layout->addWidget(description);
    auto *form = new QFormLayout;
    auto *judge = new QComboBox(&dialog);
    judge->setObjectName(QStringLiteral("hyperfruitJudgeLevel"));
    judge->addItems({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C"),
                     QStringLiteral("D"), QStringLiteral("E")});
    judge->setCurrentIndex(Settings::instance().hyperfruitJudgeLevel());
    form->addRow(tr("Judge:"), judge);
    auto *pro = new QCheckBox(tr("Pro judge"), &dialog);
    pro->setObjectName(QStringLiteral("hyperfruitProJudge"));
    pro->setChecked(Settings::instance().hyperfruitProJudge());
    form->addRow(pro);
    layout->addLayout(form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;

    Settings::instance().setHyperfruitJudgeLevel(judge->currentIndex());
    Settings::instance().setHyperfruitProJudge(pro->isChecked());
    if (d->canvas)
        d->canvas->refreshRenderSettings();
    if (d->previewWidget)
        d->previewWidget->refreshRenderSettings();
}

void MainWindow::adjustNoteSize()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Note Size"));
    dialog.setMinimumSize(400, 300);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);

    QHBoxLayout *sizeLayout = new QHBoxLayout;
    QLabel *label = new QLabel(tr("Size (pixels):"));
    QSpinBox *sizeSpin = new QSpinBox;
    sizeSpin->setRange(8, 64);
    sizeSpin->setValue(Settings::instance().noteSize());
    sizeLayout->addWidget(label);
    sizeLayout->addWidget(sizeSpin);
    layout->addLayout(sizeLayout);

    QLabel *remarkLabel = new QLabel(tr("Note: This setting affects fallback circle notes. When a skin is loaded, note size is controlled by skin calibration."));
    remarkLabel->setWordWrap(true);
    remarkLabel->setProperty("hintText", true);
    layout->addWidget(remarkLabel);

    QLabel *previewLabel = new QLabel;
    previewLabel->setFixedSize(128, 128);
    const PreviewColors prevColorsNote = previewColorsFor(Settings::instance().backgroundColor());
    previewLabel->setStyleSheet(QString("border: 1px solid %1; background: %2;")
                                    .arg(prevColorsNote.border.name(), prevColorsNote.bg.name()));
    previewLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(previewLabel, 0, Qt::AlignCenter);

    auto updatePreview = [previewLabel, sizeSpin, this]()
    {
        int sz = sizeSpin->value();
        QPixmap pix(128, 128);
        const PreviewColors prevColors = previewColorsFor(Settings::instance().backgroundColor());
        pix.fill(prevColors.bg);
        QPainter painter(&pix);
        if (d->skin && d->skin->isValid())
        {
            const QPixmap *notePix = d->skin->getNotePixmap(2);
            if (notePix && !notePix->isNull())
            {
                double scale = d->skin->getNoteScale(2);
                int scaledW = qMax(1, qRound(notePix->width() * scale));
                int scaledH = qMax(1, qRound(notePix->height() * scale));
                QPixmap scaled = notePix->scaled(scaledW, scaledH, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                painter.drawPixmap((128 - scaled.width()) / 2, (128 - scaled.height()) / 2, scaled);
            }
            else
            {
                painter.setBrush(Qt::lightGray);
                painter.setPen(Qt::NoPen);
                painter.drawEllipse((128 - sz) / 2, (128 - sz) / 2, sz, sz);
            }
        }
        else
        {
            painter.setBrush(Qt::lightGray);
            painter.setPen(Qt::NoPen);
            painter.drawEllipse((128 - sz) / 2, (128 - sz) / 2, sz, sz);
        }
        previewLabel->setPixmap(pix);
    };
    updatePreview();
    connect(sizeSpin, QOverload<int>::of(&QSpinBox::valueChanged), updatePreview);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() == QDialog::Accepted)
    {
        int newSize = sizeSpin->value();
        Settings::instance().setNoteSize(newSize);
        d->canvas->setNoteSize(newSize);
        if (d->previewWidget)
            d->previewWidget->setNoteSize(newSize);
        Logger::info(QString("Note size set to %1").arg(newSize));
    }
}

void MainWindow::calibrateSkin()
{
    if (!d->skin)
    {
        QMessageBox::information(this, tr("No Skin"), tr("No skin loaded, cannot calibrate."));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Calibrate Skin: %1").arg(d->skin->title()));
    dialog.setMinimumSize(600, 400);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);

    QTabWidget *tabs = new QTabWidget;
    QStringList typeNames = {"1/1", "1/2", "1/4", "1/8/16/32", "1/3/6/12/24", "Rain"};
    for (int i = 0; i <= 5; ++i)
    {
        QWidget *page = new QWidget;
        QVBoxLayout *pageLayout = new QVBoxLayout(page);

        QHBoxLayout *scaleLayout = new QHBoxLayout;
        QLabel *scaleLabel = new QLabel(tr("Scale Factor:"));
        QDoubleSpinBox *scaleSpin = new QDoubleSpinBox;
        scaleSpin->setRange(0.2, 3.0);
        scaleSpin->setSingleStep(0.05);
        scaleSpin->setValue(d->skin->getNoteScale(i));
        scaleLayout->addWidget(scaleLabel);
        scaleLayout->addWidget(scaleSpin);
        pageLayout->addLayout(scaleLayout);

        QLabel *previewLabel = new QLabel;
        previewLabel->setFixedSize(128, 128);
        const PreviewColors prevColorsSkin = previewColorsFor(Settings::instance().backgroundColor());
        previewLabel->setStyleSheet(QString("border: 1px solid %1; background: %2;")
                                        .arg(prevColorsSkin.border.name(), prevColorsSkin.bg.name()));
        previewLabel->setAlignment(Qt::AlignCenter);
        pageLayout->addWidget(previewLabel, 0, Qt::AlignCenter);

        auto updatePreview = [previewLabel, scaleSpin, this, i]()
        {
            double scale = scaleSpin->value();
            QPixmap pix(128, 128);
            const PreviewColors prevColors = previewColorsFor(Settings::instance().backgroundColor());
            pix.fill(prevColors.bg);
            QPainter painter(&pix);
            const QPixmap *notePix = d->skin->getNotePixmap(i);
            if (notePix && !notePix->isNull())
            {
                int scaledW = notePix->width() * scale;
                int scaledH = notePix->height() * scale;
                QPixmap scaled = notePix->scaled(scaledW, scaledH, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                painter.drawPixmap((128 - scaled.width()) / 2, (128 - scaled.height()) / 2, scaled);
            }
            else
            {
                painter.setBrush(Qt::lightGray);
                painter.drawEllipse(20, 20, 88, 88);
            }
            previewLabel->setPixmap(pix);
        };
        updatePreview();
        connect(scaleSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), updatePreview);

        pageLayout->addStretch();
        tabs->addTab(page, typeNames[i]);

        scaleSpin->setProperty("noteType", i);
        page->setProperty("scaleSpin", QVariant::fromValue(scaleSpin));
    }
    layout->addWidget(tabs);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]()
            {
        for (int i = 0; i <= 5; ++i) {
            QWidget* page = tabs->widget(i);
            QDoubleSpinBox* scaleSpin = page->property("scaleSpin").value<QDoubleSpinBox*>();
            if (scaleSpin) {
                d->skin->setNoteScale(i, scaleSpin->value());
            }
        }
        d->skin->saveConfig();
        // 皮肤校准是原地修改同一 Skin 实例，必须失效渲染器缩放缓存，
        // 否则音符与 rain 奖励预览小点不会跟随新的皮肤大小设置。
        d->canvas->invalidateSkinCache();
        Logger::info("Skin calibration saved");
        dialog.accept(); });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    dialog.exec();
}

void MainWindow::configureOutline()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Outline Settings"));
    QFormLayout form(&dialog);

    QSpinBox *widthSpin = new QSpinBox;
    widthSpin->setRange(1, 8);
    widthSpin->setValue(Settings::instance().outlineWidth());
    form.addRow(tr("Outline Width (px):"), widthSpin);

    QPushButton *colorBtn = new QPushButton;
    QColor outlineColor = Settings::instance().outlineColor();
    colorBtn->setStyleSheet(QString("background-color: %1").arg(outlineColor.name()));
    connect(colorBtn, &QPushButton::clicked, [&]()
            {
        QColor newColor = QColorDialog::getColor(outlineColor, &dialog);
        if (newColor.isValid()) {
            outlineColor = newColor;
            colorBtn->setStyleSheet(QString("background-color: %1").arg(outlineColor.name()));
        } });
    form.addRow(tr("Outline Color:"), colorBtn);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form.addRow(buttons);

    if (dialog.exec() == QDialog::Accepted)
    {
        Settings::instance().setOutlineWidth(widthSpin->value());
        Settings::instance().setOutlineColor(outlineColor);
        d->canvas->refreshRenderSettings();
        if (d->previewWidget)
            d->previewWidget->refreshRenderSettings();
        Logger::info("Outline settings updated");
    }
}

void MainWindow::adjustReferenceLineHeight()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Reference Line Height"));

    auto *layout = new QVBoxLayout(&dialog);
    auto *valueLabel = new QLabel(&dialog);
    auto *slider = new QSlider(Qt::Horizontal, &dialog);
    const int originalHeight = Settings::instance().referenceLineHeight();
    slider->setRange(Settings::minimumReferenceLineHeight, Settings::maximumReferenceLineHeight);
    slider->setMinimumWidth(300);
    slider->setValue(originalHeight);
    slider->setAccessibleName(dialog.windowTitle());
    valueLabel->setText(tr("%1% from the top").arg(originalHeight));
    const auto applyHeight = [this](int percent) {
        if (d->canvas)
            d->canvas->setReferenceLineHeight(percent);
        if (d->previewWidget)
            d->previewWidget->setReferenceLineHeight(percent);
    };
    connect(slider, &QSlider::valueChanged, &dialog, [this, valueLabel, applyHeight](int percent) {
        valueLabel->setText(tr("%1% from the top").arg(percent));
        applyHeight(percent);
    });
    layout->addWidget(valueLabel, 0, Qt::AlignCenter);
    layout->addWidget(slider);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() == QDialog::Accepted)
        Settings::instance().setReferenceLineHeight(slider->value());
    else
        applyHeight(originalHeight);
}

void MainWindow::adjustAudioVolumes()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Audio Volume"));

    auto &settings = Settings::instance();
    const int originalMusic = settings.musicVolume();
    const int originalNote = settings.noteSoundVolume();
    auto *audio = d->playbackController->audioPlayer();
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    const PreviewColors colors = previewColorsFor(settings.backgroundColor());
    const bool darkTheme = colors.textColor.lightness() > 128;
    const QColor groove = darkTheme ? colors.bg.lighter(120) : colors.bg.darker(110);
    const QColor handle = darkTheme ? colors.bg.lighter(140) : colors.bg.darker(130);
    const QString sliderStyle = QString(
        "QSlider::groove:horizontal {"
        "height: 10px; border: 1px solid %1; background: %2; border-radius: 2px;"
        "}"
        "QSlider::handle:horizontal {"
        "background: %3; width: 18px; margin: -5px 0; border-radius: 2px;"
        "}").arg(colors.border.name(), groove.name(), handle.name());

    const auto addVolume = [&](const QString &name, int volume) {
        auto *slider = new QSlider(Qt::Horizontal, &dialog);
        slider->setRange(0, 100);
        slider->setValue(volume);
        slider->setMinimumSize(260, 26);
        slider->setStyleSheet(sliderStyle);
        slider->setAccessibleName(name);
        auto *value = new QLabel(QStringLiteral("%1%").arg(volume), &dialog);
        value->setMinimumWidth(value->fontMetrics().horizontalAdvance(QStringLiteral("100%")));
        auto *row = new QHBoxLayout;
        row->addWidget(slider, 1);
        row->addWidget(value);
        form->addRow(name, row);
        connect(slider, &QSlider::valueChanged, &dialog, [value](int percent) {
            value->setText(QStringLiteral("%1%").arg(percent));
        });
        return slider;
    };
    auto *music = addVolume(tr("Music Volume"), originalMusic);
    auto *note = addVolume(tr("Note Sound Volume"), originalNote);
    connect(music, &QSlider::valueChanged, audio, &AudioPlayer::setVolumePercent);
    connect(note, &QSlider::valueChanged, d->canvas, &ChartCanvas::setNoteSoundVolume);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() == QDialog::Accepted)
    {
        settings.setMusicVolume(music->value());
        settings.setNoteSoundVolume(note->value());
    }
    else
    {
        audio->setVolumePercent(originalMusic);
        d->canvas->setNoteSoundVolume(originalNote);
    }
}
