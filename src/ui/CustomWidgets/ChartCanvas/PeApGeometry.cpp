#include "PeApGeometry.h"

#include <QPolygonF>
#include <algorithm>
#include <cmath>

namespace PeApGeometry
{
using namespace CatchAnalysis;
namespace
{
double interpolate(double from, double to, double weight)
{
    return weight == 1 ? to : from + (to - from) * weight;
}
}

Anchor anchor(const Group &group)
{
    if (group.raw.empty())
        return {StepState::Empty, {}};
    if (group.hyperAmbiguous || group.incoming.conservative)
        return {StepState::Unknown, {}};
    // PE can reach every X after a switch. A failed complete fixed-step
    // route does not invalidate the verified same-step intersection locally.
    return {StepState::Available, group.joint.isEmpty() ? QVector<Interval>{group.raw} : group.joint};
}

QVector<Interval> commonPositions(const Anchor &left, const Anchor &right)
{
    QVector<Interval> common;
    for (const Interval a : left.positions)
        for (const Interval b : right.positions)
        {
            const auto overlap = a.intersect(b);
            if (!overlap.empty())
                common.append(overlap);
        }
    return common;
}

std::optional<double> switchSlackMs(const Transition &transition, double rate)
{
    if (transition.movement != Movement::Teleport || transition.conservative
        || transition.bestPeSwitchMs.empty() || !transition.slackMs)
        return std::nullopt;
    return *transition.slackMs / rate;
}

Segment connect(const Result &result, int leftGroup, int maxGapMs, int smoothing)
{
    const auto &left = result.groups[leftGroup];
    const auto &right = result.groups[leftGroup + 1];
    const double gap = right.firstMs - left.firstMs;
    if (gap <= 0 || gap > maxGapMs)
        return {};
    const auto rain = std::upper_bound(result.rainBoundariesMs.cbegin(), result.rainBoundariesMs.cend(), left.firstMs);
    if (rain != result.rainBoundariesMs.cend() && *rain <= right.firstMs)
        return {};

    const Anchor a = anchor(left);
    const Anchor b = anchor(right);
    // A connection across multiple branches would require choosing a
    // branch correspondence. Show the separate anchors in that case.
    if (a.positions.size() != 1 || b.positions.size() != 1)
        return {};
    Segment resultSegment;
    resultSegment.connected = true;
    const Interval start = a.positions.front();
    const Interval end = b.positions.front();
    const double middle = left.firstMs + gap / 2;
    resultSegment.middleBeat = result.beatAtTime(middle);
    resultSegment.common = start.intersect(end);
    resultSegment.needsSwitch = resultSegment.common.empty();

    const int subdivisions = smoothing > 0 ? 5 : 1;
    const auto append = [&](double from, double to, Interval first, Interval last, bool includeFirst) {
        QVector<double> times;
        times.reserve(subdivisions + 2);
        for (int step = includeFirst ? 0 : 1; step <= subdivisions; ++step)
            times.append(step == subdivisions ? to : interpolate(from, to, double(step) / subdivisions));
        auto bpm = std::upper_bound(result.timing.cbegin(), result.timing.cend(), from,
            [](double t, const auto &entry) { return t < entry.accumulatedMs; });
        for (; bpm != result.timing.cend() && bpm->accumulatedMs < to; ++bpm)
            times.append(bpm->accumulatedMs);
        std::sort(times.begin(), times.end());
        times.erase(std::unique(times.begin(), times.end()), times.end());
        for (const double time : std::as_const(times))
        {
            const double u = (time - from) / (to - from);
            // Use one monotone weight for both edges. Each slice stays
            // between its endpoint positions and widths.
            const double weight = interpolate(u, u * u * (3 - 2 * u), smoothing / 100.0);
            resultSegment.samples.append(Sample{time, {
                interpolate(first.lo, last.lo, weight), interpolate(first.hi, last.hi, weight)}});
        }
    };
    if (resultSegment.common.empty())
        append(left.firstMs, right.firstMs, start, end, true);
    else
    {
        append(left.firstMs, middle, start, resultSegment.common, true);
        append(middle, right.firstMs, resultSegment.common, end, false);
    }

    QPolygonF leftRail, rightRail, center;
    for (const auto &sample : std::as_const(resultSegment.samples))
    {
        const double beat = result.beatAtTime(sample.timeMs);
        leftRail.append({sample.positions.lo, beat});
        rightRail.append({sample.positions.hi, beat});
        center.append({(sample.positions.lo + sample.positions.hi) / 2, beat});
    }
    resultSegment.rails.addPolygon(leftRail);
    resultSegment.rails.addPolygon(rightRail);
    resultSegment.center.addPolygon(center);
    std::reverse(rightRail.begin(), rightRail.end());
    leftRail += rightRail;
    resultSegment.fill.addPolygon(leftRail);
    resultSegment.fill.closeSubpath();
    return resultSegment;
}
}

