#include "analysis/catch/CatchAnalysisService.h"
#include "analysis/catch/MalodyMotion.h"
#include "app/MainWindow.h"
#include "audio/AudioPlayer.h"
#include "controller/ChartController.h"
#include "controller/PlaybackController.h"
#include "controller/SelectionController.h"
#include "document/DocumentModel.h"
#include "file/ChartIO.h"
#include "model/Skin.h"
#include "render/RainRewardGenerator.h"
#include "ui/CustomWidgets/ChartCanvas/ChartCanvas.h"
#include "ui/CustomWidgets/ChartCanvas/ChartToleranceOverlay.h"
#include "ui/CustomWidgets/ChartCanvas/PeApGeometry.h"
#include "ui/dialogs/CatchAnalysisDialog.h"
#include "ui/LongRangeSelector.h"
#include "ui/review/NoteInspector.h"
#include "utils/Settings.h"

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>

#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSemaphore>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThreadPool>
#include <QToolButton>
#include <QTranslator>
#include <QtConcurrent/QtConcurrentRun>
#include <QtTest>
#include <cmath>
#include <limits>

using namespace CatchAnalysis;

namespace
{
Chart fixture(QVector<Note> notes, double bpm = 600, int offset = 0)
{
    Chart chart;
    chart.bpmList() = {BpmEntry(0, 0, 1, bpm)};
    chart.meta().speed = 5;
    chart.meta().offset = offset;
    chart.setNotes(std::move(notes));
    return chart;
}

bool closeTo(double actual, double expected, double tolerance = 1e-7)
{
    return std::abs(actual - expected) < tolerance;
}

QByteArray bytes(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool hasLabel(const QWidget *parent, const QString &text)
{
    for (const auto *label : parent->findChildren<QLabel *>())
        if (label->isVisible() && label->text() == text)
            return true;
    return false;
}
} // namespace

class CatchAnalysisTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
    }

    void csAndNativeParameters()
    {
        Config config;
        config.ruleset = Ruleset::Osu;
        config.osuCs = 4;
        QVERIFY(closeTo(parameters(config, 5).width, 97.356));
        config.osuMod = OsuMod::Easy;
        QVERIFY(closeTo(parameters(config, 5).width, 121.268));
        config.osuMod = OsuMod::HardRockCs;
        QVERIFY(closeTo(parameters(config, 5).width, 83.0088));

        config = {};
        const auto c = parameters(config, 5);
        QVERIFY(closeTo(c.bands[0].width(), 90.308, .01));
        QVERIFY(closeTo(c.bands[1].width(), 46.466, .01));
        QVERIFY(c.bands[2].empty());
        QCOMPARE(c.fallMs, 1250);
        QCOMPARE(parameters(config, 0).fallMs, 2000);
        config.customCs = 85.0 / 7.0;
        config.pro = true;
        const auto zero = parameters(config, 5);
        QVERIFY(zero.valid && zero.nonstandard);
        QCOMPARE(zero.width, 0);
        QCOMPARE(zero.lateMs, 110);
        QVERIFY(!zero.bands[0].empty());
        QCOMPARE(zero.bands[0].width(), 0);
        QVERIFY(catcherRange(0, zero.width).contains(0));
        QVERIFY(!catcherRange(0, zero.width).empty());
        config.customCs = 4.023456789;
        auto pro = parameters(config, 5);
        config.pro = false;
        auto normal = parameters(config, 5);
        QCOMPARE(pro.width, normal.width);
        QCOMPARE(pro.bands[0].width(), normal.bands[0].width());
        QCOMPARE(pro.lateMs + 20, normal.lateMs);
        QCOMPARE(catcherRange(0, 96).hi, 48);
        QCOMPARE(catcherRange(512, 96).lo, 464);
        QVERIFY(catcherRange(-100, 96).empty());
        QVERIFY(!csWidth(std::numeric_limits<double>::infinity()));
        QVERIFY(!validSpeed(14));
    }

    void simultaneousAndPe()
    {
        ChartController controller;
        QVERIFY(controller.loadChartFromData({}, fixture({Note(0, 0, 1, 0), Note(0, 0, 4, 96), Note(1, 0, 1, 300)})));
        Config config;
        config.control = Control::Pe;
        auto result = solve(controller.snapshot(), config);
        QCOMPARE(result->groups.size(), 2);
        const auto &first = result->groups[0];
        QVERIFY(first.joint.front().contains(48));
        QCOMPARE(first.joint.front().width(), 0);
        QCOMPARE(first.noteIndices.size(), 2);
        QCOMPARE(int(result->groups[1].incoming.movement), int(Movement::Teleport));
        QCOMPARE(*result->groups[1].incoming.slackMs, 100);
        QVERIFY(closeTo(result->groups[1].incoming.peSwitchMs.width(), 100 + result->params.bands[0].width()));
        config.target = Grade::CoolPlus;
        const auto cool = solve(controller.snapshot(), config);
        QVERIFY(cool->groups[1].incoming.peSwitchMs.hi > result->groups[1].incoming.peSwitchMs.hi);

        QVERIFY(controller.loadChartFromData({}, fixture({Note(0, 0, 1, 0), Note(0, 0, 1, 97)})));
        result = solve(controller.snapshot(), config);
        QVERIFY(result->groups[0].joint.empty());
    }

    void jointRangesAndGradeWindows()
    {
        ChartController controller;
        QVERIFY(controller.loadChartFromData({}, fixture({Note(0, 0, 1, 0), Note(1, 0, 1, 140), Note(1, 1, 2, 1, 3, 4, 0), Note(2, 0, 1, 280)})));
        Config config;
        auto result = solve(controller.snapshot(), config);
        const auto &mid = result->groups[1];
        QCOMPARE(mid.raw.lo, 92);
        QCOMPARE(mid.raw.hi, 188);
        QCOMPARE(mid.joint.size(), 1);
        QCOMPARE(mid.joint.front().lo, 132);
        QCOMPARE(mid.joint.front().hi, 148);
        QCOMPARE(*mid.incoming.slackMs, 16);
        QCOMPARE(int(mid.incoming.movement), int(Movement::Dash));
        QVERIFY(mid.graded[0].positions.width() >= mid.joint.front().width());
        QVERIFY(mid.graded[1].positions.width() >= mid.graded[0].positions.width());
        QCOMPARE(mid.graded[2].positions.width(), mid.graded[1].positions.width());
        QVERIFY(mid.graded[0].positionsAt(mid.firstMs).contains(140));
        QCOMPARE(mid.baseJoint.lo, mid.joint.front().lo);
        QCOMPARE(mid.baseJoint.hi, mid.joint.front().hi);

        // The first planes are 100 ms apart. A later Cool catch is possible
        // with base Dash, while a Best catch needs more than its window allows.
        QVERIFY(controller.loadChartFromData({}, fixture({Note(0, 0, 1, 0), Note(1, 0, 1, 310)})));
        result = solve(controller.snapshot(), config);
        QVERIFY(result->groups[1].graded[0].positions.empty());
        QVERIFY(!result->groups[1].graded[1].positions.empty());
        QVERIFY(!result->groups[1].graded[1].positionsAt(result->groups[1].graded[1].times.hi).empty());
    }

    void tempoOffsetAndMalodyMods()
    {
        ChartController controller;
        Chart chart = fixture({Note(0, 0, 1, 0), Note(1, 0, 1, 300), Note(2, 0, 1, 280)}, 600, 17);
        chart.addBpm(BpmEntry(0, 1, 2, 400));
        QVERIFY(controller.loadChartFromData({}, chart));
        Config config;
        auto normal = solve(controller.snapshot(), config);
        QVERIFY(closeTo(normal->timeAtBeat(.5), 33));
        QVERIFY(closeTo(normal->timeAtBeat(1), 108));
        QVERIFY(closeTo(normal->beatAtTime(48), .6));
        QVERIFY(normal->byIndex[0].hyper.enabled());

        config.malodyMod = MalodyMod::PlusDash;
        QCOMPARE(config.playbackRate(), 1.2);
        config.malodyMod = MalodyMod::PlusRush;
        QCOMPARE(config.playbackRate(), 1.5);
        auto rush = solve(controller.snapshot(), config);
        QVERIFY(normal->config == rush->config);
        QCOMPARE(normal->byIndex[0].hyper.multiplier, rush->byIndex[0].hyper.multiplier);
        QCOMPARE(normal->groups[1].joint.front().lo, rush->groups[1].joint.front().lo);
        QCOMPARE(normal->groups[1].joint.front().hi, rush->groups[1].joint.front().hi);
        QCOMPARE(normal->params.bands[0].hi, rush->params.bands[0].hi);
    }

    void hyperAndRainBreak()
    {
        ChartController controller;
        Config config;
        auto chart = fixture({Note(0, 0, 1, 0), Note(1, 0, 1, 300), Note(1, 1, 2, 290)});
        QVERIFY(controller.loadChartFromData({}, chart));
        auto result = solve(controller.snapshot(), config);
        const auto &hyper = result->byIndex[0].hyper;
        QVERIFY(hyper.enabled());
        QVERIFY(closeTo(hyper.multiplier, 252 / (100 - 1000.0 / 60 / 4)));
        QCOMPARE(hyper.direction, 1);
        QCOMPARE(hyper.targetX, 300);
        QCOMPARE(hyper.timeoutMs, 130);
        QCOMPARE(int(result->groups[1].incoming.movement), int(Movement::Hyper));
        QVERIFY(result->groups[2].hyperCarry);

        config.ruleset = Ruleset::Osu;
        config.osuCs = 4;
        result = solve(controller.snapshot(), config);
        QVERIFY(result->byIndex[0].hyper.enabled());
        QVERIFY(result->byIndex[0].hyper.multiplierAt(0) > result->byIndex[0].hyper.multiplierAt(48));
        QCOMPARE(int(result->groups[1].incoming.movement), int(Movement::Hyper));
        QVERIFY(!result->groups[1].incoming.conservative);

        config = {};
        chart.addNote(Note(0, 1, 4, 2, 0, 1, 0));
        QVERIFY(controller.loadChartFromData({}, chart));
        result = solve(controller.snapshot(), config);
        QVERIFY(!result->byIndex[0].hyper.enabled());
        QVERIFY(result->rewards.isEmpty());
        config.rain = true;
        result = solve(controller.snapshot(), config);
        RainRewardGenerator generator;
        const auto &loaded = *controller.chart();
        generator.ensureChart(loaded.notes(), loaded.bpmList(), loaded.meta().offset, controller.revision());
        const auto drops = generator.dropsFor(loaded.notes()[1]);
        QCOMPARE(result->rewards.size(), drops.size());
        QVERIFY(!result->rewards.isEmpty());
        for (qsizetype i = 0; i < drops.size(); ++i)
            QCOMPARE(result->rewards[i].x, double(drops[i].rawX));
    }

    void retainedHyperCanMakeFollowingStepReachable()
    {
        ChartController controller;
        const auto chart = fixture({Note(0, 0, 1, 0), Note(1, 0, 1, 300),
                                    Note(1, 1, 20, 2, 0, 1, 0), Note(1, 1, 10, 185)});
        QVERIFY(controller.loadChartFromData({}, chart));
        const auto result = solve(controller.snapshot(), Config{});
        QCOMPARE(result->groups.size(), 3);
        const auto &middle = result->groups[1];
        const auto &exit = result->groups[2];
        QVERIFY(!middle.hyper.enabled());
        QVERIFY(exit.hyperCarry);
        QVERIFY(!exit.joint.isEmpty());
        QCOMPARE(int(exit.incoming.movement), int(Movement::Hyper));
        QVERIFY(!exit.incoming.conservative && !result->conservative);
        QVERIFY(closeTo(*exit.incoming.slackMs, 10 - 19 / result->groups[0].hyper.multiplier));
        QVERIFY(middle.joint.back().hi < 300);
    }

    void rainRespectsTargetAndTimeout()
    {
        const Hyper touch{1, 1, 10, 2, 100};
        const auto reset = optimizeRainPath({
            {0, {0, 0}, -1, touch},
            {5, {10, 10}, 0},
            {6, {8, 8}, 1},
            {7, {8, 8}},
        });
        QVERIFY(reset.solved);
        // Going through X=10 clears Hyper. Trying to collect both rewards
        // would require covering two units in one ms after hitting the target.
        QCOMPARE(reset.collected.size(), 1);
        const auto bypass = optimizeRainPath({
            {0, {0, 0}, -1, touch},
            {5, {9, 9}, 0},
            {6, {7, 7}, 1},
            {7, {5, 5}},
        });
        QVERIFY(bypass.solved);
        QCOMPARE(bypass.collected.size(), 2);

        const Hyper expiring{1, 1, 100, 3, 5};
        const auto expired = optimizeRainPath({
            {0, {0, 0}, -1, expiring},
            {5, {15, 15}, 0},
            {6, {17, 17}, 1},
            {7, {17, 17}},
        });
        QVERIFY(expired.solved);
        QCOMPARE(expired.collected, QVector<int>{0});
        const auto bend = optimizeRainPath({{0, {0, 0}, -1, expiring}, {10, {20, 20}}});
        QVERIFY(bend.solved);
        QCOMPARE(bend.route.size(), 3);
        QCOMPARE(bend.route[1].timeMs, 5);
        QVERIFY(closeTo(bend.route[1].x, 15));

        QVector<Interval> separated{{0, 1, false, true}, {1, 2, true, false}};
        MalodyMotion::normalize(separated);
        QCOMPARE(separated.size(), 2);
        QVERIFY(!separated[0].contains(1) && !separated[1].contains(1));
        separated.append({1, 1});
        MalodyMotion::normalize(separated);
        QCOMPARE(separated.size(), 1);
        QVERIFY(separated[0].contains(1));
    }

    void newActivationReplacesThePreviousDirectionAndSpeed()
    {
        const Hyper toRight{1, 1, 100, 3, 20};
        const Hyper toLeft{3, -1, 5, 2, 10};
        const auto path = optimizeRainPath({
            {0, {0, 0}, -1, toRight},
            {5, {15, 15}, -1, toLeft},
            {6, {12, 12}, 0},
            {6, {13, 13}, 1},
            {10, {5, 5}},
        });
        QVERIFY(path.solved);
        QCOMPARE(path.collected, QVector<int>{1});
        QCOMPARE(path.route.last().x, 5);
    }

    void rainPathKeepsEntranceAndExit()
    {
        const auto greedy = optimizeRainPath({
            {0, {0, 0}},
            {20, {20, 20}, 0},
            {21, {0, 0}, 1},
            {22, {0, 0}, 2},
            {60, {0, 0}}
        });
        QVERIFY(greedy.solved);
        QCOMPARE(greedy.collected.size(), 2);
        QVERIFY(greedy.collected.contains(1));
        QVERIFY(greedy.collected.contains(2));

        const auto constrained = optimizeRainPath({
            {0, {0, 0}},
            {12, {12, 12}, 0},
            {13, {11, 11}, 1},
            {14, {0, 0}, 2},
            {15, {0, 0}}
        });
        QVERIFY(constrained.solved);
        QCOMPARE(constrained.collected, QVector<int>{2});
        QCOMPARE(constrained.route.last().x, 0);
        for (qsizetype i = 1; i < constrained.route.size(); ++i)
        {
            const auto &a = constrained.route[i - 1];
            const auto &b = constrained.route[i];
            QVERIFY(std::abs(b.x - a.x) <= b.timeMs - a.timeMs);
        }
    }

    void asyncCacheAndSerialization()
    {
        ChartController controller;
        const auto chart = fixture({Note(0, 0, 1, 20), Note(1, 0, 1, 150)});
        QVERIFY(controller.loadChartFromData("initial.mc", chart));
        const auto encoded = CceDocument::encodeChart(*controller.chart());
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto before = data.filePath("before.mc");
        QVERIFY(ChartIO::save(before, *controller.chart()));

        Service service(&controller);
        Config config;
        Display display;
        display.overlay = true;
        service.setOptions(config, display);
        QTest::qWait(80);
        QVERIFY(!service.result());
        service.setConsumer(Service::Consumer::Overlay, true);
        QTRY_VERIFY(service.result());
        const auto cached = service.result();
        const auto revision = service.solveRevision();
        config.malodyMod = MalodyMod::PlusRush;
        service.setOptions(config, display);
        QCOMPARE(service.solveRevision(), revision);
        QVERIFY(service.result() == cached);
        QVERIFY(!controller.canUndo());
        QVERIFY(!controller.canRedo());
        QCOMPARE(CceDocument::encodeChart(*controller.chart()), encoded);
        const auto after = data.filePath("after.mc");
        QVERIFY(ChartIO::save(after, *controller.chart()));
        const auto chartPayload = [](const QString &path) {
            auto root = QJsonDocument::fromJson(bytes(path)).object();
            auto meta = root.value("meta").toObject();
            // ChartIO writes the current save timestamp to this field.
            meta.remove("time");
            root.insert("meta", meta);
            return root;
        };
        QCOMPARE(chartPayload(before), chartPayload(after));

        auto *pool = QThreadPool::globalInstance();
        const int threads = pool->maxThreadCount();
        pool->setMaxThreadCount(1);
        QSemaphore gate;
        auto hold = QtConcurrent::run([&gate] { gate.acquire(); });
        config.speedOverride = 7;
        service.setOptions(config, display);
        QTest::qWait(100);
        const bool reset = controller.loadChartFromData("other.mc", chart);
        const bool inherited = !service.config().speedOverride;
        config.speedOverride.reset();
        config.customCs = 3.123456789;
        service.setOptions(config, display);
        bool stalePublished = false;
        connect(&service, &Service::changed, this, [&] {
            if (const auto result = service.result())
                stalePublished |= !controller.isCurrent(result->version) || !(result->config == config.solveKey());
        });
        gate.release();
        hold.waitForFinished();
        pool->setMaxThreadCount(threads);

        QVERIFY(reset);
        QVERIFY(inherited);
        QTRY_VERIFY(service.result());
        QVERIFY(!stalePublished);
        QVERIFY(controller.isCurrent(service.result()->version));
        QCOMPARE(service.result()->params.speed, 5);
        QCOMPARE(service.result()->params.effectiveCs, *config.customCs);
        Service reopened(&controller);
        QCOMPARE(reopened.config().customCs, config.customCs);
        QVERIFY(!reopened.config().speedOverride);
    }

    void missingSpeedAndReadOnlyInspector()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("old.mc");
        const Chart original = fixture({Note(1, 0, 1, 10), Note(2, 0, 1, 145)});
        QVERIFY(ChartIO::save(path, original));
        auto json = QJsonDocument::fromJson(bytes(path)).object();
        auto meta = json.value("meta").toObject();
        meta.remove("mode_ext");
        meta.remove("speed");
        json.insert("meta", meta);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(QJsonDocument(json).toJson()) > 0);
        file.close();

        Chart chart;
        QVERIFY(ChartIO::load(path, chart));
        QCOMPARE(chart.meta().speed, 0);
        ChartController controller;
        QVERIFY(controller.loadChartFromData(path, chart));
        SelectionController selection;
        selection.setNotes(&controller.chart()->notes(), controller.revision());
        selection.select(0);
        Service service(&controller);
        Display display;
        display.inspector = true;
        Config config;
        config.malodyMod = MalodyMod::PlusRush;
        service.setOptions(config, display);
        CceReviewUi::NoteInspector inspector(&controller, &selection);
        inspector.setCatchAnalysisService(&service);
        inspector.setReadOnly(true);
        inspector.resize(220, 640);
        inspector.show();
        const int baseWidth = inspector.minimumSizeHint().width();
        QTRY_VERIFY(service.result());
        auto *details = inspector.findChild<QWidget *>("catchAnalysisDetails");
        QVERIFY(details && details->isVisible());
        QVERIFY(hasLabel(details, "Current → Next"));
        QVERIFY(hasLabel(details, "×1.5"));
        auto *slack = details->findChild<QLabel *>("catchOperationSlack");
        QVERIFY(slack);
        const auto result = service.result();
        QVERIFY(result->groups[1].incoming.slackMs);
        QCOMPARE(slack->text(), QString::number(*result->groups[1].incoming.slackMs / 1.5, 'f', 1));
        auto *timing = details->findChild<QWidget *>("catchAnalysisTimingDetails");
        auto *timingToggle = details->findChild<QToolButton *>("catchAnalysisTimingToggle");
        QVERIFY(timing && timingToggle && !timing->isVisible());
        QVERIFY2(inspector.minimumSizeHint().width() <= std::max(220, baseWidth),
            qPrintable(QStringLiteral("minimum hint %1, editor fields %2").arg(inspector.minimumSizeHint().width()).arg(baseWidth)));
        timingToggle->click();
        QVERIFY(timing->isVisible());
        QVERIFY(hasLabel(timing, "Absolute time (chart ms)"));
        selection.select(QSet<int>{0, 1});
        QVERIFY(hasLabel(details, "Selection statistics"));
        QVERIFY(hasLabel(details, "Normal notes"));
        auto *count = details->findChild<QLabel *>("catchSelectionCount");
        QVERIFY(count);
        QCOMPARE(count->text(), QStringLiteral("2"));
        QVERIFY(service.result() == result);
        inspector.setComparison({{chart.notes()[0], chart.notes()[1]}});
        QVERIFY(!details->isVisible());
        inspector.clearComparison();
        inspector.setDisplayNotes(&chart.notes());
        QVERIFY(!details->isVisible());
    }

    void overlayMenuLinksExistingSelectionAndCanvasClicks()
    {
        auto options = Settings::openStore();
        options.remove("catchAnalysis");
        options.setValue("catchAnalysis/control", int(Control::Pe));
        Settings::instance().setFloatingToolWindowsEnabled(false);
        Settings::instance().clearClassicLayoutState();

        ChartController controller;
        SelectionController selection;
        AudioPlayer audio;
        PlaybackController playback(&audio);
        MainWindow window(&controller, &selection, &playback, new Skin);
        window.resize(1440, 900);
        window.show();
        QVERIFY(controller.loadChartFromData({}, fixture({Note(1, 0, 1, 24), Note(2, 0, 1, 270)})));
        const auto serialized = CceDocument::encodeChart(*controller.chart());
        auto *canvas = window.findChild<ChartCanvas *>();
        auto *overlay = window.findChild<QAction *>("action.catch_tolerance_overlay");
        auto *summary = window.findChild<QLabel *>("catchAnalysisNoteSummary");
        auto *details = window.findChild<QWidget *>("catchAnalysisDetails");
        auto *legend = window.findChild<QLabel *>("catchOverlayLegend");
        auto *scope = window.findChild<QComboBox *>("catchOverlayScope");
        auto *service = window.findChild<Service *>();
        QVERIFY(canvas && overlay && summary && details && legend && scope && service);
        canvas->setScrollPos(0);
        canvas->setTimeScale(1);

        const auto selectNote = [canvas](int x, double beat) {
            const QPoint point(qRound(canvas->chartLaneXToCanvasX(x)), qRound(canvas->chartBeatToY(beat)));
            QVERIFY(canvas->rect().contains(point));
            QTest::mouseClick(canvas, Qt::LeftButton, Qt::ControlModifier, point);
        };
        selectNote(270, 2);
        QCOMPARE(selection.selectedIndices(), QSet<int>{1});
        QVERIFY(!summary->isVisible());
        QVERIFY(!legend->isVisible());
        QVERIFY(!scope->isVisible());

        overlay->setChecked(true);
        QTRY_VERIFY(details->isVisible());
        QTRY_VERIFY(hasLabel(details, "Previous → Current"));
        QVERIFY(legend->isVisible());
        QVERIFY(legend->text().contains("PE switch window"));
        QVERIFY(!legend->text().contains("CTB contact region"));
        QVERIFY(scope->isVisible());
        QCOMPARE(scope->currentIndex(), int(Scope::Local));
        const auto cached = service->result();
        const auto revision = service->solveRevision();
        scope->setCurrentIndex(int(Scope::Selection));
        QCOMPARE(service->display().scope, Scope::Selection);
        QCOMPARE(service->solveRevision(), revision);
        QVERIFY(service->result() == cached);
        QCOMPARE(selection.selectedIndices(), QSet<int>{1});

        selectNote(24, 1);
        QCOMPARE(selection.selectedIndices(), (QSet<int>{0, 1}));
        QTRY_VERIFY(hasLabel(details, "Selection statistics"));
        auto *count = details->findChild<QLabel *>("catchSelectionCount");
        QVERIFY(count);
        QCOMPARE(count->text(), QStringLiteral("2"));
        selection.clearSelection();
        QVERIFY(summary->text().contains("beat range"));
        QVERIFY(legend->isVisible());

        auto *range = window.findChild<LongRangeSelector *>();
        QVERIFY(range);
        range->setStartBeat(2);
        range->setEndBeat(2);
        QPushButton *applyRange = nullptr;
        for (auto *button : range->findChildren<QPushButton *>())
            if (button->text() == QStringLiteral("Select"))
                applyRange = button;
        QVERIFY(applyRange);
        QVERIFY(selection.selectedIndices().isEmpty());
        applyRange->click();
        QCOMPARE(selection.selectedIndices(), QSet<int>{1});
        QTRY_VERIFY(hasLabel(details, "Previous → Current"));

        auto *settings = window.findChild<QAction *>("action.catch_analysis_settings");
        QVERIFY(settings);
        int settingsScope = -1;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            Q_ASSERT(dialog);
            auto *chooser = dialog->findChild<QComboBox *>("catchAnalysisSettingsScope");
            if (chooser)
            {
                settingsScope = chooser->currentIndex();
                chooser->setCurrentIndex(int(Scope::Global));
                dialog->accept();
            }
            else
                dialog->reject();
        });
        settings->trigger();
        QCOMPARE(settingsScope, int(Scope::Selection));
        QCOMPARE(scope->currentIndex(), int(Scope::Global));
        QCOMPARE(service->solveRevision(), revision);
        QVERIFY(service->result() == cached);

        overlay->setChecked(false);
        QVERIFY(!summary->isVisible());
        QVERIFY(!legend->isVisible());
        QVERIFY(!scope->isVisible());
        QVERIFY(!controller.canUndo());
        QCOMPARE(CceDocument::encodeChart(*controller.chart()), serialized);
    }

    void workspaceLegendRestoresWithOverlayAndFollowsTheView()
    {
        auto options = Settings::openStore();
        options.remove("catchAnalysis");
        options.setValue("catchAnalysis/overlay", true);
        Settings::instance().setFloatingToolWindowsEnabled(false);
        Settings::instance().clearClassicLayoutState();
        Settings::instance().clearDockLayoutState();

        ChartController controller;
        SelectionController selection;
        AudioPlayer audio;
        PlaybackController playback(&audio);
        MainWindow window(&controller, &selection, &playback, new Skin);
        window.resize(1280, 800);
        window.show();

        auto *workspace = window.findChild<QWidget *>("chartWorkspaceRoot");
        auto *legend = window.findChild<QLabel *>("catchOverlayLegend");
        auto *canvas = window.findChild<ChartCanvas *>();
        auto *inspector = window.findChild<CceReviewUi::NoteInspector *>();
        auto *overlay = window.findChild<QAction *>("action.catch_tolerance_overlay");
        auto *floating = window.findChild<QAction *>("view.floatingWindows");
        auto *service = window.findChild<Service *>();
        QVERIFY(workspace && legend && canvas && inspector && overlay && floating && service);
        QVERIFY(overlay->isChecked());
        QVERIFY(selection.selectedIndices().isEmpty());
        QTRY_VERIFY(legend->isVisible());
        QCOMPARE(window.findChildren<QLabel *>("catchOverlayLegend").size(), 1);

        const auto belowCanvas = [&] {
            return workspace->isAncestorOf(legend) && workspace->isAncestorOf(canvas)
                && legend->mapTo(workspace, QPoint()).y()
                    >= canvas->mapTo(workspace, QPoint(0, canvas->height())).y();
        };
        QTRY_VERIFY(belowCanvas());
        QVERIFY(legend->text().contains("CTB contact region"));
        inspector->hide();
        QVERIFY(legend->isVisible());

        floating->setChecked(true);
        QTRY_VERIFY(legend->isVisible());
        QTRY_VERIFY(belowCanvas());

        const Chart presentation = fixture({Note(1, 0, 1, 80)});
        canvas->setDisplayChart(&presentation);
        QVERIFY(!legend->isVisible());
        canvas->setDisplayChart(nullptr);
        QTRY_VERIFY(legend->isVisible());

        auto config = service->config();
        auto display = service->display();
        config.control = Control::Pe;
        service->setOptions(config, display);
        QVERIFY(legend->text().contains("PE switch window"));
        QVERIFY(!legend->text().contains("CTB contact region"));

        display.raw = display.rawBands = display.grades = display.joint = display.peSwitches = display.envelope = display.bottlenecks = false;
        display.labels = SlackLabels::Off;
        service->setOptions(config, display);
        QVERIFY(legend->isVisible());
        QVERIFY(legend->text().contains("No overlay layers enabled"));

        overlay->setChecked(false);
        QVERIFY(!legend->isVisible());
        QVERIFY(legend->text().isEmpty());
    }

    void peSwitchSpanningTheViewport()
    {
        ChartController controller;
        QVERIFY(controller.loadChartFromData({}, fixture({Note(1, 0, 1, 24), Note(40, 0, 1, 270)})));
        Service service(&controller);
        Config config;
        config.control = Control::Pe;
        Display display;
        display.overlay = true;
        display.scope = Scope::Global;
        service.setOptions(config, display);

        ChartCanvas canvas;
        canvas.setChartController(&controller);
        canvas.resize(640, 480);
        canvas.setTimeScale(2);
        canvas.setScrollPos(2000);
        ChartToleranceOverlay overlay(&canvas, &service);
        overlay.updateDemand(false, true);
        QTRY_VERIFY(service.result());
        QVERIFY(!service.result()->groups[1].incoming.peSwitchMs.empty());

        const double firstY = canvas.chartBeatToY(1);
        const double lastY = canvas.chartBeatToY(40);
        QVERIFY(std::min(firstY, lastY) < 0);
        QVERIFY(std::max(firstY, lastY) > canvas.height());
        const auto paintedPixels = [&](const QSet<int> &selection) {
            QImage layer(canvas.size(), QImage::Format_ARGB32_Premultiplied);
            layer.fill(Qt::transparent);
            {
                QPainter painter(&layer);
                overlay.paint(painter, canvas.rect(), selection, true);
            }
            int count = 0;
            for (int y = 1; y + 1 < layer.height(); ++y)
                for (int x = 1; x + 1 < layer.width(); ++x)
                    count += qAlpha(layer.pixel(x, y)) != 0;
            return count;
        };
        QVERIFY(paintedPixels({}) > 100);

        display.scope = Scope::Local;
        service.setOptions(config, display);
        QVERIFY(paintedPixels({}) > 100);

        display.scope = Scope::Selection;
        service.setOptions(config, display);
        QCOMPARE(paintedPixels({}), 0);
        QVERIFY(paintedPixels({1}) > 100);

        display.view = OverlayView::ApEnvelope;
        display.ap.switches = true;
        display.ap.band = display.ap.common = display.ap.bottlenecks = false;
        display.ap.labels = SlackLabels::Off;
        service.setOptions(config, display);
        QCOMPARE(paintedPixels({}), 0);
        QVERIFY(paintedPixels({0}) > 100);
        display.scope = Scope::Local;
        service.setOptions(config, display);
        QVERIFY(paintedPixels({}) > 100);
    }

    void incrementalCoverageKeepsItsHolesAndOpacity()
    {
        using namespace CatchOverlayGeometry;
        Result result;
        result.timingValid = true;
        result.timing = {{0, 0, 600}};
        const double minusInf = -std::numeric_limits<double>::infinity();
        const TimeProfile unconstrained{minusInf, minusInf, minusInf};
        const ContactRegion best{{20, 80}, {20, 90}, unconstrained, unconstrained};
        const ContactRegion cool{{10, 90}, {10, 100}, unconstrained, unconstrained};
        const ContactRegion good{{10, 100}, {10, 100}, unconstrained, unconstrained};
        const auto bestShape = contactBand(result, best);
        const auto coolOnly = contactBand(result, cool, &best);
        const auto goodOnly = contactBand(result, good, &cool);
        QVERIFY(bestShape.fill.contains(QPointF(50, .5)));
        QVERIFY(coolOnly.fill.contains(QPointF(15, .5)));
        QVERIFY(coolOnly.fill.contains(QPointF(50, .95)));
        QVERIFY(!coolOnly.fill.contains(QPointF(50, .5)));
        QVERIFY(goodOnly.fill.contains(QPointF(95, .5)));
        QVERIFY(!goodOnly.fill.contains(QPointF(85, .5)));
        QVERIFY(contactBand(result, best, &best).fill.isEmpty());

        const ContactRegion single{{44, 44}, {50, 50}, unconstrained, unconstrained};
        QCOMPARE(contactBand(result, single).points, QVector<QPointF>{QPointF(44, .5)});

        QPainterPath left, center, right, coverage;
        left.addRect(1, 1, 10, 10);
        center.addRect(6, 1, 10, 10);
        right.addRect(20, 1, 10, 10);
        addCoverage(coverage, left);
        addCoverage(coverage, center);
        addCoverage(coverage, right);
        QImage layer(32, 12, QImage::Format_ARGB32_Premultiplied);
        layer.fill(Qt::transparent);
        QPainter painter(&layer);
        painter.fillPath(coverage, QColor(25, 180, 155, 90));
        painter.end();
        QCOMPARE(layer.pixelColor(4, 5).alpha(), 90);
        QCOMPARE(layer.pixelColor(8, 5).alpha(), 90);
        QCOMPARE(layer.pixelColor(18, 5).alpha(), 0);
        QCOMPARE(layer.pixelColor(25, 5).alpha(), 90);
    }

    void bottlenecksDistinguishKnownAndUnresolved()
    {
        using namespace CatchOverlayGeometry;
        Result result;
        result.groups.resize(2);
        auto &prior = result.groups[0];
        prior.raw = {0, 10};
        prior.noteIndices = {0};
        auto &group = result.groups[1];
        group.noteIndices = {1};
        QCOMPARE(bottleneck(result, 1, 1, 25, false), Bottleneck::EmptyFixedStep);
        group.raw = {90, 120};
        group.incoming.windowUpperSlackMs = -1;
        QCOMPARE(bottleneck(result, 1, 1, 25, false), Bottleneck::InsufficientMovement);
        QCOMPARE(bottleneck(result, 1, 1, 25, true), Bottleneck::None);
        group.incoming.conservative = true;
        QCOMPARE(bottleneck(result, 1, 1, 25, false), Bottleneck::Unknown);
        group.incoming.conservative = false;
        group.incoming.windowUpperSlackMs.reset();
        group.incoming.movement = Movement::Dash;
        group.incoming.slackMs = 30;
        QCOMPARE(bottleneck(result, 1, 1, 25, false), Bottleneck::None);
        QCOMPARE(bottleneck(result, 1, 1.5, 25, false), Bottleneck::LowSlack);
    }

    void presetsDoNotReplaceAnalysis()
    {
        ChartController controller;
        QVERIFY(controller.loadChartFromData({}, fixture({Note(1, 0, 1, 50), Note(2, 0, 1, 100)})));
        Service service(&controller);
        Display display;
        QCOMPARE(display.preset(), DisplayPreset::Clean);
        QVERIFY(display.joint && !display.raw && !display.grades);
        service.setConsumer(Service::Consumer::Inspector, true);
        QTRY_VERIFY(service.result());
        const auto result = service.result();
        const auto revision = service.solveRevision();
        const Config config = service.config();
        for (const auto preset : {DisplayPreset::Graded, DisplayPreset::Detailed, DisplayPreset::Clean})
        {
            display.applyPreset(preset);
            QCOMPARE(display.preset(), preset);
            service.setOptions(config, display);
            service.reloadOptions();
            QCOMPARE(service.display().preset(), preset);
            QCOMPARE(service.solveRevision(), revision);
            QCOMPARE(service.result(), result);
        }
        display.opacity = 28;
        display.tightOnly = true;
        service.setOptions(config, display);
        QCOMPARE(service.display().preset(), DisplayPreset::Custom);
        QCOMPARE(service.result(), result);
    }

    void peApGeometryKeepsAnchorsAndLocalPinches()
    {
        Result result;
        result.timingValid = true;
        result.timing = {{0, 0, 600}, {1, 100, 300}};
        result.groups.resize(4);
        const auto step = [&](int i, double time, Interval positions) {
            result.groups[i].firstMs = time;
            result.groups[i].raw = positions;
            result.groups[i].joint = {positions};
        };
        step(0, 30, {35, 90});
        step(1, 150, {80, 130});
        step(2, 230, {130, 170});
        step(3, 275, {20, 60});
        using namespace PeApGeometry;

        const auto linear = PeApGeometry::connect(result, 0, 180, 0);
        const auto smooth = PeApGeometry::connect(result, 0, 180, 85);
        QVERIFY(linear.connected && smooth.connected);
        QVERIFY(smooth.samples.size() > linear.samples.size());
        QCOMPARE(linear.samples.size(), 4); // Two endpoints, common anchor, BPM breakpoint.
        QVERIFY(!smooth.needsSwitch);
        QCOMPARE(smooth.common.lo, 80.0);
        QCOMPARE(smooth.common.hi, 90.0);
        QCOMPARE(smooth.samples.front().positions.lo, 35.0);
        QCOMPARE(smooth.samples.back().positions.hi, 130.0);
        bool foundBpm = false, foundPinch = false;
        for (const auto &sample : smooth.samples)
        {
            QVERIFY(sample.positions.lo <= sample.positions.hi);
            QVERIFY(sample.positions.lo >= 35 && sample.positions.hi <= 130);
            QVERIFY(sample.positions.width() >= 10);
            if (sample.timeMs == 90)
            {
                foundPinch = true;
                QCOMPARE(sample.positions.lo, 80.0);
                QCOMPARE(sample.positions.hi, 90.0);
            }
            if (sample.timeMs == 100)
                foundBpm = true;
        }
        QVERIFY(foundPinch && foundBpm);
        QCOMPARE(smooth.middleBeat, .9);

        const auto single = PeApGeometry::connect(result, 1, 180, 100);
        QVERIFY(single.connected && !single.needsSwitch && !single.common.empty());
        QCOMPARE(single.common.width(), 0.0);
        const auto fold = PeApGeometry::connect(result, 2, 180, 100);
        QVERIFY(fold.connected && fold.needsSwitch);
        QCOMPARE(fold.samples.front().positions.lo, 130.0);
        QCOMPARE(fold.samples.back().positions.lo, 20.0);

        step(3, 275, {130, 170});
        const auto flat = PeApGeometry::connect(result, 2, 180, 100);
        for (const auto &sample : flat.samples)
        {
            QCOMPARE(sample.positions.lo, 130.0);
            QCOMPARE(sample.positions.hi, 170.0);
        }
        QVERIFY(!PeApGeometry::connect(result, 0, 100, 0).connected);
        result.rainBoundariesMs = {40};
        QVERIFY(!PeApGeometry::connect(result, 0, 180, 0).connected);
        result.groups[3].joint = {{130, 140}, {145, 170}};
        const auto split = commonPositions(anchor(result.groups[2]), anchor(result.groups[3]));
        QCOMPARE(split.size(), 2);
        QVERIFY(!split.front().contains(142) && !split.back().contains(142));
        QVERIFY(!PeApGeometry::connect(result, 2, 180, 0).connected);
        result.groups[3].hyperAmbiguous = true;
        QCOMPARE(anchor(result.groups[3]).state, StepState::Unknown);
        result.groups[3].raw = {};
        QCOMPARE(anchor(result.groups[3]).state, StepState::Empty);
    }

    void peApViewUsesOneResultAndCancelRestoresPreview()
    {
        ChartController controller;
        const auto chart = fixture({Note(1, 0, 1, 100), Note(1, 0, 1, 160),
            Note(2, 0, 1, 170), Note(3, 0, 1, 400)});
        QVERIFY(controller.loadChartFromData({}, chart));
        Service service(&controller);
        ChartCanvas canvas;
        canvas.setChartController(&controller);
        QLabel legend;
        ChartToleranceOverlay overlay(&canvas, &service, &legend);
        connect(&service, &Service::changed, &overlay, [&] { overlay.updateDemand(false, true); });
        Config config;
        config.control = Control::Pe;
        config.target = Grade::GoodPlus;
        Display display;
        display.overlay = true;
        service.setOptions(config, display);
        QTRY_VERIFY(service.result());
        const auto result = service.result();
        const auto revision = service.solveRevision();
        const auto first = PeApGeometry::anchor(result->groups.front());
        QCOMPARE(first.positions.size(), 1);
        QCOMPARE(first.positions.front().lo, 112.0);
        QCOMPARE(first.positions.front().hi, 148.0);
        QVERIFY(!first.positions.front().contains(100) && !first.positions.front().contains(160));
        const auto transition = PeApGeometry::connect(*result, 1, 180, 55);
        QVERIFY(transition.connected && transition.needsSwitch);
        const auto &edge = result->groups.back().incoming;
        QVERIFY(!edge.bestPeSwitchMs.empty());
        QVERIFY(edge.bestPeSwitchMs.hi < edge.peSwitchMs.hi);

        bool previewed = false;
        QTimer::singleShot(0, &canvas, [&] {
            auto *dialog = qobject_cast<QDialog *>(qApp->activeModalWidget());
            if (!dialog)
                return;
            auto *view = dialog->findChild<QComboBox *>("catchAnalysisViewMode");
            auto *smoothing = dialog->findChild<QSpinBox *>("catchApSmoothing");
            auto *lowSlack = dialog->findChild<QSpinBox *>("catchApLowSlackMs");
            auto *labels = dialog->findChild<QComboBox *>("catchApSlackLabels");
            if (view && smoothing && lowSlack && labels)
            {
                view->setCurrentIndex(int(OverlayView::ApEnvelope));
                smoothing->setValue(0);
                lowSlack->setValue(40);
                labels->setCurrentIndex(int(SlackLabels::Visible));
                previewed = service.display().view == OverlayView::ApEnvelope && service.display().ap.smoothing == 0
                    && service.display().ap.lowSlackMs == 40 && service.display().ap.labels == SlackLabels::Visible
                    && service.result() == result && legend.text().contains("PE AP trend");
            }
            dialog->reject();
        });
        editCatchAnalysisOptions(&canvas, service, 5);
        QVERIFY(previewed);
        QCOMPARE(service.display().view, OverlayView::Interval);
        QCOMPARE(service.display().ap.smoothing, 55);
        QCOMPARE(service.display().ap.lowSlackMs, 25);
        QCOMPARE(service.display().ap.labels, SlackLabels::Selected);
        QCOMPARE(service.solveRevision(), revision);
        QVERIFY(service.result() == result);
        display.view = OverlayView::ApEnvelope;
        display.ap.smoothing = 79;
        display.ap.lowSlackMs = 28;
        display.ap.labels = SlackLabels::Visible;
        display.osu.opacity = 25;
        display.osu.raw = true;
        service.setOptions(config, display);
        service.reloadOptions();
        QCOMPARE(service.display().view, OverlayView::ApEnvelope);
        QCOMPARE(service.display().ap.smoothing, 79);
        QCOMPARE(service.display().ap.lowSlackMs, 28);
        QCOMPARE(service.display().ap.labels, SlackLabels::Visible);
        QCOMPARE(service.display().interval(Ruleset::Osu).opacity, 25);
        QVERIFY(service.display().interval(Ruleset::Osu).raw);
        QVERIFY(!service.display().interval(Ruleset::Malody).raw);
        QCOMPARE(service.solveRevision(), revision);
        QVERIFY(service.result() == result);
        display.ap.band = display.ap.common = display.ap.bottlenecks = false;
        display.ap.labels = SlackLabels::Off;
        service.setOptions(config, display);
        QVERIFY(legend.text().contains("No overlay layers enabled"));
        QVERIFY(!controller.canUndo());
        QCOMPARE(CceDocument::encodeChart(*controller.chart()), CceDocument::encodeChart(chart));
    }

    void peApShowsRealSlackWithoutSwitchGuidesOrTrend()
    {
        ChartController controller;
        const auto chart = fixture({Note(1, 0, 1, 90), Note(1, 1, 3, 400)});
        QVERIFY(controller.loadChartFromData({}, chart));
        Service service(&controller);
        ChartCanvas canvas;
        canvas.setChartController(&controller);
        canvas.resize(640, 480);
        canvas.setScrollPos(0);
        canvas.setTimeScale(2);
        Config config;
        config.control = Control::Pe;
        Display display;
        display.overlay = true;
        display.scope = Scope::Global;
        display.view = OverlayView::ApEnvelope;
        display.ap.band = display.ap.common = false;
        display.ap.maxGapMs = 1;
        display.ap.labels = SlackLabels::Off;
        service.setOptions(config, display);
        ChartToleranceOverlay overlay(&canvas, &service);
        overlay.updateDemand(false, true);
        QTRY_VERIFY(service.result());
        const auto result = service.result();
        const auto revision = service.solveRevision();
        QVERIFY(!PeApGeometry::connect(*result, 0, display.ap.maxGapMs, 0).connected);
        const auto &edge = result->groups[1].incoming;
        const auto slack = PeApGeometry::switchSlackMs(edge, 1);
        QVERIFY(slack && *slack > display.ap.lowSlackMs);
        QVERIFY(*PeApGeometry::switchSlackMs(edge, 1.5) < display.ap.lowSlackMs);
        auto conservative = edge;
        conservative.conservative = true;
        QVERIFY(!PeApGeometry::switchSlackMs(conservative, 1));

        const auto occupiedPixels = [&](const QSet<int> &selection) {
            QImage layer(canvas.size(), QImage::Format_ARGB32_Premultiplied);
            layer.fill(Qt::transparent);
            QPainter painter(&layer);
            overlay.paint(painter, canvas.rect(), selection, true);
            painter.end();
            int occupied = 0;
            for (int y = 0; y < layer.height(); ++y)
                for (int x = 0; x < layer.width(); ++x)
                    occupied += qAlpha(layer.pixel(x, y)) != 0;
            return occupied;
        };
        QCOMPARE(occupiedPixels({}), 0);
        config.malodyMod = MalodyMod::PlusRush;
        service.setOptions(config, display);
        QVERIFY(occupiedPixels({}) > 12);
        display.ap.lowSlackMs = 20;
        service.setOptions(config, display);
        QCOMPARE(occupiedPixels({}), 0);

        display.scope = Scope::Selection;
        display.ap.labels = SlackLabels::Selected;
        service.setOptions(config, display);
        QCOMPARE(occupiedPixels({}), 0);
        QVERIFY(occupiedPixels({0}) > 70);
        QVERIFY(occupiedPixels({1}) > 70);
        QCOMPARE(service.solveRevision(), revision);
        QVERIFY(service.result() == result);
        QCOMPARE(CceDocument::encodeChart(*controller.chart()), CceDocument::encodeChart(chart));
    }

    void peOverlayKeepsLegacyHyperfruitOutline()
    {
        ChartController controller;
        QVERIFY(controller.loadChartFromData({}, fixture({Note(1, 0, 1, 90), Note(2, 0, 1, 400)})));
        Service service(&controller);
        ChartCanvas canvas;
        canvas.setChartController(&controller);
        canvas.setCatchAnalysisService(&service);
        canvas.setHyperfruitEnabled(true);
        canvas.setTimeScale(1);
        canvas.setScrollPos(0);
        canvas.resize(640, 480);
        canvas.show();
        Config config;
        config.control = Control::Pe;
        Display display;
        display.followHyper = true;
        service.setOptions(config, display);
        const auto redPixels = [&] {
            const auto image = canvas.grab().toImage();
            const double dpr = image.devicePixelRatio();
            const QPoint center(qRound(canvas.chartLaneXToCanvasX(90) * dpr), qRound(canvas.chartBeatToY(1) * dpr));
            const QRect ring = QRect(center - QPoint(14, 14), QSize(29, 29)).intersected(image.rect());
            int count = 0;
            for (int y = ring.top(); y <= ring.bottom(); ++y)
                for (int x = ring.left(); x <= ring.right(); ++x)
                {
                    const QColor color = image.pixelColor(x, y);
                    count += color.red() > 200 && color.green() < 55 && color.blue() < 55;
                }
            return count;
        };
        const int legacy = redPixels();
        QVERIFY(legacy > 12);
        display.overlay = true;
        service.setOptions(config, display);
        QTRY_VERIFY(service.result());
        QVERIFY(redPixels() >= legacy * 9 / 10);
        display.view = OverlayView::ApEnvelope;
        service.setOptions(config, display);
        QVERIFY(redPixels() >= legacy * 9 / 10);
    }

    void overlayPaintsWithoutMovingNotes()
    {
        ChartController controller;
        SelectionController selection;
        QVERIFY(controller.loadChartFromData({}, fixture({Note(1, 0, 1, 0), Note(2, 0, 1, 120)})));
        selection.setNotes(&controller.chart()->notes(), controller.revision());
        Service service(&controller);
        Config config;
        Display display;
        display.scope = Scope::Global;
        service.setOptions(config, display);

        ChartCanvas canvas;
        canvas.setChartController(&controller);
        canvas.setSelectionController(&selection);
        canvas.setCatchAnalysisService(&service);
        canvas.resize(640, 480);
        canvas.show();
        const auto before = canvas.grab().toImage();
        display.overlay = true;
        service.setOptions(config, display);
        QTRY_VERIFY(service.result());
        const auto after = canvas.grab().toImage();
        const double scale = after.devicePixelRatio();
        const QPoint sample(qRound(canvas.chartLaneXToCanvasX(35) * scale), qRound(canvas.chartBeatToY(1.4) * scale));
        QVERIFY(after.rect().contains(sample));
        QVERIFY(before.pixelColor(sample) != after.pixelColor(sample));
        const auto result = service.result();
        canvas.setTimeScale(1.5);
        canvas.setScrollPos(20);
        canvas.grab();
        QVERIFY(service.result() == result);
        canvas.setTimeScale(1);
        canvas.setScrollPos(0);
        const QPoint note(qRound(canvas.chartLaneXToCanvasX(120)), qRound(canvas.chartBeatToY(2)));
        const QPoint target = note + QPoint(45, 0);
        QVERIFY(canvas.rect().contains(target));
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, note);
        QTest::mouseMove(&canvas, target);
        const auto dragging = canvas.grab().toImage();
        QCOMPARE(dragging.pixelColor(sample), before.pixelColor(sample));
        QVERIFY(service.result() == result);
        QCOMPARE(controller.chart()->notes()[0].x, 0);
        QVERIFY(!controller.canUndo());
        QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, target);
        QVERIFY(controller.canUndo());
        QTRY_VERIFY(service.result() && service.result() != result);
    }

    void captureLocalizedInspector()
    {
        const QString directory = qEnvironmentVariable("CCE_CATCH_BENCH_DIR");
        const QString translations = qEnvironmentVariable("CCE_CATCH_TRANSLATIONS");
        if (directory.isEmpty() || translations.isEmpty())
            QSKIP("Set CCE_CATCH_BENCH_DIR and CCE_CATCH_TRANSLATIONS to capture localized previews.");
        QVERIFY(QDir().mkpath(directory));
        for (const QString &language : {QStringLiteral("en_US"), QStringLiteral("zh_CN"), QStringLiteral("ja_JP")})
        {
            const QColor background = language == "ja_JP" ? QColor(Qt::white) : QColor("#181a1e");
            Settings::instance().setBackgroundColor(background);
            Settings::instance().setFloatingToolWindowsEnabled(false);
            Settings::instance().clearClassicLayoutState();
            auto options = Settings::openStore();
            options.remove("catchAnalysis");
            options.setValue("catchAnalysis/overlay", true);
            options.setValue("catchAnalysis/malodyMod", int(MalodyMod::PlusRush));
            options.setValue("catchAnalysis/control", int(Control::Pe));
            options.setValue("catchAnalysis/overlayView", int(OverlayView::ApEnvelope));
            options.setValue("catchAnalysis/scope", int(Scope::Global));
            QTranslator translator;
            QVERIFY(translator.load(QDir(translations).filePath("catch_editor_" + language + ".qm")));
            QVERIFY(qApp->installTranslator(&translator));
            const QString gradesTitle = QCoreApplication::translate("CceReviewUi::NoteInspector",
                "Grades · window and duration (real ms)");

            ChartController controller;
            SelectionController selection;
            AudioPlayer audio;
            PlaybackController playback(&audio);
            MainWindow window(&controller, &selection, &playback, new Skin);
            window.resize(1420, 1000);
            window.show();
            QVector<Note> notes;
            for (int index = 0; index < 35; ++index)
            {
                const int x = index == 13 ? 410 : qRound(240 + 115 * std::sin(index * .24));
                notes.append(Note(1 + index / 4, index % 4, 4, x));
                if (index == 6)
                    notes.append(Note(1 + index / 4, index % 4, 4, x + 78));
            }
            QVERIFY(controller.loadChartFromData({}, fixture(notes, 180)));
            selection.select(13);
            auto *canvas = window.findChild<ChartCanvas *>();
            QVERIFY(canvas);
            canvas->setScrollPos(300);
            canvas->setTimeScale(1.2);
            auto *details = window.findChild<QWidget *>("catchAnalysisDetails");
            auto *legend = window.findChild<QLabel *>("catchOverlayLegend");
            QVERIFY(details && legend);
            QTRY_VERIFY(hasLabel(details, gradesTitle));
            QVERIFY(legend->isVisible());
            for (QWidget *parent = details->parentWidget(); parent; parent = parent->parentWidget())
                if (auto *sidebar = qobject_cast<QScrollArea *>(parent))
                {
                    const int top = details->mapTo(sidebar->widget(), QPoint{}).y();
                    sidebar->verticalScrollBar()->setValue(std::max(0, top - 170));
                    break;
                }
            QCoreApplication::processEvents();
            if (language != "en_US")
                QVERIFY(gradesTitle != "Grades · window and duration (real ms)");
            QVERIFY(window.grab().save(QDir(directory).filePath("inspector-" + language + ".png")));
            if (language == "zh_CN")
            {
                QVERIFY(details->grab().save(QDir(directory).filePath("inspector-panel-zh_CN.png")));
                auto *service = window.findChild<Service *>();
                QVERIFY(service);
                auto display = service->display();
                display.view = OverlayView::Interval;
                service->previewDisplay(display);
                QVERIFY(window.grab().save(QDir(directory).filePath("inspector-zh_CN-v1.png")));

                const QString samplePath = qEnvironmentVariable("CCE_CATCH_VISUAL_CHART");
                if (!samplePath.isEmpty())
                {
                    Chart sample;
                    QVERIFY(ChartIO::load(samplePath, sample));
                    QVERIFY(controller.loadChartFromData(samplePath, sample));
                    display.view = OverlayView::ApEnvelope;
                    service->previewDisplay(display);
                    QTRY_VERIFY(service->result());
                    const auto result = service->result();
                    const double beat = qEnvironmentVariable("CCE_CATCH_VISUAL_BEAT").toDouble();
                    canvas->setScrollPos(result->timeAtBeat(beat));
                    const double selectedMs = result->timeAtBeat(beat + 3);
                    const auto step = std::lower_bound(result->groups.cbegin(), result->groups.cend(), selectedMs,
                        [](const Group &group, double time) { return group.firstMs < time; });
                    if (step != result->groups.cend())
                        selection.select(step->noteIndices.front());
                    QCoreApplication::processEvents();
                    QVERIFY(window.grab().save(QDir(directory).filePath("sample-chart-v2.png")));
                    display.view = OverlayView::Interval;
                    service->previewDisplay(display);
                    QVERIFY(window.grab().save(QDir(directory).filePath("sample-chart-v1.png")));
                }
            }
            qApp->removeTranslator(&translator);
        }
    }

    void benchmarkDenseOverlay()
    {
        const QString directory = qEnvironmentVariable("CCE_CATCH_BENCH_DIR");
        if (directory.isEmpty())
            QSKIP("Set CCE_CATCH_BENCH_DIR to record the dense overlay benchmark.");
        QVERIFY(QDir().mkpath(directory));
        QDir output(directory);
        QVector<Note> notes;
        for (int step = 0; step < 4800; ++step)
        {
            const int phase = step % 32;
            const int x = 130 + std::min(phase, 32 - phase) * 9;
            notes.append(Note(step / 16, step % 16, 16, x));
            notes.append(Note(step / 16, step % 16, 16, x + 35 + (step % 4) * 8));
        }
        notes.append(Note(300, 0, 1, 300));
        for (int beat : {30, 61, 120})
            notes.append(Note(beat, 0, 1, beat + 2, 1, 4, 256));
        auto chart = fixture(std::move(notes), 120);
        chart.addBpm(BpmEntry(65, 0, 1, 135));
        QTemporaryDir resources;
        QVERIFY(resources.isValid());
        QImage image(1280, 800, QImage::Format_RGB32);
        {
            QPainter painter(&image);
            QLinearGradient background(0, 0, 1280, 800);
            background.setColorAt(0, QColor("#472955"));
            background.setColorAt(.5, QColor("#20676b"));
            background.setColorAt(1, QColor("#916e39"));
            painter.fillRect(image.rect(), background);
            painter.setBrush(QColor(212, 179, 145, 60));
            painter.setPen(Qt::NoPen);
            for (int x = 80; x < 1280; x += 165)
                painter.drawEllipse(QPoint(x, 430 - x % 410), 190, 180);
        }
        QVERIFY(image.save(resources.filePath("background.png")));
        chart.meta().backgroundFile = QStringLiteral("background.png");
        Settings::instance().setBackgroundImageEnabled(true);
        Settings::instance().setBackgroundImageBrightness(78);
        ChartController controller;
        SelectionController selection;
        QVERIFY(controller.loadChartFromData(resources.filePath("benchmark.mc"), chart));
        selection.setNotes(&controller.chart()->notes(), controller.revision());
        QSet<int> selected;
        for (int i = 0; i < chart.notes().size(); ++i)
            if (chart.notes()[i].getStartBeat() >= 62 && chart.notes()[i].getStartBeat() < 63)
                selected.insert(i);
        selection.select(selected);
        AudioPlayer audio;
        audio.setMuted(true);
        PlaybackController playback(&audio);
        const QString music = qEnvironmentVariable("CCE_CATCH_BENCH_AUDIO");
        if (!music.isEmpty())
        {
            QVERIFY(audio.load(music));
            QTRY_VERIFY_WITH_TIMEOUT(audio.canPlay(), 6000);
        }
        Service service(&controller);
        ChartCanvas canvas;
        canvas.setChartController(&controller);
        canvas.setSelectionController(&selection);
        canvas.setPlaybackController(&playback);
        canvas.setCatchAnalysisService(&service);
        canvas.setSourceChartPath(resources.filePath("benchmark.mc"));
        canvas.setColorMode(true);
        canvas.setHyperfruitEnabled(true);
        canvas.setNoteSoundEnabled(false);
        canvas.resize(1280, 800);
        canvas.show();
        QFile csv(output.filePath("renders.csv"));
        QVERIFY(csv.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream rows(&csv);
        rows << "mode,operation,median_ms,p95_ms,samples\n";
        Config config;
        Display display;
        display.overlay = true;
        display.scope = Scope::Global;
        QElapsedTimer clock;
        clock.start();
        service.setOptions(config, display);
        while (!service.result() && clock.elapsed() < 6000)
            QTest::qWait(1);
        QVERIFY(service.result());
        rows << "analysis,first_result_including_debounce," << clock.elapsed() << ",,1\n";
        auto result = service.result();
        auto revision = service.solveRevision();

        struct Scenario
        {
            const char *name;
            bool overlay;
            bool grades;
            bool raw;
            bool envelope;
            Scope scope;
            bool pe = false;
            int apSmoothing = -1;
        };
        const Scenario scenarios[]{
            {"off", false, false, false, false, Scope::Global},
            {"clean", true, false, false, false, Scope::Global},
            {"graded", true, true, false, false, Scope::Global},
            {"detailed", true, true, true, false, Scope::Global},
            {"clean-envelope", true, false, false, true, Scope::Global},
            {"clean-local", true, false, false, false, Scope::Local},
            {"clean-selection", true, false, false, false, Scope::Selection},
            {"pe-v1", true, false, false, false, Scope::Global, true},
            {"pe-v2-linear", true, false, false, false, Scope::Global, true, 0},
            {"pe-v2-smooth", true, false, false, false, Scope::Global, true, 55},
            {"pe-v2-local", true, false, false, false, Scope::Local, true, 55},
            {"pe-v2-selection", true, false, false, false, Scope::Selection, true, 55},
        };
        for (const Scenario &scenario : scenarios)
        {
            display.overlay = scenario.overlay;
            display.grades = scenario.grades;
            display.raw = display.rawBands = scenario.raw;
            display.labels = scenario.raw ? SlackLabels::Visible : SlackLabels::Selected;
            display.envelope = scenario.envelope;
            display.scope = scenario.scope;
            display.view = scenario.apSmoothing >= 0 ? OverlayView::ApEnvelope : OverlayView::Interval;
            if (scenario.apSmoothing >= 0)
                display.ap.smoothing = scenario.apSmoothing;
            const auto controls = scenario.pe ? Control::Pe : Control::Ctb;
            const bool switchControls = config.control != controls;
            config.control = controls;
            service.setOptions(config, display);
            if (switchControls)
            {
                QTRY_VERIFY(service.result());
                result = service.result();
                revision = service.solveRevision();
            }
            QCOMPARE(service.solveRevision(), revision);
            QVERIFY(service.result() == result);
            canvas.setTimeScale(1);
            canvas.setScrollPos(32750);
            canvas.render(&image);
            QVERIFY(image.save(output.filePath(QString::fromLatin1(scenario.name) + ".png")));

            for (const QString &operation : {QStringLiteral("static"), QStringLiteral("scroll"), QStringLiteral("zoom"), QStringLiteral("audio")})
            {
                if (operation == "audio")
                {
                    if (music.isEmpty())
                        continue;
                    playback.playFromTime(32750);
                    QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= 32760, 2000);
                }
                QVector<double> samples;
                for (int i = 0; i < 55; ++i)
                {
                    if (operation == "scroll")
                        canvas.setScrollPos(32750 + i * 12);
                    else if (operation == "zoom")
                        canvas.setTimeScale(0.83 + (i % 18) * .038);
                    else if (operation == "audio")
                        QTest::qWait(8);
                    clock.start();
                    canvas.render(&image);
                    if (i >= 5)
                        samples.append(clock.nsecsElapsed() / 1e6);
                }
                if (operation == "audio")
                    playback.pause();
                std::sort(samples.begin(), samples.end());
                rows << scenario.name << ',' << operation << ',' << samples[samples.size() / 2] << ','
                     << samples[samples.size() * 95 / 100] << ',' << samples.size() << '\n';
            }
        }
        config.customCs = 4.3;
        clock.start();
        service.setOptions(config, display);
        while (!service.result() && clock.elapsed() < 6000)
            QTest::qWait(1);
        QVERIFY(service.result() && service.result() != result);
        rows << "analysis,updated_result_including_debounce," << clock.elapsed() << ",,1\n";
    }

private:
    QTemporaryDir m_settings;
};

QTEST_MAIN(CatchAnalysisTests)
#include "catch_analysis_tests.moc"

