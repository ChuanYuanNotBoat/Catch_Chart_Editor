#pragma once

#include "CatchAnalysis.h"

#include <QFutureWatcher>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QTimer>

class ChartController;

namespace CatchAnalysis
{
enum class DisplayPreset { Clean, Graded, Detailed, Custom };
enum class SlackLabels { Off, Selected, Visible };
enum class OverlayView { Interval, ApEnvelope };

struct ApDisplay
{
    int smoothing = 55;
    int maxGapMs = 180;
    int opacity = 55;
    bool band = true;
    bool anchors = false;
    bool common = true;
    bool center = false;
    bool bottlenecks = true;
    bool switches = false;
    int lowSlackMs = 25;
    SlackLabels labels = SlackLabels::Selected;
};

struct IntervalDisplay
{
    bool raw = false;
    bool rawBands = false;
    bool grades = false;
    bool joint = true;
    bool peSwitches = true;
    bool envelope = false;
    bool bottlenecks = true;
    bool tightOnly = false;
    int lowSlackMs = 25;
    SlackLabels labels = SlackLabels::Selected;
    int opacity = 55;

    void applyPreset(DisplayPreset preset);
    DisplayPreset preset() const;
};

struct Display : IntervalDisplay
{
    bool overlay = false;
    bool inspector = false;
    bool followHyper = false;
    Scope scope = Scope::Local;
    OverlayView view = OverlayView::Interval;
    ApDisplay ap;
    IntervalDisplay osu;

    bool showsAp(const Config &config) const;
    bool hasOverlayLayers(const Config &config) const;
    IntervalDisplay &interval(Ruleset ruleset) { return ruleset == Ruleset::Osu ? osu : *this; }
    const IntervalDisplay &interval(Ruleset ruleset) const { return ruleset == Ruleset::Osu ? osu : *this; }
};

class Service final : public QObject
{
    Q_OBJECT
public:
    enum class Consumer { Overlay, Inspector, Statistics, HyperOutline };

    explicit Service(ChartController *chart, QObject *parent = nullptr);
    ~Service() override;

    const Config &config() const { return m_config; }
    const Display &display() const { return m_display; }
    void setOptions(const Config &config, const Display &display);
    void reloadOptions();
    void previewDisplay(const Display &display);
    void setConsumer(Consumer consumer, bool enabled);
    ResultPtr result() const;

    // Geometry version excludes presentation settings and playback multiplier.
    quint64 solveRevision() const { return m_solveRevision; }

signals:
    void changed();

private:
    void invalidate();
    void request();
    void saveOptions() const;

    QPointer<ChartController> m_chart;
    Config m_config;
    Display m_display;
    unsigned m_consumers = 0;
    quint64 m_solveRevision = 0;
    quint64 m_runningRevision = 0;
    bool m_busy = false;
    QTimer m_debounce;
    QFutureWatcher<ResultPtr> m_watcher;
    ResultPtr m_result;
};

QStringList scopeLabels();
QString scopeHelp(Scope scope);
QString statusText(const Result &result);
QString summaryText(const Result &result, double rate, const QSet<int> *selection = nullptr);
QString movementText(Movement movement);

} // namespace CatchAnalysis

