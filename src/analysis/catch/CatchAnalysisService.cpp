#include "CatchAnalysisService.h"

#include "controller/ChartController.h"
#include "utils/Settings.h"

#include <algorithm>
#include <QSet>
#include <QStringList>
#include <QtConcurrent/QtConcurrentRun>

namespace CatchAnalysis
{
namespace
{
const auto Domains = ChartChangeType::Notes | ChartChangeType::Timing | ChartChangeType::Metadata;

template<class E>
E enumSetting(const QSettings &settings, const char *key, E fallback, int count)
{
    const int value = settings.value(QLatin1String(key), int(fallback)).toInt();
    return value >= 0 && value < count ? static_cast<E>(value) : fallback;
}

void readInterval(const QSettings &settings, IntervalDisplay &display)
{
    // The earlier "grades" key meant raw per-note rectangles. The two
    // explicit layer keys start in the new clean display for existing users.
    display.raw = settings.value("rawJudgementRange", false).toBool();
    display.rawBands = settings.value("rawContactBands", display.raw).toBool();
    display.grades = settings.value("gradedTolerance", false).toBool();
    display.joint = settings.value("joint", true).toBool();
    display.peSwitches = settings.value("peSwitches", true).toBool();
    display.envelope = settings.value("envelope", false).toBool();
    display.bottlenecks = settings.value("bottlenecks", true).toBool();
    display.tightOnly = settings.value("tightOnly", false).toBool();
    display.lowSlackMs = qBound(0, settings.value("lowSlackMs", 25).toInt(), 500);
    display.labels = enumSetting(settings, "slackLabels", display.labels, 3);
    display.opacity = qBound(5, settings.value("opacity", 55).toInt(), 100);
}

void writeInterval(QSettings &settings, const IntervalDisplay &display)
{
    settings.setValue("rawJudgementRange", display.raw);
    settings.setValue("rawContactBands", display.rawBands);
    settings.setValue("gradedTolerance", display.grades);
    settings.setValue("joint", display.joint);
    settings.setValue("peSwitches", display.peSwitches);
    settings.setValue("envelope", display.envelope);
    settings.setValue("bottlenecks", display.bottlenecks);
    settings.setValue("tightOnly", display.tightOnly);
    settings.setValue("lowSlackMs", display.lowSlackMs);
    settings.setValue("slackLabels", int(display.labels));
    settings.setValue("opacity", display.opacity);
}

QString gradeName(Grade grade)
{
    switch (grade)
    {
        case Grade::Best: return QObject::tr("Best");
        case Grade::CoolPlus: return QObject::tr("Cool+");
        case Grade::GoodPlus: return QObject::tr("Good+");
    }
    return {};
}

QString timingText(double ms, double rate)
{
    return rate == 1 ? QObject::tr("%1 chart ms").arg(ms, 0, 'f', 2)
                     : QObject::tr("%1 chart ms / %2 real ms").arg(ms, 0, 'f', 2).arg(ms / rate, 0, 'f', 2);
}

} // namespace

QString movementText(Movement movement)
{
    switch (movement)
    {
        case Movement::Unknown: return QObject::tr("Unknown");
        case Movement::SharedStep: return QObject::tr("Shared position");
        case Movement::Teleport: return QObject::tr("PE switch");
        case Movement::Walk: return QObject::tr("Walk");
        case Movement::Dash: return QObject::tr("Keyboard Dash");
        case Movement::Hyper: return QObject::tr("Hyper");
    }
    return {};
}

Service::Service(ChartController *chart, QObject *parent)
    : QObject(parent), m_chart(chart)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(40);
    connect(&m_debounce, &QTimer::timeout, this, &Service::request);
    connect(&m_watcher, &QFutureWatcher<ResultPtr>::finished, this, [this] {
        const auto value = m_watcher.result();
        m_busy = false;
        if (m_consumers && m_chart && value && m_runningRevision == m_solveRevision
            && m_chart->isCurrent(value->version, Domains))
        {
            m_result = value;
            emit changed();
        }
        if (m_consumers && !result() && !m_debounce.isActive())
            m_debounce.start();
    });
    connect(chart, &ChartController::chartChangeCommitted, this, [this](const ChartChange &change) {
        if (change.types & Domains)
            invalidate();
    });
    connect(chart, &ChartController::chartLoaded, this, [this] {
        if (m_config.speedOverride)
        {
            m_config.speedOverride.reset();
            invalidate();
        }
    });
    reloadOptions();
}

Service::~Service() = default;

bool Display::showsAp(const Config &config) const
{
    return view == OverlayView::ApEnvelope && config.ruleset == Ruleset::Malody && config.control == Control::Pe;
}

bool Display::hasOverlayLayers(const Config &config) const
{
    if (showsAp(config))
        return ap.band || ap.anchors || ap.common || ap.center || ap.bottlenecks || ap.switches
            || ap.labels != SlackLabels::Off;
    const auto &layers = interval(config.ruleset);
    const bool malody = config.ruleset == Ruleset::Malody;
    const bool pe = malody && config.control == Control::Pe;
    return layers.raw || (malody && layers.rawBands) || layers.joint || (pe && layers.peSwitches)
        || (!pe && layers.envelope) || (malody && !pe && layers.grades) || layers.bottlenecks
        || layers.labels != SlackLabels::Off || (malody && !pe && config.rain);
}

void IntervalDisplay::applyPreset(DisplayPreset choice)
{
    if (choice == DisplayPreset::Custom)
        return;
    raw = rawBands = choice == DisplayPreset::Detailed;
    grades = choice != DisplayPreset::Clean;
    joint = peSwitches = true;
    envelope = false;
    bottlenecks = true;
    tightOnly = false;
    labels = raw ? SlackLabels::Visible : SlackLabels::Selected;
}

DisplayPreset IntervalDisplay::preset() const
{
    if (!joint || !peSwitches || envelope || !bottlenecks || tightOnly)
        return DisplayPreset::Custom;
    if (!raw && !rawBands && labels == SlackLabels::Selected)
        return grades ? DisplayPreset::Graded : DisplayPreset::Clean;
    if (raw && rawBands && grades && labels == SlackLabels::Visible)
        return DisplayPreset::Detailed;
    return DisplayPreset::Custom;
}

void Service::setOptions(const Config &config, const Display &display)
{
    const bool geometryChanged = !(m_config.solveKey() == config.solveKey());
    m_config = config;
    m_display = display;
    saveOptions();
    if (geometryChanged)
        invalidate();
    else
        emit changed();
}

void Service::previewDisplay(const Display &display)
{
    m_display = display;
    emit changed();
}

void Service::reloadOptions()
{
    auto settings = Settings::openStore();
    settings.beginGroup(QStringLiteral("catchAnalysis"));
    Config config;
    config.speedOverride = m_config.speedOverride;
    config.ruleset = enumSetting(settings, "ruleset", config.ruleset, 2);
    config.control = enumSetting(settings, "control", config.control, 2);
    config.judge = enumSetting(settings, "judge", config.judge, 5);
    config.osuMod = enumSetting(settings, "osuMod", config.osuMod, 3);
    config.malodyMod = enumSetting(settings, "malodyMod", config.malodyMod, 3);
    config.target = enumSetting(settings, "target", config.target, 3);
    config.pro = settings.value("pro", false).toBool();
    config.rain = settings.value("rain", false).toBool();
    bool ok = false;
    double cs = settings.value("customCs").toDouble(&ok);
    if (ok && csWidth(cs))
        config.customCs = cs;
    cs = settings.value("osuCs", 5).toDouble(&ok);
    if (ok && csWidth(cs))
        config.osuCs = cs;

    Display display;
    display.overlay = settings.value("overlay", false).toBool();
    display.inspector = settings.value("inspector", false).toBool();
    display.followHyper = settings.value("followHyper", false).toBool();
    readInterval(settings, display);
    settings.beginGroup(QStringLiteral("osuInterval"));
    readInterval(settings, display.osu);
    settings.endGroup();
    display.scope = enumSetting(settings, "scope", display.scope, 3);
    display.view = enumSetting(settings, "overlayView", display.view, 2);
    settings.beginGroup(QStringLiteral("apView"));
    display.ap.smoothing = qBound(0, settings.value("smoothing", display.ap.smoothing).toInt(), 100);
    display.ap.maxGapMs = qBound(1, settings.value("maxGapMs", display.ap.maxGapMs).toInt(), 1000);
    display.ap.opacity = qBound(5, settings.value("opacity", display.ap.opacity).toInt(), 100);
    display.ap.band = settings.value("band", display.ap.band).toBool();
    display.ap.anchors = settings.value("anchors", display.ap.anchors).toBool();
    display.ap.common = settings.value("common", display.ap.common).toBool();
    display.ap.center = settings.value("center", display.ap.center).toBool();
    display.ap.bottlenecks = settings.value("bottlenecks", display.ap.bottlenecks).toBool();
    display.ap.switches = settings.value("switches", display.ap.switches).toBool();
    display.ap.lowSlackMs = qBound(0, settings.value("lowSlackMs", display.ap.lowSlackMs).toInt(), 500);
    display.ap.labels = enumSetting(settings, "slackLabels", display.ap.labels, 3);
    settings.endGroup();
    const bool geometryChanged = !(m_config.solveKey() == config.solveKey());
    m_config = config;
    m_display = display;
    if (geometryChanged)
        invalidate();
    else
        emit changed();
}

void Service::saveOptions() const
{
    auto settings = Settings::openStore();
    settings.beginGroup(QStringLiteral("catchAnalysis"));
    settings.setValue("ruleset", int(m_config.ruleset));
    settings.setValue("control", int(m_config.control));
    settings.setValue("judge", int(m_config.judge));
    settings.setValue("pro", m_config.pro);
    settings.setValue("osuCs", m_config.osuCs);
    settings.setValue("osuMod", int(m_config.osuMod));
    settings.setValue("malodyMod", int(m_config.malodyMod));
    settings.setValue("target", int(m_config.target));
    settings.setValue("rain", m_config.rain);
    if (m_config.customCs)
        settings.setValue("customCs", *m_config.customCs);
    else
        settings.remove("customCs");
    settings.setValue("overlay", m_display.overlay);
    settings.setValue("inspector", m_display.inspector);
    settings.setValue("followHyper", m_display.followHyper);
    writeInterval(settings, m_display);
    settings.beginGroup(QStringLiteral("osuInterval"));
    writeInterval(settings, m_display.osu);
    settings.endGroup();
    settings.setValue("scope", int(m_display.scope));
    settings.setValue("overlayView", int(m_display.view));
    settings.beginGroup(QStringLiteral("apView"));
    settings.setValue("smoothing", m_display.ap.smoothing);
    settings.setValue("maxGapMs", m_display.ap.maxGapMs);
    settings.setValue("opacity", m_display.ap.opacity);
    settings.setValue("band", m_display.ap.band);
    settings.setValue("anchors", m_display.ap.anchors);
    settings.setValue("common", m_display.ap.common);
    settings.setValue("center", m_display.ap.center);
    settings.setValue("bottlenecks", m_display.ap.bottlenecks);
    settings.setValue("switches", m_display.ap.switches);
    settings.setValue("lowSlackMs", m_display.ap.lowSlackMs);
    settings.setValue("slackLabels", int(m_display.ap.labels));
    settings.endGroup();
}

void Service::setConsumer(Consumer consumer, bool enabled)
{
    const unsigned bit = 1u << static_cast<unsigned>(consumer);
    const unsigned before = m_consumers;
    if (enabled)
        m_consumers |= bit;
    else
        m_consumers &= ~bit;
    if (!m_consumers)
        m_debounce.stop();
    else if (!before && !result())
        m_debounce.start();
}

ResultPtr Service::result() const
{
    return m_chart && m_result && m_chart->isCurrent(m_result->version, Domains) ? m_result : nullptr;
}

void Service::invalidate()
{
    ++m_solveRevision;
    m_result.reset();
    if (m_consumers)
        m_debounce.start();
    emit changed();
}

void Service::request()
{
    if (!m_chart || !m_consumers || m_busy || result())
        return;

    m_runningRevision = m_solveRevision;
    m_busy = true;
    const auto snapshot = m_chart->snapshot();
    const auto key = m_config.solveKey();
    m_watcher.setFuture(QtConcurrent::run([snapshot, key] { return solve(snapshot, key); }));
}

QStringList scopeLabels()
{
    return {QObject::tr("Local"), QObject::tr("Selection"), QObject::tr("Global")};
}

QString scopeHelp(Scope scope)
{
    switch (scope)
    {
        case Scope::Local:
            return QObject::tr("Local shows selected steps and their neighbors, or eight beats on either side of the playhead.");
        case Scope::Selection:
            return QObject::tr("Select notes on the canvas, or enter a beat range and click Select.");
        case Scope::Global:
            return QObject::tr("Show the tolerance overlay throughout the chart.");
    }
    return {};
}

QString statusText(const Result &result)
{
    if (!result.params.valid)
        return QObject::tr("Unknown · invalid Catch Speed or CS");
    if (!result.timingValid)
        return QObject::tr("Unknown · no valid BPM map");
    if (result.config.ruleset == Ruleset::Osu)
        return QObject::tr("osu!catch reference · fixed judgement time");
    const QString model = result.config.control == Control::Pe
        ? QObject::tr("Malody PE · ideal touch")
        : QObject::tr("Malody CTB · continuous movement");
    return QObject::tr("%1 · %2 target%3").arg(model, gradeName(result.config.target),
        result.params.nonstandard ? QObject::tr(" · nonstandard CS") : QString());
}

QString summaryText(const Result &result, double rate, const QSet<int> *selection)
{
    QStringList lines{statusText(result)};
    if (!result.params.valid || !result.timingValid)
        return lines.join(QLatin1Char('\n'));
    qsizetype count = 0, empty = 0, hyper = 0, unknown = 0;
    std::optional<double> minimum;
    std::optional<double> orderedWidth;
    std::optional<double> orderedTime;
    QSet<int> groups;
    const auto accumulate = [&](const NoteResult &note) {
        if (note.group < 0)
            return;
        ++count;
        hyper += note.hyper.enabled();
        groups.insert(note.group);
    };
    if (selection)
    {
        for (int index : *selection)
            if (index >= 0 && index < result.byIndex.size())
                accumulate(result.byIndex[index]);
    }
    else
    {
        for (const auto &note : result.byIndex)
            accumulate(note);
    }
    for (int index : std::as_const(groups))
    {
        const auto &group = result.groups[index];
        empty += group.joint.empty();
        unknown += index > 0 && group.incoming.movement == Movement::Unknown;
        if (group.incoming.slackMs)
            minimum = std::min(minimum.value_or(*group.incoming.slackMs), *group.incoming.slackMs);
        const auto &ordered = group.graded[static_cast<int>(result.config.target)];
        if (!ordered.positions.empty())
        {
            orderedWidth = std::min(orderedWidth.value_or(ordered.positions.width()), ordered.positions.width());
            orderedTime = std::min(orderedTime.value_or(ordered.times.width()), ordered.times.width());
        }
    }
    lines << QObject::tr("%1 notes · %2 steps · %3 empty joint steps · %4 unknown transitions")
                 .arg(count).arg(groups.size()).arg(empty).arg(unknown)
          << QObject::tr("Width %1 · playback ×%2 · %3 Hyper flags")
                 .arg(result.params.width, 0, 'f', 3).arg(rate).arg(hyper);
    if (result.config.ruleset == Ruleset::Malody)
        lines << QObject::tr("Speed %1 · fall %2").arg(result.params.speed).arg(timingText(result.params.fallMs, rate));
    else if (result.params.nonstandard)
        lines << QObject::tr("Nonstandard CS");
    if (result.config.control == Control::Ctb && rate != 1)
        lines << QObject::tr("Walk %1 · keyboard Dash %2 logical units / real ms").arg(0.5 * rate).arg(rate);
    if (orderedWidth && orderedTime)
        lines << QObject::tr("Narrowest ordered CTB spans · %1 logical units · %2")
                     .arg(*orderedWidth, 0, 'f', 2).arg(timingText(*orderedTime, rate));
    if (result.conservative)
        lines << QObject::tr("Some Hyper transitions have conservative bounds");
    if (minimum)
        lines << QObject::tr("Minimum incoming slack · %1").arg(timingText(*minimum, rate));
    if (result.config.rain)
    {
        qsizetype rewards = 0, caught = 0;
        for (const auto &reward : result.rewards)
            if (!selection || selection->contains(reward.rainIndex))
            {
                ++rewards;
                caught += reward.collected;
            }
        lines << QObject::tr("CCE preview Rain · mixed model");
        lines << (result.rainSolved
                  ? QObject::tr("%1 / %2 on the global path · %3%4").arg(caught).arg(rewards)
                        .arg(result.rainUsesOrderedSchedule ? QObject::tr("ordered schedule") : QObject::tr("fixed steps"),
                             result.rainLowerBound ? QObject::tr(" · lower bound") : QString())
                  : QObject::tr("Reward maximum unknown · %1 preview rewards").arg(rewards));
        if (result.rainSolved && rewards > 0)
            lines << QObject::tr("Maximum across contact schedules unknown");
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace CatchAnalysis

