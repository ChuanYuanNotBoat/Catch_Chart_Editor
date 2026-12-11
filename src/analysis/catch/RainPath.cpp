#include "MalodyMotion.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace CatchAnalysis
{
namespace
{
using namespace MalodyMotion;
using Scores = std::map<int, Positions>;
constexpr Interval Field{0, 512};

struct Predecessor
{
    double x;
    const Motion *motion;
    bool collected;
};

std::optional<Predecessor> predecessor(const Scores &before, const Leg &leg, const FixedEvent &event,
                                      int points, double x, bool active)
{
    std::optional<Predecessor> result;
    const auto consider = [&](int beforePoints, bool collected) {
        const auto entry = before.find(beforePoints);
        if (entry == before.end())
            return;
        for (const Motion &motion : leg)
        {
            if (motion.endsActive() != active)
                continue;
            const Interval needed = motion.sources({x, x});
            for (const Interval range : entry->second[motion.startsActive()])
            {
                const auto previous = nearestPoint(range.intersect(needed), x);
                if (previous && (!result || std::abs(*previous - x) < std::abs(result->x - x)))
                    result = Predecessor{*previous, &motion, collected};
            }
        }
    };
    // On an equal distance prefer the branch that collects this reward.
    if (event.rewardIndex >= 0 && event.range.contains(x))
        consider(points - 1, true);
    consider(points, false);
    return result;
}
} // namespace

RainPath optimizeRainPath(const QVector<FixedEvent> &events)
{
    if (events.isEmpty())
        return {true, {}};

    const auto legs = makeLegs(events);
    QVector<Scores> history;
    history.reserve(events.size() + 1);
    Positions start;
    start[false].append(Field);
    history.append(Scores{{0, start}});
    // Bounds search memory on long charts. An unfinished search has no
    // result instead of silently returning a greedy reward count.
    constexpr qsizetype intervalBudget = 500000;
    qsizetype count = 0;
    for (qsizetype i = 0; i < events.size(); ++i)
    {
        const auto &event = events[i];
        Scores next;
        const bool optional = event.rewardIndex >= 0;
        for (const auto &[points, positions] : history.constLast())
        {
            for (const Motion &motion : legs[i])
            {
                for (const Interval range : positions[motion.startsActive()])
                {
                    const Interval reachable = motion.destinations(range);
                    const Interval hit = reachable.intersect(event.range);
                    if (optional && !reachable.empty())
                        append(next[points][motion.endsActive()], reachable);
                    if (!hit.empty())
                        append(next[points + (optional ? 1 : 0)][motion.endsActive()], hit);
                }
            }
        }

        Positions higher;
        for (auto it = next.rbegin(); it != next.rend(); ++it)
        {
            for (bool active : {false, true})
            {
                auto &ranges = it->second[active];
                auto &coverage = higher[active];
                normalize(ranges);
                ranges.erase(std::remove_if(ranges.begin(), ranges.end(), [&coverage](Interval range) {
                    return covers(coverage, range);
                }), ranges.end());
                coverage += ranges;
                normalize(coverage);
                count += ranges.size();
                if (count > intervalBudget)
                    return {};
            }
        }
        for (auto it = next.begin(); it != next.end();)
            if (it->second[false].isEmpty() && it->second[true].isEmpty())
                it = next.erase(it);
            else
                ++it;
        if (next.empty())
            return {};
        history.append(std::move(next));
    }

    const auto &[maximum, finalPositions] = *history.constLast().rbegin();
    int points = maximum;
    bool active = false;
    Interval widest;
    for (bool mode : {false, true})
    {
        for (const Interval range : finalPositions[mode])
        {
            if (widest.empty() || range.width() > widest.width())
            {
                active = mode;
                widest = range;
            }
        }
    }
    auto final = nearestPoint(widest, (widest.lo + widest.hi) / 2);
    if (!final)
        return {};

    double x = *final;
    RainPath path;
    path.route.reserve(events.size());
    for (qsizetype i = events.size() - 1; i >= 0; --i)
    {
        const auto &event = events[i];
        path.route.append({event.timeMs, x});
        const auto previous = predecessor(std::as_const(history)[i], legs[i], event, points, x, active);
        if (!previous)
            return {};
        previous->motion->appendBendsReverse(path.route, event.timeMs, previous->x, x);
        if (previous->collected)
        {
            path.collected.append(event.rewardIndex);
            --points;
        }
        active = previous->motion->startsActive();
        x = previous->x;
    }
    std::reverse(path.route.begin(), path.route.end());
    path.solved = true;
    return path;
}
} // namespace CatchAnalysis

