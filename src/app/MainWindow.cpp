// MainWindow.cpp - Main window implementation.
#include "MainWindow.h"
#include <QTemporaryDir>
#include "ui/analysis/AnalysisEditor.h"
#include "MainWindowPrivate.h"
#include "review/ReviewWorkspace.h"
#include "app/Application.h"
#include "app/SessionPathUtils.h"
#include "plugin/PluginManager.h"
#include "ui/CustomWidgets/ChartCanvas/ChartCanvas.h"
#include "ui/CustomWidgets/RealtimePreviewWidget.h"
#include "ui/DensityCurve.h"
#include "ui/DockLayoutPolicy.h"
#include "ui/NoteEditPanel.h"
#include "ui/BPMTimePanel.h"
#include "ui/LongRangeSelector.h"
#include "ui/PluginActionPanel.h"

#include "ui/MetaEditPanel.h"
#include "ui/LeftPanel.h"
#include "ui/ChartStatsPanel.h"
#include "ui/dialogs/DetailedStatsDialog.h"
#include "ui/dialogs/CatchAnalysisDialog.h"
#include "ui/review/NoteInspector.h"
#include "analysis/catch/CatchAnalysisService.h"
#include "ui/dialogs/ChartMergeDialog.h"
#include "model/ChartStatistics.h"
#include "ui/dialogs/LogSettingsDialog.h"
#include "controller/ChartController.h"
#include "controller/CommandRouter.h"
#include "controller/SelectionController.h"
#include "controller/PlaybackController.h"
#include "audio/AudioPlayer.h"
#include "audio/BpmDetector.h"
#include "audio/AudioConverter.h"
#include "utils/Settings.h"
#include "utils/Translator.h"
#include "utils/DiagnosticCollector.h"
#include "file/SkinIO.h"
#include "file/ProjectIO.h"
#include "file/ChartIO.h"
#include "file/ChartFileSystem.h"
#include "model/Skin.h"
#include "render/RainRewardGenerator.h"
#include "utils/FileUtils.h"
#include "utils/Logger.h"
#include "utils/MathUtils.h"
#include "utils/NativeWindowTheme.h"
#include "utils/PlaybackStutterProbe.h"
#include "ui/PaneContainer.h"
#include "ui/WorkbenchLayout.h"
#include <DockManager.h>
#include <DockWidget.h>
#include <DockAreaWidget.h>
#include <DockAreaTitleBar.h>
#include <FloatingDockContainer.h>
#include <QMenuBar>
#include <QToolBar>
#include <QToolButton>
#include <QStatusBar>
#include <QStyle>
#include <QFileDialog>
#include <QMessageBox>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCoreApplication>
#include <QFileInfo>
#include <QDir>
#include <QSlider>
#include <QSplitter>
#include <QScrollArea>
#include <QSpinBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QColorDialog>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QRadioButton>
#include <QCheckBox>
#include <QLineEdit>
#include <QAbstractSpinBox>
#include <QTextEdit>
#include <QPlainTextEdit>
#include <QDesktopServices>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QEvent>
#include <QUrl>
#include <QSysInfo>
#include <QGroupBox>
#include <QFile>
#include <QSaveFile>
#include <QTextStream>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QInputDialog>
#include <QListWidget>
#include <QComboBox>
#include <QPushButton>
#include <QMetaObject>
#include <QProgressDialog>
#include <QThread>
#include <QTreeWidget>
#include <QSet>
#include <QPointer>
#include <QTimer>
#include <QTextBrowser>
#include <QTabWidget>
#include <QTableWidget>
#include <QHeaderView>
#include <QStandardPaths>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QStringConverter>
#include <QCryptographicHash>
#include <QDateTime>
#include <QElapsedTimer>
#include <QScopedValueRollback>
#include <QUuid>
#include <QDirIterator>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <utility>

namespace
{
    constexpr int kDockLayoutVersion = 3;

    PluginManager *activePluginManager()
    {
        auto *app = qobject_cast<Application *>(QCoreApplication::instance());
        return app ? app->pluginManager() : nullptr;
    }

    QColor sidebarTextColorFor(const QColor &bg)
    {
        return NativeWindowTheme::themeColorsFor(bg).text;
    }

    void applyFloatingWindowPalette(
        QWidget *window, const NativeWindowTheme::ThemeColors &theme)
    {
        if (!window)
            return;

        QPalette palette = window->palette();
        palette.setColor(QPalette::Window, theme.window);
        palette.setColor(QPalette::WindowText, theme.text);
        palette.setColor(QPalette::Base, theme.base);
        palette.setColor(QPalette::AlternateBase, theme.window);
        palette.setColor(QPalette::Text, theme.text);
        palette.setColor(QPalette::Button, theme.button);
        palette.setColor(QPalette::ButtonText, theme.text);
        palette.setColor(QPalette::Highlight, theme.highlight);
        palette.setColor(QPalette::HighlightedText, theme.text);
        window->setPalette(palette);
        window->setAttribute(Qt::WA_StyledBackground, true);
        window->setAutoFillBackground(true);
    }

    void applyApplicationPaletteFor(const QColor &background)
    {
        const auto theme = NativeWindowTheme::themeColorsFor(background);

        // Controls painted natively by the Windows style (message boxes,
        // check/radio indicators, buttons in plain dialogs) ignore QPalette,
        // so reinforce the theme with a minimal application stylesheet.
        const QString appStyle = NativeWindowTheme::applicationStyleSheet(background);
        if (qApp->styleSheet() != appStyle)
            qApp->setStyleSheet(appStyle);

        QPalette palette = qApp->palette();
        if (palette.color(QPalette::Window) == theme.window &&
            palette.color(QPalette::WindowText) == theme.text &&
            palette.color(QPalette::Base) == theme.base)
        {
            return;
        }

        palette.setColor(QPalette::Window, theme.window);
        palette.setColor(QPalette::WindowText, theme.text);
        palette.setColor(QPalette::Base, theme.base);
        palette.setColor(QPalette::AlternateBase, theme.window);
        palette.setColor(QPalette::Text, theme.text);
        palette.setColor(QPalette::Button, theme.button);
        palette.setColor(QPalette::ButtonText, theme.text);
        palette.setColor(QPalette::Highlight, theme.highlight);
        palette.setColor(QPalette::HighlightedText, theme.text);
        palette.setColor(QPalette::Disabled, QPalette::WindowText, theme.disabledText);
        palette.setColor(QPalette::Disabled, QPalette::Text, theme.disabledText);
        palette.setColor(QPalette::Disabled, QPalette::ButtonText, theme.disabledText);
        palette.setColor(QPalette::Disabled, QPalette::Base, theme.base);
        palette.setColor(QPalette::Disabled, QPalette::Button, theme.button);
        palette.setColor(QPalette::Disabled, QPalette::Window, theme.window);
        palette.setColor(QPalette::Disabled, QPalette::Highlight, theme.highlight);

        // Roles consumed by validation messages (QPalette::Link via
        // "color: palette(link)" stylesheets), input placeholders, tooltips
        // and rich-text links. Without them these keep the light system
        // palette and become unreadable on the dark theme.
        palette.setColor(QPalette::Link, theme.dark ? QColor(102, 179, 255) : QColor(0, 90, 255));
        palette.setColor(QPalette::LinkVisited, theme.dark ? QColor(173, 127, 255) : QColor(120, 0, 220));
        palette.setColor(QPalette::PlaceholderText, theme.disabledText);
        palette.setColor(QPalette::ToolTipBase, theme.base);
        palette.setColor(QPalette::ToolTipText, theme.text);
        palette.setColor(QPalette::BrightText, theme.dark ? Qt::white : Qt::black);
        qApp->setPalette(palette);
    }

    QString editorStatsPath(const QString &chartPath)
    {
        return chartPath.isEmpty() ? QString() : chartPath + QStringLiteral(".editor-stats.json");
    }

    ChartStatistics loadEditorStats(const QString &chartPath)
    {
        ChartStatistics stats;
        const QString path = editorStatsPath(chartPath);
        QFile file(path);
        if (!path.isEmpty() && file.open(QIODevice::ReadOnly))
        {
            const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
            stats.editTimeMs = root.value(QStringLiteral("edit_time_ms")).toVariant().toLongLong();
            stats.editCount = root.value(QStringLiteral("edit_count")).toInt();
            stats.undoCount = root.value(QStringLiteral("undo_count")).toInt();
            stats.redoCount = root.value(QStringLiteral("redo_count")).toInt();
            const QJsonObject operations = root.value(QStringLiteral("operations")).toObject();
            for (auto it = operations.begin(); it != operations.end(); ++it)
                stats.operationCounts.insert(it.key(), it.value().toInt());
        }
        return stats;
    }

    void saveEditorStats(const QString &chartPath, const ChartStatistics &stats)
    {
        const QString path = editorStatsPath(chartPath);
        if (path.isEmpty())
            return;
        QJsonObject operations;
        for (auto it = stats.operationCounts.constBegin(); it != stats.operationCounts.constEnd(); ++it)
            operations.insert(it.key(), it.value());
        QJsonObject root;
        root.insert(QStringLiteral("edit_time_ms"), QString::number(stats.editTimeMs));
        root.insert(QStringLiteral("edit_count"), stats.editCount);
        root.insert(QStringLiteral("undo_count"), stats.undoCount);
        root.insert(QStringLiteral("redo_count"), stats.redoCount);
        root.insert(QStringLiteral("operations"), operations);
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return;
        const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
        if (file.write(data) != data.size() || !file.commit())
            Logger::warn(QString("Failed to atomically save editor statistics: %1").arg(path));
    }

    QString lightweightDockStyle(const NativeWindowTheme::ThemeColors &theme)
    {
        const QString suffix = theme.dark ? QStringLiteral("_dark") : QString();
        const QString closeIcon = QStringLiteral(":/ads/images/close-button%1.svg").arg(suffix);
        const QString closeDisabledIcon = QStringLiteral(":/ads/images/close-button-disabled%1.svg").arg(suffix);
        const QString detachIcon = QStringLiteral(":/ads/images/detach-button%1.svg").arg(suffix);
        const QString detachDisabledIcon = QStringLiteral(":/ads/images/detach-button-disabled%1.svg").arg(suffix);
        const QString tabsIcon = QStringLiteral(":/ads/images/tabs-menu-button%1.svg").arg(suffix);

        return QString(
                   "ads--CDockContainerWidget, ads--CDockAreaWidget, ads--CDockWidget { background: %1; }"
                   "ads--CFloatingDockContainer { background: %1; }"
                   "ads--CDockSplitter::handle { background: %6; }"
                   "ads--CDockSplitter[compactToolStack=\"true\"]::handle { background: transparent; }"
                   "ads--CDockAreaTitleBar { background: %1; border-bottom: 1px solid %7; }"
                   "ads--CDockAreaTitleBar[compactToolHandle=\"true\"] { border: none; background: transparent; }"
                   "QLabel#compactToolDockTitle { color: %2; background: transparent; border: none; padding: 0 4px 0 7px; font-size: 11px; font-weight: 600; }"
                   "QLabel#compactToolDockGrip { color: %6; background: transparent; border: none; padding: 0 7px 0 4px; font-size: 10px; }"
                   "ads--CDockWidgetTab { background: %1; border-right: 1px solid %7; padding: 0; }"
                   "ads--CDockWidgetTab[activeTab=\"true\"] { background: %8; }"
                   "ads--CDockWidgetTab QLabel, #autoHideTitleLabel { color: %2; }"
                   "ads--CTitleBarButton, #tabCloseButton { background: transparent; border: none; color: %2; padding: 0; }"
                   "ads--CTitleBarButton:hover, #tabCloseButton:hover { background: %9; color: %2; }"
                   "#tabsMenuButton::menu-indicator { image: none; }"
                   "#tabsMenuButton { color: %2; qproperty-icon: url(%5); qproperty-iconSize: 16px; }"
                   "#dockAreaCloseButton, #tabCloseButton { color: %2; qproperty-icon: url(%3), url(%4) disabled; qproperty-iconSize: 16px; }"
                   "#detachGroupButton { color: %2; qproperty-icon: url(%10), url(%11) disabled; qproperty-iconSize: 16px; }"
                   "QScrollArea#dockWidgetScrollArea { padding: 0; border: none; }")
            .arg(theme.window.name(),
                 theme.text.name(),
                 closeIcon,
                 closeDisabledIcon,
                 tabsIcon,
                 theme.border.name(),
                 theme.border.name(),
                 theme.button.name(),
                 theme.highlight.name(),
                 detachIcon,
                 detachDisabledIcon);
    }

    bool isModifierKey(int key)
    {
        return key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta;
    }

    QString modifiersPreviewText(Qt::KeyboardModifiers mods)
    {
        QStringList parts;
        if (mods.testFlag(Qt::ControlModifier))
            parts << QObject::tr("Ctrl");
        if (mods.testFlag(Qt::AltModifier))
            parts << QObject::tr("Alt");
        if (mods.testFlag(Qt::ShiftModifier))
            parts << QObject::tr("Shift");
        if (mods.testFlag(Qt::MetaModifier))
            parts << QObject::tr("Meta");

        if (parts.isEmpty())
            return QString();
        return parts.join("+") + "+...";
    }

    bool extractSemver(const QString &text, int &major, int &minor, int &patch)
    {
        const QRegularExpression re("(\\d+)\\.(\\d+)\\.(\\d+)");
        const QRegularExpressionMatch match = re.match(text);
        if (!match.hasMatch())
            return false;

        bool ok1 = false;
        bool ok2 = false;
        bool ok3 = false;
        major = match.captured(1).toInt(&ok1);
        minor = match.captured(2).toInt(&ok2);
        patch = match.captured(3).toInt(&ok3);
        return ok1 && ok2 && ok3;
    }

    QString firstLocalMczPathFromMimeData(const QMimeData *mimeData)
    {
        if (!mimeData || !mimeData->hasUrls())
            return QString();

        const QList<QUrl> urls = mimeData->urls();
        for (const QUrl &url : urls)
        {
            if (!url.isLocalFile())
                continue;

            const QString path = url.toLocalFile();
            if (QFileInfo(path).suffix().compare(QStringLiteral("mcz"), Qt::CaseInsensitive) == 0)
                return path;
        }
        return QString();
    }

    int compareSemver(const QString &current, const QString &latest)
    {
        int cMaj = 0, cMin = 0, cPat = 0;
        int lMaj = 0, lMin = 0, lPat = 0;
        if (!extractSemver(current, cMaj, cMin, cPat) || !extractSemver(latest, lMaj, lMin, lPat))
            return 0;

        if (cMaj != lMaj)
            return (cMaj < lMaj) ? -1 : 1;
        if (cMin != lMin)
            return (cMin < lMin) ? -1 : 1;
        if (cPat != lPat)
            return (cPat < lPat) ? -1 : 1;
        return 0;
    }

    QString loadUtf8TextFile(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            return QString();

        QTextStream in(&file);
        in.setEncoding(QStringConverter::Utf8);
        return in.readAll();
    }

    QString loadDocText(const QStringList &candidatePaths, QString *resolvedPath = nullptr)
    {
        for (const QString &path : candidatePaths)
        {
            const QString text = loadUtf8TextFile(path);
            if (!text.trimmed().isEmpty())
            {
                if (resolvedPath)
                    *resolvedPath = path;
                return text;
            }
        }
        if (resolvedPath)
            resolvedPath->clear();
        return QString();
    }

    struct HistorySection
    {
        QString title;
        QStringList lines;
    };

    struct HistoryPrefixGroup
    {
        QString key;
        QString label;
        QList<HistorySection> sections;
    };

    QList<HistorySection> parseHistorySections(const QString &historyText)
    {
        QList<HistorySection> sections;
        HistorySection current;
        const QStringList rawLines = historyText.split('\n');
        for (QString line : rawLines)
        {
            line = line.trimmed();
            if (line.isEmpty())
                continue;

            if (line.startsWith("## "))
            {
                if (!current.title.isEmpty() || !current.lines.isEmpty())
                    sections.push_back(current);
                current = HistorySection{};
                current.title = line.mid(3).trimmed();
                continue;
            }

            if (current.title.isEmpty())
                current.title = QObject::tr("History");
            current.lines.push_back(line);
        }

        if (!current.title.isEmpty() || !current.lines.isEmpty())
            sections.push_back(current);
        return sections;
    }

    QString historyPrefixFromTitle(const QString &title)
    {
        const QString text = title.trimmed();
        if (text.isEmpty())
            return QString();

        const QRegularExpression re("^\\[?([A-Za-z][A-Za-z0-9_-]*)\\]?");
        const QRegularExpressionMatch m = re.match(text);
        if (!m.hasMatch())
            return QString();
        return m.captured(1).trimmed();
    }

    QString normalizedPrefixLabel(const QString &prefix)
    {
        if (prefix.isEmpty())
            return QObject::tr("Other");
        const QString lower = prefix.toLower();
        return lower.left(1).toUpper() + lower.mid(1);
    }

    QString sanitizeFileStem(QString stem)
    {
        stem = stem.trimmed();
        if (stem.isEmpty())
            return QString();

        stem.replace(QRegularExpression("[\\\\/:*?\"<>|]"), "_");
        stem.replace(QRegularExpression("\\s+"), " ");
        while (stem.endsWith(' ') || stem.endsWith('.'))
            stem.chop(1);
        return stem.trimmed();
    }

    QString computeFileQuickHash(const QString &filePath)
    {
        QFile f(filePath);
        if (!f.open(QIODevice::ReadOnly))
            return QString();
        const QByteArray chunk = f.read(65536);
        f.close();
        return QString::fromLatin1(
            QCryptographicHash::hash(chunk, QCryptographicHash::Sha256).toHex());
    }

    QList<HistoryPrefixGroup> groupHistorySectionsByPrefix(const QList<HistorySection> &sections)
    {
        QList<HistoryPrefixGroup> groups;
        for (const HistorySection &section : sections)
        {
            const QString rawPrefix = historyPrefixFromTitle(section.title);
            const QString label = normalizedPrefixLabel(rawPrefix);
            const QString key = rawPrefix.isEmpty() ? QString("__other__") : rawPrefix.toCaseFolded();

            int index = -1;
            for (int i = 0; i < groups.size(); ++i)
            {
                if (groups[i].key == key)
                {
                    index = i;
                    break;
                }
            }

            if (index < 0)
            {
                HistoryPrefixGroup group;
                group.key = key;
                group.label = label;
                groups.push_back(group);
                index = groups.size() - 1;
            }

            groups[index].sections.push_back(section);
        }
        return groups;
    }

    void setBrowserContentFromDoc(QTextBrowser *browser,
                                  const QStringList &candidatePaths,
                                  const QString &fallbackMarkdown)
    {
        if (!browser)
            return;

        QString resolvedPath;
        const QString docText = loadDocText(candidatePaths, &resolvedPath);
        if (!docText.isEmpty())
        {
            const QString lower = resolvedPath.toLower();
            if (lower.endsWith(".md") || lower.endsWith(".markdown") || lower.endsWith(".txt"))
                browser->setMarkdown(docText);
            else
                browser->setPlainText(docText);
            return;
        }
        browser->setMarkdown(fallbackMarkdown);
    }

    class ShortcutCaptureEdit final : public QLineEdit
    {
    public:
        explicit ShortcutCaptureEdit(QWidget *parent = nullptr) : QLineEdit(parent)
        {
            // Keep editable so the built-in clear button ('x') remains clickable.
            // We fully control text via key handlers below.
            setReadOnly(false);
            setClearButtonEnabled(true);
            setContextMenuPolicy(Qt::NoContextMenu);
            setDragEnabled(false);
            connect(this, &QLineEdit::textChanged, this, [this](const QString &text)
                    {
            if (text.isEmpty())
                m_sequence = QKeySequence(); });
        }

        QKeySequence keySequence() const
        {
            return m_sequence;
        }

        void setKeySequence(const QKeySequence &seq)
        {
            int k1 = seq.count() > 0 ? seq[0] : 0;
            int k2 = seq.count() > 1 ? seq[1] : 0;
            int k3 = seq.count() > 2 ? seq[2] : 0;
            int k4 = seq.count() > 3 ? seq[3] : 0;
            m_sequence = QKeySequence(k1, k2, k3, k4);
            m_replaceOnNextKey = true;
            refreshText();
        }

    protected:
        void keyPressEvent(QKeyEvent *event) override
        {
            if (!event || event->isAutoRepeat())
                return;
            const int key = event->key();
            const Qt::KeyboardModifiers mods = event->modifiers();

            if (key == Qt::Key_Backspace && mods == Qt::NoModifier)
            {
                setKeySequence(QKeySequence());
                return;
            }

            if (isModifierKey(key))
            {
                m_hasModifierPreview = true;
                const QString preview = modifiersPreviewText(mods);
                if (m_sequence.isEmpty())
                    setText(preview);
                else
                    setText(m_sequence.toString(QKeySequence::PortableText) + ", " + preview);
                return;
            }

            // Qt supports Ctrl+Shift+O and Alt+Up; modifier count must not
            // reject combinations that the application itself uses by default.
            appendChord(key | mods);
            m_hasModifierPreview = false;
        }

        void mouseDoubleClickEvent(QMouseEvent *event) override
        {
            // Do not start inline text editing behavior.
            QLineEdit::mouseDoubleClickEvent(event);
            deselect();
        }

        void keyReleaseEvent(QKeyEvent *event) override
        {
            if (!event || event->isAutoRepeat())
                return;

            if (m_hasModifierPreview && QApplication::keyboardModifiers() == Qt::NoModifier)
            {
                refreshText();
                m_hasModifierPreview = false;
            }
        }

        void focusInEvent(QFocusEvent *event) override
        {
            QLineEdit::focusInEvent(event);
            m_replaceOnNextKey = true;
        }

        void focusOutEvent(QFocusEvent *event) override
        {
            QLineEdit::focusOutEvent(event);
            if (m_hasModifierPreview)
            {
                refreshText();
                m_hasModifierPreview = false;
            }
        }

    private:
        void appendChord(int chord)
        {
            if (chord == 0)
                return;

            if (m_replaceOnNextKey)
            {
                m_sequence = QKeySequence(chord);
                m_replaceOnNextKey = false;
                refreshText();
                return;
            }

            int keys[4] = {0, 0, 0, 0};
            const int count = qMin(m_sequence.count(), 4);
            for (int i = 0; i < count; ++i)
                keys[i] = m_sequence[i];

            if (count < 4)
                keys[count] = chord;
            else
                keys[3] = chord;

            m_sequence = QKeySequence(keys[0], keys[1], keys[2], keys[3]);
            refreshText();
        }

        void refreshText()
        {
            setText(m_sequence.toString(QKeySequence::PortableText));
        }

        QKeySequence m_sequence;
        bool m_hasModifierPreview = false;
        bool m_replaceOnNextKey = true;
    };

    QString sessionWorkingCopyRootDir()
    {
        const QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        return QDir(base).filePath("session_working_copies");
    }

    QString recoveryManifestPath()
    {
        return QDir(sessionWorkingCopyRootDir()).filePath("recovery.json");
    }

    struct RecoverySessionState
    {
        QString sourcePath;
        QString workingPath;
        bool modified = false;
    };

    bool writeRecoveryState(const RecoverySessionState &state)
    {
        if (!QDir().mkpath(sessionWorkingCopyRootDir()))
            return false;

        const QJsonObject obj{
            {"source_path", state.sourcePath},
            {"working_path", state.workingPath},
            {"modified", state.modified},
            {"updated_at_utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}};
        QSaveFile file(recoveryManifestPath());
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
            return false;
        const QJsonDocument doc(obj);
        const QByteArray data = doc.toJson(QJsonDocument::Indented);
        return file.write(data) == data.size() && file.commit();
    }

    bool readRecoveryState(RecoverySessionState *state)
    {
        if (!state)
            return false;
        *state = RecoverySessionState{};

        QFile file(recoveryManifestPath());
        if (!file.exists() || !file.open(QIODevice::ReadOnly | QIODevice::Text))
            return false;

        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject())
            return false;

        const QJsonObject obj = doc.object();
        state->sourcePath = obj.value("source_path").toString();
        state->workingPath = obj.value("working_path").toString();
        state->modified = obj.value("modified").toBool(false);
        return !state->workingPath.isEmpty();
    }

    void removeRecoveryState()
    {
        QFile::remove(recoveryManifestPath());
    }

    QString workingSessionDirFromWorkingPath(const QString &workingPath)
    {
        return SessionPathUtils::sessionDirectoryForWorkingPath(
            sessionWorkingCopyRootDir(), workingPath);
    }

    void removePathRecursively(const QString &path)
    {
        if (path.isEmpty())
            return;

        // Every recursive removal in this file targets one direct child of
        // the dedicated session root. Re-derive that child through the same
        // canonical containment guard even for generated/cleanup paths, so a
        // corrupt manifest or a junction cannot broaden the delete scope.
        const QString absoluteTarget = QFileInfo(path).absoluteFilePath();
        const QString guardWorkingPath = QDir(absoluteTarget).filePath(
            QStringLiteral(".session-delete-guard.mc"));
        const QString validatedTarget = workingSessionDirFromWorkingPath(guardWorkingPath);
        if (validatedTarget.isEmpty() ||
            QDir::cleanPath(validatedTarget) != QDir::cleanPath(absoluteTarget))
        {
            Logger::warn(QString("Refusing recursive removal outside a direct session child: %1")
                             .arg(path));
            return;
        }

        const QFileInfo fi(absoluteTarget);
        if (!fi.exists() && !fi.isSymLink())
            return;

        if (fi.isDir() && !fi.isSymLink())
        {
            QDir(absoluteTarget).removeRecursively();
            return;
        }

        QFile::remove(absoluteTarget);
    }

    struct CopyProgressState
    {
        std::atomic<qint64> totalFiles{0};
        std::atomic<qint64> copiedFiles{0};
        std::atomic<qint64> totalBytes{0};
        std::atomic<qint64> copiedBytes{0};
        std::atomic<qint64> maxSingleFileMs{0};
        std::atomic<bool> cancelRequested{false};
        std::function<void()> progressChanged;
    };

    bool copyDirectoryRecursively(const QString &sourceDirPath,
                                  const QString &targetDirPath,
                                  QString *errorOut,
                                  CopyProgressState *progress)
    {
        if (errorOut)
            errorOut->clear();

        const QDir sourceDir(sourceDirPath);
        if (!sourceDir.exists())
        {
            if (errorOut)
                *errorOut = QObject::tr("Source directory does not exist:\n%1").arg(sourceDirPath);
            return false;
        }

        if (!QDir().mkpath(targetDirPath))
        {
            if (errorOut)
                *errorOut = QObject::tr("Failed to create working directory:\n%1").arg(targetDirPath);
            return false;
        }

        QVector<QFileInfo> directories;
        QVector<QFileInfo> files;
        qint64 totalBytes = 0;

        QDirIterator scanIt(sourceDirPath,
                            QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden | QDir::System,
                            QDirIterator::Subdirectories);
        while (scanIt.hasNext())
        {
            scanIt.next();
            const QFileInfo entry = scanIt.fileInfo();
            if (entry.isDir() && !entry.isSymLink())
            {
                directories.append(entry);
                continue;
            }
            files.append(entry);
            totalBytes += qMax<qint64>(0, entry.size());
        }

        if (progress)
        {
            progress->totalFiles.store(files.size());
            progress->totalBytes.store(totalBytes);
            progress->copiedFiles.store(0);
            progress->copiedBytes.store(0);
            progress->maxSingleFileMs.store(0);
            if (progress->progressChanged)
                progress->progressChanged();
        }

        for (const QFileInfo &entry : directories)
        {
            if (progress && progress->cancelRequested.load())
            {
                if (errorOut)
                    *errorOut = QObject::tr("Copy cancelled by user.");
                return false;
            }

            const QString relPath = sourceDir.relativeFilePath(entry.absoluteFilePath());
            const QString targetPath = QDir(targetDirPath).filePath(relPath);
            if (!QDir().mkpath(targetPath))
            {
                if (errorOut)
                    *errorOut = QObject::tr("Failed to create working subdirectory:\n%1").arg(targetPath);
                return false;
            }
        }

        for (const QFileInfo &entry : files)
        {
            if (progress && progress->cancelRequested.load())
            {
                if (errorOut)
                    *errorOut = QObject::tr("Copy cancelled by user.");
                return false;
            }

            const QString relPath = sourceDir.relativeFilePath(entry.absoluteFilePath());
            const QString targetPath = QDir(targetDirPath).filePath(relPath);
            if (!QDir().mkpath(QFileInfo(targetPath).absolutePath()))
            {
                if (errorOut)
                    *errorOut = QObject::tr("Failed to prepare working file path:\n%1").arg(targetPath);
                return false;
            }

            QElapsedTimer fileTimer;
            fileTimer.start();
            QString copyError;
            if (!FileUtils::copyFileSafely(entry.absoluteFilePath(), targetPath, &copyError))
            {
                if (errorOut)
                    *errorOut = copyError;
                return false;
            }

            if (progress)
            {
                progress->copiedFiles.fetch_add(1);
                progress->copiedBytes.fetch_add(qMax<qint64>(0, entry.size()));
                const qint64 fileMs = fileTimer.elapsed();
                qint64 expected = progress->maxSingleFileMs.load();
                while (fileMs > expected && !progress->maxSingleFileMs.compare_exchange_weak(expected, fileMs))
                {
                }
                if (progress->progressChanged)
                    progress->progressChanged();
            }
        }

        return true;
    }

    QString chartSongTitleFromFile(const QString &chartPath)
    {
        QFile file(chartPath);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            return QString();

        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject())
            return QString();

        const QJsonObject root = doc.object();
        const QJsonObject meta = root.value("meta").toObject();
        const QJsonObject song = meta.value("song").toObject();

        QString title = song.value("title").toString().trimmed();
        if (title.isEmpty())
            title = meta.value("title").toString().trimmed();
        return title;
    }

    QStringList collectReferencedResources(const QString &chartPath)
    {
        QStringList resources;
        QFile file(chartPath);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            return resources;

        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject())
            return resources;

        const auto appendIfPresent = [&resources](const QJsonObject &obj, const char *key)
        {
            const QString value = obj.value(QString::fromUtf8(key)).toString().trimmed();
            if (!value.isEmpty())
                resources.append(value);
        };

        const QJsonObject root = doc.object();
        const QJsonObject meta = root.value("meta").toObject();
        appendIfPresent(meta, "background");
        appendIfPresent(meta, "audio");

        // 兼容嵌套 song 对象（部分谱面把 title/audio 等写在 meta.song 内）。
        if (meta.contains("song") && meta["song"].isObject())
        {
            const QJsonObject song = meta["song"].toObject();
            appendIfPresent(song, "background");
            appendIfPresent(song, "audio");
        }

        const QJsonArray notes = root.value("note").toArray();
        for (const QJsonValue &v : notes)
        {
            if (!v.isObject())
                continue;
            appendIfPresent(v.toObject(), "sound");
        }

        resources.removeDuplicates();
        return resources;
    }

    // 将 meta/note 中引用的资源值解析为绝对路径；用于变化检测时统一比较口径。
    QString resolvedChartResourcePath(const QString &chartPath, const QString &resourceFile)
    {
        if (resourceFile.trimmed().isEmpty())
            return QString();
        if (QDir::isAbsolutePath(resourceFile))
            return QDir::cleanPath(resourceFile);
        const QString chartDir = QFileInfo(chartPath).absolutePath();
        return QDir::cleanPath(QDir(chartDir).filePath(resourceFile));
    }

    void copyReferencedExternalResources(const QString &sourceChartPath, const QString &targetChartPath)
    {
        if (sourceChartPath.isEmpty() || targetChartPath.isEmpty())
            return;

        const QString sourceChartDir = QFileInfo(sourceChartPath).absoluteDir().absolutePath();
        // This is used both for imports into a session and for saves back to
        // a library/Save As directory. Constrain copies to the chosen chart's
        // directory; a save destination need not belong to a recovery session.
        const QString targetChartDir = QFileInfo(targetChartPath).absoluteDir().absolutePath();
        const QStringList resources = collectReferencedResources(sourceChartPath);
        for (const QString &resource : resources)
        {
            if (resource.isEmpty())
                continue;

            // 解析源文件绝对路径。支持三种引用写法：
            // 1) 纯文件名（旧有行为）；
            // 2) 带路径分隔符的相对路径（含 ../ 等）；
            // 3) 绝对路径（此前被直接跳过，导致导入 .mc 时外部引用文件未被收集，
            //    而 ChartIO::load 的“路径补丁”会把这类引用改写为纯文件名）。
            const QFileInfo resourceInfo(resource);
            QString sourceAbs;
            QString targetRelative;
            if (resourceInfo.isAbsolute())
            {
                sourceAbs = QDir::cleanPath(resourceInfo.absoluteFilePath());
                targetRelative = resourceInfo.fileName();
            }
            else if (resource.contains('/') || resource.contains('\\'))
            {
                sourceAbs = QDir::cleanPath(QDir(sourceChartDir).absoluteFilePath(resource));
                targetRelative = resourceInfo.fileName();
            }
            else
            {
                sourceAbs = QDir::cleanPath(QDir(sourceChartDir).absoluteFilePath(resource));
                targetRelative = resource;
            }

            const QFileInfo sourceFi(sourceAbs);
            if (!sourceFi.exists())
            {
                Logger::warn(QString("Referenced resource not found, skipped: %1 (chart: %2)")
                                 .arg(resource, sourceChartPath));
                continue;
            }

            const QString targetAbs = QDir::cleanPath(QDir(targetChartDir).absoluteFilePath(targetRelative));
            if (!SessionPathUtils::isPathInsideRoot(targetChartDir, targetAbs))
            {
                Logger::warn(QString("Skip copying referenced resource outside target chart directory: %1").arg(resource));
                continue;
            }

            if (sourceFi.isDir() && !sourceFi.isSymLink())
            {
                QString copyError;
                if (!copyDirectoryRecursively(sourceAbs, targetAbs, &copyError, nullptr))
                {
                    Logger::warn(QString("Failed to copy referenced resource directory: %1 (%2)").arg(resource, copyError));
                }
                continue;
            }

            QDir().mkpath(QFileInfo(targetAbs).absolutePath());
            if (QFileInfo(targetAbs).exists())
            {
                // 内容相同（同修改时间与大小）时跳过，避免无谓覆盖。
                const QFileInfo targetFi(targetAbs);
                if (targetFi.lastModified() == sourceFi.lastModified()
                    && targetFi.size() == sourceFi.size())
                    continue;
            }
            QString copyError;
            if (!FileUtils::copyFileSafely(sourceAbs, targetAbs, &copyError))
            {
                Logger::warn(QString("Failed to copy referenced resource file: %1 (%2)")
                                 .arg(resource, copyError));
            }
        }
    }

    void syncSidecarDirectoryForChart(const QString &sourceChartPath, const QString &targetChartPath)
    {
        if (sourceChartPath.isEmpty() || targetChartPath.isEmpty())
            return;

        const QString analysisConfigSuffix = QStringLiteral(".analysis-config.json");
        const QString sourceConfig = sourceChartPath + analysisConfigSuffix;
        const QString targetConfig = targetChartPath + analysisConfigSuffix;
        if (QFileInfo::exists(sourceConfig) && QDir::cleanPath(sourceConfig) != QDir::cleanPath(targetConfig))
        {
            QString copyError;
            if (!FileUtils::copyFileSafely(sourceConfig, targetConfig, &copyError))
                Logger::warn(QString("Failed to sync analysis configuration: %1 -> %2 (%3)")
                                 .arg(sourceConfig, targetConfig, copyError));
        }

        const QString sourceDir = QFileInfo(sourceChartPath).absoluteDir().absolutePath();
        const QString targetDir = QFileInfo(targetChartPath).absoluteDir().absolutePath();
        if (sourceDir.isEmpty() || targetDir.isEmpty())
            return;
        if (QDir::cleanPath(sourceDir) == QDir::cleanPath(targetDir))
            return;

        const QString sourceSidecar = QDir(sourceDir).filePath(".mcce-plugin");
        if (!QDir(sourceSidecar).exists())
            return;

        const QString targetSidecar = QDir(targetDir).filePath(".mcce-plugin");
        QString copyError;
        if (!copyDirectoryRecursively(sourceSidecar, targetSidecar, &copyError, nullptr))
        {
            Logger::warn(QString("Failed to sync sidecar directory: %1 -> %2 (%3)")
                             .arg(sourceSidecar, targetSidecar, copyError));
        }
    }

    void syncAllKnownSidecars(const QString &sourceChartPath, const QString &targetChartPath)
    {
        if (sourceChartPath.isEmpty() || targetChartPath.isEmpty())
            return;

        Logger::debug(QString("syncAllKnownSidecars - Syncing known sidecars from %1 to %2")
                          .arg(sourceChartPath, targetChartPath));

        // 从 ChartFileSystem 注册表获取所有已注册的 sidecar 扩展名
        QVector<ChartFileSystem::RegisteredTypeInfo> registeredTypes = ChartFileSystem::ChartFileSystemRegistry::registeredFileTypes();
        QStringList knownSidecarExtensions;
        for (const ChartFileSystem::RegisteredTypeInfo &type : registeredTypes)
        {
            // 只处理 sidecar 文件（包含 .json 的扩展名）
            if (type.extension.contains(".json"))
            {
                knownSidecarExtensions << type.extension;
            }
        }

        QFileInfo sourceFi(sourceChartPath);
        QFileInfo targetFi(targetChartPath);
        QString sourceDir = sourceFi.absoluteDir().absolutePath();
        QString targetDir = targetFi.absoluteDir().absolutePath();
        const QString sourceChartStem = ChartFileSystem::ChartFileSystemRegistry::chartIdentifierForPath(sourceChartPath);
        const QString targetChartStem = ChartFileSystem::ChartFileSystemRegistry::chartIdentifierForPath(targetChartPath);

        QString sourceSidecarDir = QDir(sourceDir).filePath(".mcce-plugin");
        QString targetSidecarDir = QDir(targetDir).filePath(".mcce-plugin");

        // 确保目标 sidecar 目录存在
        if (!QDir(targetSidecarDir).exists())
        {
            QDir(targetSidecarDir).mkpath(".");
        }

        // 遍历已知 sidecar 文件并复制
        for (const QString &ext : knownSidecarExtensions)
        {
            QString sourceFile = QDir(sourceSidecarDir).filePath(sourceChartStem + "." + ext);
            QString targetFile = QDir(targetSidecarDir).filePath(targetChartStem + "." + ext);

            if (QFile::exists(sourceFile))
            {
                QString copyError;
                if (FileUtils::copyFileSafely(sourceFile, targetFile, &copyError))
                {
                    Logger::debug(QString("syncAllKnownSidecars - Copied sidecar: %1").arg(ext));
                }
                else
                {
                    Logger::warn(QString("syncAllKnownSidecars - Failed to copy sidecar: %1 (%2)")
                                     .arg(ext, copyError));
                }
            }
        }

        Logger::debug("syncAllKnownSidecars - Known sidecars synced");
    }

    void syncReferencedResourcesForSavedChart(const QString &workingChartPath, const QString &savedChartPath)
    {
        if (workingChartPath.isEmpty() || savedChartPath.isEmpty())
            return;
        if (QDir::cleanPath(workingChartPath) == QDir::cleanPath(savedChartPath))
            return;

        copyReferencedExternalResources(workingChartPath, savedChartPath);
    }

    void cleanupSessionWorkingCopies(const QString &preserveWorkingPath)
    {
        QDir dir(sessionWorkingCopyRootDir());
        if (!dir.exists())
            return;

        const QString preservedDir = workingSessionDirFromWorkingPath(preserveWorkingPath);
        const QFileInfoList entries = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden | QDir::System);
        for (const QFileInfo &fi : entries)
        {
            if (fi.fileName().compare("recovery.json", Qt::CaseInsensitive) == 0)
                continue;
            const QString abs = fi.absoluteFilePath();
            if (!preservedDir.isEmpty() && abs == preservedDir)
                continue;
            removePathRecursively(abs);
        }
    }

    QString buildWorkingCopyPath(const QString &sourcePath, QString *workingSessionDirOut)
    {
        if (workingSessionDirOut)
            workingSessionDirOut->clear();
        const QString fileName = QFileInfo(sourcePath).fileName();
        const QString stamp = QDateTime::currentDateTimeUtc().toString("yyyyMMdd_HHmmss_zzz");
        const QString uid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString sourceDirName = QFileInfo(sourcePath).absoluteDir().dirName();
        const QString sessionName = QString("%1_%2_%3")
                                        .arg(stamp,
                                             uid,
                                             sourceDirName.isEmpty() ? QStringLiteral("chart_session") : sourceDirName);
        const QString sessionDir = QDir(sessionWorkingCopyRootDir()).filePath(sessionName);
        const QString chartDirName = sourceDirName.isEmpty() ? QStringLiteral("chart_dir") : sourceDirName;
        const QString chartDir = QDir(sessionDir).filePath(chartDirName);
        if (workingSessionDirOut)
            *workingSessionDirOut = sessionDir;
        return QDir(chartDir).filePath(fileName);
    }

    bool createWorkingCopyFromSource(const QString &sourcePath, QString *workingPathOut, QString *errorOut)
    {
        if (workingPathOut)
            workingPathOut->clear();
        if (errorOut)
            errorOut->clear();

        if (sourcePath.isEmpty())
        {
            if (errorOut)
                *errorOut = QObject::tr("Source chart path is empty.");
            return false;
        }

        const QString rootDir = sessionWorkingCopyRootDir();
        if (!QDir().mkpath(rootDir))
        {
            if (errorOut)
                *errorOut = QObject::tr("Failed to create working copy directory:\n%1").arg(rootDir);
            return false;
        }

        const QFileInfo sourceInfo(sourcePath);
        if (!sourceInfo.exists() || !sourceInfo.isFile())
        {
            if (errorOut)
                *errorOut = QObject::tr("Source chart does not exist:\n%1").arg(sourcePath);
            return false;
        }

        QString workingSessionDir;
        const QString workingPath = buildWorkingCopyPath(sourcePath, &workingSessionDir);
        removePathRecursively(workingSessionDir);
        if (!copyDirectoryRecursively(sourceInfo.absolutePath(), QFileInfo(workingPath).absoluteDir().absolutePath(), errorOut, nullptr))
        {
            removePathRecursively(workingSessionDir);
            return false;
        }
        if (!QFile::exists(workingPath))
        {
            if (errorOut)
                *errorOut = QObject::tr("Working copy chart file is missing:\n%1").arg(workingPath);
            return false;
        }

        copyReferencedExternalResources(sourcePath, workingPath);
        syncSidecarDirectoryForChart(sourcePath, workingPath);

        if (workingPathOut)
            *workingPathOut = workingPath;
        return true;
    }

    using WorkingCopyCompletion = std::function<void(bool,
                                                     const QString &,
                                                     const QString &)>;

    void createWorkingCopyFromSourceAsync(QWidget *parent,
                                          const QString &sourcePath,
                                          WorkingCopyCompletion completion)
    {
        if (!completion)
            return;

        if (sourcePath.isEmpty())
        {
            completion(false, QString(), QObject::tr("Source chart path is empty."));
            return;
        }

        const QString rootDir = sessionWorkingCopyRootDir();
        if (!QDir().mkpath(rootDir))
        {
            completion(false,
                       QString(),
                       QObject::tr("Failed to create working copy directory:\n%1").arg(rootDir));
            return;
        }

        const QFileInfo sourceInfo(sourcePath);
        if (!sourceInfo.exists() || !sourceInfo.isFile())
        {
            completion(false,
                       QString(),
                       QObject::tr("Source chart does not exist:\n%1").arg(sourcePath));
            return;
        }

        QString workingSessionDir;
        const QString workingPath = buildWorkingCopyPath(sourcePath, &workingSessionDir);
        removePathRecursively(workingSessionDir);

        struct CopyJobState
        {
            CopyProgressState progress;
            bool success = false;
            QString error;
            qint64 startedMs = 0;
        };
        const auto state = std::make_shared<CopyJobState>();
        state->startedMs = QDateTime::currentMSecsSinceEpoch();

        auto *progressDialog = new QProgressDialog(QObject::tr("Preparing working copy..."),
                                                    QObject::tr("Cancel"),
                                                    0,
                                                    100,
                                                    parent);
        progressDialog->setWindowModality(Qt::ApplicationModal);
        progressDialog->setAutoClose(false);
        progressDialog->setAutoReset(false);
        progressDialog->show();

        const QPointer<QProgressDialog> dialogGuard(progressDialog);
        const QPointer<QObject> contextGuard(parent);
        const std::weak_ptr<CopyJobState> weakState(state);
        state->progress.progressChanged = [weakState, dialogGuard, contextGuard]()
        {
            if (!contextGuard)
                return;
            const auto state = weakState.lock();
            if (!state)
                return;
            QMetaObject::invokeMethod(
                contextGuard,
                [state, dialogGuard]()
                {
                    if (!dialogGuard)
                        return;
                    const qint64 totalFiles = qMax<qint64>(1, state->progress.totalFiles.load());
                    const qint64 copiedFiles = qBound<qint64>(0,
                                                               state->progress.copiedFiles.load(),
                                                               totalFiles);
                    const qint64 copiedBytes = qMax<qint64>(0, state->progress.copiedBytes.load());
                    const qint64 totalBytes = qMax<qint64>(0, state->progress.totalBytes.load());
                    dialogGuard->setValue(static_cast<int>((copiedFiles * 100) / totalFiles));
                    dialogGuard->setLabelText(
                        QObject::tr("Preparing working copy...\n%1/%2 files, %3/%4 MB")
                            .arg(copiedFiles)
                            .arg(totalFiles)
                            .arg(QString::number(copiedBytes / 1024.0 / 1024.0, 'f', 1))
                            .arg(QString::number(totalBytes / 1024.0 / 1024.0, 'f', 1)));
                },
                Qt::QueuedConnection);
        };

        QObject::connect(progressDialog,
                         &QProgressDialog::canceled,
                         parent,
                         [state]() { state->progress.cancelRequested.store(true); });

        QThread *worker = QThread::create([state, sourceInfo, sourcePath, workingPath, workingSessionDir]()
                                          {
            QString localError;
            const bool copied = copyDirectoryRecursively(
                sourceInfo.absolutePath(),
                QFileInfo(workingPath).absoluteDir().absolutePath(),
                &localError,
                &state->progress);
            if (copied)
            {
                copyReferencedExternalResources(sourcePath, workingPath);
                syncSidecarDirectoryForChart(sourcePath, workingPath);
                if (!QFile::exists(workingPath))
                    localError = QObject::tr("Working copy chart file is missing:\n%1").arg(workingPath);
            }

            if (state->progress.cancelRequested.load() && localError.isEmpty())
                localError = QObject::tr("Copy cancelled by user.");
            state->error = localError;
            state->success = copied && localError.isEmpty();
            if (!state->success)
                removePathRecursively(workingSessionDir);
        });

        QObject::connect(worker, &QThread::finished, worker, &QThread::deleteLater);
        QObject::connect(worker,
                         &QThread::finished,
                         parent,
                         [state,
                          dialogGuard,
                          sourcePath,
                          workingPath,
                          workingSessionDir,
                          completion = std::move(completion)]() mutable
                         {
            if (dialogGuard)
            {
                dialogGuard->setValue(100);
                dialogGuard->close();
                dialogGuard->deleteLater();
            }

            Logger::logStructured(Logger::INFO,
                                  QString("Working copy completed in %1 ms")
                                      .arg(QDateTime::currentMSecsSinceEpoch() - state->startedMs),
                                  "WorkingCopy",
                                  QMap<QString, QString>{
                                      {"source_path", sourcePath},
                                      {"working_path", workingPath},
                                      {"elapsed_ms", QString::number(QDateTime::currentMSecsSinceEpoch() - state->startedMs)},
                                      {"files_total", QString::number(state->progress.totalFiles.load())},
                                      {"files_copied", QString::number(state->progress.copiedFiles.load())},
                                      {"bytes_total", QString::number(state->progress.totalBytes.load())},
                                      {"bytes_copied", QString::number(state->progress.copiedBytes.load())},
                                      {"max_file_ms", QString::number(state->progress.maxSingleFileMs.load())},
                                      {"success", state->success ? "true" : "false"},
                                  });

            if (!state->success)
                removePathRecursively(workingSessionDir);
            completion(state->success,
                       state->success ? workingPath : QString(),
                       state->error.isEmpty()
                           ? QObject::tr("Failed to create working copy.")
                           : state->error);
        });
        worker->start();
    }

    using LoadedChartCompletion = std::function<void(bool, Chart, const QString &)>;

    void loadWorkingChartAsync(QWidget *parent,
                               ChartController *chartController,
                               const QString &workingChartPath,
                               LoadedChartCompletion completion)
    {
        if (!completion)
            return;
        if (!chartController)
        {
            completion(false, Chart(), QObject::tr("Chart controller is not available."));
            return;
        }

        struct LoadJobState
        {
            bool success = false;
            QString error;
            Chart loadedChart;
            qint64 startedMs = 0;
        };
        const auto state = std::make_shared<LoadJobState>();
        state->startedMs = QDateTime::currentMSecsSinceEpoch();

        auto *progressDialog = new QProgressDialog(QObject::tr("Loading chart data..."),
                                                    QString(),
                                                    0,
                                                    0,
                                                    parent);
        progressDialog->setWindowModality(Qt::ApplicationModal);
        progressDialog->setCancelButton(nullptr);
        progressDialog->setMinimumDuration(0);
        progressDialog->show();
        const QPointer<QProgressDialog> dialogGuard(progressDialog);

        QThread *worker = QThread::create([state, workingChartPath]()
                                          {
            Chart parsedChart;
            const bool loaded = ChartIO::load(workingChartPath, parsedChart, false);
            if (!loaded)
            {
                state->error = QObject::tr("Failed to parse chart data:\n%1").arg(workingChartPath);
                return;
            }
            state->loadedChart = std::move(parsedChart);
            state->success = true;
        });

        QObject::connect(worker, &QThread::finished, worker, &QThread::deleteLater);
        QObject::connect(worker,
                         &QThread::finished,
                         parent,
                         [state,
                          dialogGuard,
                          workingChartPath,
                          completion = std::move(completion)]() mutable
                         {
            if (dialogGuard)
            {
                dialogGuard->close();
                dialogGuard->deleteLater();
            }

            Logger::logStructured(Logger::INFO,
                                  QString("Working chart parsed in %1 ms")
                                      .arg(QDateTime::currentMSecsSinceEpoch() - state->startedMs),
                                  "WorkingCopy",
                                  QMap<QString, QString>{
                                      {"working_path", workingChartPath},
                                      {"elapsed_ms", QString::number(QDateTime::currentMSecsSinceEpoch() - state->startedMs)},
                                      {"notes", state->success ? QString::number(state->loadedChart.notes().size()) : QString("0")},
                                      {"success", state->success ? "true" : "false"},
                                  });

            completion(state->success,
                       std::move(state->loadedChart),
                       state->error.isEmpty()
                           ? QObject::tr("Failed to parse chart data.")
                           : state->error);
        });
        worker->start();
    }
}

MainWindow::MainWindow(ChartController *chartCtrl,
                       SelectionController *selCtrl,
                       PlaybackController *playCtrl,
                       Skin *skin,
                       QWidget *parent)
    : QMainWindow(parent), d(new Private)
{
    Logger::info("MainWindow constructor called");

    d->chartController = chartCtrl;
    d->selectionController = selCtrl;
    d->playbackController = playCtrl;
    d->skin = skin;
    d->canvas = nullptr;
    d->rightDensityBar = nullptr;
    d->dockManager = nullptr;
    d->workspaceDock = nullptr;
    d->leftPanelDock = nullptr;
    d->previewDock = nullptr;
    d->notePanelDock = nullptr;
    d->timingToolsDock = nullptr;
    d->playbackSpeedToolsDock = nullptr;
    d->rangeToolsDock = nullptr;
    d->mirrorToolsDock = nullptr;
    d->curveToolsDock = nullptr;
    d->pluginToolsDock = nullptr;
    d->bpmPanelDock = nullptr;
    d->metaPanelDock = nullptr;
    d->notePanel = nullptr;
    d->pluginActionPanel = nullptr;
    d->bpmPanel = nullptr;
    d->metaPanel = nullptr;
    d->leftPanel = nullptr;
    d->undoAction = nullptr;
    d->redoAction = nullptr;
    d->paste288Action = nullptr;
    d->colorAction = nullptr;
    d->timelineDivisionColorAction = nullptr;
    d->timelineDivisionColorSettingsAction = nullptr;
    d->hyperfruitAction = nullptr;
    d->verticalFlipAction = nullptr;
    d->playAction = nullptr;
    d->speedActionGroup = nullptr;
    d->skinMenu = nullptr;
    d->noteSoundMenu = nullptr;
    d->helpMenu = nullptr;
    d->pluginsMenu = nullptr;
    d->pluginToolsMenu = nullptr;
    d->pluginPanelsMenu = nullptr;
    d->pluginToolModeAction = nullptr;
    d->pluginToolModeToolbarAction = nullptr;
    d->pluginManagerToolbarAction = nullptr;
    d->mainToolBar = nullptr;
    d->pluginToolBar = nullptr;
    d->languageMenu = nullptr;
    d->languageActionGroup = nullptr;
    d->notePanelAction = nullptr;
    d->bpmPanelAction = nullptr;
    d->metaPanelAction = nullptr;
    d->checkUpdatesAction = nullptr;
    d->aboutAction = nullptr;
    d->currentChartPath.clear();
    d->sourceChartPath.clear();
    d->workingChartPath.clear();
    d->isModified = false;
    d->autoSaveTimer = nullptr;
    d->pluginToolModePluginId.clear();

    setAcceptDrops(true);
    // Establish the palette before creating the widget tree. Applying a
    // global stylesheet afterwards recursively repolishes every dock widget
    // and also slows down each subsequently created floating window.
    applyApplicationPaletteFor(Settings::instance().backgroundColor());

    setupUi();
    createCentralArea();
    d->catchAnalysis = new CatchAnalysis::Service(d->chartController, this);
    auto *catchLegend = new QLabel(d->workspaceContainer);
    catchLegend->setObjectName(QStringLiteral("catchOverlayLegend"));
    catchLegend->setTextFormat(Qt::RichText);
    catchLegend->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    catchLegend->setWordWrap(true);
    catchLegend->setContentsMargins(10, 4, 10, 4);
    catchLegend->setBackgroundRole(QPalette::AlternateBase);
    catchLegend->setAutoFillBackground(true);
    d->workspaceContainer->layout()->addWidget(catchLegend);
    d->canvas->setCatchAnalysisService(d->catchAnalysis, catchLegend);
    connect(d->chartController, &ChartController::chartLoaded, this, [this] {
        d->playbackController->setLoopRange(0, 0, false);
    });
    d->commandRouter = new CommandRouter(this);
    connect(d->commandRouter, &CommandRouter::modifierReleased, d->canvas, [this](int key) {
        if (key == Qt::Key_Alt || key == Qt::Key_AltGr)
            d->canvas->resetModeCycleWheelGesture();
    });
    d->commandRouter->setScopePredicate([this](CommandRouter::Scope scope) {
        if (scope == CommandRouter::Scope::Curve)
            return d->canvas && d->canvas->isNoteChainModeActive();
        if (scope == CommandRouter::Scope::Plugin)
            return d->canvas && d->canvas->isPluginToolModeActive() && !d->canvas->isNoteChainModeActive();
        return true;
    });
    createMenus();
    setupAutoSaveTimer();
    d->recoverySnapshotTimer = new QTimer(this);
    d->recoverySnapshotTimer->setSingleShot(true);
    d->recoverySnapshotTimer->setInterval(750);
    connect(d->recoverySnapshotTimer, &QTimer::timeout,
            this, &MainWindow::flushRecoverySnapshot);
    d->statsRefreshTimer = new QTimer(this);
    d->statsRefreshTimer->setSingleShot(true);
    d->statsRefreshTimer->setInterval(120);
    connect(d->statsRefreshTimer, &QTimer::timeout, this, [this]()
            {
        refreshChartStatistics();
        saveEditorStats(d->editStatisticsChartPath, d->editStatistics);
    });
    d->statsWatcher = new QFutureWatcher<ChartStatistics>(this);
    connect(d->statsWatcher, &QFutureWatcher<ChartStatistics>::finished, this, [this]()
            {
        const bool resultIsCurrent = d->chartController &&
            d->chartController->isCurrent(d->statsFutureVersion,
                ChartChangeType::Notes | ChartChangeType::Timing);
        if (resultIsCurrent && d->statsPanel)
        {
            ChartStatistics displayStats = d->statsWatcher->result();
            displayStats.editTimeMs = d->editStatistics.editTimeMs;
            displayStats.editCount = d->editStatistics.editCount;
            displayStats.undoCount = d->editStatistics.undoCount;
            displayStats.redoCount = d->editStatistics.redoCount;
            displayStats.operationCounts = d->editStatistics.operationCounts;
            d->statsPanel->setStatistics(displayStats);
            if (d->detailedStatsDialog)
                d->detailedStatsDialog->setStatistics(displayStats);
        }

        const bool rerun = d->statsRefreshPending || !resultIsCurrent;
        d->statsRefreshPending = false;
        if (rerun)
        {
            // Re-enter through the debounce timer so a long analysis cannot
            // create a continuous stale-result/restart loop while the user is
            // still editing.
            if (d->statsRefreshTimer)
                d->statsRefreshTimer->start();
            else
                QTimer::singleShot(0, this, &MainWindow::refreshChartStatistics);
        }
    });

    connect(d->chartController, &ChartController::chartChanged, this, [this]()
            {
        if (d->pendingPluginRequestId != 0)
        {
            if (PluginManager *pm = activePluginManager())
                pm->cancelAsyncRequest(d->pendingPluginRequestId);
            d->pendingPluginRequestId = 0;
            ++d->pluginActionGeneration;
        }
        const bool userEdit = !d->isLoadingChart;
        if (userEdit)
        {
            d->isModified = true;
            if (d->editSessionTimer.isValid())
                d->editStatistics.editTimeMs += d->editSessionTimer.restart();
            ++d->editStatistics.editCount;
            const QString action = d->chartController->nextUndoActionText();
            if (!action.isEmpty())
                ++d->editStatistics.operationCounts[action];
        }
        if (userEdit)
        {
            persistRecoveryState();
            scheduleRecoverySnapshot();
            if (d->undoAction)
                d->undoAction->setEnabled(true);
            if (d->redoAction)
                d->redoAction->setEnabled(true);
            }
    });
    connect(d->chartController, &ChartController::chartChangeCommitted,
            this,
            [this](const ChartChange &change)
            {
        const bool notesChanged = change.affects(ChartChangeType::Notes);
        const bool timingChanged = change.affects(ChartChangeType::Timing);
        if (notesChanged || timingChanged)
        {
            RainRewardGenerator::instance().invalidate();
        }
        if (notesChanged && d->selectionController && d->chartController &&
            d->chartController->chart())
        {
            d->selectionController->setNotes(&(d->chartController->chart()->notes()),
                                             change.revision);
            d->selectionController->updateSelectionFromNotes(change.revision);
        }
        if (!d->isLoadingChart && d->statsRefreshTimer && (notesChanged || timingChanged))
            d->statsRefreshTimer->start();
    });
    connect(d->chartController, &ChartController::chartChangeCommitted,
            this,
            [this](const ChartChange &change)
            {
        if (!change.affects(ChartChangeType::Resources))
            return;
        // Resource reload is metadata-specific; note and BPM edits no longer
        // pay for path resolution or filesystem checks.
        if (!d->isLoadingChart && d->chartController && d->chartController->chart() &&
            d->playbackController && d->playbackController->audioPlayer())
        {
            const MetaData &meta = d->chartController->chart()->meta();
            const QString chartPath = d->workingChartPath.isEmpty()
                                          ? (d->chartController->chartFilePath())
                                          : d->workingChartPath;

            if (meta.audioFile != d->lastLoadedAudioFile)
            {
                d->lastLoadedAudioFile = meta.audioFile;
                if (!chartPath.isEmpty() && !meta.audioFile.isEmpty())
                {
                    const QString chartDir = QFileInfo(chartPath).absolutePath();
                    const QString explicitAudioSource = d->chartController->chart()->audioSourceFullPath();
                    const QString audioPath = explicitAudioSource.isEmpty()
                                                  ? QDir(chartDir).filePath(meta.audioFile)
                                                  : explicitAudioSource;
                    if (QFile::exists(audioPath))
                    {
                        d->playbackController->audioPlayer()->load(audioPath);
                        updatePlaybackAvailability(d->playbackController->audioPlayer()->canPlay());
                        Logger::info(QString("metaDataChanged - Reloaded audio: %1").arg(audioPath));
                    }
                }
            }

            // 使用解析后的绝对路径比较，避免跨目录同名背景漏检。
            const QString resolvedBg = resolvedChartResourcePath(chartPath, meta.backgroundFile);
            if (resolvedBg != d->lastLoadedBackgroundFile)
            {
                d->lastLoadedBackgroundFile = resolvedBg;
                if (d->canvas)
                    d->canvas->refreshBackground();
            }
        }
    });
    connect(d->chartController, &ChartController::errorOccurred, this, [this](const QString &msg)
            {
        statusBar()->showMessage(msg, 3000);
        Logger::error("ChartController error: " + msg); });
    connect(d->playbackController, &PlaybackController::errorOccurred, this, [this](const QString &msg)
            {
        statusBar()->showMessage(msg, 3000);
        Logger::error("PlaybackController error: " + msg); });
    if (d->playbackController && d->playbackController->audioPlayer())
    {
        connect(d->playbackController->audioPlayer(),
                &AudioPlayer::errorOccurred,
                this,
                [this](const QString &error)
                {
                    updatePlaybackAvailability(false);
                    statusBar()->showMessage(error, 5000);
                    QMessageBox::warning(this, tr("Audio Load Error"), error);
                });
        connect(d->playbackController->audioPlayer(),
                &AudioPlayer::loadingStateChanged,
                this,
                [this](AudioPlayer::LoadingState state)
                {
                    updatePlaybackAvailability(state == AudioPlayer::LoadingState::Loaded);
                });
        updatePlaybackAvailability(d->playbackController->audioPlayer()->canPlay());
    }
    connect(d->playbackController, &PlaybackController::speedChanged, this, [this](double speed)
            {
        Settings::instance().setPlaybackSpeed(speed);
        if (d->speedActionGroup)
        {
            const QSignalBlocker blocker(d->speedActionGroup);
            d->speedActionGroup->setExclusive(false);
            for (QAction *action : d->speedActionGroup->actions())
            {
                const double actionSpeed = action->data().toDouble();
                action->setChecked(qAbs(actionSpeed - speed) < 0.0001);
            }
            d->speedActionGroup->setExclusive(true);
        } });
    d->playbackController->setSpeed(Settings::instance().playbackSpeed());
    connect(d->leftPanel, &LeftPanel::pluginQuickActionTriggered, this, &MainWindow::triggerPluginQuickAction);
    QTimer::singleShot(0, this, [this]()
                       {
        if (PluginManager *pm = activePluginManager())
        {
            connect(pm, &PluginManager::pluginsChanged, this, [this, pm]()
                    {
                        refreshPluginUiExtensions();

                        if (!d->chartController)
                            return;
                        const QString chartPath = d->chartController->chartFilePath().trimmed();
                        if (chartPath.isEmpty())
                            return;

                        // After plugin reload, replay chart context so stateful plugins
                        // can rebuild their runtime actions/panels consistently.
                        pm->notifyChartLoaded(chartPath);
                        pm->notifyChartChanged();
                        refreshPluginUiExtensions();
                    });
            refreshPluginUiExtensions();
        } });
    QTimer::singleShot(0, this, [this]()
                       { tryRecoverPreviousSession(); });

    d->reviewWorkspace = new CceReview::ReviewWorkspace(d->chartController, d->selectionController,
                                                       d->canvas, this);
    d->reviewWorkspace->installMenus(d->commandRouter,d->mainToolBar);
    if (auto *inspector = qobject_cast<CceReviewUi::NoteInspector *>(d->reviewWorkspace->inspector()))
        inspector->setCatchAnalysisService(d->catchAnalysis);
    d->reviewWorkspace->installCommentSources(d->bpmPanel, d->metaPanel);
    connect(d->reviewWorkspace, &CceReview::ReviewWorkspace::statusMessage, this,
            [this](const QString &message) { statusBar()->showMessage(message, 10000); });
    connect(d->reviewWorkspace,&CceReview::ReviewWorkspace::projectOpened,this,[this](const QString &path) {
        ++d->documentGeneration;
        if(d->recoverySnapshotTimer)d->recoverySnapshotTimer->stop();
        d->workingChartPath.clear();d->sourceChartPath.clear();d->currentChartPath=path;d->isModified=false;
        d->editStatisticsChartPath.clear();
        d->editSessionTimer.invalidate();
        d->canvas->setSourceChartPath({});
    });
    if (auto *statsLayout = qobject_cast<QVBoxLayout *>(d->statsPanel->layout()))
        statsLayout->addWidget(d->reviewWorkspace->inspector());
    if (d->floatingToolWindowsEnabled)
        configureCompactToolDock(d->statsToolsDock);
    if (auto *metaLayout = qobject_cast<QVBoxLayout *>(d->metaPanel->layout()))
        metaLayout->insertWidget(qMax(0, metaLayout->count() - 1),
                                 d->reviewWorkspace->createExportConfiguration(d->metaPanel));
    configureClassicSidebars();
    if (!d->floatingToolWindowsEnabled)
        restoreClassicLayoutState();
    applySidebarTheme();
    Logger::info("MainWindow constructor finished");
}

MainWindow::~MainWindow()
{
    saveDockLayout();
    delete d->reviewWorkspace;
    d->reviewWorkspace = nullptr;
    if (d->pendingPluginRequestId != 0)
    {
        if (PluginManager *pm = activePluginManager())
            pm->cancelAsyncRequest(d->pendingPluginRequestId);
        d->pendingPluginRequestId = 0;
    }
    // Private is deleted before QObject tears down child objects. Destroy the
    // watcher explicitly so a background completion cannot deliver a lambda
    // that reads Private during that gap. The worker owns only its Chart
    // snapshot and may finish independently.
    delete d->statsWatcher;
    d->statsWatcher = nullptr;
    if (d->editSessionTimer.isValid())
        d->editStatistics.editTimeMs += d->editSessionTimer.elapsed();
    saveEditorStats(d->editStatisticsChartPath, d->editStatistics);
    clearWorkingCopySession(true);
    closePluginPanels();
    if (d->dockManager)
    {
        // Destroy ADS while Private is still alive: floating dock destruction
        // emits signals whose handlers update the plugin dock registry.
        delete d->dockManager;
        d->dockManager = nullptr;
    }
    delete d->skin;
    delete d;
    Logger::info("MainWindow destroyed");
}

void MainWindow::setupUi()
{
    setWindowTitle(tr("Catch Chart Editor"));
    resize(1200, 800);
    const QByteArray geometry = Settings::instance().mainWindowGeometry();
    if (!geometry.isEmpty() && !restoreGeometry(geometry))
        Logger::warn("Failed to restore main window geometry; using defaults.");
    Logger::debug("MainWindow UI setup completed");
}

void MainWindow::createMenus()
{
    Logger::debug("Creating menus...");
    menuBar()->clear();
    d->commandRouter->clear();
    if (d->languageActionGroup)
    {
        delete d->languageActionGroup;
        d->languageActionGroup = nullptr;
    }
    if (d->speedActionGroup)
    {
        delete d->speedActionGroup;
        d->speedActionGroup = nullptr;
    }

    createFileMenu();
    createEditMenu();
    createViewMenu();
    if(d->reviewWorkspace)d->reviewWorkspace->installMenus(d->commandRouter,d->mainToolBar);
    createSettingsMenu();
    createPlaybackMenu();
    createToolsAndPluginsMenus();
    createHelpMenu();
    registerCanvasCommands();
    configureClassicSidebars();

    Logger::debug("Menus created");
}

void MainWindow::createFileMenu()
{
    QMenu *fileMenu = menuBar()->addMenu(tr("&File"));
    QAction *newAction = fileMenu->addAction(tr("&New Chart..."), this, &MainWindow::newChart);
    registerShortcutAction(newAction, "file.new_chart", QKeySequence::New);
    fileMenu->addSeparator();
    QAction *openAction = fileMenu->addAction(tr("&Open Chart..."), this, &MainWindow::openChart);
    registerShortcutAction(openAction, "file.open_chart", QKeySequence::Open);
    QAction *openFolderAction = fileMenu->addAction(tr("Open &Folder..."), this, &MainWindow::openFolder);
    QAction *openImportedAction = fileMenu->addAction(tr("Open &Imported Charts..."), this, &MainWindow::openImportedLibrary);
    registerShortcutAction(openImportedAction, "file.open_imported_charts", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    d->reloadChartAction = fileMenu->addAction(tr("&Reload Chart"), this, &MainWindow::reloadChart);
    registerShortcutAction(d->reloadChartAction, "file.reload_chart", QKeySequence(Qt::Key_F5));
    d->reloadChartAction->setEnabled(false);
    QAction *saveAction = fileMenu->addAction(tr("&Save"), this, &MainWindow::saveChart);
    registerShortcutAction(saveAction, "file.save", QKeySequence::Save);
    QAction *saveAsAction = fileMenu->addAction(tr("Save &As..."), this, &MainWindow::saveChartAs);
    fileMenu->addSeparator();
    QAction *exportAction = fileMenu->addAction(tr("&Export .mcz..."), this, &MainWindow::exportMcz);
    QAction *exportPureAction = fileMenu->addAction(tr("Export .mcz (&Pure)..."), this, &MainWindow::exportMczPure);
    QAction *mergeAction = fileMenu->addAction(tr("Merge Charts..."), this, &MainWindow::mergeCharts);
    registerShortcutAction(mergeAction, "file.merge_charts", {});
    fileMenu->addSeparator();
    QAction *switchDifficultyAction = fileMenu->addAction(tr("Switch &Difficulty..."), this, &MainWindow::switchDifficulty);
    fileMenu->addSeparator();
    QAction *exitAction = fileMenu->addAction(tr("E&xit"), this, &QWidget::close);
    registerShortcutAction(exitAction, "file.exit", QKeySequence::Quit);
}

void MainWindow::createEditMenu()
{
    QMenu *editMenu = menuBar()->addMenu(tr("&Edit"));
    d->undoAction = editMenu->addAction(tr("&Undo"), this, &MainWindow::undo);
    registerShortcutAction(d->undoAction, "edit.undo", QKeySequence::Undo);
    d->undoAction->setEnabled(true);
    d->redoAction = editMenu->addAction(tr("&Redo"), this, &MainWindow::redo);
    registerShortcutAction(d->redoAction, "edit.redo", QKeySequence::Redo);
    d->redoAction->setEnabled(true);
    editMenu->addSeparator();
    QAction *copyAction = editMenu->addAction(tr("&Copy"));
    connect(copyAction, &QAction::triggered, d->canvas, &ChartCanvas::handleCopy);
    registerShortcutAction(copyAction, "edit.copy", QKeySequence::Copy);
    QAction *pasteAction = editMenu->addAction(tr("&Paste"), d->canvas, &ChartCanvas::paste);
    registerShortcutAction(pasteAction, "edit.paste", QKeySequence::Paste);
    editMenu->addSeparator();
    d->deleteAction = editMenu->addAction(tr("&Delete"));
    registerShortcutAction(d->deleteAction, "edit.delete", QKeySequence::Delete);
    connect(d->deleteAction, &QAction::triggered, this, [this]()
            {
        if (d->canvas && d->canvas->isNoteChainEditingMode() && d->canvas->noteChainEditor() &&
            d->canvas->noteChainEditor()->hasSelectedItems()) {
            d->canvas->noteChainEditor()->setHostContext(d->canvas->pluginCanvasActionContext());
            d->canvas->noteChainEditor()->deleteSelected();
            d->canvas->update();
            Logger::debug("Deleted native Note Chain selection via menu shortcut");
            return;
        }
        if (d->canvas && d->canvas->triggerPluginDeleteSelection()) {
            Logger::debug("Deleted plugin selection via menu");
            return;
        }
        if (d->selectionController && !d->selectionController->selectedIndices().isEmpty()) {
            QSet<int> selected = d->selectionController->selectedIndices();
            const auto& notes = d->chartController->chart()->notes();
            QList<int> sorted = selected.values();
            std::sort(sorted.begin(), sorted.end(), std::greater<int>());
            QVector<Note> notesToDelete;
            for (int idx : sorted) {
                if (idx >= 0 && idx < notes.size()) {
                    notesToDelete.append(notes[idx]);
                }
            }
            if (!notesToDelete.isEmpty()) {
                d->chartController->removeNotes(notesToDelete);
            }
            d->selectionController->clearSelection();
            Logger::debug("Deleted selected notes via menu");
         } });

    // Cycling the Note editor's five modes must use the radio buttons' existing
    // signal path, including native curve/anchor mode transitions. CommandRouter
    // also reaches detached ADS panels and suppresses dialog/input activation.
    editMenu->addSeparator();
    QAction *previousModeAction = editMenu->addAction(tr("Previous Edit Mode"), this,
        [this, editMenu]() { cycleNoteEditMode(-1, editMenu); });
    previousModeAction->setAutoRepeat(false);
    registerShortcutAction(previousModeAction, "edit.previous_mode", QKeySequence(Qt::ALT | Qt::Key_Up));
    QAction *nextModeAction = editMenu->addAction(tr("Next Edit Mode"), this,
        [this, editMenu]() { cycleNoteEditMode(1, editMenu); });
    nextModeAction->setAutoRepeat(false);
    registerShortcutAction(nextModeAction, "edit.next_mode", QKeySequence(Qt::ALT | Qt::Key_Down));

    // Explicit paste timing mode is available in the Edit and canvas menus.
    editMenu->addSeparator();
    if (!d->paste288Action)
    {
        d->paste288Action = new QAction(this);
        d->paste288Action->setObjectName(QStringLiteral("action.paste_quantize_288"));
        d->paste288Action->setCheckable(true);
        connect(d->paste288Action, &QAction::toggled, this, &MainWindow::togglePaste288Division);
    }
    d->paste288Action->setText(tr("Quantize Paste to 1/288"));
    d->paste288Action->setToolTip(
        tr("Round pasted Normal/Rain note start and end beats to 1/288 and store denominator 288."));
    {
        const QSignalBlocker blocker(d->paste288Action);
        d->paste288Action->setChecked(Settings::instance().pasteUse288Division());
    }
    editMenu->addAction(d->paste288Action);
}

void MainWindow::createViewMenu()
{
    QMenu *viewMenu = menuBar()->addMenu(tr("&View"));
    auto *analysisAction = viewMenu->addAction(tr("Analysis Editor…"));
    analysisAction->setObjectName(QStringLiteral("action.analysis_editor"));
    connect(analysisAction, &QAction::triggered, this, [this] {
        if (!d->analysisEditor) d->analysisEditor = new AnalysisEditor(d->chartController, d->selectionController,
            d->playbackController, d->canvas, d->notePanel->longRangeSelector(), this);
        d->analysisEditor->show(); d->analysisEditor->raise(); d->analysisEditor->activateWindow();
    });
    viewMenu->addSeparator();
    if (d->dockManager)
    {
        if (!d->floatingToolWindowsAction)
        {
            d->floatingToolWindowsAction = new QAction(this);
            d->floatingToolWindowsAction->setObjectName("view.floatingWindows");
            d->floatingToolWindowsAction->setCheckable(true);
            connect(d->floatingToolWindowsAction, &QAction::toggled, this,
                    [this](bool enabled) { setFloatingToolWindowsEnabled(enabled); });
        }
        d->floatingToolWindowsAction->setText(tr("Enable Floating Windows"));
        {
            const QSignalBlocker blocker(d->floatingToolWindowsAction);
            d->floatingToolWindowsAction->setChecked(d->floatingToolWindowsEnabled);
        }
        viewMenu->addAction(d->floatingToolWindowsAction);
        d->panelsMenu = viewMenu->addMenu(tr("Panels"));
        d->panelsMenu->setObjectName(QStringLiteral("menu.panels"));
        QAction *showWorkspaceAction = d->panelsMenu->addAction(
            tr("Show Main Editor"), this, [this]()
            {
                ensureWorkspaceDockVisible();
                showDockPanel(d->workspaceDock);
            });
        showWorkspaceAction->setObjectName(QStringLiteral("action.show_main_editor"));
        QAction *reopenPanelsAction = d->panelsMenu->addAction(
            tr("Reopen All Closed Panels"), this, [this]()
            {
                ensureWorkspaceDockVisible();
                const QList<ads::CDockWidget *> docks = {
                    d->leftPanelDock, d->previewDock, d->notePanelDock,
                    d->timingToolsDock, d->playbackSpeedToolsDock,
                    d->rangeToolsDock, d->mirrorToolsDock,
                    d->curveToolsDock, d->pluginToolsDock,
                    d->bpmPanelDock, d->metaPanelDock, d->statsToolsDock};
                for (ads::CDockWidget *dock : docks)
                {
                    if (dock && dock->isClosed())
                        dock->toggleView(true);
                }
                statusBar()->showMessage(tr("Closed panels reopened."), 2000);
            });
        reopenPanelsAction->setObjectName(QStringLiteral("action.reopen_closed_panels"));
        d->panelsMenu->addSeparator();
        const QList<ads::CDockWidget *> docks = {
            d->leftPanelDock, d->previewDock, d->notePanelDock,
            d->timingToolsDock, d->playbackSpeedToolsDock,
            d->rangeToolsDock, d->mirrorToolsDock,
            d->curveToolsDock, d->pluginToolsDock,
            d->bpmPanelDock, d->metaPanelDock, d->statsToolsDock};
        for (ads::CDockWidget *dock : docks)
        {
            if (dock)
                d->panelsMenu->addAction(dock->toggleViewAction());
        }
        d->panelsMenu->addSeparator();
        QAction *resetPanelsAction = d->panelsMenu->addAction(
            tr("Reset Panel Layout"), this, &MainWindow::resetDockLayout);
        resetPanelsAction->setObjectName(QStringLiteral("action.reset_panel_layout"));

        if (!d->panelsToolbarAction)
        {
            d->panelsToolbarAction = new QAction(this);
            d->panelsToolbarAction->setObjectName(QStringLiteral("action.panels"));
        }
        d->panelsToolbarAction->setText(tr("Panels"));
        d->panelsToolbarAction->setToolTip(
            tr("Open or restore panels and the main editor"));
        d->panelsToolbarAction->setMenu(d->panelsMenu);
        updateToolDockActionVisibility();
        viewMenu->addSeparator();
        if (!d->moveViewAction)
        {
            d->moveViewAction = new QAction(this);
            d->moveViewAction->setObjectName(QStringLiteral("action.move_view"));
            connect(d->moveViewAction, &QAction::triggered, this, &MainWindow::moveView);
        }
        d->moveViewAction->setText(tr("Move View..."));
        if (!d->resetViewLocationAction)
        {
            d->resetViewLocationAction = new QAction(this);
            d->resetViewLocationAction->setObjectName(
                QStringLiteral("action.reset_view_location"));
            connect(d->resetViewLocationAction, &QAction::triggered,
                    this, &MainWindow::resetViewLocation);
        }
        d->resetViewLocationAction->setText(tr("Reset View Location"));
        viewMenu->addAction(d->moveViewAction);
        viewMenu->addAction(d->resetViewLocationAction);
        updateToolDockActionVisibility();
        viewMenu->addSeparator();
    }
    d->colorAction = viewMenu->addAction(tr("&Color Notes"));
    d->colorAction->setCheckable(true);
    d->colorAction->setChecked(Settings::instance().colorNoteEnabled());
    connect(d->colorAction, &QAction::toggled, this, &MainWindow::toggleColorMode);
    d->timelineDivisionColorAction = viewMenu->addAction(tr("Color Timeline Divisions"));
    d->timelineDivisionColorAction->setCheckable(true);
    d->timelineDivisionColorAction->setChecked(Settings::instance().timelineDivisionColorEnabled());
    connect(d->timelineDivisionColorAction, &QAction::toggled, this, &MainWindow::toggleTimelineDivisionColorMode);
    d->timelineDivisionColorSettingsAction = viewMenu->addAction(tr("Timeline Division Color Advanced Settings..."));
    connect(d->timelineDivisionColorSettingsAction, &QAction::triggered, this, &MainWindow::openTimelineDivisionColorSettings);
    d->hyperfruitAction = viewMenu->addAction(tr("&Hyperfruit Outline"));
    d->hyperfruitAction->setCheckable(true);
    d->hyperfruitAction->setChecked(Settings::instance().hyperfruitOutlineEnabled());
    connect(d->hyperfruitAction, &QAction::toggled, this, &MainWindow::toggleHyperfruitMode);
    d->rainRewardPreviewAction = viewMenu->addAction(tr("Rain Reward Preview"));
    d->rainRewardPreviewAction->setCheckable(true);
    d->rainRewardPreviewAction->setChecked(Settings::instance().rainRewardPreviewEnabled());
    connect(d->rainRewardPreviewAction, &QAction::toggled, this, &MainWindow::toggleRainRewardPreview);
    d->verticalFlipAction = viewMenu->addAction(tr("&Vertical Flip"));
    d->verticalFlipAction->setCheckable(true);
    d->verticalFlipAction->setChecked(Settings::instance().verticalFlip());
    connect(d->verticalFlipAction, &QAction::toggled, this, &MainWindow::toggleVerticalFlip);

    // Background image toggle.
    QAction *spectrumAction = viewMenu->addAction(tr("Show Spectrum Overlay"));
    spectrumAction->setObjectName(QStringLiteral("action.spectrum_overlay"));
    spectrumAction->setCheckable(true);
    spectrumAction->setChecked(Settings::instance().spectrumOverlayEnabled());
    connect(spectrumAction, &QAction::toggled, this, [this](bool enabled) {
        Settings::instance().setSpectrumOverlayEnabled(enabled);
        if (d->canvas)
            d->canvas->setSpectrumOverlayEnabled(enabled);
    });
    auto *toleranceAction = viewMenu->addAction(tr("Catch Tolerance Overlay"));
    toleranceAction->setObjectName(QStringLiteral("action.catch_tolerance_overlay"));
    toleranceAction->setCheckable(true);
    toleranceAction->setChecked(d->catchAnalysis->display().overlay);
    connect(toleranceAction, &QAction::toggled, this, [this](bool enabled) {
        auto display = d->catchAnalysis->display();
        display.overlay = enabled;
        d->catchAnalysis->setOptions(d->catchAnalysis->config(), display);
    });
    QAction *bgImageAction = viewMenu->addAction(tr("Show Background Image"));
    bgImageAction->setCheckable(true);
    bgImageAction->setChecked(Settings::instance().backgroundImageEnabled());
    connect(bgImageAction, &QAction::toggled, this, [this](bool on)
            {
    Settings::instance().setBackgroundImageEnabled(on);
    if (d->canvas) d->canvas->refreshBackground(); });
    QAction *bgBrightnessAction = viewMenu->addAction(tr("Background Image Brightness..."));
    connect(bgBrightnessAction, &QAction::triggered, this, [this]()
            {
    bool ok = false;
    const int current = Settings::instance().backgroundImageBrightness();
    const int brightness = QInputDialog::getInt(
        this,
        tr("Background Image Brightness"),
        tr("Brightness (%):"),
        current,
        0,
        200,
        5,
        &ok);
    if (!ok)
        return;

    Settings::instance().setBackgroundImageBrightness(brightness);
    if (d->canvas)
        d->canvas->refreshBackground();
    statusBar()->showMessage(tr("Background image brightness: %1%").arg(brightness), 2000); });

    QMenu *bgColorMenu = viewMenu->addMenu(tr("Background Color"));
    bgColorMenu->addAction(tr("Black"), [this]()
                           {
    // Use a softer dark tone to keep UI readable and avoid pure-black harshness.
    Settings::instance().setBackgroundColor(QColor(24, 26, 30));
    applySidebarTheme();
    if (d->canvas) d->canvas->refreshBackground(); });
    bgColorMenu->addAction(tr("White"), [this]()
                           {
    Settings::instance().setBackgroundColor(Qt::white);
    applySidebarTheme();
    if (d->canvas) d->canvas->refreshBackground(); });
    bgColorMenu->addAction(tr("Gray"), [this]()
                           {
    Settings::instance().setBackgroundColor(QColor(40, 40, 40));
    applySidebarTheme();
    if (d->canvas) d->canvas->refreshBackground(); });
    bgColorMenu->addAction(tr("Custom..."), [this]()
                           {
    const QColor current = Settings::instance().backgroundColor();
    const QColor picked = QColorDialog::getColor(current, this, tr("Select Background Color"));
    if (!picked.isValid())
        return;
    Settings::instance().setBackgroundColor(picked);
    applySidebarTheme();
    if (d->canvas) d->canvas->refreshBackground(); });
}

void MainWindow::createSettingsMenu()
{
    QMenu *settingsMenu = menuBar()->addMenu(tr("&Settings"));
    d->noteSizeAction = settingsMenu->addAction(tr("Note Size..."));
    connect(d->noteSizeAction, &QAction::triggered, this, &MainWindow::adjustNoteSize);
    d->calibrateSkinAction = settingsMenu->addAction(tr("Calibrate Skin..."));
    connect(d->calibrateSkinAction, &QAction::triggered, this, &MainWindow::calibrateSkin);
    d->outlineAction = settingsMenu->addAction(tr("Outline Settings..."));
    connect(d->outlineAction, &QAction::triggered, this, &MainWindow::configureOutline);
    auto *catchAnalysisAction = settingsMenu->addAction(tr("Catch Analysis…"));
    catchAnalysisAction->setObjectName(QStringLiteral("action.catch_analysis_settings"));
    connect(catchAnalysisAction, &QAction::triggered, this, [this] {
        editCatchAnalysisOptions(this, *d->catchAnalysis, d->chartController->chart()->meta().speed);
    });
    QAction *hyperfruitJudgeAction = settingsMenu->addAction(tr("Hyperfruit Judge..."));
    hyperfruitJudgeAction->setObjectName(QStringLiteral("hyperfruitJudgeAction"));
    connect(hyperfruitJudgeAction, &QAction::triggered, this, &MainWindow::configureHyperfruitJudge);
    QAction *referenceLineAction = settingsMenu->addAction(tr("Reference Line Height..."));
    referenceLineAction->setObjectName(QStringLiteral("referenceLineHeightAction"));
    connect(referenceLineAction, &QAction::triggered, this, &MainWindow::adjustReferenceLineHeight);
    QAction *audioVolumesAction = settingsMenu->addAction(tr("Audio Volume..."));
    audioVolumesAction->setObjectName(QStringLiteral("audioVolumesAction"));
    connect(audioVolumesAction, &QAction::triggered, this, &MainWindow::adjustAudioVolumes);
    QAction *sessionSettingsAction = settingsMenu->addAction(tr("Session Settings..."));
    connect(sessionSettingsAction, &QAction::triggered, this, &MainWindow::openSessionSettings);
    settingsMenu->addSeparator();
    d->skinMenu = settingsMenu->addMenu(tr("&Skin"));
    populateSkinMenu();
    d->noteSoundMenu = settingsMenu->addMenu(tr("Note &Sound"));
    populateNoteSoundMenu();
    settingsMenu->addSeparator();
    QAction *shortcutSettingsAction = settingsMenu->addAction(tr("Keyboard Shortcuts..."));
    connect(shortcutSettingsAction, &QAction::triggered, this, &MainWindow::configureShortcuts);
    settingsMenu->addSeparator();
    d->languageMenu = settingsMenu->addMenu(tr("Language"));
    d->languageActionGroup = new QActionGroup(this);
    d->languageActionGroup->setExclusive(true);

    const QString currentLanguage = Settings::instance().language();
    const auto langs = Translator::instance().availableLanguages();
    for (auto it = langs.cbegin(); it != langs.cend(); ++it)
    {
        QAction *act = d->languageMenu->addAction(it.value());
        act->setCheckable(true);
        act->setData(it.key());
        act->setActionGroup(d->languageActionGroup);
        act->setChecked(it.key() == currentLanguage);
        connect(act, &QAction::triggered, this, &MainWindow::changeLanguage);
    }
    settingsMenu->addSeparator();
    QAction *settingsTransferAction = settingsMenu->addAction(tr("Settings Backup and Transfer..."));
    connect(settingsTransferAction, &QAction::triggered, this,
            &MainWindow::openSettingsTransfer);
}

void MainWindow::createPlaybackMenu()
{
    QMenu *playMenu = menuBar()->addMenu(tr("&Playback"));
    d->playAction = playMenu->addAction(tr("&Play/Pause"), this, &MainWindow::togglePlayback);
    d->playAction->setEnabled(d->audioPlaybackReady);
    registerShortcutAction(d->playAction, "playback.play_pause", QKeySequence(Qt::Key_Space));

    playMenu->addSeparator();
    QMenu *speedMenu = playMenu->addMenu(tr("&Speed"));
    d->speedActionGroup = new QActionGroup(this);
    d->speedActionGroup->setExclusive(true);
    for (double sp : {0.25, 0.5, 0.75, 1.0, 1.5, 2.0})
    {
        QAction *act = speedMenu->addAction(tr("%1x").arg(sp), [this, sp]()
                                            {
            d->playbackController->setSpeed(sp);
            Logger::info(QString("Playback speed set to %1x").arg(sp)); });
        act->setCheckable(true);
        act->setData(sp);
        act->setActionGroup(d->speedActionGroup);
        act->setChecked(qFuzzyCompare(sp, Settings::instance().playbackSpeed()));
    }
    QMenu *fpsCapMenu = playMenu->addMenu(tr("Playback FPS Cap"));
    QActionGroup *fpsCapGroup = new QActionGroup(this);
    fpsCapGroup->setExclusive(true);
    const QList<QPair<QString, int>> fpsCapOptions = {
        {tr("Lock 60 FPS"), 60},
        {tr("Lock 90 FPS"), 90},
        {tr("Lock 120 FPS"), 120},
        {tr("Match Display Refresh Rate"), 0},
    };
    const int currentFpsCap = Settings::instance().playbackFrameRateCap();
    for (const auto &option : fpsCapOptions)
    {
        QAction *capAction = fpsCapMenu->addAction(option.first);
        capAction->setCheckable(true);
        capAction->setData(option.second);
        capAction->setActionGroup(fpsCapGroup);
        capAction->setChecked(option.second == currentFpsCap);
        connect(capAction, &QAction::triggered, this, [this, capAction]()
                {
                    const int fpsCap = capAction->data().toInt();
                    Settings::instance().setPlaybackFrameRateCap(fpsCap);
                    if (d->playbackController)
                        d->playbackController->setFrameRateCap(fpsCap);
                    const QString capText = (fpsCap <= 0) ? tr("Match Display Refresh Rate") : QString::number(fpsCap);
                    statusBar()->showMessage(tr("Playback FPS cap: %1").arg(capText), 2000); });
    }
}

void MainWindow::createToolsAndPluginsMenus()
{
    QMenu *toolsMenu = menuBar()->addMenu(tr("&Tools"));
    d->pluginsMenu = menuBar()->addMenu(tr("&Plugins"));
    QAction *pluginManagerAction = d->pluginsMenu->addAction(tr("&Plugin Manager..."));
    connect(pluginManagerAction, &QAction::triggered, this, &MainWindow::openPluginManager);
    d->pluginToolsMenu = d->pluginsMenu->addMenu(tr("Plugin &Actions"));
    connect(d->pluginToolsMenu, &QMenu::aboutToShow, this, &MainWindow::populatePluginToolsMenu);
    d->pluginPanelsMenu = d->pluginsMenu->addMenu(tr("Plugin &Panels"));
    connect(d->pluginPanelsMenu, &QMenu::aboutToShow, this, &MainWindow::populatePluginPanelsMenu);
    d->pluginToolModeAction = d->pluginsMenu->addAction(tr("Curve Edit Tool"));
    d->pluginToolModeAction->setCheckable(true);
    d->pluginToolModeAction->setEnabled(true);
    connect(d->pluginToolModeAction, &QAction::toggled, this, [this](bool checked) {
        if (d->canvas) {
            d->canvas->setNoteChainModeActive(checked);
            d->canvas->setMode(checked ? ChartCanvas::AnchorPlace : ChartCanvas::PlaceNote);
        }
        if (d->notePanel) {
            d->notePanel->setNoteChainControlsVisible(checked);
            d->notePanel->setModeFromHost(checked ? NoteEditPanel::PlaceAnchorMode
                                                  : NoteEditPanel::PlaceNoteMode);
            if (checked && d->canvas && d->canvas->noteChainEditor()) {
                auto *ed = d->canvas->noteChainEditor();
                d->notePanel->syncNoteChainControlsFromEditor(ed->state().anchorPlacementEnabled(),
                    ed->state().curveVisible(),
                    ed->state().activeLinkShape() == "polyline",
                    ed->state().noteCurveSnapEnabled(),
                    ed->state().selectionTargetEnabled("anchors"),
                    ed->state().selectionTargetEnabled("segments"),
                    ed->state().selectionTargetEnabled("notes"));
            }
        }
        if (checked)
        {
            showEditorPanel(d->notePanel);
            showDockPanel(d->curveToolsDock);
        }
        else if (d->curveToolsDock)
        {
            d->curveToolsDock->toggleView(false);
        }
        if (d->pluginToolModeToolbarAction) { const QSignalBlocker b(d->pluginToolModeToolbarAction); d->pluginToolModeToolbarAction->setChecked(checked); }
        if (d->curvePanelAction) { const QSignalBlocker b(d->curvePanelAction); d->curvePanelAction->setChecked(checked); }
    });
    QAction *exportCurveStyleAction = d->pluginsMenu->addAction(tr("Export Curve Style..."));
    connect(exportCurveStyleAction, &QAction::triggered, this, [this]() {
        if (!d->canvas) return;
        if (!d->canvas->isNoteChainModeActive()) {
            if (d->pluginToolModeAction) d->pluginToolModeAction->setChecked(true);
            else d->canvas->setNoteChainModeActive(true);
        }
        auto *editor = d->canvas->noteChainEditor();
        if (!editor) return;
        const QString path = QFileDialog::getSaveFileName(
            this, tr("Export Curve Style"), Settings::instance().lastOpenPath(),
            tr("Curve Style (*.curve_style.json);;JSON Files (*.json)"));
        if (path.isEmpty()) return;
        QString error;
        if (!editor->exportStylePreset(path, &error))
            QMessageBox::warning(this, tr("Export Curve Style"), error);
    });
    QAction *importCurveStyleAction = d->pluginsMenu->addAction(tr("Import Curve Style..."));
    connect(importCurveStyleAction, &QAction::triggered, this, [this]() {
        if (!d->canvas) return;
        if (!d->canvas->isNoteChainModeActive()) {
            if (d->pluginToolModeAction) d->pluginToolModeAction->setChecked(true);
            else d->canvas->setNoteChainModeActive(true);
        }
        auto *editor = d->canvas->noteChainEditor();
        if (!editor) return;
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Import Curve Style"), Settings::instance().lastOpenPath(),
            tr("Curve Style (*.curve_style.json *.json);;All Files (*.*)"));
        if (path.isEmpty()) return;
        QString error;
        if (!editor->importStylePreset(path, &error))
            QMessageBox::warning(this, tr("Import Curve Style"), error);
    });

    QMenu *overlayMenu = d->pluginsMenu->addMenu(tr("Plugin Overlay Elements"));
    auto addOverlayToggle = [this, overlayMenu](const QString &key, const QString &label, bool defaultValue)
    {
        QAction *act = overlayMenu->addAction(label);
        act->setCheckable(true);
        act->setChecked(defaultValue);
        connect(act, &QAction::toggled, this, [this, key](bool on)
                {
            if (!d->canvas)
                return;
            QVariantMap toggles;
            toggles.insert(key, on);
            d->canvas->setPluginOverlayToggles(toggles); });
    };
    addOverlayToggle("overlay_enabled", tr("Enable Overlay"), true);
    addOverlayToggle("preview", tr("Preview Notes"), true);
    addOverlayToggle("control_points", tr("Control Points"), true);
    addOverlayToggle("handles", tr("Handles"), true);
    addOverlayToggle("sample_points", tr("Sample Points"), true);
    addOverlayToggle("labels", tr("Labels"), true);

    d->pluginsMenu->addSeparator();
    QAction *gridAction = toolsMenu->addAction(tr("&Grid Settings..."), d->canvas, &ChartCanvas::showGridSettings);
    toolsMenu->addSeparator();
    QAction *logSettingsAction = toolsMenu->addAction(tr("&Log Settings..."));
    connect(logSettingsAction, &QAction::triggered, this, &MainWindow::openLogSettings);
    QAction *exportDiagAction = toolsMenu->addAction(tr("&Export Diagnostics Report..."));
    connect(exportDiagAction, &QAction::triggered, this, &MainWindow::exportDiagnosticsReport);
}

void MainWindow::createHelpMenu()
{
    d->helpMenu = menuBar()->addMenu(tr("&Help"));
    d->checkUpdatesAction = d->helpMenu->addAction(tr("Check for Updates..."), this, &MainWindow::checkForUpdates);
    d->helpMenu->addSeparator();
    d->helpDocAction = d->helpMenu->addAction(tr("Help Documentation..."), this, &MainWindow::showHelpPage);
    d->aboutAction = d->helpMenu->addAction(tr("About..."), this, &MainWindow::showAboutPage);
    d->versionAction = d->helpMenu->addAction(tr("Version Information..."), this, &MainWindow::showVersionPage);
    d->logsAction = d->helpMenu->addAction(tr("Logs..."), this, &MainWindow::showLogsPage);
}

void MainWindow::registerShortcutAction(QAction *action, const QString &actionId, const QKeySequence &defaultShortcut)
{
    d->commandRouter->registerAction(action, actionId, defaultShortcut,
        actionId.startsWith("file.") ? CommandRouter::Scope::Window : CommandRouter::Scope::Editor);
}

void MainWindow::registerCanvasCommands()
{
    // These actions are also the authoritative entries shown in shortcut settings.
    // Their callbacks take semantic arguments, never synthetic/default key events.
    using Scope = CommandRouter::Scope;
    const auto add = [this](const QString &id, const QString &label, const QKeySequence &binding,
                           Scope scope, std::function<void()> execute) {
        QAction *action = new QAction(label, this);
        action->setProperty("canvasCommand", true);
        action->setAutoRepeat(id.startsWith("canvas."));
        addAction(action);
        connect(action, &QAction::triggered, this, std::move(execute));
        d->commandRouter->registerAction(action, id, binding, scope);
    };
    add("edit.cancel", tr("Cancel Current Operation"), QKeySequence(Qt::Key_Escape), Scope::Editor,
        [this]() { d->canvas->cancelEditorOperation(); });
    add("canvas.scroll_forward", tr("Scroll Forward by Division"), QKeySequence(Qt::Key_Up), Scope::Editor,
        [this]() { d->canvas->scrollByDivision(1, false); });
    add("canvas.scroll_backward", tr("Scroll Backward by Division"), QKeySequence(Qt::Key_Down), Scope::Editor,
        [this]() { d->canvas->scrollByDivision(-1, false); });
    add("canvas.scroll_forward_beat", tr("Scroll Forward by Beat"), QKeySequence(Qt::SHIFT | Qt::Key_Up), Scope::Editor,
        [this]() { d->canvas->scrollByDivision(1, true); });
    add("canvas.scroll_backward_beat", tr("Scroll Backward by Beat"), QKeySequence(Qt::SHIFT | Qt::Key_Down), Scope::Editor,
        [this]() { d->canvas->scrollByDivision(-1, true); });
    add("canvas.select_previous", tr("Select Previous Note"), QKeySequence(Qt::Key_Left), Scope::Editor,
        [this]() { d->canvas->navigateSelection(-1, false); });
    add("canvas.select_next", tr("Select Next Note"), QKeySequence(Qt::Key_Right), Scope::Editor,
        [this]() { d->canvas->navigateSelection(1, false); });
    add("canvas.extend_previous", tr("Extend Selection to Previous Note"), QKeySequence(Qt::SHIFT | Qt::Key_Left), Scope::Editor,
        [this]() { d->canvas->navigateSelection(-1, true); });
    add("canvas.extend_next", tr("Extend Selection to Next Note"), QKeySequence(Qt::SHIFT | Qt::Key_Right), Scope::Editor,
        [this]() { d->canvas->navigateSelection(1, true); });
    add("curve.toggle_anchor", tr("Toggle Anchor Placement"), QKeySequence(Qt::Key_A), Scope::Curve,
        [this]() { d->canvas->noteChainEditor()->toggleAnchorPlacement(); });
    add("curve.delete", tr("Delete Curve Selection (Alternate)"), QKeySequence(Qt::Key_Backspace), Scope::Curve,
        [this]() {
            if (d->canvas->isNoteChainEditingMode())
                d->deleteAction->trigger();
        });
    add("curve.commit", tr("Commit Curve to Notes"), QKeySequence(Qt::Key_Return), Scope::Curve,
        [this]() { d->canvas->commitToolNotes(); });
    add("plugin.commit", tr("Commit Plugin Tool to Notes"), QKeySequence(Qt::Key_Return), Scope::Plugin,
        [this]() { d->canvas->commitToolNotes(); });
}

void MainWindow::cycleNoteEditMode(int direction, QMenu *allowedPopup, bool fromCanvasWheel)
{
    if (!d->notePanel || direction == 0 || QApplication::activeModalWidget())
        return;

    QWidget *popup = QApplication::activePopupWidget();
    const bool fromAllowedPopup = popup && allowedPopup && popup == allowedPopup;
    if (popup && !fromAllowedPopup)
        return;

    // A canvas wheel signal already proves that the gesture originated in this
    // editor. On Qt/Windows, Alt may activate the menu bar or temporarily clear
    // QApplication::activeWindow() while the wheel event is being delivered.
    // Do not silently discard that gesture; keep the active-window restriction
    // for application-wide keyboard shortcuts, which lack a canvas origin.
    if (!fromCanvasWheel && !fromAllowedPopup)
    {
        QWidget *activeWindow = QApplication::activeWindow();
        if (activeWindow != this
            && !qobject_cast<ads::CFloatingDockContainer *>(activeWindow))
            return;
    }

    QWidget *focus = QApplication::focusWidget();
    if (!fromCanvasWheel && !fromAllowedPopup && (qobject_cast<QLineEdit *>(focus)
        || qobject_cast<QTextEdit *>(focus)
        || qobject_cast<QPlainTextEdit *>(focus)
        || qobject_cast<QAbstractSpinBox *>(focus)
        || qobject_cast<QComboBox *>(focus)))
        return;

    d->notePanel->cycleMode(direction);
}

void MainWindow::configureShortcuts()
{
    if (d->commandRouter->commands().isEmpty())
    {
        QMessageBox::information(this, tr("Keyboard Shortcuts"), tr("No configurable shortcuts are available."));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Keyboard Shortcuts"));
    dialog.setStyleSheet(NativeWindowTheme::dialogStyleSheet(Settings::instance().backgroundColor()));
    dialog.resize(760, 640);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Rebind shortcuts. Clear a field to disable a shortcut."), &dialog));
    QLabel *limitHint = new QLabel(tr("Press a new shortcut to replace the current one; additional strokes form a sequence (up to four). Backspace or the clear button disables it. Bindings apply to menus, canvas and floating panels. Text inputs and dialogs keep their own editing keys."), &dialog);
    limitHint->setWordWrap(true);
    layout->addWidget(limitHint);

    QScrollArea *scroll = new QScrollArea(&dialog);
    scroll->setWidgetResizable(true);
    QWidget *rows = new QWidget(scroll);
    QFormLayout *form = new QFormLayout(rows);
    QHash<QString, ShortcutCaptureEdit *> editors;

    for (const auto &command : d->commandRouter->commands())
    {
        const QString actionId = command.id;
        QAction *action = command.action;
        if (!action)
            continue;

        QWidget *row = new QWidget(&dialog);
        QHBoxLayout *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);

        ShortcutCaptureEdit *edit = new ShortcutCaptureEdit(row);
        edit->setObjectName("shortcut." + actionId);
        edit->setKeySequence(action->shortcut());

        QPushButton *resetBtn = new QPushButton(tr("Reset"), row);
        connect(resetBtn, &QPushButton::clicked, this, [defaultBinding = command.defaultBinding, edit]()
                { edit->setKeySequence(defaultBinding); });

        rowLayout->addWidget(edit, 1);
        rowLayout->addWidget(resetBtn);

        QString label = action->text();
        label.remove('&');
        label += QStringLiteral("\n(%1)").arg(CommandRouter::scopeLabel(command.scope));
        form->addRow(label, row);
        editors.insert(actionId, edit);
    }

    scroll->setWidget(rows);
    layout->addWidget(scroll, 1);
    QPushButton *reference = new QPushButton(tr("Shortcut Reference"), &dialog);
    connect(reference, &QPushButton::clicked, &dialog, [this, &dialog]() {
        QDialog help(&dialog);
        help.setWindowTitle(tr("Shortcut Reference"));
        help.resize(800, 600);
        QVBoxLayout *helpLayout = new QVBoxLayout(&help);
        QTextBrowser *browser = new QTextBrowser(&help);
        browser->setMarkdown(d->commandRouter->referenceMarkdown());
        helpLayout->addWidget(browser);
        help.exec();
    });
    layout->addWidget(reference);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QPushButton *resetAllBtn = buttons->addButton(tr("Reset All"), QDialogButtonBox::ResetRole);
    connect(resetAllBtn, &QPushButton::clicked, this, [this, &editors]()
            {
        for (const auto &command : d->commandRouter->commands())
            if (auto *edit = editors.value(command.id))
                edit->setKeySequence(command.defaultBinding);
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [this, &dialog, &editors]() {
        QHash<QString, QKeySequence> bindings;
        for (auto it = editors.constBegin(); it != editors.constEnd(); ++it)
            bindings.insert(it.key(), it.value()->keySequence());
        QString error;
        QString conflictingId;
        if (!d->commandRouter->applyBindings(bindings, &error, &conflictingId))
        {
            QMessageBox::warning(&dialog, tr("Keyboard Shortcuts"), error);
            if (auto *edit = editors.value(conflictingId))
                edit->setFocus();
            return;
        }
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted)
        return;

    statusBar()->showMessage(tr("Keyboard shortcuts updated."), 2500);
}

void MainWindow::createCentralArea()
{
    Logger::debug("Creating central area...");

    ads::CDockManager::setConfigFlag(ads::CDockManager::OpaqueSplitterResize, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::FocusHighlighting, false);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaDynamicTabsMenuButtonVisibility, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::MiddleMouseButtonClosesTab, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DragPreviewShowsContentPixmap, false);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DragPreviewIsDynamic, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DragPreviewHasWindowFrame, false);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DisableStylesheet, true);
    d->dockManager = new ads::CDockManager(this);
    d->dockManager->setObjectName(QStringLiteral("mainDockManager"));
    const auto dockTheme = NativeWindowTheme::themeColorsFor(Settings::instance().backgroundColor());
    const bool darkTheme = dockTheme.dark;
    d->dockManager->setColorSchemeMode(darkTheme
                                           ? ads::CDockManager::ColorSchemeMode::Dark
                                           : ads::CDockManager::ColorSchemeMode::Light);
    connect(d->dockManager,
            &ads::CDockManager::floatingWidgetCreated,
            this,
            [this](ads::CFloatingDockContainer *floatingWindow)
            {
                const auto theme = NativeWindowTheme::themeColorsFor(Settings::instance().backgroundColor());
                applyFloatingWindowPalette(floatingWindow, theme);
                NativeWindowTheme::apply(floatingWindow, theme.window, theme.text, theme.border, true);
            });

    d->leftPanel = new LeftPanel(d->dockManager);
    d->leftPanel->setObjectName("leftPanelRoot");
    d->leftPanel->setAttribute(Qt::WA_StyledBackground, true);
    d->leftPanel->setChartController(d->chartController);
    d->leftPanel->setPlaybackController(d->playbackController);

    d->statsPanel = new ChartStatsPanel(d->dockManager);
    connect(d->statsPanel, &ChartStatsPanel::detailedStatsRequested,
            this, &MainWindow::openDetailedStatsDialog);
    refreshChartStatistics();

    d->canvas = new ChartCanvas(d->dockManager);
    d->canvas->setChartController(d->chartController);
    d->canvas->setSelectionController(d->selectionController);
    d->canvas->setPlaybackController(d->playbackController);
    d->canvas->setColorMode(Settings::instance().colorNoteEnabled());
    d->canvas->setHyperfruitEnabled(Settings::instance().hyperfruitOutlineEnabled());
    d->canvas->setRainRewardPreviewEnabled(Settings::instance().rainRewardPreviewEnabled());
    d->canvas->setSpectrumOverlayEnabled(Settings::instance().spectrumOverlayEnabled());
    if (d->skin)
        d->canvas->setSkin(d->skin);
    d->canvas->setNoteSize(Settings::instance().noteSize());
    d->canvas->setNoteSoundVolume(Settings::instance().noteSoundVolume());
    QString noteSoundPath = Settings::instance().noteSoundPath();
    if (!noteSoundPath.isEmpty() && !QFile::exists(noteSoundPath))
    {
        noteSoundPath.clear();
        Settings::instance().setNoteSoundPath(QString());
    }
    d->canvas->setNoteSoundFile(noteSoundPath);
    d->canvas->setNoteSoundEnabled(!noteSoundPath.isEmpty());

    connect(d->canvas, &ChartCanvas::modeCycleRequested, this,
            [this](int direction) { cycleNoteEditMode(direction, nullptr, true); });

    d->previewWidget = new RealtimePreviewWidget(d->dockManager);
    d->previewWidget->setChartController(d->chartController);
    d->previewWidget->setPlaybackController(d->playbackController);
    d->previewWidget->setColorMode(Settings::instance().colorNoteEnabled());
    d->previewWidget->setHyperfruitEnabled(Settings::instance().hyperfruitOutlineEnabled());
    d->previewWidget->setRainRewardPreviewEnabled(Settings::instance().rainRewardPreviewEnabled());
    d->previewWidget->setNoteSize(Settings::instance().noteSize());
    d->previewWidget->setCurrentTimeMs(d->canvas->currentPlayTime());

    connect(d->canvas, &ChartCanvas::statusMessage, this, [this](const QString &msg)
            { statusBar()->showMessage(msg, 2000); });
    connect(d->canvas, &ChartCanvas::scrollPositionChanged, this, [this](double)
            {
        if (!d->previewWidget || !d->canvas)
            return;
        if (d->playbackController && d->playbackController->state() == PlaybackController::Playing)
            return;
        d->previewWidget->setCurrentTimeMs(d->canvas->currentPlayTime()); });

    d->leftPanel->setChartCanvas(d->canvas);

    d->rightDensityBar = new DensityCurve(d->dockManager);
    d->rightDensityBar->setChartController(d->chartController);
    d->rightDensityBar->setPlaybackController(d->playbackController);
    d->rightDensityBar->setCanvas(d->canvas);

    d->workspaceContainer = new QWidget(d->dockManager);
    d->workspaceContainer->setObjectName(QStringLiteral("chartWorkspaceRoot"));
    auto *workspaceLayout = new QVBoxLayout(d->workspaceContainer);
    workspaceLayout->setContentsMargins(0, 0, 0, 0);
    workspaceLayout->setSpacing(0);
    auto *canvasLayout = new QHBoxLayout;
    workspaceLayout->addLayout(canvasLayout, 1);
    canvasLayout->setContentsMargins(0, 0, 0, 0);
    canvasLayout->setSpacing(0);
    canvasLayout->addWidget(d->canvas, 1);
    canvasLayout->addWidget(d->rightDensityBar, 0);

    connect(d->rightDensityBar, &DensityCurve::seekGestureStarted, this, [this]()
            {
        d->densitySeekGestureActive = true;
        d->densityPendingSeekMs = std::numeric_limits<double>::quiet_NaN();
        if (d->playbackController && d->playbackController->state() == PlaybackController::Playing)
        {
            Logger::debug("Playback paused due to density bar drag interaction");
            d->playbackController->pause();
        } });

    const auto clampSeekMs = [this](double targetTimeMs) -> double
    {
        double clamped = qMax(0.0, targetTimeMs);
        if (d->playbackController && d->playbackController->audioPlayer())
        {
            const qint64 duration = d->playbackController->audioPlayer()->duration();
            if (duration > 0)
                clamped = qBound(0.0, clamped, static_cast<double>(duration));
        }
        return clamped;
    };

    connect(d->rightDensityBar, &DensityCurve::seekPreviewRequested, this, [this, clampSeekMs](double targetTimeMs)
            {
        if (!d->canvas)
            return;
        const double clamped = clampSeekMs(targetTimeMs);
        d->densityPendingSeekMs = clamped;
        // Preview path: update visual playhead only; defer real seek to gesture end.
        d->canvas->setScrollPos(clamped); });

    connect(d->rightDensityBar, &DensityCurve::seekRequested, this, [this, clampSeekMs](double targetTimeMs)
            {
        if (!d->playbackController || !d->canvas)
            return;
        const double clamped = clampSeekMs(targetTimeMs);
        d->densityPendingSeekMs = clamped;
        d->canvas->setScrollPos(clamped);
        // Fallback for non-gesture calls.
        if (!d->densitySeekGestureActive)
            d->playbackController->seekTo(clamped); });

    connect(d->rightDensityBar, &DensityCurve::seekGestureFinished, this, [this]()
            {
        if (d->playbackController && std::isfinite(d->densityPendingSeekMs))
            d->playbackController->seekTo(d->densityPendingSeekMs);
        d->densitySeekGestureActive = false; });

    d->notePanel = new NoteEditPanel(d->dockManager);
    d->notePanel->setObjectName(QStringLiteral("notePanelRoot"));
    d->notePanel->setAttribute(Qt::WA_StyledBackground, true);
    d->pluginActionPanel = new PluginActionPanel(d->dockManager);
    d->pluginActionPanel->setObjectName(QStringLiteral("pluginActionPanelRoot"));
    d->pluginActionPanel->setAttribute(Qt::WA_StyledBackground, true);
    d->bpmPanel = new BPMTimePanel(d->dockManager);
    d->bpmPanel->setObjectName(QStringLiteral("bpmPanelRoot"));
    d->bpmPanel->setAttribute(Qt::WA_StyledBackground, true);
    d->metaPanel = new MetaEditPanel(d->dockManager);
    d->metaPanel->setObjectName(QStringLiteral("metaPanelRoot"));
    d->metaPanel->setAttribute(Qt::WA_StyledBackground, true);
    d->currentRightPanel = d->notePanel;

    d->notePanel->setChartController(d->chartController);
    d->notePanel->setSelectionController(d->selectionController);
    d->notePanel->setPlaybackController(d->playbackController);
    connect(d->notePanel, &NoteEditPanel::playbackSpeedChanged, this,
            [this](double speed)
            {
                if (!d->playbackController)
                    return;
                d->playbackController->setSpeed(speed);
                Logger::info(QString("Playback speed set to %1x").arg(speed));
            });
    d->pluginActionPanel->setChartController(d->chartController);
    d->pluginActionPanel->setSelectionController(d->selectionController);
    d->pluginActionPanel->setPlaybackController(d->playbackController);
    d->pluginActionPanel->setViewportRange(d->canvas->timeDivision(),
                                           d->canvas->scrollBeat(),
                                           d->canvas->scrollBeat() + d->canvas->visibleBeatRange());
    connect(d->pluginActionPanel, &PluginActionPanel::actionRequested, this,
            [this](QVariantMap meta, const QVariantMap &actionContext)
            {
                meta.insert(QStringLiteral("action_context"), actionContext);
                runPluginActionWithMeta(meta);
            });
    d->bpmPanel->setChartController(d->chartController);
    d->bpmPanel->setPlaybackController(d->playbackController);
    d->bpmPanel->setMainCanvas(d->canvas);
    d->metaPanel->setChartController(d->chartController);
    connect(d->metaPanel, &MetaEditPanel::backgroundResourceChanged, this,
            [this](const QString &fileName)
            {
                if (d->canvas)
                    d->canvas->refreshBackground();
                Q_UNUSED(fileName);
            });

    connect(d->metaPanel, &MetaEditPanel::audioFileChanged, this,
            [this](const QString &fileName)
            {
                if (!d->playbackController || !d->playbackController->audioPlayer() || fileName.isEmpty())
                    return;

                const QString chartPath = d->workingChartPath.isEmpty()
                                              ? (d->chartController ? d->chartController->chartFilePath() : QString())
                                              : d->workingChartPath;
                if (chartPath.isEmpty())
                    return;

                const QString chartDir = QFileInfo(chartPath).absolutePath();
                const QString audioPath = QDir(chartDir).filePath(fileName);

                if (!QFile::exists(audioPath))
                {
                    const QString msg = tr("Audio file not found: %1").arg(audioPath);
                    statusBar()->showMessage(msg, 5000);
                    Logger::warn("MetaEditPanel::audioFileChanged - " + msg);
                    return;
                }

                d->playbackController->audioPlayer()->load(audioPath);
                updatePlaybackAvailability(d->playbackController->audioPlayer()->canPlay());
                statusBar()->showMessage(tr("Audio reloaded: %1").arg(fileName), 3000);
                Logger::info(QString("MetaEditPanel::audioFileChanged - Reloaded audio: %1").arg(audioPath));
            });

    connect(d->metaPanel, &MetaEditPanel::saveRequested, this, &MainWindow::saveChart);

    // Connect NoteEditPanel signals.
    connect(d->notePanel, &NoteEditPanel::timeDivisionChanged, d->canvas, &ChartCanvas::setTimeDivision);
    connect(d->notePanel, &NoteEditPanel::gridDivisionChanged, d->canvas, &ChartCanvas::setGridDivision);
    connect(d->notePanel, &NoteEditPanel::gridSnapChanged, d->canvas, [this](bool on)
            {
        Logger::info(QString("[Grid] MainWindow::gridSnapChanged signal received: %1").arg(on));
        d->canvas->setGridSnap(on); });
    connect(d->notePanel, &NoteEditPanel::dragGridSnapChanged, d->canvas, &ChartCanvas::setDragGridSnap);
    connect(d->notePanel, &NoteEditPanel::modeChanged, d->canvas, [this](int mode)
            {
        if (mode == NoteEditPanel::PlaceAnchorMode)
        {
            if (d->pluginToolModeAction && !d->pluginToolModeAction->isChecked())
                d->pluginToolModeAction->setChecked(true);
            else
                d->canvas->setNoteChainModeActive(true);
            d->canvas->setMode(ChartCanvas::AnchorPlace);
            if (d->canvas->noteChainEditor()) {
                d->canvas->noteChainEditor()->setHostContext(d->canvas->pluginCanvasActionContext());
                d->canvas->noteChainEditor()->setAnchorPlacementEnabled(true);
            }
            return;
        }

        if (d->canvas->isPluginToolModeActive())
            togglePluginEnhancedToolMode(false);
        d->canvas->setMode(static_cast<ChartCanvas::Mode>(mode));
        if (d->canvas->isNoteChainModeActive() && d->canvas->noteChainEditor())
            d->canvas->noteChainEditor()->setHostContext(d->canvas->pluginCanvasActionContext()); });
    connect(d->notePanel, &NoteEditPanel::copyRequested, d->canvas, &ChartCanvas::handleCopy);
    connect(d->notePanel, &NoteEditPanel::deleteOnceRequested, this, [this]()
            {
        if (d->deleteAction)
            d->deleteAction->trigger(); });
    connect(d->notePanel, &NoteEditPanel::mirrorAxisChanged, d->canvas, &ChartCanvas::setMirrorAxisX);
    connect(d->notePanel, &NoteEditPanel::mirrorGuideVisibilityChanged, d->canvas, &ChartCanvas::setMirrorGuideVisible);
    connect(d->notePanel, &NoteEditPanel::mirrorPreviewVisibilityChanged, d->canvas, &ChartCanvas::setMirrorPreviewVisible);
    connect(d->notePanel, &NoteEditPanel::mirrorFlipRequested, d->canvas, &ChartCanvas::flipSelectedNotes);
    connect(d->notePanel, &NoteEditPanel::pluginPlacementActionTriggered, this, &MainWindow::triggerPluginQuickAction);
    // NoteChain native controls
    connect(d->notePanel, &NoteEditPanel::noteChainAnchorPlaceToggled, this, [this](bool on) {
        if (!d->canvas)
            return;
        if (on && !d->canvas->isNoteChainModeActive()) {
            if (d->pluginToolModeAction) d->pluginToolModeAction->setChecked(true);
            else d->canvas->setNoteChainModeActive(true);
        }
        if (!d->canvas->noteChainEditor())
            return;
        d->canvas->setMode(on ? ChartCanvas::AnchorPlace : ChartCanvas::Select);
        d->notePanel->setModeFromHost(on ? NoteEditPanel::PlaceAnchorMode : NoteEditPanel::SelectMode);
        d->canvas->noteChainEditor()->setAnchorPlacementEnabled(on);
        d->canvas->noteChainEditor()->setHostContext(d->canvas->pluginCanvasActionContext()); });
    connect(d->notePanel, &NoteEditPanel::noteChainCurveVisibleToggled, this, [this](bool on) {
        if (d->canvas && d->canvas->noteChainEditor()) d->canvas->noteChainEditor()->setCurveVisible(on); });
    connect(d->notePanel, &NoteEditPanel::noteChainPolylineModeToggled, this, [this](bool on) {
        if (d->canvas && d->canvas->noteChainEditor()) d->canvas->noteChainEditor()->setPolylineMode(on); });
    connect(d->notePanel, &NoteEditPanel::noteChainNoteCurveSnapToggled, this, [this](bool on) {
        if (!d->canvas || !d->canvas->noteChainEditor())
            return;
        d->canvas->noteChainEditor()->setNoteCurveSnapEnabled(on);
        if (on && d->canvas->isNoteChainModeActive()) {
            d->canvas->setMode(ChartCanvas::Select);
            d->notePanel->setModeFromHost(NoteEditPanel::SelectMode);
            d->canvas->noteChainEditor()->setAnchorPlacementEnabled(false);
            d->canvas->noteChainEditor()->setHostContext(d->canvas->pluginCanvasActionContext());
        } });
    connect(d->notePanel, &NoteEditPanel::noteChainSelectAnchorsToggled, this, [this](bool on) {
        if (d->canvas && d->canvas->noteChainEditor()) d->canvas->noteChainEditor()->setSelectAnchorsEnabled(on); });
    connect(d->notePanel, &NoteEditPanel::noteChainSelectSegmentsToggled, this, [this](bool on) {
        if (d->canvas && d->canvas->noteChainEditor()) d->canvas->noteChainEditor()->setSelectSegmentsEnabled(on); });
    connect(d->notePanel, &NoteEditPanel::noteChainSelectNotesToggled, this, [this](bool on) {
        if (!d->canvas || !d->canvas->noteChainEditor())
            return;
        d->canvas->noteChainEditor()->setSelectNotesEnabled(on);
        if (on && d->canvas->isNoteChainModeActive()) {
            d->canvas->setMode(ChartCanvas::Select);
            d->notePanel->setModeFromHost(NoteEditPanel::SelectMode);
            d->canvas->noteChainEditor()->setAnchorPlacementEnabled(false);
            d->canvas->noteChainEditor()->setHostContext(d->canvas->pluginCanvasActionContext());
        } });
    connect(d->notePanel, &NoteEditPanel::noteChainCommitRequested, this, [this]() {
        if (d->canvas && d->canvas->noteChainEditor()) {
            d->canvas->noteChainEditor()->setHostContext(d->canvas->pluginCanvasActionContext());
            d->canvas->noteChainEditor()->commitCurveToNotes();
            d->canvas->update();
        } });
    connect(d->notePanel, &NoteEditPanel::noteChainConnectRequested, this, [this]() {
        if (d->canvas && d->canvas->noteChainEditor()) { d->canvas->noteChainEditor()->connectSelectedAnchors(); d->canvas->update(); } });
    connect(d->notePanel, &NoteEditPanel::noteChainDisconnectRequested, this, [this]() {
        if (d->canvas && d->canvas->noteChainEditor()) { d->canvas->noteChainEditor()->disconnectSelectedSegments(); d->canvas->update(); } });
    connect(d->notePanel, &NoteEditPanel::noteChainDeleteRequested, this, [this]() {
        if (d->canvas && d->canvas->noteChainEditor()) { d->canvas->noteChainEditor()->deleteSelected(); d->canvas->update(); } });
    connect(d->notePanel, &NoteEditPanel::noteChainResetRequested, this, [this]() {
        if (d->canvas && d->canvas->noteChainEditor()) { d->canvas->noteChainEditor()->resetCurve(); d->canvas->update(); } });
    connect(d->canvas, &ChartCanvas::noteChainControlsChanged, this, [this]() {
        if (!d->notePanel || !d->canvas || !d->canvas->noteChainEditor()) return;
        const auto &state = d->canvas->noteChainEditor()->state();
        if (d->canvas->isNoteChainModeActive()) {
            if (state.anchorPlacementEnabled()) {
                d->canvas->setMode(ChartCanvas::AnchorPlace);
                d->notePanel->setModeFromHost(NoteEditPanel::PlaceAnchorMode);
            } else if (d->notePanel->currentMode() == NoteEditPanel::PlaceAnchorMode) {
                d->canvas->setMode(ChartCanvas::Select);
                d->notePanel->setModeFromHost(NoteEditPanel::SelectMode);
            }
        }
        d->notePanel->syncNoteChainControlsFromEditor(
            state.anchorPlacementEnabled(), state.curveVisible(),
            state.activeLinkShape() == QLatin1String("polyline"), state.noteCurveSnapEnabled(),
            state.selectionTargetEnabled(QStringLiteral("anchors")),
            state.selectionTargetEnabled(QStringLiteral("segments")),
            state.selectionTargetEnabled(QStringLiteral("notes")));
    });
    connect(d->canvas, &ChartCanvas::mirrorAxisChanged, d->notePanel, &NoteEditPanel::setMirrorAxisValue);


    // Connect LongRangeSelector range overlay signals to ChartCanvas.
    connect(d->notePanel, &NoteEditPanel::rangeChanged,
            d->canvas, &ChartCanvas::setRangeOverlay);
    connect(d->notePanel, &NoteEditPanel::rangeVisibilityChanged,
            d->canvas, &ChartCanvas::setRangeOverlayVisible);

    // Feedback from canvas range drag back to LongRangeSelector input boxes.
    connect(d->canvas, &ChartCanvas::rangeDragFinished,
            d->notePanel->longRangeSelector(), [this](double startBeat, double endBeat)
            {
                d->notePanel->longRangeSelector()->setStartBeat(startBeat);
                d->notePanel->longRangeSelector()->setEndBeat(endBeat);
            });

    d->workspaceDock = new ads::CDockWidget(d->dockManager, tr("Chart Workspace"));
    d->workspaceDock->setObjectName(QStringLiteral("dock.workspace"));
    d->workspaceDock->setFeature(ads::CDockWidget::DockWidgetClosable, false);
    d->workspaceDock->setWidget(d->workspaceContainer, ads::CDockWidget::ForceNoScrollArea);
    ads::CDockAreaWidget *workspaceArea = d->dockManager->setCentralWidget(d->workspaceDock);
    DockLayoutPolicy::applyPrimaryWorkspaceDockPolicy(d->workspaceDock);

    d->leftPanelDock = new ads::CDockWidget(d->dockManager, tr("Navigation"));
    d->leftPanelDock->setObjectName(QStringLiteral("dock.navigation"));
    d->leftPanelDock->setWidget(d->leftPanel, ads::CDockWidget::ForceScrollArea);
    ads::CDockAreaWidget *leftArea = d->dockManager->addDockWidget(
        ads::LeftDockWidgetArea, d->leftPanelDock, workspaceArea);

    d->previewDock = new ads::CDockWidget(d->dockManager, tr("Realtime Preview"));
    d->previewDock->setObjectName(QStringLiteral("dock.preview"));
    d->previewDock->setWidget(d->previewWidget, ads::CDockWidget::ForceNoScrollArea);
    d->dockManager->addDockWidget(ads::RightDockWidgetArea, d->previewDock, leftArea);

    QWidget *timingTools = d->notePanel->takeTimingToolsWidget();
    QWidget *playbackSpeedTools = d->notePanel->takePlaybackSpeedToolsWidget();
    QWidget *rangeTools = d->notePanel->takeRangeToolsWidget();
    QWidget *mirrorTools = d->notePanel->takeMirrorToolsWidget();
    QWidget *curveTools = d->notePanel->takeCurveToolsWidget();
    timingTools->setObjectName(QStringLiteral("timingToolsRoot"));
    playbackSpeedTools->setObjectName(QStringLiteral("playbackSpeedToolsRoot"));
    rangeTools->setObjectName(QStringLiteral("rangeToolsRoot"));
    mirrorTools->setObjectName(QStringLiteral("mirrorToolsRoot"));
    curveTools->setObjectName(QStringLiteral("curveToolsRoot"));

    d->notePanelDock = new ads::CDockWidget(d->dockManager, tr("Note Input"));
    d->notePanelDock->setObjectName(QStringLiteral("dock.note"));
    d->notePanelDock->setWidget(d->notePanel, ads::CDockWidget::ForceScrollArea);
    configureNotePanelScrollArea();
    ads::CDockAreaWidget *editorArea = d->dockManager->addDockWidget(
        ads::RightDockWidgetArea, d->notePanelDock, workspaceArea);

    d->timingToolsDock = new ads::CDockWidget(d->dockManager, tr("Timing & Grid"));
    d->timingToolsDock->setObjectName(QStringLiteral("dock.note.timing"));
    d->timingToolsDock->setWidget(timingTools, ads::CDockWidget::ForceScrollArea);
    ads::CDockAreaWidget *timingArea = d->dockManager->addDockWidget(
        ads::BottomDockWidgetArea, d->timingToolsDock, editorArea);
    timingArea->setAllowedAreas(ads::OuterDockAreas);
    configureCompactToolDock(d->timingToolsDock);

    d->playbackSpeedToolsDock = new ads::CDockWidget(d->dockManager, tr("Playback Speed"));
    d->playbackSpeedToolsDock->setObjectName(QStringLiteral("dock.playback.speed"));
    d->playbackSpeedToolsDock->setWidget(playbackSpeedTools, ads::CDockWidget::ForceScrollArea);
    ads::CDockAreaWidget *playbackSpeedArea = d->dockManager->addDockWidget(
        ads::BottomDockWidgetArea, d->playbackSpeedToolsDock, timingArea);
    playbackSpeedArea->setAllowedAreas(ads::OuterDockAreas);
    configureCompactToolDock(d->playbackSpeedToolsDock);

    d->rangeToolsDock = new ads::CDockWidget(d->dockManager, tr("Range Select"));
    d->rangeToolsDock->setObjectName(QStringLiteral("dock.note.range"));
    d->rangeToolsDock->setWidget(rangeTools, ads::CDockWidget::ForceScrollArea);
    ads::CDockAreaWidget *rangeArea = d->dockManager->addDockWidget(
        ads::BottomDockWidgetArea, d->rangeToolsDock, playbackSpeedArea);
    rangeArea->setAllowedAreas(ads::OuterDockAreas);
    configureCompactToolDock(d->rangeToolsDock);

    d->mirrorToolsDock = new ads::CDockWidget(d->dockManager, tr("Mirror Flip"));
    d->mirrorToolsDock->setObjectName(QStringLiteral("dock.note.mirror"));
    d->mirrorToolsDock->setWidget(mirrorTools, ads::CDockWidget::ForceScrollArea);
    ads::CDockAreaWidget *mirrorArea = d->dockManager->addDockWidget(
        ads::BottomDockWidgetArea, d->mirrorToolsDock, rangeArea);
    mirrorArea->setAllowedAreas(ads::OuterDockAreas);
    configureCompactToolDock(d->mirrorToolsDock);

    d->curveToolsDock = new ads::CDockWidget(d->dockManager, tr("Curve Tools"));
    d->curveToolsDock->setObjectName(QStringLiteral("dock.note.curve"));
    d->curveToolsDock->setWidget(curveTools, ads::CDockWidget::ForceScrollArea);
    ads::CDockAreaWidget *curveArea = d->dockManager->addDockWidget(
        ads::BottomDockWidgetArea, d->curveToolsDock, mirrorArea);
    curveArea->setAllowedAreas(ads::OuterDockAreas);
    configureCompactToolDock(d->curveToolsDock);

    d->pluginToolsDock = new ads::CDockWidget(d->dockManager, tr("Plugin Tools"));
    d->pluginToolsDock->setObjectName(QStringLiteral("dock.plugin.tools"));
    d->pluginToolsDock->setWidget(d->pluginActionPanel, ads::CDockWidget::ForceScrollArea);
    ads::CDockAreaWidget *pluginArea = d->dockManager->addDockWidget(
        ads::BottomDockWidgetArea, d->pluginToolsDock, curveArea);
    pluginArea->setAllowedAreas(ads::OuterDockAreas);
    configureCompactToolDock(d->pluginToolsDock);

    d->bpmPanelDock = new ads::CDockWidget(d->dockManager, tr("BPM & Timing"));
    d->bpmPanelDock->setObjectName(QStringLiteral("dock.bpm"));
    d->bpmPanelDock->setWidget(d->bpmPanel, ads::CDockWidget::ForceScrollArea);
    d->dockManager->addDockWidgetTabToArea(d->bpmPanelDock, editorArea);

    d->metaPanelDock = new ads::CDockWidget(d->dockManager, tr("Metadata"));
    d->metaPanelDock->setObjectName(QStringLiteral("dock.metadata"));
    d->metaPanelDock->setWidget(d->metaPanel, ads::CDockWidget::ForceScrollArea);
    d->dockManager->addDockWidgetTabToArea(d->metaPanelDock, editorArea);

    // 统计面板：默认停靠左侧栏（Navigation）区域底部，可像其它工具块一样拖出。
    d->statsToolsDock = new ads::CDockWidget(d->dockManager, tr("Chart Statistics"));
    d->statsToolsDock->setObjectName(QStringLiteral("dock.chart.stats"));
    d->statsToolsDock->setWidget(d->statsPanel, ads::CDockWidget::ForceScrollArea);
    ads::CDockAreaWidget *statsArea = d->dockManager->addDockWidget(
        ads::BottomDockWidgetArea, d->statsToolsDock, leftArea);
    statsArea->setAllowedAreas(ads::OuterDockAreas);
    configureCompactToolDock(d->statsToolsDock);
    d->dockManager->setSplitterSizes(leftArea, {150, 200, 120});

    d->notePanelDock->setAsCurrentTab();
    d->curveToolsDock->toggleView(false);
    d->pluginToolsDock->toggleView(false);

    // Keep the former Note editor reading order while allowing every medium-
    // grained block to be detached. Docked blocks remain simultaneously
    // visible in a vertical stack instead of turning into switching tabs.
    d->dockManager->setSplitterSizes(leftArea, {150, 200});
    d->dockManager->setSplitterSizes(workspaceArea, {350, 650, 300});
    d->dockManager->setSplitterSizes(editorArea, {270, 130, 145, 210, 170, 260, 260});

    connect(d->dockManager, &ads::CDockManager::stateRestored, this, [this]()
            {
                const QList<ads::CDockWidget *> toolDocks = {
                    d->timingToolsDock, d->playbackSpeedToolsDock,
                    d->rangeToolsDock, d->mirrorToolsDock,
                    d->curveToolsDock, d->pluginToolsDock, d->statsToolsDock};
                for (ads::CDockWidget *dock : toolDocks)
                    configureCompactToolDock(dock);
                DockLayoutPolicy::refreshCompactToolDockPolicies(d->dockManager);
                DockLayoutPolicy::applyPrimaryWorkspaceDockPolicy(d->workspaceDock);
            });

    d->defaultDockLayoutState = d->dockManager->saveState(kDockLayoutVersion);
    // Only restore the persisted ADS layout when the startup mode is actually
    // the floating (multi-window) one. Restoring in legacy mode materializes
    // the saved floating windows for a moment before
    // setFloatingToolWindowsEnabled(false) tears them down again, which shows
    // up as a startup flicker of floating windows.
    if (Settings::instance().floatingToolWindowsEnabled())
        restoreDockLayout();
    ensurePlaybackSpeedDockAssigned();
    ensureStatsDockAssigned();

    d->mainToolBar = addToolBar(tr("Tools"));
    d->notePanelAction = d->mainToolBar->addAction(tr("Note"), [this]()
                                                   { showEditorPanel(d->notePanel); });
    d->bpmPanelAction = d->mainToolBar->addAction(tr("BPM"), [this]()
                                                  { showEditorPanel(d->bpmPanel); });
    d->metaPanelAction = d->mainToolBar->addAction(tr("Meta"), [this]()
                                                   { showEditorPanel(d->metaPanel); });
    d->curvePanelAction = d->mainToolBar->addAction(tr("Curve"));
    d->curvePanelAction->setCheckable(true);
    d->curvePanelAction->setEnabled(true);
    connect(d->curvePanelAction, &QAction::toggled, this, [this](bool checked) {
        if (d->canvas) {
            d->canvas->setNoteChainModeActive(checked);
            d->canvas->setMode(checked ? ChartCanvas::AnchorPlace : ChartCanvas::PlaceNote);
        }
        if (d->notePanel) {
            d->notePanel->setNoteChainControlsVisible(checked);
            d->notePanel->setModeFromHost(checked ? NoteEditPanel::PlaceAnchorMode
                                                  : NoteEditPanel::PlaceNoteMode);
            // Sync checkbox states from editor
            if (checked && d->canvas && d->canvas->noteChainEditor()) {
                auto *ed = d->canvas->noteChainEditor();
                d->notePanel->syncNoteChainControlsFromEditor(ed->state().anchorPlacementEnabled(),
                    ed->state().curveVisible(),
                    ed->state().activeLinkShape() == "polyline",
                    ed->state().noteCurveSnapEnabled(),
                    ed->state().selectionTargetEnabled("anchors"),
                    ed->state().selectionTargetEnabled("segments"),
                    ed->state().selectionTargetEnabled("notes"));
            }
        }
        if (checked)
            showEditorPanel(d->notePanel);
        if (d->pluginToolModeAction) { const QSignalBlocker b(d->pluginToolModeAction); d->pluginToolModeAction->setChecked(checked); }
    });
    for (auto *action : {d->notePanelAction, d->bpmPanelAction, d->metaPanelAction, d->curvePanelAction})
        action->setProperty("toolPage", true);
    setFloatingToolWindowsEnabled(Settings::instance().floatingToolWindowsEnabled());
    Logger::debug("Central area created with LeftPanel.");
}

void MainWindow::refreshChartStatistics()
{
    if (!d->statsPanel || !d->chartController || !d->statsWatcher)
        return;
    if (d->statsWatcher->isRunning())
    {
        d->statsRefreshPending = true;
        return;
    }

    auto snapshot = d->chartController->snapshot();
    d->statsFutureVersion = snapshot.version();
    d->statsWatcher->setFuture(QtConcurrent::run(
        [snapshot = std::move(snapshot)]()
        {
            return ChartStatsCalculator::compute(&snapshot.chart(), snapshot.chart().meta().offset);
        }));
}

void MainWindow::openDetailedStatsDialog()
{
    if (!d->detailedStatsDialog)
    {
        d->detailedStatsDialog = new DetailedStatsDialog(this);
        // 非模态：show() 而非 exec()，主窗口操作不受阻塞；关闭仅隐藏、复用实例。
        d->detailedStatsDialog->setModal(false);
        d->detailedStatsDialog->setAttribute(Qt::WA_DeleteOnClose, false);
        auto *summary = new QLabel(d->detailedStatsDialog);
        summary->setTextFormat(Qt::PlainText);
        summary->setWordWrap(true);
        const int section = d->detailedStatsDialog->addSection(tr("Catch Analysis"));
        d->detailedStatsDialog->setSectionContent(section, summary);
        const auto refresh = [this, service = d->catchAnalysis, summary] {
            const auto result = service->result();
            summary->setText(result ? CatchAnalysis::summaryText(*result, service->config().playbackRate())
                                    : tr("Catch analysis pending"));
        };
        connect(&Translator::instance(), &Translator::languageChanged, d->detailedStatsDialog,
                [this, dialog = d->detailedStatsDialog, section, refresh] {
                    dialog->setSectionTitle(section, tr("Catch Analysis"));
                    refresh();
                });
        connect(d->catchAnalysis, &CatchAnalysis::Service::changed, summary, refresh);
        connect(d->detailedStatsDialog, &QDialog::finished, d->catchAnalysis, [service = d->catchAnalysis] {
            service->setConsumer(CatchAnalysis::Service::Consumer::Statistics, false);
        });
        connect(d->detailedStatsDialog, &DetailedStatsDialog::dialogClosed, d->catchAnalysis, [service = d->catchAnalysis] {
            service->setConsumer(CatchAnalysis::Service::Consumer::Statistics, false);
        });
        refresh();
        if (d->statsPanel)
            d->detailedStatsDialog->setStatistics(d->statsPanel->statistics());
    }
    // Always push the latest statistics when (re)showing the dialog, so
    // stale data from a previous chart is not displayed after switching.
    if (d->statsPanel)
        d->detailedStatsDialog->setStatistics(d->statsPanel->statistics());
    d->catchAnalysis->setConsumer(CatchAnalysis::Service::Consumer::Statistics, true);
    d->detailedStatsDialog->show();
    d->detailedStatsDialog->raise();
    d->detailedStatsDialog->activateWindow();
}

// ==================== beatmap root path ====================
QString MainWindow::beatmapRootPath() const
{
    return Settings::instance().defaultBeatmapPath();
}

QString MainWindow::chartPackName(const QString &sourceChartPath) const
{
    if (sourceChartPath.isEmpty())
        return {};

    const QDir chartDirectory = QFileInfo(sourceChartPath).absoluteDir();
    const QString chartLocation = chartDirectory.absolutePath();
    if (SessionPathUtils::isPathInsideRoot(d->importedPackDirectory, chartLocation))
        return d->importedPackName;

    const QDir library(beatmapRootPath());
    if (SessionPathUtils::isPathInsideRoot(library.absolutePath(), chartLocation))
    {
        const QString relativePath = library.relativeFilePath(chartLocation);
        if (relativePath != QStringLiteral("."))
            return relativePath.section('/', 0, 0);
    }
    return chartDirectory.dirName();
}

void MainWindow::enqueueDocumentTransaction(DocumentTransaction transaction)
{
    if (!transaction)
        return;

    d->documentTransactions.enqueue(std::move(transaction));
    if (d->documentTransactionRunning)
        return;

    d->documentTransactionRunning = true;
    DocumentTransaction next = d->documentTransactions.dequeue();
    next();
}

void MainWindow::finishDocumentTransaction()
{
    if (!d)
        return;

    d->documentTransactionRunning = false;
    if (d->documentTransactions.isEmpty())
        return;

    d->documentTransactionRunning = true;
    DocumentTransaction next = d->documentTransactions.dequeue();
    next();
}

void MainWindow::saveDocumentAsync(const QString &path,
                                   const QString &workingPath,
                                   bool syncResources,
                                   bool showProgress,
                                   DocumentSaveCompletion completion)
{
    if (!d->chartController || path.trimmed().isEmpty())
    {
        if (completion)
            completion(false, workingPath, tr("Chart save path is empty."));
        return;
    }

    Chart snapshot = *d->chartController->chart();
    const auto reviewSnapshot = d->reviewWorkspace ? d->reviewWorkspace->chartReviewState() : QJsonObject();
    const QString targetPath = path;
    const QString sessionWorkingPath = workingPath;
    enqueueDocumentTransaction(
        [this,
         snapshot = std::move(snapshot),
         reviewSnapshot,
         targetPath,
         sessionWorkingPath,
         syncResources,
         showProgress,
         completion = std::move(completion)]() mutable
        {
            struct SaveJobState
            {
                bool success = false;
                QString workingPath;
                QString error;
            };
            const auto state = std::make_shared<SaveJobState>();

            QPointer<QProgressDialog> progressGuard;
            if (showProgress)
            {
                auto *progressDialog = new QProgressDialog(
                    tr("Saving chart..."), QString(), 0, 0, this);
                progressDialog->setWindowTitle(tr("Save Chart"));
                progressDialog->setWindowModality(Qt::ApplicationModal);
                progressDialog->setCancelButton(nullptr);
                progressDialog->setMinimumDuration(0);
                progressDialog->show();
                progressGuard = progressDialog;
            }

            QThread *worker = QThread::create(
                [state,
                 snapshot = std::move(snapshot),
                 reviewSnapshot,
                 targetPath,
                 sessionWorkingPath,
                 syncResources]() mutable
                {
                    QString error;
                    bool success = ChartIO::save(targetPath, snapshot);
                    QString resolvedWorkingPath = sessionWorkingPath;
                    if (!success)
                    {
                        error = QObject::tr("Failed to save chart: %1").arg(targetPath);
                    }
                    else if (!sessionWorkingPath.isEmpty() &&
                             QDir::cleanPath(sessionWorkingPath) != QDir::cleanPath(targetPath))
                    {
                        if (!ChartIO::save(sessionWorkingPath, snapshot))
                        {
                            success = false;
                            error = QObject::tr("Failed to update working copy: %1")
                                        .arg(sessionWorkingPath);
                        }
                        else if (syncResources)
                        {
                            copyReferencedExternalResources(sessionWorkingPath, targetPath);
                            syncSidecarDirectoryForChart(sessionWorkingPath, targetPath);
                        }
                    }
                    else if (success && sessionWorkingPath.isEmpty())
                    {
                        if (!createWorkingCopyFromSource(targetPath,
                                                          &resolvedWorkingPath,
                                                          &error))
                        {
                            success = false;
                            if (error.isEmpty())
                                error = QObject::tr("Failed to create working copy.");
                        }
                    }

                    if (success && !reviewSnapshot.isEmpty())
                    {
                        success = CceReview::ReviewWorkspace::writeChartReview(targetPath, reviewSnapshot, &error);
                        if (success && !resolvedWorkingPath.isEmpty()
                            && QDir::cleanPath(resolvedWorkingPath) != QDir::cleanPath(targetPath))
                            success = CceReview::ReviewWorkspace::writeChartReview(resolvedWorkingPath, reviewSnapshot, &error);
                    }
                    state->success = success;
                    state->workingPath = resolvedWorkingPath;
                    state->error = error;
                });

            QObject::connect(worker, &QThread::finished, worker, &QThread::deleteLater);
            QObject::connect(worker,
                             &QThread::finished,
                             this,
                             [this,
                              state,
                              reviewSnapshot,
                              progressGuard,
                              completion = std::move(completion)]() mutable
                             {
                if (progressGuard)
                {
                    progressGuard->close();
                    progressGuard->deleteLater();
                }
                if (completion)
                    completion(state->success, state->workingPath, state->error);
                if (state->success && !reviewSnapshot.isEmpty() && d->reviewWorkspace
                    && reviewSnapshot != d->reviewWorkspace->chartReviewState())
                    d->isModified = true;
                finishDocumentTransaction();
            });
            worker->start();
        });
}

void MainWindow::persistRecoveryState()
{
    if(d->reviewWorkspace && d->reviewWorkspace->projectMode())return;
    if (d->workingChartPath.isEmpty() || !d->isModified)
    {
        removeRecoveryState();
        return;
    }
    if (workingSessionDirFromWorkingPath(d->workingChartPath).isEmpty())
    {
        Logger::warn(QString("Refusing to persist a recovery manifest for an out-of-root working path: %1")
                         .arg(d->workingChartPath));
        removeRecoveryState();
        return;
    }

    RecoverySessionState state;
    state.sourcePath = d->sourceChartPath;
    state.workingPath = d->workingChartPath;
    state.modified = d->isModified;
    writeRecoveryState(state);
}

void MainWindow::scheduleRecoverySnapshot()
{
    if(d->reviewWorkspace && d->reviewWorkspace->projectMode())return;
    if (!d->isModified || d->workingChartPath.isEmpty() || !d->chartController)
        return;
    if (d->recoverySnapshotTimer)
        d->recoverySnapshotTimer->start();
}

void MainWindow::flushRecoverySnapshot()
{
    if(d->reviewWorkspace && d->reviewWorkspace->projectMode())return;
    if (!d->isModified || d->workingChartPath.isEmpty() || !d->chartController)
        return;
    if (workingSessionDirFromWorkingPath(d->workingChartPath).isEmpty())
    {
        Logger::warn(QString("Refusing to write a recovery snapshot outside the session root: %1")
                         .arg(d->workingChartPath));
        removeRecoveryState();
        return;
    }

    const QString workingPath = d->workingChartPath;
    const quint64 documentGeneration = d->documentGeneration;
    saveDocumentAsync(
        workingPath,
        workingPath,
        false,
        false,
        [this, workingPath, documentGeneration](bool success,
                                                const QString &,
                                                const QString &error)
        {
            if (d->documentGeneration != documentGeneration)
                return;
            if (!success)
            {
                Logger::warn(QString("Failed to persist recovery snapshot: %1 (%2)")
                                 .arg(workingPath, error));
                return;
            }
            persistRecoveryState();
        });
}

void MainWindow::clearWorkingCopySession(bool removeWorkingFile)
{
    ++d->documentGeneration;
    if (d->recoverySnapshotTimer)
        d->recoverySnapshotTimer->stop();
    if (removeWorkingFile && !d->workingChartPath.isEmpty())
        removePathRecursively(workingSessionDirFromWorkingPath(d->workingChartPath));
    d->workingChartPath.clear();
    d->sourceChartPath.clear();
    d->importedPackDirectory.clear();
    d->importedPackName.clear();
    if (d->canvas)
        d->canvas->setSourceChartPath(QString());
    removeRecoveryState();
    cleanupSessionWorkingCopies(QString());
}

void MainWindow::setupAutoSaveTimer()
{
    if (d->autoSaveTimer)
    {
        d->autoSaveTimer->stop();
        d->autoSaveTimer->deleteLater();
    }
    d->autoSaveTimer = new QTimer(this);
    d->autoSaveTimer->setTimerType(Qt::CoarseTimer);
    d->autoSaveTimer->setInterval(Settings::instance().autoSaveIntervalSec() * 1000);
    connect(d->autoSaveTimer, &QTimer::timeout, this, [this]()
            { performAutoSaveTick(); });
    if (Settings::instance().autoSaveEnabled())
        d->autoSaveTimer->start();
}

void MainWindow::performAutoSaveTick()
{
    if (!Settings::instance().autoSaveEnabled())
        return;
    if (!d->isModified || !d->chartController)
        return;

    QString sourcePath = d->sourceChartPath;
    if (sourcePath.isEmpty())
        sourcePath = d->currentChartPath;
    if (sourcePath.isEmpty())
        return;

    const quint64 saveRevision = d->chartController->revision();
    const quint64 documentGeneration = d->documentGeneration;
    saveDocumentAsync(
        sourcePath,
        d->workingChartPath,
        true,
        false,
        [this, sourcePath, saveRevision, documentGeneration](bool success,
                                                             const QString &workingPath,
                                                             const QString &error)
        {
            if (d->documentGeneration != documentGeneration)
                return;
            if (!success)
            {
                Logger::warn(QString("Auto-save failed: %1 (%2)").arg(sourcePath, error));
                return;
            }

            d->sourceChartPath = sourcePath;
            d->currentChartPath = sourcePath;
            d->workingChartPath = workingPath;
            if (d->canvas)
                d->canvas->setSourceChartPath(sourcePath);
            if (d->chartController->revision() == saveRevision)
                d->isModified = false;
            persistRecoveryState();
            if (!d->isModified)
                statusBar()->showMessage(tr("Auto-saved: %1").arg(sourcePath), 1200);
        });
}

void MainWindow::tryRecoverPreviousSession()
{
    RecoverySessionState state;
    if (!readRecoveryState(&state))
    {
        cleanupSessionWorkingCopies(QString());
        return;
    }
    if (workingSessionDirFromWorkingPath(state.workingPath).isEmpty())
    {
        Logger::warn(QString("Ignoring recovery manifest with an out-of-root working path: %1")
                         .arg(state.workingPath));
        removeRecoveryState();
        cleanupSessionWorkingCopies(QString());
        return;
    }
    if (!state.modified)
    {
        removeRecoveryState();
        cleanupSessionWorkingCopies(QString());
        return;
    }
    if (!QFile::exists(state.workingPath))
    {
        removeRecoveryState();
        cleanupSessionWorkingCopies(QString());
        return;
    }

    QMessageBox::StandardButton choice = QMessageBox::question(
        this,
        tr("Recover Unsaved Session"),
        tr("Detected that the previous session may not have exited normally.\n"
           "Unsaved edits were found in a recovery working copy.\n"
           "Do you want to recover them now?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::Yes);
    if (choice != QMessageBox::Yes)
    {
        removePathRecursively(workingSessionDirFromWorkingPath(state.workingPath));
        removeRecoveryState();
        cleanupSessionWorkingCopies(QString());
        return;
    }

    bool recovered = false;
    {
        QScopedValueRollback<bool> loadingGuard(d->isLoadingChart, true);
        recovered = d->chartController->loadChart(state.workingPath);
    }
    if (!recovered)
    {
        QMessageBox::warning(this, tr("Recovery Failed"), tr("Failed to load the recovery working copy."));
        removePathRecursively(workingSessionDirFromWorkingPath(state.workingPath));
        removeRecoveryState();
        cleanupSessionWorkingCopies(QString());
        return;
    }

    ++d->documentGeneration;
    d->sourceChartPath = state.sourcePath;
    d->workingChartPath = state.workingPath;
    d->currentChartPath = state.sourcePath;
    d->editStatisticsChartPath = state.sourcePath;
    d->editStatistics = loadEditorStats(state.sourcePath);
    d->editSessionTimer.restart();
    refreshChartStatistics();
    if (d->canvas)
        d->canvas->setSourceChartPath(state.sourcePath);

    // 恢复音频加载（正常打开流程在 loadChartFile 中完成，崩溃恢复路径缺失此步骤）
    updatePlaybackAvailability(false);
    if (d->chartController && d->chartController->chart())
    {
        const MetaData &recoveryMeta = d->chartController->chart()->meta();
        const QString audioFile = recoveryMeta.audioFile;
        if (!audioFile.isEmpty())
        {
            const QString sourceDir = QFileInfo(state.sourcePath).absolutePath();
            const QString audioPath = sourceDir + "/" + audioFile;
            if (QFile::exists(audioPath))
            {
                d->playbackController->audioPlayer()->load(audioPath);
            }
            else
            {
                const QString msg = tr("Audio file not found: %1").arg(audioPath);
                statusBar()->showMessage(msg, 5000);
            }
        }
        d->lastLoadedAudioFile = recoveryMeta.audioFile;
        d->lastLoadedBackgroundFile = resolvedChartResourcePath(
            state.workingPath, recoveryMeta.backgroundFile);
    }

    d->isModified = true;
    d->canvas->update();
    if (d->pluginActionPanel)
    {
        d->pluginActionPanel->setViewportRange(
            d->canvas->timeDivision(), d->canvas->scrollBeat(),
            d->canvas->scrollBeat() + d->canvas->visibleBeatRange());
    }
    statusBar()->showMessage(tr("Recovered unsaved session"), 3000);
    cleanupSessionWorkingCopies(d->workingChartPath);
    persistRecoveryState();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!confirmSaveIfModified(tr("Closing the application will end this editing session.")))
    {
        event->ignore();
        return;
    }

    saveDockLayout();
    clearWorkingCopySession(true);
    event->accept();

    // ADS keeps floating containers alive so their panels can be reopened.
    // Queue the exit after this close event so those top-level windows cannot
    // keep the application event loop running after the editor is closed.
    Logger::info("Main window close accepted; scheduling application exit.");
    QTimer::singleShot(0, QCoreApplication::instance(), []()
                       { QCoreApplication::exit(0); });
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (firstLocalMczPathFromMimeData(event ? event->mimeData() : nullptr).isEmpty())
    {
        if (event)
            event->ignore();
        return;
    }

    event->acceptProposedAction();
}

void MainWindow::dragMoveEvent(QDragMoveEvent *event)
{
    if (firstLocalMczPathFromMimeData(event ? event->mimeData() : nullptr).isEmpty())
    {
        if (event)
            event->ignore();
        return;
    }

    event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QString mczPath = firstLocalMczPathFromMimeData(event ? event->mimeData() : nullptr);
    if (mczPath.isEmpty())
    {
        if (event)
            event->ignore();
        return;
    }

    event->acceptProposedAction();
    statusBar()->showMessage(tr("Importing MCZ: %1").arg(QFileInfo(mczPath).fileName()), 2000);
    loadChartFile(mczPath);
}

bool MainWindow::confirmSaveIfModified(const QString &reasonText)
{
    if (d->reviewWorkspace && d->reviewWorkspace->projectMode())
        return d->reviewWorkspace->confirmClose();
    if (!d->isModified)
        return true;

    QMessageBox::StandardButton choice = QMessageBox::warning(
        this,
        tr("Unsaved Changes"),
        tr("Current chart has unsaved changes.\n%1\nDo you want to save before continuing?")
            .arg(reasonText),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);

    if (choice == QMessageBox::Cancel)
        return false;

    if (choice == QMessageBox::Discard)
    {
        if (PluginManager *pm = activePluginManager())
            pm->notifyHostDiscardChanges(reasonText);
        return true;
    }

    QString savePath = d->sourceChartPath;
    if (savePath.isEmpty())
        savePath = d->currentChartPath;
    if (savePath.isEmpty())
    {
        savePath = QFileDialog::getSaveFileName(
            this,
            tr("Save Chart As"),
            Settings::instance().lastOpenPath(),
            tr("Malody Catch Chart (*.mc);;All Files (*.*)"));
        if (savePath.isEmpty())
            return false;
    }

    bool completed = false;
    bool saved = false;
    QString saveError;
    QEventLoop loop;
    const quint64 documentGeneration = d->documentGeneration;
    saveDocumentAsync(
        savePath,
        d->workingChartPath,
        true,
        true,
        [this,
         savePath,
         documentGeneration,
         &completed,
         &saved,
         &saveError,
         &loop](bool success,
                const QString &workingPath,
                const QString &error)
        {
            completed = true;
            if (d->documentGeneration != documentGeneration)
            {
                saved = false;
                saveError = tr("The active chart changed before saving completed.");
                loop.quit();
                return;
            }
            saved = success;
            saveError = error;
            if (success)
            {
                if (d->editStatisticsChartPath != savePath)
                {
                    saveEditorStats(d->editStatisticsChartPath, d->editStatistics);
                    d->editStatisticsChartPath = savePath;
                }
                d->sourceChartPath = savePath;
                d->currentChartPath = savePath;
                d->workingChartPath = workingPath;
                if (d->canvas)
                    d->canvas->setSourceChartPath(savePath);
                Settings::instance().setLastOpenPath(QFileInfo(savePath).absolutePath());
                d->isModified = false;
                persistRecoveryState();
                statusBar()->showMessage(tr("Saved: %1").arg(savePath), 2000);
                if (PluginManager *pm = activePluginManager())
                    pm->notifyChartSaved(savePath);
            }
            loop.quit();
        });
    if (!completed)
        loop.exec();
    if (!saved)
    {
        QMessageBox::critical(this,
                              tr("Error"),
                              saveError.isEmpty() ? tr("Failed to save chart.") : saveError);
        return false;
    }
    return true;
}

// ==================== New chart ====================
void MainWindow::newChart()
{
    Logger::info("New chart requested");

    if (!confirmSaveIfModified(tr("Creating a new chart will replace the current one in editor.")))
        return;

    // Step 1: Select audio file. Non-OGG audio is converted automatically.
    const QString audioPath = QFileDialog::getOpenFileName(
        this, tr("Select Audio File"), beatmapRootPath(),
        tr("Audio Files (*.ogg *.oga *.mp3 *.wav *.flac *.m4a *.aac *.wma "
           "*.opus *.aif *.aiff *.mka);;All Files (*.*)"));
    if (audioPath.isEmpty())
    {
        Logger::debug("New chart cancelled (no audio selected)");
        return;
    }

    const QFileInfo audioInfo(audioPath);
    const QString audioSuffix = audioInfo.suffix();                 // e.g. "ogg"
    const QString audioStem = audioInfo.completeBaseName();         // e.g. "Astral Sky,非可逆リズム - ..."

    // Malody charts can only reference OGG music, so non-OGG sources are
    // converted at the destination. Content-hash dedup only makes sense for
    // OGG sources (a freshly converted file can never byte-match an existing
    // OGG anyway).
    const bool sourceIsOgg = AudioConverter::isOggFile(audioPath);

    // Step 2: Build time-stamped identifiers up front.
    const uint timestamp = static_cast<uint>(QDateTime::currentSecsSinceEpoch());

    // Step 2.5: Check if identical audio already exists in beatmap dirs (dedup).
    const QString audioHash = sourceIsOgg ? computeFileQuickHash(audioPath) : QString();
    QString songDir;
    QString targetAudioName;
    QString targetAudioPath;
    bool reusedExisting = false;
    if (!audioHash.isEmpty())
    {
        QDirIterator dirIt(beatmapRootPath(), QDir::Dirs | QDir::NoDotAndDotDot);
        while (dirIt.hasNext())
        {
            dirIt.next();
            QDirIterator oggIt(dirIt.filePath(), {"*.ogg"}, QDir::Files);
            while (oggIt.hasNext())
            {
                oggIt.next();
                if (computeFileQuickHash(oggIt.filePath()) == audioHash)
                {
                    songDir = dirIt.filePath();
                    targetAudioName = QFileInfo(oggIt.filePath()).fileName();
                    targetAudioPath = oggIt.filePath();
                    reusedExisting = true;
                    Logger::info(QString("New chart - reuse existing audio in: %1").arg(songDir));
                    break;
                }
            }
            if (reusedExisting)
                break;
        }
    }

    const auto finishNewChart = [this,
                                 timestamp,
                                 audioStem](const QString &resolvedSongDir,
                                             const QString &resolvedTargetAudioName,
                                             const QString &resolvedTargetAudioPath)
    {
        // Step 5: Build default MetaData (title = original audio stem).
        MetaData meta;
        meta.title = audioStem;
        meta.artist.clear();
        meta.chartAuthor = d->reviewWorkspace ? d->reviewWorkspace->activeAuthorName() : QString();
        meta.difficulty = QStringLiteral("-New");
        meta.audioFile = resolvedTargetAudioName;
        meta.speed = 5;
        meta.firstBpm = 120.0;

        // Step 6: Create default chart and save to time-stamped .mc.
        Chart chart = ChartIO::createDefaultChart(meta);
        chart.setAudioSourceFullPath(resolvedTargetAudioPath);
        const QString mcPath = QDir(resolvedSongDir).filePath(QString::number(timestamp) + ".mc");
        if (!ChartIO::save(mcPath, chart))
        {
            QMessageBox::critical(this,
                                  tr("Error"),
                                  tr("Failed to create chart file:\n%1").arg(mcPath));
            return;
        }

        // Step 7: Auto-detect BPM and offset from the audio with progress dialog.
        auto *bpmProgress = new QProgressDialog(
            tr("Measuring BPM, please wait..."), QString(), 0, 0, this);
        bpmProgress->setWindowTitle(tr("Auto Timing"));
        bpmProgress->setWindowModality(Qt::WindowModal);
        bpmProgress->setCancelButton(nullptr);
        bpmProgress->setMinimumDuration(0);
        bpmProgress->show();
        const QPointer<QProgressDialog> progressGuard(bpmProgress);

        Logger::info(QString("New chart - measuring audio timing: %1").arg(resolvedTargetAudioPath));
        BpmDetector::detectFromFileDetailedAsync(
            this,
            resolvedTargetAudioPath,
            0.0,
            static_cast<double>(std::numeric_limits<int>::max()) * 1000.0,
            [this,
             progressGuard,
             chart = std::move(chart),
             meta,
             mcPath](bool detected,
                     BpmDetector::DetectionResult detResult,
                     const QString &detectionError) mutable
            {
                if (progressGuard)
                {
                    progressGuard->close();
                    progressGuard->deleteLater();
                }

                if (detected && detResult.bpm > 0.0)
                {
                    chart.meta().firstBpm = detResult.bpm;
                    chart.meta().offset = static_cast<int>(qRound(detResult.estimatedOffsetMs));
                    chart.bpmList().clear();
                    chart.addBpm(BpmEntry(0, 0, 1, detResult.bpm));
                    ChartIO::save(mcPath, chart);

                    statusBar()->showMessage(
                        tr("BPM detected: %1, offset: %2 ms")
                            .arg(QString::number(detResult.bpm, 'f', 1))
                            .arg(chart.meta().offset),
                        5000);
                }
                else
                {
                    Logger::warn(QString("New chart - auto-timing failed: %1").arg(detectionError));
                    statusBar()->showMessage(
                        tr("Auto-timing skipped (detection failed). Default BPM=120."), 5000);
                }

                Logger::info(QString("New chart created: %1 (title=%2, bpm=%3)")
                                 .arg(mcPath, meta.title, QString::number(chart.meta().firstBpm, 'f', 1)));

                // Step 8: Open the chart in editor.
                // The replacement was confirmed before the potentially long copy/
                // conversion/detection flow. Do not ask a second time when opening it.
                loadChartFile(mcPath, false);
            });
    };

    if (!reusedExisting)
    {
        // Step 3: Create new song subdirectory — truncate stem to keep total path under MAX_PATH.
        QString dirStem = sanitizeFileStem(audioStem);
        const int kMaxDirNameLen = 50;
        if (dirStem.length() > kMaxDirNameLen)
            dirStem = dirStem.left(kMaxDirNameLen).trimmed();
        songDir = QDir(beatmapRootPath()).filePath(dirStem);
        if (!QDir().mkpath(songDir))
        {
            QMessageBox::critical(this, tr("Error"), tr("Failed to create directory:\n%1").arg(songDir));
            return;
        }

        // Step 4: Copy audio file using short time-stamped name (avoid long paths).
        // Non-OGG sources are transcoded straight to "<timestamp>.ogg".
        targetAudioName = QString::number(timestamp) +
                          (sourceIsOgg ? QStringLiteral(".") + audioSuffix
                                       : QStringLiteral(".ogg"));
        targetAudioPath = QDir(songDir).filePath(targetAudioName);
        if (sourceIsOgg)
        {
            if (!QFile::copy(audioPath, targetAudioPath))
            {
                QMessageBox::critical(this, tr("Error"),
                                      tr("Failed to copy audio file to:\n%1").arg(targetAudioPath));
                return;
            }
        }
        else
        {
            AudioConverter::convertToOggWithProgressAsync(
                this,
                audioPath,
                targetAudioPath,
                [this, finishNewChart, songDir, targetAudioName, targetAudioPath](
                    bool success,
                    const QString &convertError)
                {
                    if (!success)
                    {
                        QMessageBox::critical(
                            this,
                            tr("Error"),
                            tr("Failed to convert audio to OGG:\n%1").arg(convertError));
                        return;
                    }
                    Logger::info(QString("New chart - audio converted successfully: %1").arg(targetAudioPath));
                    finishNewChart(songDir, targetAudioName, targetAudioPath);
                });
            return;
        }
    }

    finishNewChart(songDir, targetAudioName, targetAudioPath);
}

// ==================== Open chart file (.mc/.mcz) ====================
void MainWindow::openChart()
{
    QString startDir = Settings::instance().lastProjectPath();
    if (startDir.isEmpty() || !QDir(startDir).exists())
    {
        startDir = beatmapRootPath();
    }

    QString fileName = QFileDialog::getOpenFileName(this, tr("Open Chart"), startDir,
                                                    tr("Malody Catch Chart (*.mc *.mcz);;All Files (*.*)"));
    if (fileName.isEmpty())
        return;

    loadChartFile(fileName);
}

// ==================== Open folder ====================
void MainWindow::openFolder()
{
    QString startDir = Settings::instance().lastProjectPath();
    if (startDir.isEmpty() || !QDir(startDir).exists())
    {
        startDir = beatmapRootPath();
    }

    QString dirPath = QFileDialog::getExistingDirectory(this, tr("Open Folder"), startDir);
    if (dirPath.isEmpty())
        return;

    Settings::instance().setLastProjectPath(dirPath);
    Logger::info(QString("Opening folder: %1").arg(dirPath));

    QList<QPair<QString, QString>> charts = ProjectIO::findChartsInDirectory(dirPath);
    if (charts.isEmpty())
    {
        QMessageBox::information(this, tr("No Charts"), tr("No .mc files found in the selected folder."));
        return;
    }

    QString selectedPath = selectChartFromFolder(dirPath, charts, tr("Select Chart in Folder"));
    if (selectedPath.isEmpty())
        return;

    loadChartFile(selectedPath);
}

void MainWindow::openImportedLibrary()
{
    const QString beatmapDir = beatmapRootPath();
    QDir().mkpath(beatmapDir);

    const QString selectedPath = selectChartFromLibrary(beatmapDir);
    if (selectedPath.isEmpty())
        return;

    Settings::instance().setLastProjectPath(beatmapDir);
    loadChartFile(selectedPath);
}

// ==================== Load chart core logic ====================
bool MainWindow::loadChartForAutomation(const QString &filePath, QString *errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    const QFileInfo requestedInfo(filePath);
    if (!requestedInfo.isFile())
    {
        if (errorMessage)
            *errorMessage = tr("Chart does not exist: %1").arg(filePath);
        return false;
    }
    if (requestedInfo.suffix().compare(QStringLiteral("mc"), Qt::CaseInsensitive) != 0)
    {
        if (errorMessage)
            *errorMessage = tr("Automated chart loading requires an extracted .mc chart.");
        return false;
    }
    if (d->isModified)
    {
        if (errorMessage)
            *errorMessage = tr("Cannot load an automated test chart while the current chart has unsaved changes.");
        return false;
    }

    bool completed = false;
    bool loaded = false;
    QString loadError;
    QEventLoop loop;
    loadChartFile(requestedInfo.absoluteFilePath(),
                  false,
                  [&completed, &loaded, &loadError, &loop](bool success, const QString &error)
                  {
        completed = true;
        loaded = success;
        loadError = error;
        loop.quit();
    });
    if (!completed)
        loop.exec();
    if (!loaded)
    {
        if (errorMessage)
            *errorMessage = loadError.isEmpty() ? tr("The automated test chart could not be loaded.")
                                                : loadError;
        return false;
    }
    const QString loadedPath = QFileInfo(d->currentChartPath).absoluteFilePath();
    if (QDir::cleanPath(loadedPath).compare(QDir::cleanPath(requestedInfo.absoluteFilePath()),
                                            Qt::CaseInsensitive) != 0)
    {
        if (errorMessage)
            *errorMessage = tr("The automated test chart could not be loaded.");
        return false;
    }
    return true;
}
// ==================== Reload current chart ====================
void MainWindow::reloadChart()
{
    const QString path = d->sourceChartPath.isEmpty() ? d->currentChartPath : d->sourceChartPath;
    if (path.isEmpty() || !QFileInfo::exists(path))
    {
        statusBar()->showMessage(tr("No chart to reload."), 3000);
        return;
    }

    Logger::info(QString("Reloading chart: %1").arg(path));
    if (!confirmSaveIfModified(tr("Reloading the chart will discard unsaved changes.")))
        return;

    statusBar()->showMessage(tr("Reloading: %1").arg(QFileInfo(path).fileName()), 3000);
    loadChartFile(path, false);
}

void MainWindow::loadChartFile(const QString &filePath,
                               bool confirmUnsaved,
                               ChartLoadCompletion completion)
{
    Logger::info(QString("Loading chart file: %1").arg(filePath));
    if (confirmUnsaved
        && !confirmSaveIfModified(tr("Opening another chart will replace the current one in editor.")))
    {
        if (completion)
            completion(false, tr("Chart loading was cancelled."));
        return;
    }
    if (d->statsRefreshTimer)
        d->statsRefreshTimer->stop();
    if (!d->editStatisticsChartPath.isEmpty())
    {
        if (d->editSessionTimer.isValid())
            d->editStatistics.editTimeMs += d->editSessionTimer.restart();
        saveEditorStats(d->editStatisticsChartPath, d->editStatistics);
    }
    // Keep the current session and recovery manifest alive until the
    // replacement working copy has parsed and applied successfully. Every
    // early-return path below therefore leaves the open document recoverable.
    const QString previousWorkingChartPath = d->workingChartPath;

    QString actualChartPath = filePath;
    QString importedPackDirectory;
    QFileInfo fi(filePath);
    if (fi.suffix().toLower() == "mcz")
    {
        QString beatmapDir = beatmapRootPath();
        const QString baseName = fi.completeBaseName();
        const QString defaultTargetDir = beatmapDir + "/" + baseName;
        QString targetDir = defaultTargetDir;

        QDir().mkpath(beatmapDir);

        const bool defaultDirExists = QDir(defaultTargetDir).exists();
        const bool hasExistingImportedCharts = !ProjectIO::findChartsInDirectory(defaultTargetDir).isEmpty();
        if (defaultDirExists && hasExistingImportedCharts)
        {
            QMessageBox chooser(this);
            chooser.setIcon(QMessageBox::Question);
            chooser.setWindowTitle(tr("Chart Already Imported"));
            chooser.setText(tr("This song appears to be imported already."));
            chooser.setInformativeText(tr("Open an imported chart from the local library, or import this MCZ again into a new folder?"));

            QPushButton *openImportedBtn = chooser.addButton(tr("Open Imported"), QMessageBox::AcceptRole);
            QPushButton *reimportBtn = chooser.addButton(tr("Import Again"), QMessageBox::ActionRole);
            chooser.addButton(QMessageBox::Cancel);
            chooser.setDefaultButton(openImportedBtn);
            chooser.exec();

            if (chooser.clickedButton() == openImportedBtn)
            {
                const QString selectedChart = selectChartFromLibrary(beatmapDir, baseName);
                if (selectedChart.isEmpty())
                    return;
                actualChartPath = selectedChart;
                Settings::instance().setLastProjectPath(beatmapDir);
            }
            else if (chooser.clickedButton() == reimportBtn)
            {
                // 避免重复导入同名 MCZ 时目录冲突：自动追加序号。
                for (int i = 2; QDir(targetDir).exists(); ++i)
                {
                    targetDir = QString("%1/%2 (%3)").arg(beatmapDir, baseName).arg(i);
                }
            }
            else
            {
                return;
            }
        }

        if (actualChartPath == filePath)
        {
            QString extractedDir;
            if (!ProjectIO::extractMcz(filePath, targetDir, extractedDir))
            {
                QMessageBox::critical(this, tr("Error"), tr("Failed to extract MCZ file."));
                return;
            }

            QList<QPair<QString, QString>> charts = ProjectIO::findChartsInDirectory(extractedDir);
            if (charts.isEmpty())
            {
                QMessageBox::critical(this, tr("Error"), tr("No .mc files found in the extracted content."));
                return;
            }

            actualChartPath = selectChartFromList(charts, tr("Select Chart from MCZ"));
            if (actualChartPath.isEmpty())
                return;

            Settings::instance().setLastProjectPath(beatmapDir);
        }

        if (SessionPathUtils::isPathInsideRoot(targetDir, QFileInfo(actualChartPath).absolutePath()))
            importedPackDirectory = targetDir;
    }

    closePluginPanels(tr("Plugin panels were closed after chart switch."));

    createWorkingCopyFromSourceAsync(
        this,
        actualChartPath,
        [this,
         filePath,
         actualChartPath,
         importedPackDirectory,
         previousWorkingChartPath,
         completion = std::move(completion)](bool copied,
                                              const QString &workingChartPath,
                                              const QString &copyError) mutable
        {
            if (!copied)
            {
                if (completion)
                    completion(false,
                               copyError.isEmpty() ? tr("Failed to create working copy.")
                                                   : copyError);
                QMessageBox::critical(this,
                                      tr("Error"),
                                      copyError.isEmpty() ? tr("Failed to create working copy.")
                                                          : copyError);
                return;
            }

            loadWorkingChartAsync(
                this,
                d->chartController,
                workingChartPath,
                [this,
                 filePath,
                 actualChartPath,
                 importedPackDirectory,
                 previousWorkingChartPath,
                 workingChartPath,
                 completion = std::move(completion)](bool parsed,
                                                     Chart loadedChart,
                                                     const QString &loadChartError) mutable
                {
                    if (!parsed)
                    {
                        if (completion)
                            completion(false,
                                       loadChartError.isEmpty() ? tr("Failed to load chart.")
                                                                : loadChartError);
                        removePathRecursively(workingSessionDirFromWorkingPath(workingChartPath));
                        // 加载失败也重推统计：统计面板/详细统计窗口必须与当前实际加载的谱面一致。
                        refreshChartStatistics();
                        QMessageBox::critical(
                            this,
                            tr("Error"),
                            loadChartError.isEmpty() ? tr("Failed to load chart.") : loadChartError);
                        return;
                    }

                    bool chartLoaded = false;
                    {
                        QScopedValueRollback<bool> loadingGuard(d->isLoadingChart, true);
                        chartLoaded = d->chartController->loadChartFromData(
                            workingChartPath, std::move(loadedChart));
                    }
                    if (!chartLoaded)
                    {
                        if (completion)
                            completion(false, tr("Failed to apply loaded chart."));
                        removePathRecursively(workingSessionDirFromWorkingPath(workingChartPath));
                        refreshChartStatistics();
                        QMessageBox::critical(this, tr("Error"), tr("Failed to apply loaded chart."));
                        return;
                    }

                    ++d->documentGeneration;
                    if (d->recoverySnapshotTimer)
                        d->recoverySnapshotTimer->stop();
                    if (!previousWorkingChartPath.isEmpty() &&
                        QDir::cleanPath(previousWorkingChartPath) != QDir::cleanPath(workingChartPath))
                    {
                        removePathRecursively(workingSessionDirFromWorkingPath(previousWorkingChartPath));
                    }
                    removeRecoveryState();
                    cleanupSessionWorkingCopies(workingChartPath);

                    d->sourceChartPath = actualChartPath;
                    d->workingChartPath = workingChartPath;
                    d->currentChartPath = actualChartPath;
                    if (!importedPackDirectory.isEmpty())
                    {
                        d->importedPackDirectory = importedPackDirectory;
                        d->importedPackName = QFileInfo(filePath).completeBaseName();
                    }
                    else if (!SessionPathUtils::isPathInsideRoot(d->importedPackDirectory,
                                                                 QFileInfo(actualChartPath).absolutePath()))
                    {
                        d->importedPackDirectory.clear();
                        d->importedPackName.clear();
                    }
                    d->editStatisticsChartPath = actualChartPath;
                    d->editStatistics = loadEditorStats(actualChartPath);
                    d->editSessionTimer.restart();
                    refreshChartStatistics();
                    if (d->reloadChartAction)
                        d->reloadChartAction->setEnabled(true);
                    if (d->canvas)
                        d->canvas->setSourceChartPath(actualChartPath);
                    Settings::instance().setLastOpenPath(QFileInfo(actualChartPath).absolutePath());

                    if (QFileInfo(filePath).suffix().toLower() != "mcz")
                    {
                        Settings::instance().setLastProjectPath(QFileInfo(actualChartPath).absolutePath());
                    }

                    const QString chartDir = QFileInfo(actualChartPath).absolutePath();
                    const MetaData &loadedMeta = d->chartController->chart()->meta();
                    const QString audioFile = loadedMeta.audioFile;
                    updatePlaybackAvailability(false);
                    if (!audioFile.isEmpty())
                    {
                        // 优先使用 Chart 对象记录的音频源完整路径（已在加载时解析并重命名）
                        QString audioPath = d->chartController->chart()->audioSourceFullPath();
                        if (audioPath.isEmpty() || !QFile::exists(audioPath))
                        {
                            // 回退到基于原始谱面目录的路径
                            audioPath = QDir(chartDir).filePath(audioFile);
                        }

                        if (QFile::exists(audioPath))
                        {
                            d->playbackController->audioPlayer()->load(audioPath);
                            Logger::info(QString("MainWindow::loadChartFile - Loaded audio from: %1")
                                             .arg(audioPath));
                        }
                        else
                        {
                            const QString msg = tr("Audio file not found: %1").arg(audioPath);
                            statusBar()->showMessage(msg, 5000);
                            QMessageBox::warning(this, tr("Audio Load Error"), msg);
                        }
                    }

                    // Initialize resource cache for change detection（背景存解析后的绝对路径）。
                    d->lastLoadedAudioFile = loadedMeta.audioFile;
                    d->lastLoadedBackgroundFile =
                        resolvedChartResourcePath(d->workingChartPath, loadedMeta.backgroundFile);

                    // Force background refresh: during chart loading, isLoadingChart is true
                    // so the chartChanged handler's userEdit block (which normally refreshes
                    // the background) is skipped. The canvas' chartLoaded handler already
                    // invalidates its background cache unconditionally; this repaint keeps
                    // the frame in sync right away.
                    if (d->canvas)
                        d->canvas->refreshBackground();

                    // Reset playback state and position when switching charts
                    d->playbackController->stop();
                    d->playbackController->audioPlayer()->setAdjustedPosition(0);

                    d->canvas->update();
                    if (d->pluginActionPanel)
                    {
                        d->pluginActionPanel->setViewportRange(
                            d->canvas->timeDivision(),
                            d->canvas->scrollBeat(),
                            d->canvas->scrollBeat() + d->canvas->visibleBeatRange());
                    }
                    d->isModified = false;

                    persistRecoveryState();
                    statusBar()->showMessage(
                        tr("Loaded: %1").arg(QFileInfo(actualChartPath).fileName()), 3000);
                    if (completion)
                        completion(true, QString());
                });
        });
}
QString MainWindow::selectChartFromList(const QList<QPair<QString, QString>> &charts, const QString &title)
{
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.setStyleSheet(NativeWindowTheme::dialogStyleSheet(Settings::instance().backgroundColor()));
    dialog.setMinimumWidth(350);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Select a chart:")));

    QListWidget *list = new QListWidget();
    for (const auto &chart : charts)
    {
        QString display = chart.second;
        QListWidgetItem *item = new QListWidgetItem(display, list);
        item->setData(Qt::UserRole, chart.first);
        item->setToolTip(chart.first);
    }
    layout->addWidget(list);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted || list->currentItem() == nullptr)
        return QString();

    return list->currentItem()->data(Qt::UserRole).toString();
}

QString MainWindow::selectChartFromFolder(const QString &rootDir,
                                          const QList<QPair<QString, QString>> &charts,
                                          const QString &title)
{
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.setStyleSheet(NativeWindowTheme::dialogStyleSheet(Settings::instance().backgroundColor()));
    dialog.resize(620, 460);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Select a chart (grouped by song):")));

    QTreeWidget *tree = new QTreeWidget(&dialog);
    tree->setColumnCount(2);
    tree->setHeaderLabels(QStringList() << tr("Song / Folder / Chart") << tr("Difficulty"));
    tree->setRootIsDecorated(true);
    tree->setTextElideMode(Qt::ElideMiddle);
    constexpr int kPickerDifficultyColumnWidth = 150;
    constexpr int kPickerPrimaryMinWidth = 420;
    if (QHeaderView *header = tree->header())
    {
        header->setSectionResizeMode(0, QHeaderView::Interactive);
        header->setSectionResizeMode(1, QHeaderView::Fixed);
        header->setStretchLastSection(false);
    }
    tree->setColumnWidth(1, kPickerDifficultyColumnWidth);
    const int primaryMaxWidth = qMax(kPickerPrimaryMinWidth, dialog.width() - kPickerDifficultyColumnWidth - 72);
    const int savedPrimaryWidth = Settings::instance().chartPickerPrimaryColumnWidth();
    tree->setColumnWidth(0, qBound(kPickerPrimaryMinWidth, savedPrimaryWidth, primaryMaxWidth));
    layout->addWidget(tree);

    QHash<QString, QTreeWidgetItem *> songItems;
    QHash<QString, QTreeWidgetItem *> folderItems;
    QTreeWidgetItem *firstChartItem = nullptr;

    const QDir root(rootDir);
    for (const auto &chart : charts)
    {
        const QString chartPath = chart.first;
        const QString difficulty = chart.second;
        const QFileInfo chartInfo(chartPath);
        const QString relDir = root.relativeFilePath(chartInfo.absolutePath());
        const QString folderLabel = (relDir == "." || relDir.isEmpty()) ? tr("(Root)") : relDir;

        QString songTitle = chartSongTitleFromFile(chartPath);
        if (songTitle.isEmpty())
        {
            const QString fallback = chartInfo.absoluteDir().dirName();
            songTitle = fallback.isEmpty() ? chartInfo.completeBaseName() : fallback;
        }

        QTreeWidgetItem *songItem = songItems.value(songTitle, nullptr);
        if (!songItem)
        {
            songItem = new QTreeWidgetItem(tree);
            songItem->setText(0, songTitle);
            songItem->setExpanded(true);
            songItems.insert(songTitle, songItem);
        }

        const QString folderKey = songTitle + QStringLiteral("||") + folderLabel;
        QTreeWidgetItem *folderItem = folderItems.value(folderKey, nullptr);
        if (!folderItem)
        {
            folderItem = new QTreeWidgetItem(songItem);
            folderItem->setText(0, folderLabel);
            folderItem->setExpanded(true);
            folderItems.insert(folderKey, folderItem);
        }

        QTreeWidgetItem *chartItem = new QTreeWidgetItem(folderItem);
        chartItem->setText(0, chartInfo.fileName());
        chartItem->setText(1, difficulty);
        chartItem->setData(0, Qt::UserRole, chartPath);
        chartItem->setToolTip(0, chartPath);
        if (!firstChartItem)
            firstChartItem = chartItem;
    }

    if (tree->topLevelItemCount() == 0)
    {
        QMessageBox::information(this, tr("No Charts"), tr("No .mc files found in the selected folder."));
        return QString();
    }

    tree->expandToDepth(1);
    if (firstChartItem)
        tree->setCurrentItem(firstChartItem);

    connect(tree, &QTreeWidget::itemDoubleClicked, &dialog, [&dialog](QTreeWidgetItem *item, int)
            {
        if (!item->data(0, Qt::UserRole).toString().isEmpty())
            dialog.accept(); });

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    const int dialogResult = dialog.exec();
    Settings::instance().setChartPickerPrimaryColumnWidth(tree->columnWidth(0));
    if (dialogResult != QDialog::Accepted || tree->currentItem() == nullptr)
        return QString();

    const QString selectedPath = tree->currentItem()->data(0, Qt::UserRole).toString();
    if (selectedPath.isEmpty())
    {
        QMessageBox::information(this, tr("Select Chart"), tr("Please select a chart item, not a song or folder group."));
        return QString();
    }

    return selectedPath;
}

QString MainWindow::selectChartFromLibrary(const QString &libraryRoot, const QString &preferredSong)
{
    QDir rootDir(libraryRoot);
    if (!rootDir.exists())
        return QString();

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Imported Chart Library"));
    dialog.setStyleSheet(NativeWindowTheme::dialogStyleSheet(Settings::instance().backgroundColor()));
    dialog.resize(560, 420);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Select a chart from imported songs:")));

    QTreeWidget *tree = new QTreeWidget(&dialog);
    tree->setColumnCount(2);
    tree->setHeaderLabels(QStringList() << tr("Song / Chart") << tr("Difficulty"));
    tree->setRootIsDecorated(true);
    tree->setTextElideMode(Qt::ElideMiddle);
    constexpr int kPickerDifficultyColumnWidth = 150;
    constexpr int kPickerPrimaryMinWidth = 420;
    if (QHeaderView *header = tree->header())
    {
        header->setSectionResizeMode(0, QHeaderView::Interactive);
        header->setSectionResizeMode(1, QHeaderView::Fixed);
        header->setStretchLastSection(false);
    }
    tree->setColumnWidth(1, kPickerDifficultyColumnWidth);
    const int primaryMaxWidth = qMax(kPickerPrimaryMinWidth, dialog.width() - kPickerDifficultyColumnWidth - 72);
    const int savedPrimaryWidth = Settings::instance().chartPickerPrimaryColumnWidth();
    tree->setColumnWidth(0, qBound(kPickerPrimaryMinWidth, savedPrimaryWidth, primaryMaxWidth));
    layout->addWidget(tree);

    QStringList songDirs = rootDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &songName : songDirs)
    {
        const QString songPath = rootDir.absoluteFilePath(songName);
        const QList<QPair<QString, QString>> charts = ProjectIO::findChartsInDirectory(songPath);
        if (charts.isEmpty())
            continue;

        QTreeWidgetItem *songItem = new QTreeWidgetItem(tree);
        songItem->setText(0, songName);
        songItem->setExpanded(songName == preferredSong);

        for (const auto &chart : charts)
        {
            QTreeWidgetItem *chartItem = new QTreeWidgetItem(songItem);
            chartItem->setText(0, QFileInfo(chart.first).fileName());
            chartItem->setText(1, chart.second);
            chartItem->setData(0, Qt::UserRole, chart.first);
            chartItem->setToolTip(0, chart.first);
        }

        if (songName == preferredSong && songItem->childCount() > 0)
            tree->setCurrentItem(songItem->child(0));
    }

    if (tree->topLevelItemCount() == 0)
    {
        QMessageBox::information(this, tr("No Charts"), tr("No imported .mc files were found in the local library."));
        return QString();
    }

    tree->expandToDepth(0);
    connect(tree, &QTreeWidget::itemDoubleClicked, &dialog, [&dialog](QTreeWidgetItem *item, int)
            {
        if (!item->data(0, Qt::UserRole).toString().isEmpty())
            dialog.accept(); });

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    const int dialogResult = dialog.exec();
    Settings::instance().setChartPickerPrimaryColumnWidth(tree->columnWidth(0));
    if (dialogResult != QDialog::Accepted || tree->currentItem() == nullptr)
        return QString();

    const QString selectedPath = tree->currentItem()->data(0, Qt::UserRole).toString();
    if (selectedPath.isEmpty())
    {
        QMessageBox::information(this, tr("Select Chart"), tr("Please select a chart item, not a song folder."));
        return QString();
    }

    return selectedPath;
}

void MainWindow::switchDifficulty()
{
    if (!d->chartController || !d->chartController->chart())
    {
        QMessageBox::information(this, tr("No Chart"), tr("No chart is currently open."));
        return;
    }

    QString currentDir = QFileInfo(d->currentChartPath).absolutePath();
    QList<QPair<QString, QString>> charts = ProjectIO::findChartsInDirectory(currentDir);
    if (charts.size() <= 1)
    {
        QMessageBox::information(this, tr("No Other Charts"), tr("No other difficulties found in this directory."));
        return;
    }

    QList<QPair<QString, QString>> otherCharts;
    for (const auto &chart : charts)
    {
        if (chart.first != d->currentChartPath)
            otherCharts.append(chart);
    }
    if (otherCharts.isEmpty())
    {
        QMessageBox::information(this, tr("No Other Charts"), tr("No other difficulties found."));
        return;
    }

    QString newPath = selectChartFromList(otherCharts, tr("Switch Difficulty"));
    if (newPath.isEmpty())
        return;

    loadChartFile(newPath);
}

void MainWindow::saveChart()
{
    if (d->reviewWorkspace && d->reviewWorkspace->projectMode()) {
        d->reviewWorkspace->saveProjectDialog(); return;
    }
    Logger::info("Save chart requested");
    QString currentPath = d->sourceChartPath;
    if (currentPath.isEmpty())
        currentPath = d->currentChartPath;
    if (currentPath.isEmpty())
    {
        currentPath = QFileDialog::getSaveFileName(
            this,
            tr("Save Chart As"),
            Settings::instance().lastOpenPath(),
            tr("Malody Catch Chart (*.mc);;All Files (*.*)"));
        if (currentPath.isEmpty())
        {
            Logger::debug("Save cancelled (empty current path and user cancelled Save As)");
            return;
        }
    }

    const quint64 saveRevision = d->chartController->revision();
    const quint64 documentGeneration = d->documentGeneration;
    saveDocumentAsync(
        currentPath,
        d->workingChartPath,
        true,
        true,
        [this, currentPath, saveRevision, documentGeneration](bool success,
                                                              const QString &workingPath,
                                                              const QString &error)
        {
            if (d->documentGeneration != documentGeneration)
                return;
            if (!success)
            {
                Logger::error("Failed to save chart: " + currentPath + " (" + error + ")");
                QMessageBox::critical(
                    this,
                    tr("Error"),
                    error.isEmpty() ? tr("Failed to save chart.") : error);
                return;
            }

            if (d->editStatisticsChartPath != currentPath)
            {
                saveEditorStats(d->editStatisticsChartPath, d->editStatistics);
                d->editStatisticsChartPath = currentPath;
            }
            d->sourceChartPath = currentPath;
            d->currentChartPath = currentPath;
            d->workingChartPath = workingPath;
            if (d->canvas)
                d->canvas->setSourceChartPath(currentPath);
            Settings::instance().setLastOpenPath(QFileInfo(currentPath).absolutePath());
            if (d->chartController->revision() == saveRevision)
                d->isModified = false;
            persistRecoveryState();
            statusBar()->showMessage(tr("Saved: %1").arg(currentPath), 2000);
            Logger::info("Chart saved: " + currentPath);
            if (PluginManager *pm = activePluginManager())
                pm->notifyChartSaved(currentPath);
        });
}

void MainWindow::saveChartAs()
{
    if (d->reviewWorkspace && d->reviewWorkspace->projectMode()) {
        d->reviewWorkspace->saveProjectDialog(); return;
    }
    Logger::info("Save chart as requested");
    QString fileName = QFileDialog::getSaveFileName(this, tr("Save Chart As"), Settings::instance().lastOpenPath(),
                                                    tr("Malody Catch Chart (*.mc);;All Files (*.*)"));
    if (fileName.isEmpty())
    {
        Logger::debug("Save as cancelled");
        return;
    }
    const quint64 saveRevision = d->chartController->revision();
    const quint64 documentGeneration = d->documentGeneration;
    saveDocumentAsync(
        fileName,
        d->workingChartPath,
        true,
        true,
        [this, fileName, saveRevision, documentGeneration](bool success,
                                                           const QString &workingPath,
                                                           const QString &error)
        {
            if (d->documentGeneration != documentGeneration)
                return;
            if (!success)
            {
                Logger::error("Failed to save chart as: " + fileName + " (" + error + ")");
                QMessageBox::critical(
                    this,
                    tr("Error"),
                    error.isEmpty() ? tr("Failed to save chart.") : error);
                return;
            }

            if (d->editStatisticsChartPath != fileName)
            {
                saveEditorStats(d->editStatisticsChartPath, d->editStatistics);
                d->editStatisticsChartPath = fileName;
            }
            d->sourceChartPath = fileName;
            d->currentChartPath = fileName;
            d->workingChartPath = workingPath;
            if (d->canvas)
                d->canvas->setSourceChartPath(fileName);
            if (d->chartController->revision() == saveRevision)
                d->isModified = false;
            persistRecoveryState();
            statusBar()->showMessage(tr("Saved: %1").arg(fileName), 2000);
            Logger::info("Chart saved as: " + fileName);
            if (PluginManager *pm = activePluginManager())
                pm->notifyChartSaved(fileName);
        });
}

void MainWindow::mergeCharts()
{
    if (!d->chartMergeDialog)
    {
        d->chartMergeDialog = new ChartMergeDialog(beatmapRootPath(), this);
        connect(d->chartMergeDialog, &ChartMergeDialog::previewRequested, this, [this](const QString &path) {
            if (!confirmSaveIfModified(tr("Preview merged charts"))) return;
            // The merge workspace can be regenerated or closed independently.
            // Keep the imported project saveable after its temporary files go away.
            const QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                                 + "/merged-charts/" + QUuid::createUuid().toString(QUuid::WithoutBraces);
            const QString imported = QDir(root).filePath("merged.cceproj");
            QString error;
            if (!QDir().mkpath(root) || !QFile::copy(path, imported))
            {
                QMessageBox::warning(this, tr("Merge Charts"), tr("Cannot import merged preview."));
                return;
            }
            if (!d->reviewWorkspace->openProject(imported, &error))
                QMessageBox::warning(this, tr("Merge Charts"), error);
            else
            {
                d->reviewWorkspace->showPanel();
                statusBar()->showMessage(tr("Merged charts loaded with one layer per segment."), 6000);
            }
        });
    }
    d->chartMergeDialog->show();
    d->chartMergeDialog->raise();
    d->chartMergeDialog->activateWindow();
}

void MainWindow::exportMcz()
{
    exportMczInternal(false);
}

void MainWindow::exportMczPure()
{
    exportMczInternal(true);
}

void MainWindow::exportMczInternal(bool pureMode)
{
    Logger::info(pureMode ? "Export .mcz (pure) requested"
                          : "Export .mcz requested");

    if (d->currentChartPath.isEmpty())
    {
        QMessageBox::information(this, tr("No Chart"), tr("Please open a chart first before exporting."));
        return;
    }

    const bool exportProject = d->reviewWorkspace && d->reviewWorkspace->projectMode();
    QString exportChartPath = d->workingChartPath;
    if (exportChartPath.isEmpty() || !QFile::exists(exportChartPath))
        exportChartPath = d->currentChartPath;

    QString suggestedStem;
    if (!exportProject)
    {
        QDirIterator charts(QFileInfo(exportChartPath).absolutePath(), {QStringLiteral("*.mc")},
                            QDir::Files, QDirIterator::Subdirectories);
        if (charts.hasNext())
        {
            charts.next();
            if (charts.hasNext())
                suggestedStem = sanitizeFileStem(chartPackName(d->currentChartPath));
        }
    }
    if (suggestedStem.isEmpty() && d->chartController && d->chartController->chart())
        suggestedStem = sanitizeFileStem(d->chartController->chart()->meta().title);
    if (suggestedStem.isEmpty())
        suggestedStem = sanitizeFileStem(QFileInfo(d->currentChartPath).completeBaseName());
    if (suggestedStem.isEmpty())
        suggestedStem = "chart";

    QString initialDir;
    const QString lastPath = Settings::instance().lastOpenPath();
    if (!lastPath.isEmpty())
    {
        const QFileInfo lastInfo(lastPath);
        if (lastInfo.exists() && lastInfo.isDir())
            initialDir = lastInfo.absoluteFilePath();
        else if (!lastInfo.absolutePath().isEmpty())
            initialDir = lastInfo.absolutePath();
    }
    if (initialDir.isEmpty())
        initialDir = QFileInfo(d->currentChartPath).absolutePath();

    const QString initialPath = QDir(initialDir).filePath(suggestedStem + ".mcz");
    const QString dialogTitle = pureMode ? tr("Export .mcz (Pure)") : tr("Export .mcz");
    QString fileName = QFileDialog::getSaveFileName(this, dialogTitle, initialPath,
                                                    tr("Malody Catch Pack (*.mcz);;All Files (*.*)"));
    if (fileName.isEmpty())
    {
        Logger::debug(pureMode ? "Export .mcz (pure) cancelled" : "Export .mcz cancelled");
        return;
    }

    try
    {
        Logger::info(QString("MainWindow::exportMczInternal - Exporting to: %1 (mode=%2)")
                         .arg(fileName, pureMode ? "pure" : "full"));

        if(exportProject) {
            QTemporaryDir staging;
            QString error;
            const QString chart=staging.filePath("chart.mc");
            if(!staging.isValid() || !d->reviewWorkspace->exportChart(chart,{},&error) ||
                !ProjectIO::exportToMczPure(fileName,chart)) {
                QMessageBox::critical(this,tr("Error"),error.isEmpty()?tr("Failed to export chart to MCZ format."):error);
                return;
            }
            statusBar()->showMessage(tr("Exported: %1").arg(fileName),3000);
            return;
        }

        // Export from the session working copy, not directly from the source directory.
        // currentChartPath is the last explicitly saved source .mc and can lag behind
        // the in-memory editor state. Snapshot the current chart into the working copy
        // first so metadata changes (notably offset) are included in the MCZ.
        if (!d->chartController || !d->chartController->chart() ||
            !ChartIO::save(exportChartPath, *d->chartController->chart()))
        {
            Logger::error(QString("MainWindow::exportMczInternal - Failed to snapshot current chart before export: %1")
                              .arg(exportChartPath));
            QMessageBox::critical(this,
                                  tr("Error"),
                                  tr("Failed to save the current chart state before export."));
            return;
        }

        Logger::debug(QString("MainWindow::exportMczInternal - Packing current working state from: %1")
                          .arg(exportChartPath));

        const bool ok = pureMode
                            ? ProjectIO::exportToMczPure(fileName, exportChartPath)
                            : ProjectIO::exportToMcz(fileName, exportChartPath);
        if (ok)
        {
            statusBar()->showMessage(tr("Exported: %1").arg(fileName), 3000);
            Logger::info(QString("MainWindow::exportMczInternal - Successfully exported to: %1").arg(fileName));
            QMessageBox::information(this, tr("Success"), tr("Chart exported successfully to:\n%1").arg(fileName));
        }
        else
        {
            Logger::error(QString("MainWindow::exportMczInternal - Failed to export to: %1").arg(fileName));
            QMessageBox::critical(this, tr("Error"), tr("Failed to export chart to MCZ format."));
        }
    }
    catch (const std::exception &e)
    {
        Logger::error(QString("MainWindow::exportMczInternal - Exception: %1").arg(e.what()));
        QMessageBox::critical(this, tr("Error"), tr("Exception during export: %1").arg(e.what()));
    }
    catch (...)
    {
        Logger::error("MainWindow::exportMczInternal - Unknown exception");
        QMessageBox::critical(this, tr("Error"), tr("Unknown exception during export."));
    }
}

// ==================== Undo / Redo ====================
void MainWindow::undo()
{
    if (d->chartController)
    {
        Logger::debug("Undo triggered");
        ++d->editStatistics.undoCount;
        if (!d->chartController->canUndo() && d->canvas && d->canvas->isNoteChainModeActive())
        {
            d->canvas->noteChainEditor()->undo();
            return;
        }
        const QString actionText = d->chartController->nextUndoActionText();
        d->chartController->undo();
        if (d->canvas && d->canvas->noteChainEditor())
            d->canvas->noteChainEditor()->onHostUndo(actionText);
        if (PluginManager *pm = activePluginManager())
            pm->notifyHostUndo(actionText);
    }
}

void MainWindow::redo()
{
    if (d->chartController)
    {
        Logger::debug("Redo triggered");
        ++d->editStatistics.redoCount;
        if (!d->chartController->canRedo() && d->canvas && d->canvas->isNoteChainModeActive())
        {
            d->canvas->noteChainEditor()->redo();
            return;
        }
        const QString actionText = d->chartController->nextRedoActionText();
        d->chartController->redo();
        if (d->canvas && d->canvas->noteChainEditor())
            d->canvas->noteChainEditor()->onHostRedo(actionText);
        if (PluginManager *pm = activePluginManager())
            pm->notifyHostRedo(actionText);
    }
}

void MainWindow::toggleColorMode(bool on)
{
    Logger::info(QString("Color mode toggled to %1").arg(on));
    Settings::instance().setColorNoteEnabled(on);
    d->canvas->setColorMode(on);
    if (d->previewWidget)
        d->previewWidget->setColorMode(on);
}

void MainWindow::toggleTimelineDivisionColorMode(bool on)
{
    Logger::info(QString("Timeline division color mode toggled to %1").arg(on));
    Settings::instance().setTimelineDivisionColorEnabled(on);
    if (d->canvas)
        d->canvas->refreshRenderSettings();
}

void MainWindow::openTimelineDivisionColorSettings()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Timeline Division Color Advanced Settings"));
    QVBoxLayout *layout = new QVBoxLayout(&dialog);

    const QColor baseBg = Settings::instance().backgroundColor();
    const QColor fg = sidebarTextColorFor(baseBg);
    const bool darkTheme = (fg.lightness() > 128);
    const QColor panelBg = darkTheme ? baseBg.lighter(108) : baseBg.darker(103);
    const QColor panelInputBg = darkTheme ? panelBg.lighter(120) : panelBg.darker(105);
    const QColor panelButtonBg = darkTheme ? panelBg.lighter(132) : panelBg.darker(112);
    const QColor panelBorder = darkTheme ? panelBg.lighter(165) : panelBg.darker(145);
    const QColor selectionText = darkTheme ? QColor(20, 20, 20) : QColor(245, 245, 245);
    dialog.setStyleSheet(QString(
                             "QDialog { background-color: %1; color: %2; }"
                             "QLabel, QCheckBox, QRadioButton, QGroupBox { color: %2; }"
                             "QGroupBox { border: 1px solid %4; margin-top: 8px; padding-top: 8px; }"
                             "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: %2; }"
                             "QLineEdit, QComboBox, QListWidget { background-color: %3; color: %2; border: 1px solid %4; }"
                             "QListWidget::item:selected { background-color: %5; color: %6; }"
                             "QPushButton { background-color: %5; color: %2; border: 1px solid %4; padding: 3px 8px; }")
                             .arg(panelBg.name(), fg.name(), panelInputBg.name(),
                                  panelBorder.name(), panelButtonBg.name(), selectionText.name()));

    QCheckBox *enableCheck = new QCheckBox(tr("Enable Timeline Division Coloring"), &dialog);
    enableCheck->setChecked(Settings::instance().timelineDivisionColorEnabled());
    layout->addWidget(enableCheck);

    QFormLayout *form = new QFormLayout;
    QComboBox *presetCombo = new QComboBox(&dialog);
    presetCombo->addItem(tr("Custom"), "custom");
    presetCombo->addItem(tr("Classic"), "classic");
    presetCombo->addItem(tr("All"), "all");
    const QString preset = Settings::instance().timelineDivisionColorPreset().toLower();
    const int presetIndex = qMax(0, presetCombo->findData(preset));
    presetCombo->setCurrentIndex(presetIndex);
    form->addRow(tr("Preset:"), presetCombo);
    layout->addLayout(form);

    QGroupBox *customGroup = new QGroupBox(tr("Custom Rules"), &dialog);
    QVBoxLayout *customLayout = new QVBoxLayout(customGroup);

    QLabel *commonLabel = new QLabel(tr("Common divisions:"), customGroup);
    customLayout->addWidget(commonLabel);

    QWidget *commonWrap = new QWidget(customGroup);
    QHBoxLayout *commonLayout = new QHBoxLayout(commonWrap);
    commonLayout->setContentsMargins(0, 0, 0, 0);
    commonLayout->setSpacing(8);

    const QList<int> commonDivisions = {1, 2, 3, 4, 6, 8, 12, 16, 24, 32};
    const QList<int> savedCustom = Settings::instance().timelineDivisionColorCustomDivisions();
    QHash<int, QCheckBox *> commonChecks;
    for (int div : commonDivisions)
    {
        QCheckBox *cb = new QCheckBox(QString("/%1").arg(div), commonWrap);
        cb->setChecked(savedCustom.contains(div));
        commonChecks.insert(div, cb);
        commonLayout->addWidget(cb);
    }
    commonLayout->addStretch(1);
    customLayout->addWidget(commonWrap);

    QLabel *extraLabel = new QLabel(tr("Extra divisions (manual):"), customGroup);
    customLayout->addWidget(extraLabel);

    QListWidget *extraList = new QListWidget(customGroup);
    for (int div : savedCustom)
    {
        if (!commonDivisions.contains(div))
            extraList->addItem(QString::number(div));
    }
    customLayout->addWidget(extraList);

    QHBoxLayout *addRow = new QHBoxLayout;
    QLineEdit *addEdit = new QLineEdit(customGroup);
    addEdit->setPlaceholderText(tr("Enter denominator, e.g. 48"));
    QPushButton *addBtn = new QPushButton(tr("Add"), customGroup);
    QPushButton *removeBtn = new QPushButton(tr("Remove Selected"), customGroup);
    addRow->addWidget(addEdit, 1);
    addRow->addWidget(addBtn);
    addRow->addWidget(removeBtn);
    customLayout->addLayout(addRow);

    layout->addWidget(customGroup);

    auto refreshCustomEnabled = [presetCombo, customGroup]()
    {
        const QString p = presetCombo->currentData().toString().toLower();
        customGroup->setEnabled(p == "custom");
    };
    refreshCustomEnabled();
    connect(presetCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [refreshCustomEnabled](int)
            { refreshCustomEnabled(); });

    connect(addBtn, &QPushButton::clicked, &dialog, [this, addEdit, extraList, commonDivisions]()
            {
        bool ok = false;
        const int v = addEdit->text().trimmed().toInt(&ok);
        if (!ok || v <= 0)
        {
            QMessageBox::warning(this, tr("Invalid Division"), tr("Please enter a positive integer denominator."));
            return;
        }
        if (commonDivisions.contains(v))
        {
            QMessageBox::information(this, tr("Already In Common List"), tr("This division is already in common rules. Please use its checkbox."));
            return;
        }
        for (int i = 0; i < extraList->count(); ++i)
        {
            if (extraList->item(i)->text().toInt() == v)
                return;
        }
        extraList->addItem(QString::number(v));
        addEdit->clear(); });

    connect(removeBtn, &QPushButton::clicked, &dialog, [extraList]()
            { qDeleteAll(extraList->selectedItems()); });

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted)
        return;

    const bool enabled = enableCheck->isChecked();
    const QString selectedPreset = presetCombo->currentData().toString().toLower();
    QList<int> customRules;
    for (int div : commonDivisions)
    {
        QCheckBox *cb = commonChecks.value(div, nullptr);
        if (cb && cb->isChecked())
            customRules.append(div);
    }
    for (int i = 0; i < extraList->count(); ++i)
    {
        bool ok = false;
        const int v = extraList->item(i)->text().toInt(&ok);
        if (ok && v > 0)
            customRules.append(v);
    }

    Settings::instance().setTimelineDivisionColorEnabled(enabled);
    Settings::instance().setTimelineDivisionColorPreset(selectedPreset);
    Settings::instance().setTimelineDivisionColorCustomDivisions(customRules);

    if (d->timelineDivisionColorAction)
        d->timelineDivisionColorAction->setChecked(enabled);
    if (d->canvas)
        d->canvas->refreshRenderSettings();
}

void MainWindow::toggleHyperfruitMode(bool on)
{
    Logger::info(QString("Hyperfruit mode toggled to %1").arg(on));
    Settings::instance().setHyperfruitOutlineEnabled(on);
    d->canvas->setHyperfruitEnabled(on);
    if (d->previewWidget)
        d->previewWidget->setHyperfruitEnabled(on);
}

void MainWindow::toggleRainRewardPreview(bool on)
{
    Logger::info(QString("Rain reward preview toggled to %1").arg(on));
    Settings::instance().setRainRewardPreviewEnabled(on);
    if (d->canvas)
        d->canvas->setRainRewardPreviewEnabled(on);
    if (d->previewWidget)
        d->previewWidget->setRainRewardPreviewEnabled(on);
}

void MainWindow::toggleVerticalFlip(bool flipped)
{
    Logger::info(QString("Vertical flip toggled to %1").arg(flipped));
    Settings::instance().setVerticalFlip(flipped);
    d->canvas->setVerticalFlip(flipped);
}

void MainWindow::updatePlaybackAvailability(bool canPlay)
{
    d->audioPlaybackReady = canPlay;
    if (d->playAction)
        d->playAction->setEnabled(canPlay);
}

void MainWindow::togglePlayback()
{
    if (!d->audioPlaybackReady)
    {
        statusBar()->showMessage(tr("Audio is not ready. Please reload a valid audio file."), 3000);
        return;
    }
    if (d->playbackController->state() == PlaybackController::Playing)
    {
        d->playbackController->pause();
        Logger::debug("Playback paused");
    }
    else
    {
        double startTime = d->canvas->currentPlayTime();
        const Chart *chart = d->chartController->chart();
        if (chart)
        {
            const QVector<BpmEntry> &bpmList = chart->bpmList();
            int offset = chart->meta().offset;
            int timeDivision = d->canvas ? d->canvas->timeDivision() : 4;
            startTime = MathUtils::snapTimeToGrid(startTime, bpmList, offset, timeDivision);
        }
        d->playbackController->playFromTime(startTime);
        if (d->playbackController->state() == PlaybackController::Playing)
            Logger::debug(QString("Playback started from %1ms").arg(startTime));
        else
            Logger::warn(QString("Playback start request rejected at %1ms").arg(startTime));
    }
}

bool MainWindow::event(QEvent *event)
{
    const bool profileBackingStoreUpdate =
        event && event->type() == QEvent::UpdateRequest &&
        d && d->playbackController &&
        d->playbackController->state() == PlaybackController::Playing &&
        PlaybackStutterProbe::sessionActive();
    QElapsedTimer timer;
    if (profileBackingStoreUpdate)
        timer.start();

    const bool handled = QMainWindow::event(event);

    if (profileBackingStoreUpdate)
    {
        const double elapsedMs =
            static_cast<double>(timer.nsecsElapsed()) / 1000000.0;
        const double frameBudgetMs =
            1000.0 / qMax(1.0, d->playbackController->effectiveFrameRate());
        PlaybackStutterProbe::recordDuration(
            QStringLiteral("ui.backing_store.MainWindow.UpdateRequest"),
            elapsedMs,
            frameBudgetMs,
            true);
    }
    return handled;
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange)
    {
        retranslateUi();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::retranslateUi()
{
    setWindowTitle(tr("Catch Chart Editor"));
    updateDockTitles();
    createMenus();
    if (d->mainToolBar)
        d->mainToolBar->setWindowTitle(tr("Tools"));
    if (d->pluginToolBar)
        d->pluginToolBar->setWindowTitle(tr("Plugins"));
    if (d->notePanelAction)
        d->notePanelAction->setText(tr("Note"));
    if (d->bpmPanelAction)
        d->bpmPanelAction->setText(tr("BPM"));
    if (d->metaPanelAction)
        d->metaPanelAction->setText(tr("Meta"));
    if (d->curvePanelAction)
        d->curvePanelAction->setText(tr("Curve"));
    if (d->pluginManagerToolbarAction)
        d->pluginManagerToolbarAction->setText(tr("Plugins"));
    if (d->pluginToolModeToolbarAction)
        d->pluginToolModeToolbarAction->setText(tr("Launch Curve Tool"));
    if (d->leftPanel)
        d->leftPanel->retranslateUi();
    if (d->notePanel)
        d->notePanel->retranslateUi();
    if (d->pluginActionPanel)
        d->pluginActionPanel->retranslateUi();
    if (d->bpmPanel)
        d->bpmPanel->retranslateUi();
    if (d->metaPanel)
        d->metaPanel->retranslateUi();
    if (d->statsPanel)
        d->statsPanel->retranslateUi();
    if (d->detailedStatsDialog)
        d->detailedStatsDialog->retranslateUi();
    applySidebarTheme();
    Logger::debug("UI retranslated");
}

void MainWindow::moveView()
{
    if (!d->workbenchLayout)
    {
        statusBar()->showMessage(tr("View movement is available in the classic workbench."),
                                 2500);
        return;
    }

    const QList<QPair<QString, QString>> views = {
        {QStringLiteral("navigation"), tr("Navigation")},
        {QStringLiteral("preview"), tr("Realtime Preview")},
        {QStringLiteral("note"), tr("Note Editor")},
        {QStringLiteral("bpm"), tr("BPM & Timing")},
        {QStringLiteral("meta"), tr("Metadata")}};
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Move View"));
    QFormLayout form(&dialog);
    auto *viewCombo = new QComboBox(&dialog);
    for (const auto &view : views)
    {
        if (d->workbenchLayout->panePart(view.first))
            viewCombo->addItem(view.second, view.first);
    }
    if (viewCombo->count() == 0)
        return;

    auto *locationCombo = new QComboBox(&dialog);
    locationCombo->addItem(tr("Primary Sidebar"),
                           static_cast<int>(WorkbenchLayout::Part::PrimarySidebar));
    locationCombo->addItem(tr("Realtime Preview"),
                           static_cast<int>(WorkbenchLayout::Part::PreviewArea));
    locationCombo->addItem(tr("Auxiliary Sidebar"),
                           static_cast<int>(WorkbenchLayout::Part::AuxiliarySidebar));
    locationCombo->addItem(tr("Bottom Panel"),
                           static_cast<int>(WorkbenchLayout::Part::BottomPanel));
    form.addRow(tr("View:"), viewCombo);
    form.addRow(tr("Location:"), locationCombo);

    auto syncLocation = [this, viewCombo, locationCombo]()
    {
        WorkbenchLayout::Part part = WorkbenchLayout::Part::Editor;
        if (!d->workbenchLayout->panePart(viewCombo->currentData().toString(), &part))
            return;
        const int index = locationCombo->findData(static_cast<int>(part));
        if (index >= 0)
            locationCombo->setCurrentIndex(index);
    };
    connect(viewCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            &dialog, [syncLocation](int) { syncLocation(); });

    QString currentViewId = QStringLiteral("note");
    if (d->currentRightPanel == d->bpmPanel)
        currentViewId = QStringLiteral("bpm");
    else if (d->currentRightPanel == d->metaPanel)
        currentViewId = QStringLiteral("meta");
    const int currentIndex = viewCombo->findData(currentViewId);
    if (currentIndex >= 0)
        viewCombo->setCurrentIndex(currentIndex);
    syncLocation();

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         &dialog);
    form.addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;

    const QString paneId = viewCombo->currentData().toString();
    const auto targetPart = static_cast<WorkbenchLayout::Part>(
        locationCombo->currentData().toInt());
    if (!d->workbenchLayout->movePane(paneId, targetPart))
    {
        QMessageBox::warning(this, tr("Move View"),
                             tr("The selected view could not be moved."));
        return;
    }

    saveClassicLayoutState();
    configureNotePanelScrollArea();
    applySidebarTheme();
    statusBar()->showMessage(tr("View moved."), 2000);
}

void MainWindow::resetViewLocation()
{
    if (!d->workbenchLayout)
    {
        statusBar()->showMessage(tr("View locations are available in the classic workbench."),
                                 2500);
        return;
    }

    const QList<QPair<QString, QString>> views = {
        {QStringLiteral("navigation"), tr("Navigation")},
        {QStringLiteral("preview"), tr("Realtime Preview")},
        {QStringLiteral("note"), tr("Note Editor")},
        {QStringLiteral("bpm"), tr("BPM & Timing")},
        {QStringLiteral("meta"), tr("Metadata")}};
    QStringList ids;
    QStringList labels;
    for (const auto &view : views)
    {
        if (d->workbenchLayout->panePart(view.first))
        {
            ids.append(view.first);
            labels.append(view.second);
        }
    }
    if (ids.isEmpty())
        return;

    QString currentViewId = QStringLiteral("note");
    if (d->currentRightPanel == d->bpmPanel)
        currentViewId = QStringLiteral("bpm");
    else if (d->currentRightPanel == d->metaPanel)
        currentViewId = QStringLiteral("meta");
    const int currentIndex = qMax(0, ids.indexOf(currentViewId));
    bool accepted = false;
    const QString label = QInputDialog::getItem(
        this, tr("Reset View Location"), tr("View:"), labels, currentIndex, false, &accepted);
    if (!accepted)
        return;

    const int index = labels.indexOf(label);
    if (index < 0 || !d->workbenchLayout->resetPaneLocation(ids.at(index)))
    {
        QMessageBox::warning(this, tr("Reset View Location"),
                             tr("The selected view location could not be reset."));
        return;
    }

    saveClassicLayoutState();
    configureNotePanelScrollArea();
    applySidebarTheme();
    statusBar()->showMessage(tr("View location reset."), 2000);
}

void MainWindow::showEditorPanel(QWidget *panel)
{
    if (!panel)
        return;

    if (!d->floatingToolWindowsEnabled)
    {
        if (panel == d->notePanel || panel == d->bpmPanel || panel == d->metaPanel)
        {
            d->currentRightPanel = panel;
            QString panelId = QStringLiteral("note");
            if (panel == d->bpmPanel)
                panelId = QStringLiteral("bpm");
            else if (panel == d->metaPanel)
                panelId = QStringLiteral("meta");
            Settings::instance().setClassicRightPanelId(panelId);
        }
        if (d->notePanel)
        {
            if (d->workbenchLayout)
                d->workbenchLayout->setPaneVisible(QStringLiteral("note"),
                                                    panel == d->notePanel);
            else
                d->notePanel->setVisible(panel == d->notePanel);
        }
        if (d->bpmPanel)
        {
            if (d->workbenchLayout)
                d->workbenchLayout->setPaneVisible(QStringLiteral("bpm"),
                                                    panel == d->bpmPanel);
            else
                d->bpmPanel->setVisible(panel == d->bpmPanel);
        }
        if (d->metaPanel)
        {
            if (d->workbenchLayout)
                d->workbenchLayout->setPaneVisible(QStringLiteral("meta"),
                                                    panel == d->metaPanel);
            else
                d->metaPanel->setVisible(panel == d->metaPanel);
        }
        // PaneContainer::setPaneVisible() owns visibility in the stable classic
        // workbench. Re-showing Note's scroll host here would undo hiding it
        // whenever BPM or Meta is selected. Only the old legacy fallback
        // layout uses one shared scroll area that must be shown explicitly.
        if (!d->workbenchLayout && d->legacyRightScrollArea)
            d->legacyRightScrollArea->show();
        return;
    }

    ads::CDockWidget *dock = nullptr;
    if (panel == d->notePanel)
        dock = d->notePanelDock;
    else if (panel == d->bpmPanel)
        dock = d->bpmPanelDock;
    else if (panel == d->metaPanel)
        dock = d->metaPanelDock;
    else if (panel == d->leftPanel)
        dock = d->leftPanelDock;
    else if (panel == d->previewWidget)
        dock = d->previewDock;

    if (!dock)
        return;

    showDockPanel(dock);
}

void MainWindow::showDockPanel(ads::CDockWidget *dock)
{
    if (!dock)
        return;

    if (!d->floatingToolWindowsEnabled
        && (dock == d->pluginToolsDock || dock == d->curveToolsDock))
    {
        if (dock == d->pluginToolsDock)
        {
            Settings::instance().setClassicPluginToolsVisible(true);
            if (d->notePanel)
                d->notePanel->setEmbeddedPluginToolsVisible(true);
        }

        showEditorPanel(d->notePanel);
        QScrollArea *scrollArea = d->legacyRightScrollArea;
        if (d->workbenchLayout)
        {
            if (PaneContainer *container = d->workbenchLayout->paneContainerForPane(
                    QStringLiteral("note")))
            {
                scrollArea = container->scrollAreaForPane(QStringLiteral("note"));
            }
        }
        if (dock == d->pluginToolsDock && scrollArea)
        {
            const QPointer<QScrollArea> scrollAreaGuard(scrollArea);
            const QPointer<PluginActionPanel> pluginPanelGuard(d->pluginActionPanel);
            // Showing the embedded panel changes the note page's content height.
            // Wait for its layout pass before scrolling, otherwise the old
            // geometry can leave the plugin controls clipped at the viewport edge.
            QTimer::singleShot(0, this, [scrollAreaGuard, pluginPanelGuard]()
            {
                if (scrollAreaGuard && pluginPanelGuard)
                    scrollAreaGuard->ensureWidgetVisible(pluginPanelGuard, 0, 0);
            });
        }
        return;
    }

    dock->toggleView(true);
    dock->setAsCurrentTab();
    dock->raise();
    dock->activateWindow();
}

void MainWindow::configureCompactToolDock(ads::CDockWidget *dock)
{
    if (!dock)
        return;

    dock->setFeature(ads::CDockWidget::NoTab, true);
    DockLayoutPolicy::applyCompactToolDockPolicy(dock);
    if (!dock->property("compactToolDockConfigured").toBool())
    {
        dock->setProperty("compactToolDockConfigured", true);
        const QPointer<ads::CDockWidget> guardedDock(dock);
        const auto scheduleRefresh = [this, guardedDock]()
        {
            QTimer::singleShot(0, this, [this, guardedDock]()
                               {
                if (guardedDock)
                    updateCompactToolDockHandle(guardedDock); });
        };
        connect(dock, &ads::CDockWidget::topLevelChanged, this,
                [scheduleRefresh](bool) { scheduleRefresh(); });
        connect(dock, &ads::CDockWidget::viewToggled, this,
                [scheduleRefresh](bool) { scheduleRefresh(); });
    }

    updateCompactToolDockHandle(dock);
}

void MainWindow::updateCompactToolDockHandle(ads::CDockWidget *dock)
{
    DockLayoutPolicy::applyCompactToolDockPolicy(dock);
    if (!dock || !dock->dockAreaWidget())
        return;

    ads::CDockAreaTitleBar *titleBar = dock->dockAreaWidget()->titleBar();
    if (!titleBar)
        return;

    // A floating container already has a native window caption. Its content
    // must be freely resizable, so remove the dock-only natural-height policy.
    if (dock->isFloating())
    {
        titleBar->hide();
        DockLayoutPolicy::refreshCompactToolDockPolicies(d->dockManager);
        return;
    }

    titleBar->setProperty("compactToolHandle", true);
    titleBar->setCursor(Qt::SizeAllCursor);
    titleBar->setToolTip(titleBar->titleBarButtonToolTip(ads::TitleBarButtonUndock));
    titleBar->setFixedHeight(22);
    titleBar->style()->unpolish(titleBar);
    titleBar->style()->polish(titleBar);
    const ads::TitleBarButton hiddenButtons[] = {
        ads::TitleBarButtonTabsMenu,
        ads::TitleBarButtonUndock,
        ads::TitleBarButtonClose,
        ads::TitleBarButtonAutoHide,
        ads::TitleBarButtonMinimize};
    for (ads::TitleBarButton buttonId : hiddenButtons)
    {
        if (ads::CTitleBarButton *button = titleBar->button(buttonId))
            button->setShowInTitleBar(false);
    }

    QLabel *title = titleBar->findChild<QLabel *>(
        QStringLiteral("compactToolDockTitle"), Qt::FindDirectChildrenOnly);
    QLabel *grip = titleBar->findChild<QLabel *>(
        QStringLiteral("compactToolDockGrip"), Qt::FindDirectChildrenOnly);
    if (!title || !grip)
    {
        // Hide the normal tab text and window buttons. The transparent label
        // pair only paints the pane header; mouse events continue to reach the
        // full ADS title bar, giving the user a much larger drag target.
        const QList<QWidget *> titleItems = titleBar->findChildren<QWidget *>(
            QString(), Qt::FindDirectChildrenOnly);
        for (QWidget *item : titleItems)
            item->hide();

        title = new QLabel(titleBar);
        title->setObjectName(QStringLiteral("compactToolDockTitle"));
        title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        title->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        title->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        title->setFixedHeight(22);

        grip = new QLabel(QStringLiteral("⠿"), titleBar);
        grip->setObjectName(QStringLiteral("compactToolDockGrip"));
        grip->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        grip->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        grip->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        grip->setFixedHeight(22);
        grip->setToolTip(titleBar->titleBarButtonToolTip(ads::TitleBarButtonUndock));
        titleBar->insertWidget(0, grip);
        titleBar->insertWidget(0, title);
    }

    if (auto *splitter = qobject_cast<QSplitter *>(dock->dockAreaWidget()->parentWidget()))
    {
        splitter->setProperty("compactToolStack", true);
        splitter->setHandleWidth(3);
        splitter->style()->unpolish(splitter);
        splitter->style()->polish(splitter);
    }

    title->setText(dock->windowTitle());
    title->setToolTip(dock->windowTitle());
    title->show();
    grip->show();
    titleBar->show();
    DockLayoutPolicy::refreshCompactToolDockPolicies(d->dockManager);
}

void MainWindow::saveDockLayout()
{
    // Import replaces the saved layout as well. Do not overwrite it with the
    // still-running pre-import UI while the user exits to restart.
    if (d->settingsImportPendingRestart)
        return;
    Settings::instance().setMainWindowGeometry(saveGeometry());
    if (d->dockManager && d->floatingToolWindowsEnabled)
        Settings::instance().setDockLayoutState(d->dockManager->saveState(kDockLayoutVersion));
    else if (!d->floatingToolWindowsEnabled)
        saveClassicLayoutState();
}

bool MainWindow::restoreDockLayout()
{
    if (!d->dockManager)
        return false;

    // Defensive guard: the legacy (non-floating) layout does not use the ADS
    // state at all, so restoring it here would only create transient floating
    // containers that get torn down again right away.
    if (d->floatingToolWindowsInitialized && !d->floatingToolWindowsEnabled)
        return false;

    const QByteArray state = Settings::instance().dockLayoutState();
    if (state.isEmpty())
    {
        ensureWorkspaceDockVisible();
        return false;
    }

    if (!d->dockManager->restoreState(state, kDockLayoutVersion))
    {
        Logger::warn("Failed to restore ADS panel layout; reverting to defaults.");
        Settings::instance().clearDockLayoutState();
        if (!d->defaultDockLayoutState.isEmpty())
            d->dockManager->restoreState(d->defaultDockLayoutState, kDockLayoutVersion);
        ensureWorkspaceDockVisible();
        return false;
    }
    ensureWorkspaceDockVisible();
    return true;
}

void MainWindow::resetDockLayout()
{
    if (!d->dockManager)
        return;

    if (!d->floatingToolWindowsEnabled)
    {
        Settings::instance().clearClassicLayoutState();
        d->currentRightPanel = d->notePanel;
        if (d->workbenchLayout)
        {
            d->workbenchLayout->resetState();
            d->workbenchLayout->setPaneVisible(QStringLiteral("navigation"), true);
        }
        if (d->notePanel)
        {
            if (d->workbenchLayout)
                d->workbenchLayout->setPaneVisible(QStringLiteral("note"), true);
            else
                d->notePanel->setVisible(true);
            d->notePanel->setEmbeddedPluginToolsVisible(false);
        }
        if (d->bpmPanel)
        {
            if (d->workbenchLayout)
                d->workbenchLayout->setPaneVisible(QStringLiteral("bpm"), false);
            else
                d->bpmPanel->setVisible(false);
        }
        if (d->metaPanel)
        {
            if (d->workbenchLayout)
                d->workbenchLayout->setPaneVisible(QStringLiteral("meta"), false);
            else
                d->metaPanel->setVisible(false);
        }
        if (d->legacySplitter && !d->workbenchLayout)
            d->legacySplitter->setSizes({150, 200, 700, 300});
        statusBar()->showMessage(tr("Classic panel layout reset."), 2000);
        return;
    }

    if (d->defaultDockLayoutState.isEmpty())
        return;
    if (!d->dockManager->restoreState(d->defaultDockLayoutState, kDockLayoutVersion))
    {
        statusBar()->showMessage(tr("Failed to reset panel layout."), 3000);
        return;
    }

    Settings::instance().clearDockLayoutState();
    ensureWorkspaceDockVisible();
    if (d->notePanelDock)
        d->notePanelDock->setAsCurrentTab();
    if (d->timingToolsDock)
        d->timingToolsDock->setAsCurrentTab();
    statusBar()->showMessage(tr("Panel layout reset."), 2000);
}

void MainWindow::updateDockTitles()
{
    if (d->workspaceDock)
        d->workspaceDock->setWindowTitle(tr("Chart Workspace"));
    if (d->leftPanelDock)
        d->leftPanelDock->setWindowTitle(tr("Navigation"));
    if (d->previewDock)
        d->previewDock->setWindowTitle(tr("Realtime Preview"));
    if (d->notePanelDock)
        d->notePanelDock->setWindowTitle(
            d->floatingToolWindowsEnabled ? tr("Note Input") : tr("Note Editor"));
    if (d->timingToolsDock)
        d->timingToolsDock->setWindowTitle(tr("Timing & Grid"));
    if (d->playbackSpeedToolsDock)
        d->playbackSpeedToolsDock->setWindowTitle(tr("Playback Speed"));
    if (d->rangeToolsDock)
        d->rangeToolsDock->setWindowTitle(tr("Range Select"));
    if (d->mirrorToolsDock)
        d->mirrorToolsDock->setWindowTitle(tr("Mirror Flip"));
    if (d->curveToolsDock)
        d->curveToolsDock->setWindowTitle(tr("Curve Tools"));
    if (d->pluginToolsDock)
        d->pluginToolsDock->setWindowTitle(tr("Plugin Tools"));
    if (d->bpmPanelDock)
        d->bpmPanelDock->setWindowTitle(tr("BPM & Timing"));
    if (d->metaPanelDock)
        d->metaPanelDock->setWindowTitle(tr("Metadata"));
    if (d->statsToolsDock)
        d->statsToolsDock->setWindowTitle(tr("Chart Statistics"));

    if (d->floatingToolWindowsEnabled)
    {
        const QList<ads::CDockWidget *> toolDocks = {
            d->timingToolsDock, d->playbackSpeedToolsDock,
            d->rangeToolsDock, d->mirrorToolsDock,
            d->curveToolsDock, d->pluginToolsDock, d->statsToolsDock};
        for (ads::CDockWidget *dock : toolDocks)
            updateCompactToolDockHandle(dock);
    }
}

// ==================== Paste 288 division option slot ====================
void MainWindow::togglePaste288Division(bool enabled)
{
    Settings::instance().setPasteUse288Division(enabled);
    Logger::info(QString("Paste 288 division: %1").arg(enabled ? "enabled" : "disabled"));
    statusBar()->showMessage(
        enabled ? tr("Paste timing: quantize to 1/288")
                : tr("Paste timing: preserve normal timing"),
        2500);
    if (d->canvas)
        d->canvas->update();
}

void MainWindow::changeLanguage()
{
    QAction *act = qobject_cast<QAction *>(sender());
    if (!act)
        return;

    const QString languageCode = act->data().toString();
    const QString languageName = act->text();
    if (languageCode.isEmpty() || languageCode == Settings::instance().language())
        return;

    if (!Translator::instance().setLanguage(languageCode))
    {
        QMessageBox::warning(this, tr("Language"), tr("Failed to load language pack: %1").arg(languageCode));
        return;
    }

    Settings::instance().setLanguage(languageCode);

    QTimer::singleShot(0, this, [this]()
                       {
        if (PluginManager *pm = activePluginManager())
        {
            pm->reloadPlugins();
            refreshPluginUiExtensions();
        } });

    statusBar()->showMessage(tr("Language changed to %1").arg(languageName), 2000);
}

void MainWindow::checkForUpdates()
{
    statusBar()->showMessage(tr("Checking for updates..."), 2000);

    auto *manager = new QNetworkAccessManager(this);
    QNetworkRequest request(QUrl("https://api.github.com/repos/ChuanYuanNotBoat/Malody_Catch_Editor/releases/latest"));
    request.setHeader(QNetworkRequest::UserAgentHeader, "CatchChartEditor Update Checker");
    request.setRawHeader("Accept", "application/vnd.github+json");

    QNetworkReply *reply = manager->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, manager]()
            {
        const QString currentVersion = QCoreApplication::applicationVersion();
        if (reply->error() != QNetworkReply::NoError)
        {
            QMessageBox::warning(this,
                                 tr("Check for Updates"),
                                 tr("Update check failed: %1").arg(reply->errorString()));
            reply->deleteLater();
            manager->deleteLater();
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const QJsonObject obj = doc.object();
        const QString latestTag = obj.value("tag_name").toString();
        const QString latestName = obj.value("name").toString();
        const QString latestVersion = latestTag.isEmpty() ? latestName : latestTag;
        const QString releaseUrl = obj.value("html_url").toString("https://github.com/ChuanYuanNotBoat/Malody_Catch_Editor/releases/latest");

        const int cmp = compareSemver(currentVersion, latestVersion);
        if (cmp < 0)
        {
            QMessageBox box(this);
            box.setIcon(QMessageBox::Information);
            box.setWindowTitle(tr("Update Available"));
            box.setText(tr("A newer version is available."));
            box.setInformativeText(tr("Current: %1\nLatest: %2\n\nOpen release page?")
                                       .arg(currentVersion, latestVersion));
            QPushButton *openButton = box.addButton(tr("Open Release Page"), QMessageBox::AcceptRole);
            box.addButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() == openButton)
                QDesktopServices::openUrl(QUrl(releaseUrl));
        }
        else if (cmp == 0)
        {
            QMessageBox::information(this,
                                     tr("Check for Updates"),
                                     tr("You are using the latest version.\nCurrent: %1").arg(currentVersion));
        }
        else
        {
            QMessageBox::information(this,
                                     tr("Check for Updates"),
                                     tr("Current version appears newer than latest release.\nCurrent: %1\nLatest: %2")
                                         .arg(currentVersion, latestVersion));
        }

        reply->deleteLater();
        manager->deleteLater(); });
}

void MainWindow::showHelpPage()
{
    showInfoCenter(0);
}

void MainWindow::showAboutPage()
{
    showInfoCenter(1);
}

void MainWindow::showVersionPage()
{
    showInfoCenter(2);
}

void MainWindow::showLogsPage()
{
    showInfoCenter(4);
}

void MainWindow::showInfoCenter(int initialTab)
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Help Center"));
    dialog.setStyleSheet(NativeWindowTheme::dialogStyleSheet(Settings::instance().backgroundColor()));
    dialog.resize(840, 600);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);

    QTabWidget *tabs = new QTabWidget(&dialog);
    layout->addWidget(tabs, 1);

    const QString docsDir = QCoreApplication::applicationDirPath() + "/docs";

    // Help tab: user-facing documentation.
    QTextBrowser *helpBrowser = new QTextBrowser(&dialog);
    helpBrowser->setOpenExternalLinks(true);
    setBrowserContentFromDoc(
        helpBrowser,
        QStringList{docsDir + "/help.md"},
        tr("# Help Documentation\n\n"
           "Create a `docs/help.md` file to customize this page.\n\n"
           "Quick start:\n"
           "1. Open a `.mc` chart.\n"
           "2. Choose edit mode in the right panel.\n"
           "3. Edit notes and save/export `.mcz`."));
    tabs->addTab(helpBrowser, tr("Help"));

    // About tab: keep it flexible for long-form "mixed" content.
    QTextBrowser *aboutBrowser = new QTextBrowser(&dialog);
    aboutBrowser->setOpenExternalLinks(true);
    setBrowserContentFromDoc(
        aboutBrowser,
        QStringList{docsDir + "/about.md"},
        tr("# About\n\n"
           "Create a `docs/about.md` file to customize this page."));
    tabs->addTab(aboutBrowser, tr("About"));

    // Version tab: show build/runtime version information.
    QTextBrowser *versionBrowser = new QTextBrowser(&dialog);
    versionBrowser->setOpenExternalLinks(true);
    const QString versionDoc = loadDocText(QStringList{docsDir + "/version.md"});
    const QString historyDoc = loadDocText(QStringList{
        docsDir + "/history.md",
        docsDir + "/changelog.md"});
    QString versionMarkdown = QString("# %1\n\n"
                                      "- **%2** %3\n"
                                      "- **%4** %5\n"
                                      "- **%6** %7\n"
                                      "- **%8** %9\n\n")
                                  .arg(QCoreApplication::applicationName(),
                                       tr("Application Version:"),
                                       QCoreApplication::applicationVersion(),
                                       tr("Qt Runtime:"),
                                       qVersion(),
                                       tr("Build ABI:"),
                                       QSysInfo::buildAbi(),
                                       tr("Operating System:"),
                                       QSysInfo::prettyProductName());
    if (!versionDoc.trimmed().isEmpty())
    {
        versionMarkdown += tr("## Version Notes\n\n");
        versionMarkdown += versionDoc;
        versionMarkdown += "\n\n";
    }
    versionMarkdown += tr("## History Updates\n\n"
                          "Open the **History** tab for collapsible long update notes.");
    versionBrowser->setMarkdown(versionMarkdown);
    tabs->addTab(versionBrowser, tr("Version"));

    // History tab: collapsible long update notes.
    QWidget *historyTab = new QWidget(&dialog);
    QVBoxLayout *historyLayout = new QVBoxLayout(historyTab);
    QLabel *historyHint = new QLabel(tr("Long update notes are grouped by prefix and version and can be collapsed."), historyTab);
    historyHint->setWordWrap(true);
    historyLayout->addWidget(historyHint);

    QTreeWidget *historyTree = new QTreeWidget(historyTab);
    historyTree->setHeaderHidden(true);
    historyLayout->addWidget(historyTree, 1);

    QHBoxLayout *historyButtons = new QHBoxLayout;
    QPushButton *expandAllBtn = new QPushButton(tr("Expand All"), historyTab);
    QPushButton *collapseAllBtn = new QPushButton(tr("Collapse All"), historyTab);
    historyButtons->addWidget(expandAllBtn);
    historyButtons->addWidget(collapseAllBtn);
    historyButtons->addStretch(1);
    historyLayout->addLayout(historyButtons);

    const QList<HistorySection> sections = parseHistorySections(historyDoc);
    const QList<HistoryPrefixGroup> groups = groupHistorySectionsByPrefix(sections);
    if (groups.isEmpty())
    {
        auto *emptyItem = new QTreeWidgetItem(historyTree);
        emptyItem->setText(0, tr("No history document found. Put one in `docs/history.md` or `docs/changelog.md`."));
    }
    else
    {
        for (int g = 0; g < groups.size(); ++g)
        {
            const HistoryPrefixGroup &group = groups[g];
            auto *groupItem = new QTreeWidgetItem(historyTree);
            groupItem->setText(0, group.label);

            for (int i = 0; i < group.sections.size(); ++i)
            {
                const HistorySection &section = group.sections[i];
                auto *sectionItem = new QTreeWidgetItem(groupItem);
                sectionItem->setText(0, section.title);
                for (const QString &line : section.lines)
                {
                    auto *lineItem = new QTreeWidgetItem(sectionItem);
                    lineItem->setText(0, line);
                }
                sectionItem->setExpanded(g == 0 && i == 0);
            }
            groupItem->setExpanded(g == 0);
        }
    }

    connect(expandAllBtn, &QPushButton::clicked, historyTree, &QTreeWidget::expandAll);
    connect(collapseAllBtn, &QPushButton::clicked, historyTree, &QTreeWidget::collapseAll);
    tabs->addTab(historyTab, tr("History"));

    // Logs tab: quick log access and overview.
    QWidget *logTab = new QWidget(&dialog);
    QVBoxLayout *logLayout = new QVBoxLayout(logTab);
    QLabel *logHint = new QLabel(tr("Logs are generated in the application 'logs' directory."), logTab);
    logHint->setWordWrap(true);
    logLayout->addWidget(logHint);

    QTableWidget *logTable = new QTableWidget(logTab);
    logTable->setColumnCount(3);
    logTable->setHorizontalHeaderLabels({tr("File"), tr("Size (KB)"), tr("Modified")});
    logTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    logTable->setSelectionMode(QAbstractItemView::SingleSelection);
    logTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    logTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    logTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    logTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    logLayout->addWidget(logTable, 1);

    QHBoxLayout *logButtons = new QHBoxLayout;
    QPushButton *refreshBtn = new QPushButton(tr("Refresh"), logTab);
    QPushButton *openSelectedBtn = new QPushButton(tr("Open Selected Log"), logTab);
    QPushButton *openCurrentBtn = new QPushButton(tr("Open Current Log"), logTab);
    QPushButton *openDirBtn = new QPushButton(tr("Open Log Folder"), logTab);
    logButtons->addWidget(refreshBtn);
    logButtons->addWidget(openSelectedBtn);
    logButtons->addWidget(openCurrentBtn);
    logButtons->addWidget(openDirBtn);
    logButtons->addStretch(1);
    logLayout->addLayout(logButtons);
    tabs->addTab(logTab, tr("Logs"));

    auto logsDirPath = [this]() -> QString
    {
        const QString currentLog = Logger::logFilePath();
        if (!currentLog.isEmpty())
            return QFileInfo(currentLog).absolutePath();
        return QCoreApplication::applicationDirPath() + "/logs";
    };

    auto refreshLogs = [logTable, logsDirPath]()
    {
        const QDir dir(logsDirPath());
        const QFileInfoList files = dir.entryInfoList(
            QStringList() << "*.log" << "*.jsonl",
            QDir::Files | QDir::NoSymLinks,
            QDir::Time);

        logTable->setRowCount(files.size());
        for (int i = 0; i < files.size(); ++i)
        {
            const QFileInfo &fi = files[i];
            auto *nameItem = new QTableWidgetItem(fi.fileName());
            nameItem->setData(Qt::UserRole, fi.absoluteFilePath());
            auto *sizeItem = new QTableWidgetItem(QString::number(fi.size() / 1024.0, 'f', 1));
            auto *timeItem = new QTableWidgetItem(fi.lastModified().toString("yyyy-MM-dd HH:mm:ss"));
            logTable->setItem(i, 0, nameItem);
            logTable->setItem(i, 1, sizeItem);
            logTable->setItem(i, 2, timeItem);
        }
        if (logTable->rowCount() > 0)
            logTable->selectRow(0);
    };

    connect(refreshBtn, &QPushButton::clicked, &dialog, refreshLogs);
    connect(openSelectedBtn, &QPushButton::clicked, &dialog, [this, logTable]()
            {
        const int row = logTable->currentRow();
        if (row < 0 || !logTable->item(row, 0))
            return;
        const QString path = logTable->item(row, 0)->data(Qt::UserRole).toString();
        if (!path.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        else
            QMessageBox::information(this, tr("Logs"), tr("No log file selected.")); });
    connect(openCurrentBtn, &QPushButton::clicked, &dialog, [this]()
            {
        const QString currentLog = Logger::logFilePath();
        if (currentLog.isEmpty())
        {
            QMessageBox::information(this, tr("Logs"), tr("Current log file is not available yet."));
            return;
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(currentLog)); });
    connect(openDirBtn, &QPushButton::clicked, &dialog, [this, logsDirPath]()
            {
        const QString dir = logsDirPath();
        if (!QFileInfo::exists(dir))
        {
            QMessageBox::information(this, tr("Logs"), tr("Log folder does not exist yet."));
            return;
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });

    refreshLogs();
    if (initialTab >= 0 && initialTab < tabs->count())
        tabs->setCurrentIndex(initialTab);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    layout->addWidget(buttons);

    // Apply theme-aware styling to the Help Center dialog
    {
        const QColor bg = Settings::instance().backgroundColor();
        const auto theme = NativeWindowTheme::themeColorsFor(bg);
        const QColor selectedTabBg = theme.dark ? theme.button.lighter(120) : theme.button.darker(110);

        QString helpDialogCss = QString(
            "QDialog { background-color: %1; color: %2; }"
            "QLabel, QCheckBox, QGroupBox { color: %2; }"
            "QLineEdit, QAbstractSpinBox, QComboBox, QTextEdit, QPlainTextEdit, QTextBrowser {"
            "  background-color: %3; color: %2; border: 1px solid %4; }"
            "QPushButton { background-color: %5; color: %2; border: 1px solid %4; padding: 3px 8px; }"
            "QPushButton:disabled { color: %6; }"
            "QGroupBox { border: 1px solid %4; margin-top: 8px; padding-top: 10px; }"
            "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: %2; }"
            "QTabWidget::pane { border: 1px solid %4; }"
            "QTabBar::tab { background-color: %3; color: %2; padding: 4px 12px; border: 1px solid %4; }"
            "QTabBar::tab:selected { background-color: %7; color: %2; border: 1px solid %4; }"
            "QTreeWidget { background-color: %3; color: %2; border: 1px solid %4; }"
            "QTableWidget { background-color: %3; color: %2; border: 1px solid %4; }"
            "QHeaderView::section { background-color: %5; color: %2; border: 1px solid %4; padding: 4px; }")
            .arg(theme.window.name(), theme.text.name(), theme.base.name(), theme.border.name(),
                 theme.button.name(), theme.disabledText.name(), selectedTabBg.name());
        dialog.setStyleSheet(helpDialogCss);
    }

    dialog.exec();
}

void MainWindow::applySidebarTheme()
{
    const QColor bg = Settings::instance().backgroundColor();
    const auto theme = NativeWindowTheme::themeColorsFor(bg);
    applyApplicationPaletteFor(bg);
    const bool darkTheme = theme.dark;
    const QColor panelBg = theme.window;
    const QColor panelInputBg = theme.base;
    const QColor panelButtonBg = theme.button;
    const QColor panelButtonHoverBg = theme.highlight;
    const QColor panelButtonPressedBg = panelButtonBg.darker(118);
    const QColor panelBorder = theme.border;
    const QColor panelDisabledText = theme.disabledText;

    auto applyPanelStyle = [&](QWidget *panel, const QString &rootName, bool flatRoot = false,
                               const QString &additionalCss = {})
    {
        if (!panel)
            return;

        const QString rootBorder = flatRoot
                                       ? QStringLiteral("border: none;")
                                       : QStringLiteral("border: 1px solid %1;").arg(panelBorder.name());
        const QString css = QString(
                                "QWidget#%9 { background-color: %1; color: %2; %10 }"
                                "QLabel, QCheckBox, QRadioButton, QGroupBox { color: %2; }"
                                "QGroupBox { border: 1px solid %4; border-radius: 6px; margin-top: 8px; padding-top: 10px; }"
                                "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: %2; }"
                                "QLineEdit, QAbstractSpinBox, QComboBox, QListWidget, QTextEdit, QPlainTextEdit {"
                                "  background-color: %3; color: %2; border: 1px solid %4; }"
                                "QAbstractItemView { background-color: %3; color: %2; border: 1px solid %4; selection-background-color: %5; selection-color: %6; }"
                                "QPushButton { background-color: %5; color: %2; border: 1px solid %4; border-radius: 6px; padding: 4px 8px; }"
                                "QPushButton:hover { background-color: %7; }"
                                "QPushButton:pressed { background-color: %8; }"
                                "QPushButton:checked { background-color: %7; }"
                                "QPushButton:disabled { color: %6; }"
                                "QToolButton { background-color: %5; color: %2; border: 1px solid %4; border-radius: 6px; padding: 4px 8px; }"
                                "QToolButton:hover { background-color: %7; }"
                                "QToolButton:pressed { background-color: %8; }"
                                "QToolButton:checked { background-color: %7; }"
                                "QToolButton:disabled { color: %6; }"
                                "QScrollBar:vertical, QScrollBar:horizontal { background-color: %1; }")
                                .arg(panelBg.name(), theme.text.name(), panelInputBg.name(), panelBorder.name(), panelButtonBg.name(),
                                     panelDisabledText.name(), panelButtonHoverBg.name(), panelButtonPressedBg.name(), rootName,
                                     rootBorder);

        panel->setStyleSheet(css + additionalCss);
    };

    if (d->workbenchLayout)
    {
        const QString navigationCss = QString(
            "QWidget#classicSidebarHeader { background: %1; border-bottom: 1px solid %2; }"
            "QLabel#classicSidebarTitle { font-weight: 600; color: %3; padding-bottom: 2px; }"
            "QToolButton[sidebarPage=\"true\"] { border: none; border-radius: 4px; padding: 7px 8px; background: transparent; }"
            "QToolButton[sidebarPage=\"true\"]:checked { background: %4; color: %5; font-weight: 600; }"
            "QToolButton[sidebarPage=\"true\"]:hover { background: %4; }"
            "QTabWidget::pane { border: none; }"
            "QTabBar::tab { background: %1; color: %3; padding: 6px 8px; border-bottom: 2px solid transparent; }"
            "QTabBar::tab:selected { border-bottom-color: %4; font-weight: 600; }"
            "QHeaderView::section { background: %1; color: %3; padding: 4px; border: none; }"
            "QTreeView::item { padding: 4px 2px; }")
            .arg(panelBg.name(), panelBorder.name(), theme.text.name(), theme.highlight.name(),
                 QApplication::palette().color(QPalette::HighlightedText).name());
        applyPanelStyle(d->workbenchLayout, "classicWorkbench", true, navigationCss);
    }
    applyPanelStyle(d->leftPanel, "leftPanelRoot");
    if (d->floatingToolWindowsEnabled)
    {
        applyPanelStyle(d->notePanel, "notePanelRoot");
        if (d->timingToolsDock)
            applyPanelStyle(d->timingToolsDock->widget(), "timingToolsRoot", true);
        if (d->playbackSpeedToolsDock)
            applyPanelStyle(d->playbackSpeedToolsDock->widget(), "playbackSpeedToolsRoot", true);
        if (d->rangeToolsDock)
            applyPanelStyle(d->rangeToolsDock->widget(), "rangeToolsRoot", true);
        if (d->mirrorToolsDock)
            applyPanelStyle(d->mirrorToolsDock->widget(), "mirrorToolsRoot", true);
        if (d->curveToolsDock)
            applyPanelStyle(d->curveToolsDock->widget(), "curveToolsRoot", true);
        if (d->statsToolsDock)
            applyPanelStyle(d->statsToolsDock->widget(), "chartStatsRoot", true);
        applyPanelStyle(d->pluginActionPanel, "pluginActionPanelRoot", true);
        applyPanelStyle(d->bpmPanel, "bpmPanelRoot");
        applyPanelStyle(d->metaPanel, "metaPanelRoot");
    }
    else
    {
        // Match the pre-ADS stylesheet boundary: the whole switchable right
        // sidebar is one styled surface, rather than several panel windows.
        const auto applyClassicPaneStyle = [this, &applyPanelStyle](
                                               const QString &paneId,
                                               QWidget *panel,
                                               const QString &rootName)
        {
            if (!panel)
                return;
            if (!d->workbenchLayout)
            {
                panel->setStyleSheet(QString());
                return;
            }
            WorkbenchLayout::Part part = WorkbenchLayout::Part::Editor;
            const bool inAuxiliarySidebar = d->workbenchLayout->panePart(paneId, &part)
                                             && part == WorkbenchLayout::Part::AuxiliarySidebar;
            if (inAuxiliarySidebar)
                panel->setStyleSheet(QString());
            else
                applyPanelStyle(panel, rootName);
        };
        applyClassicPaneStyle(QStringLiteral("note"), d->notePanel, "notePanelRoot");
        applyClassicPaneStyle(QStringLiteral("bpm"), d->bpmPanel, "bpmPanelRoot");
        applyClassicPaneStyle(QStringLiteral("meta"), d->metaPanel, "metaPanelRoot");
        if (d->pluginActionPanel)
            d->pluginActionPanel->setStyleSheet(QString());
        applyPanelStyle(d->legacyRightPanelContainer, "rightPanelRoot");
    }

    if (d->workbenchLayout)
    {
        const QColor accent = darkTheme ? QColor("#83b9ef") : QColor("#245d9b");
        const QColor active = darkTheme ? QColor("#304256") : QColor("#dfebf7");
        for (auto *header : d->workbenchLayout->findChildren<QWidget *>("classicSidebarHeader"))
            header->setStyleSheet(QString(
                "QWidget#classicSidebarHeader { background: %1; border-bottom: 1px solid %2; }"
                "QLabel#classicSidebarTitle { color: %3; font-weight: 600; }"
                "QToolButton[sidebarPage=\"true\"] { background: transparent; border: none; border-bottom: 2px solid transparent; border-radius: 3px; padding: 7px 8px; }"
                "QToolButton[sidebarPage=\"true\"]:hover { background: %4; }"
                "QToolButton[sidebarPage=\"true\"]:checked { background: %4; color: %3; border-bottom-color: %5; font-weight: 600; }")
                .arg(panelBg.name(), panelBorder.name(), theme.text.name(), active.name(), accent.name()));
    }

    if (d->dockManager)
    {
        QPalette palette = d->dockManager->palette();
        palette.setColor(QPalette::Window, panelBg);
        palette.setColor(QPalette::WindowText, theme.text);
        palette.setColor(QPalette::Base, panelInputBg);
        palette.setColor(QPalette::AlternateBase, panelBg);
        palette.setColor(QPalette::Text, theme.text);
        palette.setColor(QPalette::Button, panelButtonBg);
        palette.setColor(QPalette::ButtonText, theme.text);
        palette.setColor(QPalette::Highlight, panelButtonHoverBg);
        palette.setColor(QPalette::HighlightedText, theme.text);
        d->dockManager->setPalette(palette);
        d->dockManager->setColorSchemeMode(darkTheme
                                               ? ads::CDockManager::ColorSchemeMode::Dark
                                               : ads::CDockManager::ColorSchemeMode::Light);
        const QString dockStyle = lightweightDockStyle(theme);
        if (d->dockManager->styleSheet() != dockStyle)
            d->dockManager->setStyleSheet(dockStyle);

        if (d->floatingToolWindowsEnabled)
        {
            for (ads::CFloatingDockContainer *floatingWindow : d->dockManager->floatingWidgets())
            {
                applyFloatingWindowPalette(floatingWindow, theme);
                NativeWindowTheme::apply(floatingWindow, panelBg, theme.text, panelBorder, true);
            }
        }
    }

    NativeWindowTheme::apply(this, panelBg, theme.text, panelBorder);

    if (menuBar())
    {
        const QString menuCss = QString(
                                    "QMenuBar { background-color: %1; color: %2; }"
                                    "QMenuBar::item { background: transparent; color: %2; padding: 4px 8px; }"
                                    "QMenuBar::item:selected { background: %3; }"
                                    "QMenu { background-color: %1; color: %2; border: 1px solid %4; }"
                                    "QMenu::item { color: %2; padding: 5px 24px 5px 10px; }"
                                    "QMenu::item:selected { background-color: %3; color: %2; }"
                                    "QMenu::item:disabled { color: %5; }")
                                    .arg(bg.name(), theme.text.name(), panelButtonBg.name(), panelBorder.name(),
                                         panelDisabledText.name());
        menuBar()->setStyleSheet(menuCss);
        if (d->skinMenu)
            d->skinMenu->setStyleSheet(menuCss);
        if (d->noteSoundMenu)
            d->noteSoundMenu->setStyleSheet(menuCss);
        if (d->languageMenu)
            d->languageMenu->setStyleSheet(menuCss);
        if (d->pluginsMenu)
            d->pluginsMenu->setStyleSheet(menuCss);
        if (d->pluginToolsMenu)
            d->pluginToolsMenu->setStyleSheet(menuCss);
        if (d->pluginPanelsMenu)
            d->pluginPanelsMenu->setStyleSheet(menuCss);
    }

    if (d->mainToolBar)
    {
        const QString toolbarCss = QString(
                                       "QToolBar { background-color: %1; color: %2; border-bottom: 1px solid %3; border-top: 1px solid %3; spacing: 6px; padding: 2px 4px; }"
                                       "QToolButton { background-color: %4; color: %2; border: 1px solid %3; border-radius: 6px; padding: 4px 8px; }"
                                       "QToolButton:hover { background-color: %5; }"
                                       "QToolButton:pressed { background-color: %6; }")
                                       .arg(panelBg.name(), theme.text.name(), panelBorder.name(), panelButtonBg.name(),
                                            panelButtonHoverBg.name(), panelButtonPressedBg.name());
        d->mainToolBar->setStyleSheet(toolbarCss);
        if (d->pluginToolBar)
            d->pluginToolBar->setStyleSheet(toolbarCss);
    }

    if (statusBar())
    {
        statusBar()->setStyleSheet(QString("QStatusBar { background-color: %1; color: %2; border-top: 1px solid %3; }")
                                       .arg(panelBg.name(), theme.text.name(), panelBorder.name()));
    }

    if (d->legacySplitter)
    {
        d->legacySplitter->setStyleSheet(
            QStringLiteral("QSplitter::handle { background-color: %1; }")
                .arg(panelBorder.name()));
    }

    if (d->rightDensityBar)
        d->rightDensityBar->update();

}
