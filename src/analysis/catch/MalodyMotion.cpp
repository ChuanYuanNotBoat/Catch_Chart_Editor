#include "MalodyMotion.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <utility>

namespace CatchAnalysis::MalodyMotion
{
namespace
{
constexpr Interval Field{0, 512};
constexpr double Infinity = std::numeric_limits<double>::infinity();

Interval directed(Interval range, int direction)
{
    return direction > 0 ? range : Interval{-range.hi, -range.lo, range.hiOpen, range.loOpen};
}

double gap(Interval a, Interval b)
{
    return std::max({0.0, a.lo - b.hi, b.lo - a.hi});
}

Interval beforeTarget(double target)
{
    return {-Infinity, target, false, true};
}

double boostedDistance(double from, double to, double target)
{
    const double distance = std::abs(to - from);
    return to > from ? std::min(distance, target - from) : distance;
}

void measureTransition(const Motion &motion, const QVector<Interval> &from, const QVector<Interval> &to,
                       Transition &transition)
{
    for (const Interval entry : from)
    {
        const Interval possible = motion.destinations(entry);
        for (const Interval exit : to)
        {
            if (possible.intersect(exit).empty())
                continue;

            Movement movement = Movement::Hyper;
            if (motion.kind != Kind::TouchTarget && !entry.intersect(exit).empty())
                movement = Movement::SharedStep;
            else if (!motion.destinations(entry, .5, false).intersect(exit).empty())
                movement = Movement::Walk;
            else if (!motion.destinations(entry, 1, false).intersect(exit).empty())
                movement = Movement::Dash;
            if (transition.movement == Movement::Unknown || movement < transition.movement)
                transition.movement = movement;

            const double slack = std::max(0.0, motion.duration - motion.minimumTime(entry, exit));
            transition.slackMs = std::max(transition.slackMs.value_or(0), slack);
        }
    }
}
} // namespace

void append(QVector<Interval> &ranges, Interval range)
{
    if (!range.empty())
        ranges.append(range);
}

void normalize(QVector<Interval> &ranges)
{
    std::sort(ranges.begin(), ranges.end(), [](Interval a, Interval b) {
        return a.lo < b.lo || (a.lo == b.lo && a.loOpen < b.loOpen);
    });
    qsizetype count = 0;
    for (const Interval next : std::as_const(ranges))
    {
        if (count > 0)
        {
            auto &last = ranges[count - 1];
            if (next.lo < last.hi || (next.lo == last.hi && !(next.loOpen && last.hiOpen)))
            {
                if (next.hi > last.hi)
                {
                    last.hi = next.hi;
                    last.hiOpen = next.hiOpen;
                }
                else if (next.hi == last.hi)
                    last.hiOpen = last.hiOpen && next.hiOpen;
                continue;
            }
        }
        ranges[count++] = next;
    }
    ranges.resize(count);
}

bool covers(const QVector<Interval> &ranges, Interval range)
{
    const auto after = std::upper_bound(ranges.cbegin(), ranges.cend(), range.lo,
        [](double x, Interval other) { return x < other.lo; });
    if (after == ranges.cbegin())
        return false;
    const Interval outer = *std::prev(after);
    const bool coversLow = outer.lo < range.lo || !outer.loOpen || range.loOpen;
    const bool coversHigh = outer.hi > range.hi
        || (outer.hi == range.hi && (!outer.hiOpen || range.hiOpen));
    return coversLow && coversHigh;
}

std::optional<double> nearestPoint(Interval range, double preferred)
{
    if (range.empty())
        return {};
    double x = std::clamp(preferred, range.lo, range.hi);
    if (x == range.lo && range.loOpen)
        x = std::nextafter(range.lo, range.hi);
    if (x == range.hi && range.hiOpen)
        x = std::nextafter(range.hi, range.lo);
    return range.contains(x) ? std::optional<double>{x} : std::nullopt;
}

Interval Motion::destinations(Interval from, double speed, bool useBoost) const
{
    if (kind == Kind::Base)
        return from.expanded(speed * duration).intersect(Field);

    const double target = hyper.targetX * hyper.direction;
    const Interval x = directed(from, hyper.direction).intersect(beforeTarget(target));
    if (x.empty())
        return {};
    const double multiplier = useBoost ? hyper.multiplier : 1;
    const double boostDistance = speed * multiplier;
    Interval reachable;
    if (kind == Kind::Retain)
        reachable = x.expanded(boostDistance * duration).intersect(beforeTarget(target));
    else if (kind == Kind::TouchTarget)
    {
        const double touchTime = (target - x.hi) / boostDistance;
        if (touchTime > duration)
            return {};
        const double afterTouch = speed * (duration - touchTime);
        reachable = {target - afterTouch, target + afterTouch, x.hiOpen, x.hiOpen};
    }
    else
    {
        // Travel toward the target is bounded by both the timeout budget and
        // the base-speed remainder after touching it.
        const double budget = speed * (duration + (multiplier - 1) * remaining);
        const double toward = std::min(x.hi + budget, target + speed * duration + (x.hi - target) / multiplier);
        reachable = {x.lo - budget, toward, x.loOpen, x.hiOpen};
    }
    return directed(reachable, hyper.direction).intersect(Field);
}

Interval Motion::sources(Interval to) const
{
    if (to.empty())
        return {};
    if (kind == Kind::Base)
        return to.expanded(duration).intersect(Field);

    const double target = hyper.targetX * hyper.direction;
    const double multiplier = hyper.multiplier;
    const Interval y = directed(to, hyper.direction);
    Interval entry;
    if (kind == Kind::Retain)
        entry = y.intersect(beforeTarget(target)).expanded(multiplier * duration);
    else if (kind == Kind::TouchTarget)
    {
        const double afterTouch = gap(y, {target, target});
        if (afterTouch > duration)
            return {};
        const bool open = (target <= y.lo && y.loOpen) || (target >= y.hi && y.hiOpen);
        entry = {target - multiplier * (duration - afterTouch), target, open, true};
    }
    else
    {
        const double budget = duration + (multiplier - 1) * remaining;
        const double lower = std::max(y.lo - budget, target + multiplier * (y.lo - target - duration));
        entry = {lower, y.hi + budget, y.loOpen, y.hiOpen};
    }
    return directed(entry.intersect(beforeTarget(target)), hyper.direction).intersect(Field);
}

double Motion::minimumTime(Interval from, Interval to) const
{
    if (kind == Kind::Base)
        return gap(from, to);
    if (kind == Kind::Retain)
        return gap(from, to) / hyper.multiplier;

    const double target = hyper.targetX * hyper.direction;
    const Interval x = directed(from, hyper.direction);
    const Interval y = directed(to, hyper.direction);
    const double touch = (target - x.hi) / hyper.multiplier;
    const double viaTarget = touch <= remaining ? touch + gap(y, {target, target}) : Infinity;
    if (kind == Kind::TouchTarget)
        return viaTarget;

    const double distance = gap(x, y);
    const double boosted = x.hi < y.lo ? boostedDistance(x.hi, y.lo, target) : distance;
    const double boostTime = std::min(remaining, boosted / hyper.multiplier);
    const double arrival = distance - boostTime * (hyper.multiplier - 1);
    return std::min(viaTarget, std::max(remaining, arrival));
}

void Motion::appendBendsReverse(QVector<RoutePoint> &route, double endTime, double from, double to) const
{
    if (kind == Kind::Base || kind == Kind::Retain || (kind == Kind::Expire && from == to))
        return;

    const double startTime = endTime - duration;
    if (kind == Kind::TouchTarget)
    {
        const double hitTime = std::abs(hyper.targetX - from) / hyper.multiplier;
        const double arrival = hitTime + std::abs(hyper.targetX - to);
        if (arrival < duration)
            route.append({startTime + arrival, to});
        if (hitTime < arrival)
            route.append({startTime + hitTime, hyper.targetX});
        return;
    }

    const double distance = std::abs(to - from);
    const double boosted = boostedDistance(from * hyper.direction, to * hyper.direction,
                                           hyper.targetX * hyper.direction);
    const double boostTime = std::min(remaining, boosted / hyper.multiplier);
    const double arrival = distance - boostTime * (hyper.multiplier - 1);
    if (arrival < duration)
        route.append({startTime + arrival, to});
    if (boostTime < arrival && boostTime > 0)
    {
        const double direction = to > from ? 1 : -1;
        route.append({startTime + boostTime, from + direction * boostTime * hyper.multiplier});
    }
}

QVector<Leg> makeLegs(const QVector<FixedEvent> &events)
{
    QVector<Leg> legs;
    if (events.isEmpty())
        return legs;
    legs.reserve(events.size());
    Hyper active;
    double expiry = -Infinity;
    double time = events.front().timeMs;
    for (const auto &event : events)
    {
        const double dt = event.timeMs - time;
        const double remaining = expiry - time;
        const bool activates = event.activation.enabled();
        Leg motions;
        motions.append({Kind::Base, dt, 0, {}, activates});
        if (remaining > 0)
        {
            if (event.timeMs < expiry)
            {
                motions.append({Kind::Retain, dt, remaining, active, activates});
                motions.append({Kind::TouchTarget, dt, remaining, active, activates});
            }
            else
                motions.append({Kind::Expire, dt, remaining, active, activates});
        }
        legs.append(std::move(motions));
        if (activates)
        {
            active = event.activation;
            expiry = event.timeMs + active.timeoutMs;
        }
        time = event.timeMs;
    }
    return legs;
}

QVector<FixedEvent> normalEvents(const QVector<Group> &groups)
{
    QVector<FixedEvent> events;
    events.reserve(groups.size());
    for (const Group &group : groups)
        events.append({group.firstMs, group.raw, -1, group.hyper});
    return events;
}

void solveNormalSteps(QVector<Group> &groups)
{
    if (groups.isEmpty())
        return;

    const auto legs = makeLegs(normalEvents(groups));
    QVector<Positions> forward;
    forward.reserve(groups.size());
    Positions start;
    start[false].append(Field);
    for (qsizetype i = 0; i < groups.size(); ++i)
    {
        const Positions &prev = forward.isEmpty() ? start : forward.constLast();
        Positions next;
        for (const Motion &motion : legs[i])
            for (const Interval range : prev[motion.startsActive()])
                append(next[motion.endsActive()], groups[i].raw.intersect(motion.destinations(range)));
        for (auto &ranges : next)
            normalize(ranges);
        forward.append(std::move(next));
    }

    Positions viable = forward.constLast();
    for (qsizetype i = groups.size() - 1; i >= 0; --i)
    {
        Group &group = groups[i];
        group.joint = viable[false] + viable[true];
        normalize(group.joint);

        if (i == 0)
            break;
        Positions before;
        const auto &entry = std::as_const(forward)[i - 1];
        for (const Motion &motion : legs[i])
        {
            const auto &from = entry[motion.startsActive()];
            const auto &to = viable[motion.endsActive()];
            if (!groups[i - 1].hyper.enabled() && motion.startsActive() && !from.isEmpty())
                group.hyperCarry = true;
            for (const Interval interval : to)
            {
                const Interval needed = motion.sources(interval);
                for (const Interval range : from)
                    append(before[motion.startsActive()], range.intersect(needed));
            }
            measureTransition(motion, from, to, group.incoming);
        }
        for (auto &ranges : before)
            normalize(ranges);
        viable = std::move(before);
    }
}
} // namespace CatchAnalysis::MalodyMotion

