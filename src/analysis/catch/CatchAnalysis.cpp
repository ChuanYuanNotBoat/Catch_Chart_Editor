#include "CatchAnalysis.h"
#include "MalodyMotion.h"

#include "render/RainRewardGenerator.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace CatchAnalysis
{
namespace
{
constexpr double FieldEnd = 512;
constexpr double Walk = 0.5;
constexpr double Dash = 1;
constexpr double GraceMs = 1000.0 / 60.0 / 4.0;
constexpr Interval Field{0, FieldEnd};

double gap(Interval a, Interval b)
{
    return std::max({0.0, b.lo - a.hi, a.lo - b.hi});
}

Interval clip(Interval i)
{
    return i.intersect(Field);
}

// The osu! activation speed is based on the distance from the catch
// position to the target. Hitting the target spends the remainder of this
// continuous step at base speed. Both extreme maps are monotone.
double osuRightEdge(double x, double target, double dt, double boostTime)
{
    const double baseRight = x + dt;
    if (x < target - boostTime)
        return std::min(x + (target - x) * dt / boostTime, target + dt - boostTime);
    if (x > target + boostTime)
        return x + (x - target) * dt / boostTime;
    return baseRight;
}

double osuRightInverse(double x, double target, double dt, double boostTime)
{
    if (x <= target - boostTime + dt)
        return dt >= boostTime ? -std::numeric_limits<double>::infinity()
                               : target + (x - target) / (1 - dt / boostTime);
    if (x <= target + boostTime + dt)
        return x - dt;
    return target + (x - target) / (1 + dt / boostTime);
}

Interval reach(Interval from, const Hyper &hyper, double dt, bool osuHyper)
{
    if (from.empty() || !osuHyper || !hyper.enabled())
        return clip(from.expanded(dt));
    return clip({-osuRightEdge(-from.lo, -hyper.targetX, dt, hyper.osuTimeMs),
                 osuRightEdge(from.hi, hyper.targetX, dt, hyper.osuTimeMs)});
}

Interval preimage(Interval to, const Hyper &hyper, double dt, bool osuHyper)
{
    if (to.empty() || !osuHyper || !hyper.enabled())
        return clip(to.expanded(dt));
    return clip({osuRightInverse(to.lo, hyper.targetX, dt, hyper.osuTimeMs),
                 -osuRightInverse(-to.hi, -hyper.targetX, dt, hyper.osuTimeMs)});
}

QVector<Interval> propagate(const QVector<Group> &groups, bool osuHyper, bool teleport)
{
    if (groups.isEmpty())
        return {};
    QVector<Interval> result(groups.size());
    result.front() = groups.front().raw;
    for (qsizetype i = 1; i < groups.size(); ++i)
    {
        const auto &left = groups[i - 1];
        const auto &right = groups[i];
        const auto possible = teleport && !result[i - 1].empty() ? Field
                            : reach(result[i - 1], left.hyper, right.firstMs - left.firstMs, osuHyper);
        result[i] = right.raw.intersect(possible);
    }
    for (qsizetype i = groups.size() - 1; i > 0; --i)
    {
        const auto &left = groups[i - 1];
        const auto &right = groups[i];
        const auto possible = teleport && !result[i].empty() ? Field
                            : preimage(result[i], left.hyper, right.firstMs - left.firstMs, osuHyper);
        result[i - 1] = result[i - 1].intersect(possible);
    }
    return result;
}

double timeAtBeat(const QVector<MathUtils::BpmCacheEntry> &timing, double beat)
{
    auto segment = std::upper_bound(timing.cbegin(), timing.cend(), beat,
        [](double value, const auto &entry) { return value < entry.beatPos; });
    if (segment != timing.cbegin())
        --segment;
    return segment->accumulatedMs + (beat - segment->beatPos) * (60000.0 / segment->bpm);
}

void initializeHyper(Result &result, const Chart &chart, const QVector<int> &ordered, bool malody)
{
    const double halfWidth = result.params.width / (malody ? 2.0 : 2.0 * 0.8);
    double excess = halfWidth;
    int lastDirection = 0;
    QVector<int> sequence;
    if (malody)
        sequence = ordered;
    else
        for (int index : ordered)
            if (chart.notes()[index].isNormal())
                sequence.append(index);

    for (qsizetype i = 1; i < sequence.size(); ++i)
    {
        const auto leftIndex = sequence[i - 1];
        const auto rightIndex = sequence[i];
        const auto &left = chart.notes()[leftIndex];
        const auto &right = chart.notes()[rightIndex];
        if (!left.isNormal() || !right.isNormal())
            continue;

        auto &source = result.byIndex[leftIndex];
        if (source.group < 0 || result.byIndex[rightIndex].group < 0)
            continue;
        const double nextMs = result.byIndex[rightIndex].noteMs;
        const double interval = nextMs - source.noteMs;
        const double dt = malody ? interval - GraceMs : std::trunc(nextMs) - std::trunc(source.noteMs) - GraceMs;
        if (malody && dt <= 0)
            continue;
        const int direction = right.x > left.x ? 1 : -1;
        const double distance = std::abs(double(right.x) - left.x)
                              - (direction == lastDirection ? excess : halfWidth);
        if (distance > dt * Dash)
        {
            source.hyper = {rightIndex, direction, double(right.x),
                            malody ? distance / (dt * Dash) : 1.0, result.params.lateMs,
                            malody ? 0.0 : std::max(1.0, interval - 1000.0 / 60.0)};
            auto &group = result.groups[source.group];
            if (!malody && group.noteIndices.size() > 1)
                group.hyperAmbiguous = true;
            else
                group.hyper = source.hyper;
            excess = halfWidth;
        }
        else
            excess = std::clamp(dt * Dash - distance, 0.0, halfWidth);
        lastDirection = direction;
    }
}

double minTravel(Interval from, Interval to, const Hyper &h)
{
    const double rawGap = gap(from, to);
    if (!h.enabled() || rawGap == 0)
        return rawGap / Dash;
    const double start = from.hi < to.lo ? from.hi : from.lo;
    const double end = from.hi < to.lo ? to.lo : to.hi;
    const bool toward = (end - start) * (h.targetX - start) > 0;
    const double beforeTarget = toward ? std::min(rawGap, std::abs(h.targetX - start)) : rawGap;
    return (beforeTarget / h.multiplierAt(start) + rawGap - beforeTarget) / Dash;
}

void populateTransitions(Result &result, bool statefulMalody, bool teleport)
{
    auto &groups = result.groups;
    const auto &config = result.config;
    const auto &bands = result.params.bands;
    double lastContact = bands.front().hi;
    for (int i = 1; i <= static_cast<int>(config.target); ++i)
        if (!bands[i].empty())
            lastContact = bands[i].hi;
    const double timeTail = lastContact - bands.front().lo;
    double activeUntil = -std::numeric_limits<double>::infinity();
    for (qsizetype i = 1; i < groups.size(); ++i)
    {
        const auto &left = groups[i - 1];
        auto &right = groups[i];
        const auto &hyper = left.hyper;
        const double dt = right.firstMs - left.firstMs;
        const bool possibleCarry = statefulMalody && left.firstMs < activeUntil;
        if (statefulMalody && hyper.enabled())
            activeUntil = left.firstMs + hyper.timeoutMs;

        Transition &transition = right.incoming;
        transition.conservative = left.hyperAmbiguous;
        result.conservative |= transition.conservative;
        if (left.raw.empty() || right.raw.empty())
            continue;
        const double rawGap = gap(left.raw, right.raw);
        if (teleport)
        {
            transition.windowUpperSlackMs = dt + timeTail;
            if (!left.joint.empty() && !right.joint.empty())
            {
                transition.movement = rawGap == 0 ? Movement::SharedStep : Movement::Teleport;
                transition.slackMs = dt;
                if (rawGap > 0)
                {
                    // Vary this switch while keeping all other switches at their
                    // first-contact steps. The destination must be hit before
                    // the following step if it uses an incompatible position.
                    const auto window = [&](double tail) -> Interval {
                        const double latest = right.firstMs + tail;
                        if (i + 1 < groups.size() && groups[i + 1].firstMs <= latest)
                            return {left.firstMs, groups[i + 1].firstMs, false,
                                    gap(right.joint.front(), groups[i + 1].joint.front()) > 0};
                        return {left.firstMs, latest};
                    };
                    transition.bestPeSwitchMs = window(bands.front().width());
                    transition.peSwitchMs = window(timeTail);
                    transition.peSwitchEndOpen = transition.peSwitchMs.hiOpen;
                    transition.peSwitchMs.hiOpen = false;
                }
            }
            continue;
        }

        // This bound is for two windows without Hyper. There is no such
        // bound here when activation or retained state might help.
        if (!hyper.enabled() && !possibleCarry && !transition.conservative)
            transition.windowUpperSlackMs = dt + timeTail - rawGap / Dash;
        if (statefulMalody || left.joint.empty() || right.joint.empty())
            continue;

        const auto leftRange = left.joint.front();
        const auto rightRange = right.joint.front();
        const double jointGap = gap(leftRange, rightRange);
        const double baseSlack = dt - jointGap / Dash;
        transition.slackMs = std::max(0.0, dt - minTravel(leftRange, rightRange, hyper));
        if (jointGap == 0)
            transition.movement = Movement::SharedStep;
        else if (jointGap <= Walk * dt)
            transition.movement = Movement::Walk;
        else if (baseSlack >= 0)
            transition.movement = Movement::Dash;
        else if (hyper.enabled())
            transition.movement = Movement::Hyper;
    }
}

void populateRain(Result &result, const ChartSnapshot &snapshot, const QVector<int> &ordered)
{
    const auto &chart = snapshot.chart();
    RainRewardGenerator generator;
    generator.ensureChart(chart.notes(), chart.bpmList(), chart.meta().offset, snapshot.revision());
    auto events = MalodyMotion::normalEvents(result.groups);
    for (int index : ordered)
    {
        const auto &note = chart.notes()[index];
        if (!note.isRainNote())
            continue;
        for (const RainDrop &drop : generator.dropsFor(note))
        {
            const double beat = note.getStartBeat() + drop.beatOffset;
            const double ms = result.timeAtBeat(beat);
            if (!std::isfinite(ms))
                continue;
            const int reward = static_cast<int>(result.rewards.size());
            const Interval range = catcherRange(drop.rawX, result.params.width);
            result.rewards.append({index, ms, beat, double(drop.rawX), range});
            events.append({ms, range, reward});
        }
    }
    if (result.rewards.isEmpty())
    {
        result.rainSolved = true;
        result.rainLowerBound = false;
        return;
    }
    const auto search = [](QVector<FixedEvent> candidate) {
        std::stable_sort(candidate.begin(), candidate.end(), [](const FixedEvent &a, const FixedEvent &b) {
            return a.timeMs < b.timeMs;
        });
        return optimizeRainPath(candidate);
    };
    RainPath path = search(events);
    const auto schedule = orderedSchedule(result.groups, result.config.target);
    if (!schedule.isEmpty())
    {
        bool different = false;
        for (qsizetype i = 0; i < schedule.size(); ++i)
        {
            different |= events[i].timeMs != schedule[i];
            events[i].timeMs = schedule[i];
            // An incidental earlier catch can change activation time on an
            // ordered schedule. Only its base-speed witness is guaranteed.
            events[i].activation = {};
        }
        if (different)
        {
            auto alternative = search(std::move(events));
            if (alternative.solved && (!path.solved || alternative.collected.size() > path.collected.size()))
            {
                path = std::move(alternative);
                result.rainUsesOrderedSchedule = true;
            }
        }
    }
    result.rainLowerBound = result.rainUsesOrderedSchedule;
    result.rainSolved = path.solved;
    result.rainRoute = path.route;
    result.collectedRewards = path.collected.size();
    for (int index : path.collected)
        result.rewards[index].collected = true;
    std::stable_sort(result.rewards.begin(), result.rewards.end(), [](const Reward &a, const Reward &b) {
        return a.timeMs < b.timeMs;
    });
}

} // namespace

Config Config::solveKey() const
{
    Config key = *this;
    key.malodyMod = MalodyMod::Normal;
    if (ruleset == Ruleset::Osu)
    {
        key.control = Control::Ctb;
        key.judge = Judge::C;
        key.pro = false;
        key.customCs.reset();
        key.speedOverride.reset();
        key.target = Grade::Best;
        key.rain = false;
    }
    else
    {
        key.osuCs = 5;
        key.osuMod = OsuMod::Normal;
        if (control == Control::Pe)
            key.rain = false;
    }
    return key;
}

bool Config::operator==(const Config &o) const
{
    return ruleset == o.ruleset && control == o.control && judge == o.judge && pro == o.pro
        && customCs == o.customCs && osuCs == o.osuCs && osuMod == o.osuMod && malodyMod == o.malodyMod
        && speedOverride == o.speedOverride && target == o.target && rain == o.rain;
}

double Config::playbackRate() const
{
    if (ruleset == Ruleset::Malody)
    {
        if (malodyMod == MalodyMod::PlusDash)
            return 1.2;
        if (malodyMod == MalodyMod::PlusRush)
            return 1.5;
    }
    return 1;
}

Interval Interval::intersect(Interval other) const
{
    const double lower = std::max(lo, other.lo);
    const double upper = std::min(hi, other.hi);
    return {lower, upper, (lower == lo && loOpen) || (lower == other.lo && other.loOpen),
                          (upper == hi && hiOpen) || (upper == other.hi && other.hiOpen)};
}

Interval Interval::expanded(double amount) const
{
    return empty() ? Interval{} : Interval{lo - amount, hi + amount, loOpen, hiOpen};
}

std::optional<double> csWidth(double cs)
{
    const double width = std::abs(cs - 85.0 / 7.0) * 0.14 * 85.4;
    if (!std::isfinite(width))
        return {};
    return width;
}

bool validSpeed(double speed)
{
    const double fall = 2000.0 - 150.0 * speed;
    return std::isfinite(fall) && fall > 0;
}

Parameters parameters(const Config &config, int metaSpeed)
{
    Parameters params;
    if (config.ruleset == Ruleset::Osu)
    {
        double cs = config.osuCs;
        if (!csWidth(cs))
            return params;
        if (config.osuMod == OsuMod::Easy)
            cs *= 0.5;
        else if (config.osuMod == OsuMod::HardRockCs)
            cs = std::min(1.3 * cs, 10.0);
        const auto width = csWidth(cs);
        if (!width)
            return params;
        params.width = *width;
        params.nonstandard = config.osuCs < 0 || config.osuCs > 10;
        params.effectiveCs = cs;
        params.bands[0] = {0, 0};
        params.valid = true;
        return params;
    }

    constexpr double scales[] = {1.25, 1.1, 1, .92, .84};
    constexpr int late[] = {150, 140, 130, 122, 114};
    constexpr double fieldWidth = 40.0 / 3.0;
    constexpr double fieldHeight = 5.0;
    constexpr double fruitAnchor = fieldHeight * 45.0 / 41.0;
    constexpr double judgeLine = -3.74;
    constexpr double catcherHeight = .1;
    const auto judge = static_cast<int>(config.judge);
    if (judge < 0 || judge >= 5)
        return params;
    params.speed = config.speedOverride.value_or(metaSpeed);
    if (!validSpeed(params.speed))
        return params;
    params.fallMs = 2000.0 - 150.0 * params.speed;
    params.lateMs = late[judge] - (config.pro ? 20 : 0);
    const double nativeWidth = 96.0 * scales[judge] * (config.pro ? .95 : 1);
    const auto width = config.customCs ? csWidth(*config.customCs) : std::optional<double>{nativeWidth};
    if (!width)
        return params;
    params.width = *width;
    params.nonstandard = config.customCs && (*config.customCs < 0 || *config.customCs > 10);
    params.effectiveCs = config.customCs.value_or(5.0 + (1.0 - params.width / 85.4) / .14);
    const double n = fieldWidth / 10.0 * (params.width / 96.0);
    const double inverseQ = params.fallMs / std::abs(judgeLine - fruitAnchor);
    const double first = -catcherHeight / 2 * inverseQ;
    const double best = (n - catcherHeight) / 2 * inverseQ;
    const double cool = (n - catcherHeight / 2) * inverseQ;
    const double good = (n + catcherHeight / 2) * inverseQ;
    const Interval clamp{-params.fallMs, params.lateMs};
    params.bands = {Interval{first, best}.intersect(clamp), Interval{best, cool}.intersect(clamp),
                    Interval{cool, good}.intersect(clamp)};
    for (int i = 1; i < 3; ++i)
        if (params.bands[i].width() == 0)
            params.bands[i] = {};
    params.valid = true;
    return params;
}

double Hyper::multiplierAt(double x) const
{
    return osuTimeMs > 0 ? std::max(1.0, std::abs(targetX - x) / (Dash * osuTimeMs)) : multiplier;
}

Interval catcherRange(double x, double width)
{
    return clip({x - width / 2, x + width / 2});
}

double Result::timeAtBeat(double beat) const
{
    return timingValid ? CatchAnalysis::timeAtBeat(timing, beat) : 0;
}

double Result::beatAtTime(double ms) const
{
    if (!timingValid)
        return 0;
    auto segment = std::upper_bound(timing.cbegin(), timing.cend(), ms,
        [](double value, const auto &entry) { return value < entry.accumulatedMs; });
    if (segment != timing.cbegin())
        --segment;
    return segment->beatPos + (ms - segment->accumulatedMs) * (segment->bpm / 60000.0);
}

ResultPtr solve(const ChartSnapshot &snapshot, const Config &input)
{
    auto result = std::make_shared<Result>();
    result->version = snapshot.version();
    result->config = input.solveKey();
    const Chart &chart = snapshot.chart();
    result->params = parameters(result->config, chart.meta().speed);
    result->timing = MathUtils::buildBpmTimeCache(chart.bpmList(), chart.meta().offset);
    result->timingValid = !result->timing.isEmpty() && std::all_of(result->timing.cbegin(), result->timing.cend(),
        [](const auto &entry) { return std::isfinite(entry.bpm) && entry.bpm > 0 && std::isfinite(entry.accumulatedMs); });
    if (!result->params.valid || !result->timingValid)
        return result;

    const bool malody = result->config.ruleset == Ruleset::Malody;
    const bool teleport = result->config.control == Control::Pe;
    const auto &notes = chart.notes();
    result->byIndex.resize(notes.size());
    QVector<int> ordered;
    ordered.reserve(notes.size());
    for (int i = 0; i < notes.size(); ++i)
        if (notes[i].isNormal() || notes[i].isRainNote())
            ordered.append(i);
    std::stable_sort(ordered.begin(), ordered.end(), [&notes](int a, int b) {
        return notes[a].startPosition() < notes[b].startPosition();
    });

    const auto firstOffset = result->params.bands[0].lo;
    for (int i : ordered)
    {
        const Note &note = notes[i];
        if (!note.isNormal())
        {
            if (malody && teleport)
            {
                const double start = result->timeAtBeat(note.getStartBeat()) + firstOffset;
                const double end = result->timeAtBeat(note.getEndBeat()) + firstOffset;
                if (std::isfinite(start) && std::isfinite(end))
                    result->rainBoundariesMs += {start, end};
            }
            continue;
        }
        const double ms = MathUtils::beatToMs(note.beatNum, note.numerator, note.denominator, result->timing);
        if (!std::isfinite(ms))
        {
            result->conservative = true;
            continue;
        }
        const double first = ms + firstOffset;
        const Interval raw = catcherRange(note.x, result->params.width);
        auto &groups = result->groups;
        if (groups.isEmpty() || groups.back().firstMs != first)
        {
            Group group;
            group.firstMs = first;
            group.raw = raw;
            groups.append(std::move(group));
        }
        else
            groups.back().raw = groups.back().raw.intersect(raw);
        groups.back().noteIndices.append(i);
        result->byIndex[i] = {i, ms, raw, {}, int(groups.size() - 1)};
    }

    std::sort(result->rainBoundariesMs.begin(), result->rainBoundariesMs.end());
    if (!teleport)
        initializeHyper(*result, chart, ordered, malody);
    const auto base = propagate(result->groups, false, teleport);
    for (qsizetype i = 0; i < base.size(); ++i)
        result->groups[i].baseJoint = base[i];

    const bool statefulMalody = malody && !teleport
        && std::any_of(result->groups.cbegin(), result->groups.cend(), [](const Group &group) {
            return group.hyper.enabled();
        });
    if (statefulMalody)
        MalodyMotion::solveNormalSteps(result->groups);
    else
    {
        const auto joint = malody ? base : propagate(result->groups, true, false);
        for (qsizetype i = 0; i < joint.size(); ++i)
            MalodyMotion::append(result->groups[i].joint, joint[i]);
    }
    populateTransitions(*result, statefulMalody, teleport);
    solveOrderedContacts(*result);
    if (result->config.rain)
        populateRain(*result, snapshot, ordered);
    return result;
}

Interval baseEnvelopeAt(const Group &left, const Group &right, double ms)
{
    return clip(left.baseJoint.expanded(Dash * (ms - left.firstMs)).intersect(
                right.baseJoint.expanded(Dash * (right.firstMs - ms))));
}

QVector<double> envelopeBreaks(const Result &result, int i, Interval times)
{
    const auto &a = result.groups[i];
    const auto &b = result.groups[i + 1];
    const Interval domain = times.intersect({a.firstMs, b.firstMs});
    if (domain.empty() || a.baseJoint.empty() || b.baseJoint.empty())
        return {};
    QVector<double> points{domain.lo, domain.hi};
    const auto addPoint = [&](double t) {
        if (domain.lo < t && t < domain.hi)
            points.append(t);
    };
    addPoint((a.firstMs + b.firstMs + (a.baseJoint.lo - b.baseJoint.lo) / Dash) / 2);
    addPoint((a.firstMs + b.firstMs + (b.baseJoint.hi - a.baseJoint.hi) / Dash) / 2);
    addPoint(a.firstMs + a.baseJoint.lo / Dash);
    addPoint(b.firstMs - b.baseJoint.lo / Dash);
    addPoint(a.firstMs + (FieldEnd - a.baseJoint.hi) / Dash);
    addPoint(b.firstMs - (FieldEnd - b.baseJoint.hi) / Dash);
    auto bpm = std::upper_bound(result.timing.cbegin(), result.timing.cend(), domain.lo,
        [](double t, const auto &entry) { return t < entry.accumulatedMs; });
    for (; bpm != result.timing.cend() && bpm->accumulatedMs < domain.hi; ++bpm)
        addPoint(bpm->accumulatedMs);
    std::sort(points.begin(), points.end());
    return points;
}

} // namespace CatchAnalysis

