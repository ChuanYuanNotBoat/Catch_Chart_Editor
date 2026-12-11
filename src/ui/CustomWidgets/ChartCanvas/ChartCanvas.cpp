#include "ChartCanvas.h"
#include "controller/ChartController.h"
#include "ChartSpectrumOverlay.h"
#include "ChartToleranceOverlay.h"
#include "utils/Translator.h"
#include "controller/SelectionController.h"
#include "controller/PlaybackController.h"
#include "audio/NoteSoundPlayer.h"
#include "editor/NoteChain/NoteChainEditor.h"
#include "render/NoteRenderer.h"
#include "render/GridRenderer.h"
#include "render/BackgroundRenderer.h"
#include "render/HyperfruitDetector.h"
#include "render/RainRewardGenerator.h"
#include "render/RainVisibilityIndex.h"
#include "utils/MathUtils.h"
#include "utils/Settings.h"
#include "utils/Logger.h"
#include "model/Chart.h"
#include <QPainter>
#include <QDir>
#include <QMouseEvent>
#include <QFileInfo>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QCheckBox>
#include <QClipboard>
#include <QMimeData>
#include <QMessageBox>
#include <QMenu>
#include <QAction>
#include "app/Application.h"
#include "plugin/PluginManager.h"
#include <QShowEvent>
#include <QScreen>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>


namespace
{
    PluginManager *activePluginManager()
    {
        auto *app = qobject_cast<Application *>(QCoreApplication::instance());
        if (!app || !app->pluginSystemReady())
            return nullptr;
        return app->pluginManager();
    }
}

ChartCanvas::ChartCanvas(QWidget *parent)
    : QWidget(parent),
      m_chartController(nullptr),
      m_selectionController(nullptr),
      m_playbackController(nullptr),
      m_noteRenderer(new NoteRenderer),
      m_gridRenderer(new GridRenderer),
      m_hyperfruitDetector(new HyperfruitDetector),
      m_backgroundRenderer(new BackgroundRenderer),
      m_currentMode(PlaceNote),
      m_colorMode(true),
      m_hyperfruitEnabled(true),
      m_verticalFlip(true),
      m_referenceLineRatio(Settings::instance().referenceLineHeight() / 100.0),
      m_timeDivision(Settings::instance().editorTimeDivision()),
      m_gridDivision(Settings::instance().editorGridDivision()),
      m_gridSnap(Settings::instance().editorGridSnapEnabled()),
      m_dragGridSnap(Settings::instance().editorDragGridSnapEnabled()),
      m_scrollBeat(0),
      m_baseVisibleBeatRange(10),
      m_timeScale(Settings::instance().editorTimeScale()),
      m_currentPlayTime(0),
      m_autoScrollEnabled(true),
      m_isSelecting(false),
      m_isDragging(false),
      m_mirrorAxisX(Settings::instance().mirrorAxisX()),
      m_mirrorGuideVisible(Settings::instance().mirrorGuideVisible()),
      m_mirrorPreviewVisible(Settings::instance().mirrorPreviewVisible()),
      m_isDraggingMirrorGuide(false),
      m_isPasting(false),
      m_useCursorPaste(false),
      m_pasteCursorPos(0, 0),
      m_intervalState(IntervalNone),
      m_intervalStartTime(0.0),
      m_isMovingSelection(false),
      m_moveDeltaBeatRaw(0.0),
      m_moveDeltaXRaw(0.0),
      m_gridSnapBackup(false),
      m_wasGridSnapEnabled(false),
      m_dragReferenceIndex(-1),
      m_noteSnapReferenceActiveForMove(false),
      m_rainFirst(true),
      m_snapToGrid(true),
      m_snapTimerId(0),
      m_isScrolling(false),
      m_lastOverlayQueryMs(0),
      m_overlayQueryBlockedUntilMs(0),
      m_pluginToolModeActive(false),
      m_pluginToolPluginId(QString()),
      m_pluginPlacementDensityOverride(0),
      m_hyperCacheValid(false),
      m_backgroundCacheDirty(true),
      m_noteDataDirty(true),
      m_timesDirty(true),
      m_bpmCacheDirty(true),
      m_frameCount(0),
      m_currentFps(0.0),
      m_isPlaying(false),
      m_isDraggingPaste(false),
      m_pasteTimeOffset(0.0),
      m_pasteXOffset(0.0),
      m_pasteTimeOffsetRaw(0.0),
      m_pasteXOffsetRaw(0.0),
      m_pasteAnchorBeat(0.0),
      m_pasteRefBeat(0.0),
      m_pasteDragReferenceIndex(-1),
    m_pasteBaseOriginalTimeMs((std::numeric_limits<double>::max)()),
      m_lastScrollSignalTimeMs(0),
      m_noteSoundPlayer(nullptr),
      m_lastNoteSoundTimeMs(0.0),
      m_gridCacheStartBeat(0.0),
      m_gridCacheEndBeat(0.0),
      m_gridCacheDivision(0),
      m_gridCacheTimeDivision(0),
      m_gridCacheVerticalFlip(false),
      m_gridCacheColorEnabled(false),
      m_gridCacheValid(false),
      m_gridCachePadPx(0),
      m_lastPlaybackFrameSeq(-1),
      m_lastPlaybackPredictedTimeMs(-1.0),
      m_lastPlaybackTargetTimeMs(-1.0),
      m_lastPlaybackStepMs(-1.0),
      m_lastPlaybackScrollStepPx(-1.0),
      m_lastPlaybackPlayheadYPx(-1.0),
      m_lastPlaybackPlayheadStepPx(-1.0),
      m_lastPaintProbeNs(0),
      m_lastPaintIntervalMs(-1.0),
      m_paintMotionProbeValid(false),
      m_lastPaintScrollBeat(0.0),
      m_lastPaintScrollVelocityPxPerSecond(-1.0),
      m_overlayPlaybackIntervalMs(kOverlayQueryIntervalMsToolModePlaying),
      m_overlayQueryTimer(new QTimer(this)),
      m_overlayQueryScheduled(false),
      m_overlayQueryInCanvasInput(false),
      m_lastPluginMouseMoveDispatchMs(0),
      m_overlayQueryIntervalMsIdle(0),
      m_selectionAnchorIndex(-1),
      m_selectionExtentIndex(-1)
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(800, 400);
    setAttribute(Qt::WA_OpaquePaintEvent, true);

    m_noteRenderer->setNoteSize(Settings::instance().noteSize());
    m_noteSoundPlayer = new NoteSoundPlayer(this);
    // Audio submissions must keep running while presentation waits for paint.
    // This timer still shares the UI event loop; it cannot hide a UI-thread stall.
    m_noteSoundTimer.setTimerType(Qt::PreciseTimer);
    m_noteSoundTimer.setInterval(1);
    connect(&m_noteSoundTimer, &QTimer::timeout, this, [this] {
        if (m_playbackController && m_isPlaying)
            advanceNoteSoundClock(m_playbackController->currentTime());
    });
    m_noteSoundPlayer->setVolumePercent(Settings::instance().noteSoundVolume());
    const QString noteSoundPath = Settings::instance().noteSoundPath();
    m_noteSoundPlayer->setSoundFile(noteSoundPath);
    m_noteSoundPlayer->setEnabled(!noteSoundPath.isEmpty());

    m_fpsTimer.start();
    m_playbackVisualClock.start();
    m_pluginOverlayToggles.insert("overlay_enabled", true);
    m_pluginOverlayToggles.insert("preview", true);
    m_pluginOverlayToggles.insert("control_points", true);
    m_pluginOverlayToggles.insert("handles", true);
    m_pluginOverlayToggles.insert("sample_points", true);
    m_pluginOverlayToggles.insert("labels", true);


    connect(m_overlayQueryTimer, &QTimer::timeout, this, &ChartCanvas::onOverlayQueryTimerFire);
}

ChartCanvas::~ChartCanvas()
{
    delete m_noteRenderer;
    delete m_gridRenderer;
    delete m_hyperfruitDetector;
    delete m_backgroundRenderer;
}


const Chart *ChartCanvas::chart() const
{
    if (m_displayChart) return m_displayChart.get();
    return m_chartController ? m_chartController->chart() : nullptr;
}

void ChartCanvas::setDisplayChart(const Chart *readOnlyChart)
{
    cancelOperation();
    m_displayChart = readOnlyChart ? std::make_unique<Chart>(*readOnlyChart) : nullptr;
    if (m_toleranceOverlay)
        m_toleranceOverlay->updateDemand(m_hyperfruitEnabled, !m_displayChart);
    invalidateChartCaches(true);
    RainRewardGenerator::instance().invalidate();
    update();
}

void ChartCanvas::rebuildBpmTimeCache() const
{
    m_bpmTimeCache.clear();
    if (!chart())
    {
        m_bpmCacheDirty = false;
        return;
    }

    const auto &bpmList = chart()->bpmList();
    if (bpmList.isEmpty())
    {
        m_bpmCacheDirty = false;
        return;
    }

    const int offset = chart()->meta().offset;
    m_bpmTimeCache = MathUtils::buildBpmTimeCache(bpmList, offset);
    m_bpmCacheDirty = false;
}

const QVector<MathUtils::BpmCacheEntry> &ChartCanvas::bpmTimeCache() const
{
    if (m_bpmCacheDirty)
        rebuildBpmTimeCache();
    return m_bpmTimeCache;
}

double ChartCanvas::beatFromTimeMs(double timeMs) const
{
    const QVector<MathUtils::BpmCacheEntry> &cache = bpmTimeCache();
    if (cache.isEmpty())
        return 0.0;

    int lo = 0;
    int hi = cache.size() - 1;
    while (lo < hi)
    {
        const int mid = (lo + hi + 1) / 2;
        if (cache[mid].accumulatedMs <= timeMs)
            lo = mid;
        else
            hi = mid - 1;
    }

    const MathUtils::BpmCacheEntry &segment = cache[lo];
    if (segment.bpm <= 0.0)
        return segment.beatPos;
    return segment.beatPos + (timeMs - segment.accumulatedMs) * (segment.bpm / 60000.0);
}

double ChartCanvas::referenceLineBeatOffset() const
{
    return (m_verticalFlip ? 1.0 - m_referenceLineRatio : m_referenceLineRatio) * effectiveVisibleBeatRange();
}

double ChartCanvas::minimumScrollBeat() const
{
    // The viewport may extend before the audio starts so time 0 can sit on
    // the reference line. Navigation itself must stop at audio time 0.
    return chart() ? beatFromTimeMs(0.0) - referenceLineBeatOffset() : 0.0;
}

void ChartCanvas::rebuildNoteTimesCache()
{
    if (!chart())
    {
        m_noteBeatPositions.clear();
        m_noteEndBeatPositions.clear();
        m_noteXPositions.clear();
        m_noteTimesMs.clear();
        m_noteTypes.clear();
        m_sortedSelectionNoteIndicesByBeat.clear();
        m_sortedNormalNoteIndicesByBeat.clear();
        m_sortedRainNoteIndicesByBeat.clear();
        m_rainIntervalIndex.clear();
        m_playableNoteTimesMs.clear();
        publishNoteSoundTimes();
        m_timesDirty = false;
        m_noteDataDirty = false;
        return;
    }
    const auto &notes = chart()->notes();
    m_sortedSelectionNoteIndicesByBeat.clear();
    m_sortedSelectionNoteIndicesByBeat.reserve(notes.size());
    for (int i = 0; i < notes.size(); ++i)
        m_sortedSelectionNoteIndicesByBeat.append(i);
    std::sort(m_sortedSelectionNoteIndicesByBeat.begin(),
              m_sortedSelectionNoteIndicesByBeat.end(),
              [&notes](int a, int b)
              {
                  const int positionOrder = notes[a].startPosition().compare(notes[b].startPosition());
                  if (positionOrder != 0)
                      return positionOrder < 0;
                  if (notes[a].x != notes[b].x)
                      return notes[a].x < notes[b].x;
                  return a < b;
              });
    const auto &bpmList = chart()->bpmList();

    if (bpmList.isEmpty())
    {
        Logger::warn("ChartCanvas::rebuildNoteTimesCache: BPM list is empty, cannot compute times.");
        m_noteBeatPositions.clear();
        m_noteEndBeatPositions.clear();
        m_noteXPositions.clear();
        m_noteTimesMs.clear();
        m_noteTypes.clear();
        m_sortedNormalNoteIndicesByBeat.clear();
        m_sortedRainNoteIndicesByBeat.clear();
        m_rainIntervalIndex.clear();
        m_playableNoteTimesMs.clear();
        publishNoteSoundTimes();
        m_timesDirty = false;
        m_noteDataDirty = false;
        return;
    }

    const QVector<MathUtils::BpmCacheEntry> &bpmCache = bpmTimeCache();
    if (bpmCache.isEmpty())
    {
        m_noteBeatPositions.clear();
        m_noteEndBeatPositions.clear();
        m_noteXPositions.clear();
        m_noteTimesMs.clear();
        m_noteTypes.clear();
        m_sortedNormalNoteIndicesByBeat.clear();
        m_sortedRainNoteIndicesByBeat.clear();
        m_rainIntervalIndex.clear();
        m_playableNoteTimesMs.clear();
        publishNoteSoundTimes();
        m_timesDirty = false;
        m_noteDataDirty = false;
        return;
    }

    const int N = notes.size();
    m_noteBeatPositions.resize(N);
    m_noteEndBeatPositions.resize(N);
    m_noteXPositions.resize(N);
    m_noteTimesMs.resize(N);
    m_noteTypes.resize(N);
    m_sortedNormalNoteIndicesByBeat.clear();
    m_sortedRainNoteIndicesByBeat.clear();
    m_sortedNormalNoteIndicesByBeat.reserve(N);
    m_sortedRainNoteIndicesByBeat.reserve(N);
    m_playableNoteTimesMs.clear();
    m_playableNoteTimesMs.reserve(N);

    for (int i = 0; i < N; ++i)
    {
        const Note &note = notes[i];
        m_noteTypes[i] = note.type;
        if (note.type == NoteType::SOUND)
        {
            m_noteBeatPositions[i] = 0.0;
            m_noteEndBeatPositions[i] = 0.0;
            m_noteXPositions[i] = 0.0;
            m_noteTimesMs[i] = 0.0;
            continue;
        }
        double beat = MathUtils::beatToFloat(note.beatNum, note.numerator, note.denominator);
        m_noteBeatPositions[i] = beat;
        m_noteTimesMs[i] = MathUtils::beatToMs(note.beatNum, note.numerator, note.denominator, bpmCache);
        m_playableNoteTimesMs.append(m_noteTimesMs[i]);
        if (note.type == NoteType::RAIN)
        {
            double endBeat = MathUtils::beatToFloat(note.endBeatNum, note.endNumerator, note.endDenominator);
            m_noteEndBeatPositions[i] = endBeat;
            m_sortedRainNoteIndicesByBeat.append(i);
        }
        else
        {
            m_noteEndBeatPositions[i] = beat;
            m_sortedNormalNoteIndicesByBeat.append(i);
        }
        m_noteXPositions[i] = static_cast<double>(note.x) / static_cast<double>(kLaneWidth);
    }

    std::sort(m_sortedNormalNoteIndicesByBeat.begin(),
              m_sortedNormalNoteIndicesByBeat.end(),
              [&notes](int a, int b)
              {
                  return notes[a].startPosition() < notes[b].startPosition();
              });
    std::sort(m_sortedRainNoteIndicesByBeat.begin(),
              m_sortedRainNoteIndicesByBeat.end(),
              [&notes](int a, int b)
              {
                  return notes[a].startPosition() < notes[b].startPosition();
              });
    m_rainIntervalIndex.build(
        m_sortedRainNoteIndicesByBeat, m_noteBeatPositions, m_noteEndBeatPositions);
    std::sort(m_playableNoteTimesMs.begin(), m_playableNoteTimesMs.end());
    publishNoteSoundTimes();

    m_timesDirty = false;
    m_noteDataDirty = false;
}

void ChartCanvas::setChartController(ChartController *controller)
{
    if (m_chartController == controller)
        return;
    if (!m_analysisNoteDraft.isEmpty())
    {
        setAnalysisNoteDraft({});
        emit analysisNoteDraftCancelled();
    }

    if (m_chartController)
    {
        disconnect(m_chartController, &ChartController::chartChangeCommitted, this, nullptr);
        disconnect(m_chartController, &ChartController::chartLoaded, this, nullptr);
    }
    m_chartController = controller;
    if (m_spectrumOverlay)
        m_spectrumOverlay->setChartController(controller);
    m_chartRevision = controller ? controller->revision() : 0;
    if (m_noteChainEditor)
        m_noteChainEditor->setChartController(controller);
    if (controller)
    {
        connect(controller,
                &ChartController::chartChangeCommitted,
                this,
            [this](const ChartChange &change)
                {
            invalidateChartCaches(change);
            if (change.affects(ChartChangeType::Notes) ||
                change.affects(ChartChangeType::Timing))
            {
                RainRewardGenerator::instance().invalidate();
            }
            if (change.affects(ChartChangeType::Resources))
                m_lastKnownBackgroundFile = currentBackgroundPath();
            update();
        });

        // Keep the path tracker synchronized for consumers that inspect it;
        // the typed load change already invalidates the background cache.
        connect(controller, &ChartController::chartLoaded, this, [this]() {
            m_hasSelectedCommentRegion = false;
            if (m_chartController && m_chartController->chart())
                m_lastKnownBackgroundFile = currentBackgroundPath();
        });
        m_hyperfruitDetector->setJudgeLevel(Settings::instance().hyperfruitJudgeLevel(),
                                           Settings::instance().hyperfruitProJudge());
        m_noteRenderer->setHyperfruitDetector(m_hyperfruitDetector);

        // Initialize background file tracking so note edits don't trigger unnecessary bg regen
        if (controller->chart())
            m_lastKnownBackgroundFile = currentBackgroundPath();
    }
    invalidateChartCaches(true);
    update();
}

void ChartCanvas::setPlaybackController(PlaybackController *controller)
{
    if (m_spectrumOverlay)
        m_spectrumOverlay->setPlaybackController(controller);
    if (m_playbackController == controller)
        return;

    if (m_playbackController)
    {
        disconnect(m_playbackController, &PlaybackController::positionChanged, this, &ChartCanvas::playbackPositionChanged);
        disconnect(m_playbackController, &PlaybackController::playbackFrameTick, this, &ChartCanvas::onPlaybackFrameTick);
        disconnect(m_playbackController, &PlaybackController::stateChanged, this, nullptr);
        disconnect(m_playbackController, &PlaybackController::playbackStarting, this, nullptr);
        disconnect(m_playbackController, &PlaybackController::loopRangeChanged, this, nullptr);
        disconnect(m_playbackController, &PlaybackController::seeked, this, nullptr);
        m_playbackController->audioPlayer()->setNoteSoundTimes({});
    }

    m_playbackController = controller;
    m_noteSoundTimer.stop();
    m_currentPlayTime = 0;

    if (m_playbackController)
    {
        publishNoteSoundSettings();
        publishNoteSoundTimes();
        connect(m_playbackController, &PlaybackController::loopRangeChanged, this, [this] { update(); });
        const auto resetNoteSoundCursor = [this](double timeMs) {
            if (m_timesDirty || m_noteDataDirty)
                rebuildNoteTimesCache();
            m_lastNoteSoundTimeMs = qMax(0.0, timeMs);
            m_noteSoundStartInclusive = true;
        };
        connect(m_playbackController, &PlaybackController::seeked, this, resetNoteSoundCursor);
        connect(m_playbackController, &PlaybackController::playbackStarting, this, resetNoteSoundCursor);
        attachDisplayFrameWindow();
        if (m_displayFrameScreen)
            m_playbackController->setDisplayRefreshRate(m_displayFrameScreen->refreshRate());
        connect(m_playbackController, &PlaybackController::positionChanged, this, &ChartCanvas::playbackPositionChanged);
        connect(m_playbackController, &PlaybackController::playbackFrameTick, this, &ChartCanvas::onPlaybackFrameTick);
        connect(m_playbackController, &PlaybackController::stateChanged,
                this, [this](PlaybackController::State state)
                {
            if (state == PlaybackController::Playing) {
                m_autoScrollEnabled = true;
                m_isPlaying = true;
                m_lastScrollSignalTimeMs = 0;
                m_lastPlaybackFrameSeq = -1;
                m_lastPlaybackPredictedTimeMs = -1.0;
                m_lastPlaybackTargetTimeMs = -1.0;
                m_lastPlaybackStepMs = -1.0;
                m_lastPlaybackScrollStepPx = -1.0;
                m_lastPlaybackPlayheadYPx = -1.0;
                m_lastPlaybackPlayheadStepPx = -1.0;
                m_lastPaintProbeNs = 0;
                m_lastPaintIntervalMs = -1.0;
                m_paintMotionProbeValid = false;
                m_lastPaintScrollBeat = 0.0;
                m_lastPaintScrollVelocityPxPerSecond = -1.0;
                const double startMs = m_playbackController ? m_playbackController->currentTime() : m_currentPlayTime;
                m_currentPlayTime = qMax(0.0, startMs);
                resetNoteSoundProbeStats();
                m_noteSoundTimer.start();
                requestNextFrame();
            } else {
                m_isPlaying = false;
                m_noteSoundTimer.stop();
                m_lastPlaybackFrameSeq = -1;
                m_lastPlaybackPredictedTimeMs = -1.0;
                m_lastPlaybackTargetTimeMs = -1.0;
                m_lastPlaybackStepMs = -1.0;
                m_lastPlaybackScrollStepPx = -1.0;
                m_lastPlaybackPlayheadYPx = -1.0;
                m_lastPlaybackPlayheadStepPx = -1.0;
                m_lastPaintProbeNs = 0;
                m_lastPaintIntervalMs = -1.0;
                m_paintMotionProbeValid = false;
                m_lastPaintScrollBeat = 0.0;
                m_lastPaintScrollVelocityPxPerSecond = -1.0;
                logNoteSoundProbeSummary();
                snapPlayheadToGrid();
                update();
            } });
        m_currentPlayTime = m_playbackController->currentTime();
    }

    update();
}

void ChartCanvas::setSelectionController(SelectionController *controller)
{
    if (m_selectionController == controller)
        return;
    if (m_selectionController)
        disconnect(m_selectionController, nullptr, this, nullptr);

    m_selectionController = controller;
    if (m_selectionController)
    {
        connect(m_selectionController,
                &SelectionController::selectionChanged,
                this,
                [this](const QSet<int> &) {
                    invalidateMirrorPreviewCache();
                    update();
                });
    }
    invalidateMirrorPreviewCache();
    update();
}

void ChartCanvas::setSkin(Skin *skin)
{
    m_noteRenderer->setSkin(skin);
    update();
}

void ChartCanvas::invalidateSkinCache()
{
    m_noteRenderer->invalidateSkinPixmapCache();
    update();
}

void ChartCanvas::setColorMode(bool enabled)
{
    if (m_colorMode == enabled)
        return;
    m_colorMode = enabled;
    m_noteRenderer->setShowColors(enabled);
    update();
}

void ChartCanvas::setHyperfruitEnabled(bool enabled)
{
    if (m_hyperfruitEnabled == enabled)
        return;
    m_hyperfruitEnabled = enabled;
    m_noteRenderer->setHyperfruitEnabled(enabled);
    if (m_toleranceOverlay)
        m_toleranceOverlay->updateDemand(enabled, !m_displayChart);
    m_hyperCacheValid = false;
    update();
}

void ChartCanvas::setRainRewardPreviewEnabled(bool enabled)
{
    m_noteRenderer->setRainRewardPreviewEnabled(enabled);
    update();
}

bool ChartCanvas::isVerticalFlip() const
{
    return m_verticalFlip;
}

void ChartCanvas::setVerticalFlip(bool flip)
{
    if (m_verticalFlip == flip)
        return;
    const double referenceBeat = m_scrollBeat + referenceLineBeatOffset();
    const bool showsAudioLeadIn = chart() && m_scrollBeat < beatFromTimeMs(0.0)
        && qAbs(referenceBeat - beatFromTimeMs(m_currentPlayTime)) < 1e-6;
    m_verticalFlip = flip;
    if (showsAudioLeadIn)
    {
        m_scrollBeat = qMax(minimumScrollBeat(), referenceBeat - referenceLineBeatOffset());
        emit scrollPositionChanged(m_scrollBeat);
    }
    invalidateGridCache();
    emit verticalFlipChanged(flip);
    update();
}

void ChartCanvas::setTimeDivision(int division)
{
    division = qBound(1, division, 96);
    if (division != m_timeDivision)
    {
        m_timeDivision = division;
        Settings::instance().setEditorTimeDivision(division);
        invalidateGridCache();
        invalidatePastePreviewCache();
        snapPlayheadToGrid();
        update();
        emit timeDivisionChanged(division);
    }
}

void ChartCanvas::setAnalysisNoteDraft(QVector<Note> notes)
{
    if (notes.size() > 4096 || std::any_of(notes.cbegin(), notes.cend(), [](const auto &n) { return !n.isNormal() || !n.isValid(); }))
        notes.clear();
    std::stable_sort(notes.begin(), notes.end(), [](const auto &a, const auto &b) { return a.startPosition() < b.startPosition(); });
    m_analysisNoteDraft = std::move(notes);
    m_analysisNoteDraftBeats.clear();
    m_analysisNoteDraftBeats.reserve(m_analysisNoteDraft.size());
    for (const auto &note : m_analysisNoteDraft) m_analysisNoteDraftBeats.append(note.getStartBeat());
    update();
}

void ChartCanvas::setGridDivision(int division)
{
    division = qBound(4, division, 64);
    if (m_gridDivision != division)
    {
        m_gridDivision = division;
        Settings::instance().setEditorGridDivision(division);
        invalidateGridCache();
        update();
    }
}

void ChartCanvas::setGridSnap(bool snap)
{
    if (m_gridSnap == snap)
        return;
    m_gridSnap = snap;
    Settings::instance().setEditorGridSnapEnabled(snap);
}

void ChartCanvas::setDragGridSnap(bool snap)
{
    m_dragGridSnap = snap;
    Settings::instance().setEditorDragGridSnapEnabled(snap);
}

void ChartCanvas::setScrollPos(double timeMs)
{
    if (!chart())
        return;

    const double clampedTimeMs = qMax(0.0, timeMs);

    const double targetBeat = beatFromTimeMs(clampedTimeMs);
    const double newScrollBeat = qMax(minimumScrollBeat(), targetBeat - referenceLineBeatOffset());

    const bool scrollChanged = qAbs(newScrollBeat - m_scrollBeat) >= 1e-6;
    const bool timeChanged = qAbs(clampedTimeMs - m_currentPlayTime) >= 0.05;
    if (!scrollChanged && !timeChanged)
        return;

    m_scrollBeat = newScrollBeat;
    m_currentPlayTime = clampedTimeMs;
    if (timeChanged) emit currentTimeChanged(m_currentPlayTime);
    update();
    if (scrollChanged)
        emit scrollPositionChanged(m_scrollBeat);
}

void ChartCanvas::setReferenceLineHeight(int percent)
{
    const double ratio = qBound(Settings::minimumReferenceLineHeight, percent,
                                Settings::maximumReferenceLineHeight) / 100.0;
    if (qFuzzyCompare(m_referenceLineRatio, ratio))
        return;

    const double referenceBeat = m_scrollBeat + referenceLineBeatOffset();
    m_referenceLineRatio = ratio;
    if (chart())
    {
        m_scrollBeat = qMax(minimumScrollBeat(), referenceBeat - referenceLineBeatOffset());
        emit scrollPositionChanged(m_scrollBeat);
    }
    invalidateGridCache();
    invalidatePastePreviewCache();
    update();
}

void ChartCanvas::syncCurrentPlayTimeToReferenceLine()
{
    if (!chart())
        return;

    const auto &bpmList = chart()->bpmList();
    const int offset = chart()->meta().offset;
    const double baselineBeat = m_scrollBeat + referenceLineBeatOffset();

    int beatNum = 0;
    int numerator = 0;
    int denominator = 1;
    MathUtils::floatToBeat(baselineBeat, beatNum, numerator, denominator);
    m_currentPlayTime = qMax(0.0, MathUtils::beatToMs(beatNum, numerator, denominator, bpmList, offset));
    emit currentTimeChanged(m_currentPlayTime);
}

void ChartCanvas::setNoteSize(int size)
{
    if (m_noteRenderer->getNoteSize() == size)
        return;
    m_noteRenderer->setNoteSize(size);
    update();
}

void ChartCanvas::refreshRenderSettings()
{
    m_noteRenderer->refreshSettings();
    m_hyperfruitDetector->setJudgeLevel(Settings::instance().hyperfruitJudgeLevel(),
                                       Settings::instance().hyperfruitProJudge());
    m_hyperCacheValid = false;
    setSpectrumOverlayEnabled(Settings::instance().spectrumOverlayEnabled());
    invalidateGridCache();
    update();
}

void ChartCanvas::setMode(Mode mode)
{
    if (m_currentMode == mode)
        return;
    const bool wasEditingCurve = isNoteChainEditingMode();
    if (mode != PlaceRain)
    {
        m_rainFirst = true;
    }
    m_currentMode = mode;
    if (wasEditingCurve && !isNoteChainEditingMode() && m_noteChainEditor)
    {
        m_noteChainEditor->cancelInteraction();
        if (m_noteChainEditor->state().projectDirty() && !m_noteChainEditor->currentSidecarPath().isEmpty())
            m_noteChainEditor->saveProject();
        unsetCursor();
    }
    update();
}

void ChartCanvas::setCatchAnalysisService(CatchAnalysis::Service *service, QLabel *legend)
{
    m_toleranceOverlay = new ChartToleranceOverlay(this, service, legend);
    const auto refresh = [this] {
        if (m_toleranceOverlay->updateDemand(m_hyperfruitEnabled, !m_displayChart))
            m_hyperCacheValid = false;
        update();
    };
    connect(service, &CatchAnalysis::Service::changed, this, refresh);
    if (legend)
        connect(&Translator::instance(), &Translator::languageChanged, this, refresh);
    refresh();
}

void ChartCanvas::setSpectrumOverlayEnabled(bool enabled)
{
    if (enabled == spectrumOverlayEnabled())
        return;
    if (enabled)
    {
        m_spectrumOverlay = new ChartSpectrumOverlay(this);
        m_spectrumOverlay->setChartController(m_chartController);
        m_spectrumOverlay->setPlaybackController(m_playbackController);
    }
    else
    {
        delete m_spectrumOverlay;
        m_spectrumOverlay = nullptr;
    }
    update();
}

void ChartCanvas::setNoteSoundFile(const QString &filePath)
{
    if (!m_noteSoundPlayer)
        return;
    if (m_noteSoundPlayer->soundFile() == filePath)
        return;
    m_noteSoundPlayer->setSoundFile(filePath);
    publishNoteSoundSettings();
}

void ChartCanvas::setNoteSoundEnabled(bool enabled)
{
    if (!m_noteSoundPlayer)
        return;
    if (m_noteSoundPlayer->isEnabled() == enabled)
        return;
    m_noteSoundPlayer->setEnabled(enabled);
    publishNoteSoundSettings();
}

void ChartCanvas::setNoteSoundVolume(int volumePercent)
{
    if (!m_noteSoundPlayer)
        return;
    if (m_noteSoundPlayer->volumePercent() == volumePercent)
        return;
    m_noteSoundPlayer->setVolumePercent(volumePercent);
    publishNoteSoundSettings();
}

void ChartCanvas::publishNoteSoundSettings()
{
    if (m_playbackController)
    {
        const int volume = m_noteSoundPlayer->isEnabled() ? m_noteSoundPlayer->volumePercent() : 0;
        m_playbackController->audioPlayer()->setNoteSound(m_noteSoundPlayer->soundFile(), volume);
    }
}

void ChartCanvas::publishNoteSoundTimes()
{
    if (m_playbackController)
        m_playbackController->audioPlayer()->setNoteSoundTimes(m_playableNoteTimesMs);
}

void ChartCanvas::invalidateChartCaches(bool includeBackground)
{
    m_hyperCacheValid = false;
    m_noteDataDirty = true;
    m_timesDirty = true;
    m_bpmCacheDirty = true;
    invalidatePastePreviewCache();
    invalidateMirrorPreviewCache();
    invalidateGridCache();
    if (includeBackground)
        m_backgroundCacheDirty = true;
    resetOverlayQueryState();
}

void ChartCanvas::invalidateChartCaches(const ChartChange &change)
{
    m_chartRevision = change.revision;

    const bool notesChanged = change.affects(ChartChangeType::Notes);
    const bool timingChanged = change.affects(ChartChangeType::Timing);
    if (notesChanged)
    {
        m_noteDataDirty = true;
        m_timesDirty = true;
        m_hyperCacheValid = false;
        resetOverlayQueryState();
        invalidatePastePreviewCache();
        invalidateMirrorPreviewCache();
    }
    if (timingChanged)
    {
        m_timesDirty = true;
        m_bpmCacheDirty = true;
        m_hyperCacheValid = false;
        invalidateGridCache();
        resetOverlayQueryState();
        invalidatePastePreviewCache();
        invalidateMirrorPreviewCache();
    }
    if (change.affects(ChartChangeType::Resources))
        m_backgroundCacheDirty = true;
}

void ChartCanvas::resetOverlayQueryState()
{
    m_overlayCache.clear();
    m_lastOverlayQueryMs = 0;
    m_overlayQueryBlockedUntilMs = 0;
    m_overlayPlaybackIntervalMs = kOverlayQueryIntervalMsToolModePlaying;
}

void ChartCanvas::startOverlayQueryTimer()
{
    if (m_overlayQueryTimer->isActive())
        return;

    const bool isPlaying = m_isPlaying;
    int intervalMs;
    if (isPlaying)
        intervalMs = m_overlayPlaybackIntervalMs;
    else
        intervalMs = kOverlayQueryIntervalMsIdle; // perf fix D: idle 800ms rather than 33ms

    m_overlayQueryTimer->start(intervalMs);
    m_overlayQueryScheduled = false;
}

void ChartCanvas::stopOverlayQueryTimer()
{
    m_overlayQueryTimer->stop();
    m_overlayQueryScheduled = false;
}

void ChartCanvas::onOverlayQueryTimerFire()
{
    if (m_overlayQueryScheduled || m_overlayQueryInCanvasInput)
        return;

    PluginManager *pm = activePluginManager();
    if (!pm || !m_pluginToolModeActive)
        return;

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const bool canQuery = nowMs >= m_overlayQueryBlockedUntilMs;

    if (!canQuery)
        return;

    m_overlayQueryScheduled = true;

    QVariantMap overlayContext = buildPluginCanvasContext();
    overlayContext.insert("overlay_snapshot_requested_at_ms", nowMs);

    QElapsedTimer requestTimer;
    requestTimer.start();

    QList<PluginInterface::CanvasOverlayItem> newItems = pm->canvasOverlays(overlayContext);
    m_overlayCache = newItems;
    m_lastOverlayQueryMs = nowMs;

    const qint64 elapsedMs = requestTimer.elapsed();
    const bool isPlaying = m_isPlaying;

    if (isPlaying)
    {
        if (elapsedMs > kOverlayPlaybackQueryBudgetMs)
        {
            if (m_overlayPlaybackIntervalMs < kOverlayQueryIntervalMsToolModePlayingMedium)
                m_overlayPlaybackIntervalMs = kOverlayQueryIntervalMsToolModePlayingMedium;
            else if (m_overlayPlaybackIntervalMs < kOverlayQueryIntervalMsToolModePlayingSlow)
                m_overlayPlaybackIntervalMs = kOverlayQueryIntervalMsToolModePlayingSlow;
        }
        else if (m_overlayPlaybackIntervalMs > kOverlayQueryIntervalMsToolModePlaying)
        {
            m_overlayPlaybackIntervalMs = (m_overlayPlaybackIntervalMs > kOverlayQueryIntervalMsToolModePlayingMedium)
                                              ? kOverlayQueryIntervalMsToolModePlayingMedium
                                              : kOverlayQueryIntervalMsToolModePlaying;
        }
        m_overlayQueryBlockedUntilMs = 0;
    }
    else
    {
        m_overlayPlaybackIntervalMs = kOverlayQueryIntervalMsToolModePlaying;
        if (elapsedMs > kOverlaySlowCallThresholdMs)
        {
            m_overlayQueryBlockedUntilMs = nowMs + kOverlaySlowCallBackoffMs;
            Logger::warn(QString("Plugin overlay query is slow (%1 ms); temporarily throttling for %2 ms.")
                             .arg(elapsedMs)
                             .arg(kOverlaySlowCallBackoffMs));
        }
        else
        {
            m_overlayQueryBlockedUntilMs = 0;
        }
    }

    // Adaptive timer interval
    int nextIntervalMs;
    if (isPlaying)
        nextIntervalMs = m_overlayPlaybackIntervalMs;
    else
        nextIntervalMs = kOverlayQueryIntervalMsToolMode;

    m_overlayQueryTimer->start(nextIntervalMs);
    m_overlayQueryScheduled = false;

    update();
}
