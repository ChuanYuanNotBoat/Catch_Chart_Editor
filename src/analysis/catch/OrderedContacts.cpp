#include "CatchAnalysis.h"

#include <algorithm>
#include <limits>

namespace CatchAnalysis
{
namespace
{
constexpr double NegativeInfinity = -std::numeric_limits<double>::infinity();

struct Boundary
{
    Interval x;
    TimeProfile time;
};

// The earliest time at x is a 1-Lipschitz function. Extending the reachable
// domain adds the two unit-speed rays from its endpoints. Waiting then
// intersects the arrival surface with the next note's time window.
Boundary advance(const Boundary &prev, Interval range, Interval time)
{
    if (prev.x.empty() || time.empty())
        return {};
    TimeProfile earliest{
        std::max(prev.time.flat, time.lo),
        prev.time.at(prev.x.hi) - prev.x.hi,
        prev.time.at(prev.x.lo) + prev.x.lo};
    if (earliest.flat > time.hi)
        return {};
    return {range.intersect({earliest.fall - time.hi, time.hi - earliest.rise}), earliest};
}

double minTime(const TimeProfile &profile, Interval x)
{
    const double vertex = (profile.fall - profile.rise) / 2;
    return profile.at(std::clamp(vertex, x.lo, x.hi));
}

ContactRegion combine(const Boundary &forward, const Boundary &backward)
{
    Interval x = forward.x.intersect(backward.x);
    if (x.empty())
        return {};
    // A contact time exists exactly when every forward plane plus every
    // reverse plane is nonpositive. Slopes are 0, +1, -1.
    const auto &f = forward.time;
    const auto &b = backward.time;
    if (std::max({f.flat + b.flat, f.rise + b.fall, f.fall + b.rise}) > 0)
        return {};
    x.lo = std::max({x.lo, f.flat + b.fall, f.fall + b.flat, (f.fall + b.fall) / 2});
    x.hi = std::min({x.hi, -f.flat - b.rise, -f.rise - b.flat, -(f.rise + b.rise) / 2});
    if (x.empty())
        return {};
    return {x, {minTime(f, x), -minTime(b, x)}, f, b};
}

} // namespace

double TimeProfile::at(double x) const
{
    return std::max({flat, rise + x, fall - x});
}

Interval ContactRegion::positionsAt(double timeMs) const
{
    if (!times.contains(timeMs))
        return {};
    return positions.intersect({std::max(earliest.fall - timeMs, reverseLatest.fall + timeMs),
                                std::min(timeMs - earliest.rise, -timeMs - reverseLatest.rise)});
}

QVector<double> ContactRegion::breakpoints(Interval visible) const
{
    const Interval t = times.intersect(visible);
    if (t.empty())
        return {};
    QVector<double> points{t.lo, t.hi};
    // The lower and upper boundaries each consist of three lines. Their
    // crossings include every possible change of slope.
    for (double crossing : {earliest.fall - positions.lo, positions.lo - reverseLatest.fall,
                            (earliest.fall - reverseLatest.fall) / 2,
                            positions.hi + earliest.rise, -positions.hi - reverseLatest.rise,
                            (earliest.rise - reverseLatest.rise) / 2})
        if (t.lo < crossing && crossing < t.hi)
            points.append(crossing);
    return points;
}

// Each group contributes one contact. An incidental earlier contact during
// the same window consumes that fruit at an equal or better grade. This
// base-speed solve does not depend on when that contact activates Hyper.
void solveOrderedContacts(Result &result)
{
    auto &groups = result.groups;
    if (groups.isEmpty() || result.config.ruleset != Ruleset::Malody || result.config.control != Control::Ctb)
        return;

    constexpr Boundary Unconstrained{{0, 512}, {NegativeInfinity, NegativeInfinity, NegativeInfinity}};
    const auto firstBand = result.params.bands[0];
    double tail = firstBand.width();
    QVector<Boundary> forward(groups.size());
    for (int grade = 0; grade < 3; ++grade)
    {
        const auto band = result.params.bands[grade];
        if (!band.empty())
            tail = band.hi - firstBand.lo;

        auto prior = Unconstrained;
        for (qsizetype i = 0; i < groups.size(); ++i)
        {
            const auto &group = groups[i];
            prior = advance(prior, group.raw, {group.firstMs, group.firstMs + tail});
            forward[i] = prior;
        }
        prior = Unconstrained;
        for (qsizetype i = groups.size() - 1; i >= 0; --i)
        {
            auto &group = groups[i];
            prior = advance(prior, group.raw, {-group.firstMs - tail, -group.firstMs});
            group.graded[grade] = combine(forward[i], prior);
        }
    }
}

QVector<double> orderedSchedule(const QVector<Group> &groups, Grade grade)
{
    if (groups.isEmpty())
        return {};
    QVector<double> schedule(groups.size());
    const auto &last = groups.constLast().graded[static_cast<int>(grade)];
    if (last.positions.empty())
        return {};
    double x = (last.positions.lo + last.positions.hi) / 2;
    double time = last.earliest.at(x);
    schedule.last() = time;
    for (qsizetype i = groups.size() - 2; i >= 0; --i)
    {
        const auto &region = groups[i].graded[static_cast<int>(grade)];
        const auto &f = region.earliest;
        const double leftCone = time - x;
        const double rightCone = time + x;
        if (f.rise > leftCone || f.fall > rightCone)
            return {};
        const auto range = region.positions.intersect({
            std::max(f.flat - leftCone, (f.fall - leftCone) / 2),
            std::min(rightCone - f.flat, (rightCone - f.rise) / 2)});
        if (range.empty())
            return {};
        x = std::clamp(x, range.lo, range.hi);
        time = f.at(x);
        schedule[i] = time;
    }
    return schedule;
}

} // namespace CatchAnalysis

