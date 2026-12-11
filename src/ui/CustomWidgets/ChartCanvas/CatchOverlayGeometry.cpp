#include "CatchOverlayGeometry.h"

#include <algorithm>

namespace CatchOverlayGeometry
{
using namespace CatchAnalysis;
namespace
{
void appendSlice(Shape &shape, Interval a, Interval b, double firstBeat, double lastBeat)
{
    if (a.empty() || b.empty())
        return;

    const QPointF first(a.lo, firstBeat);
    const QPointF last(b.lo, lastBeat);
    if (firstBeat == lastBeat)
    {
        if (a.width() == 0)
            shape.points.append(first);
        else
        {
            shape.rails.moveTo(first);
            shape.rails.lineTo(a.hi, firstBeat);
        }
    }
    else if (a.width() == 0 && b.width() == 0)
    {
        shape.rails.moveTo(first);
        shape.rails.lineTo(last);
    }
    else
    {
        shape.fill.moveTo(first);
        shape.fill.lineTo(last);
        shape.fill.lineTo(b.hi, lastBeat);
        shape.fill.lineTo(a.hi, firstBeat);
        shape.fill.closeSubpath();
    }
}

void orderedUnique(QVector<double> &points)
{
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
}

void appendBpmChanges(const Result &result, Interval domain, QVector<double> &points)
{
    auto segment = std::upper_bound(result.timing.cbegin(), result.timing.cend(), domain.lo,
        [](double t, const auto &entry) { return t < entry.accumulatedMs; });
    for (; segment != result.timing.cend() && segment->accumulatedMs < domain.hi; ++segment)
        points.append(segment->accumulatedMs);
}
} // namespace

Shape contactBand(const Result &result, const ContactRegion &outer, const ContactRegion *inner)
{
    Shape shape;
    if (outer.times.empty())
        return shape;
    shape.beats = {result.beatAtTime(outer.times.lo), result.beatAtTime(outer.times.hi)};
    QVector<double> knots = outer.breakpoints(outer.times);
    if (inner)
        knots += inner->breakpoints(outer.times);
    appendBpmChanges(result, outer.times, knots);
    orderedUnique(knots);

    if (knots.size() == 1)
    {
        const Interval range = outer.positionsAt(knots.front());
        const Interval covered = inner ? range.intersect(inner->positionsAt(knots.front())) : Interval{};
        if (covered.empty())
            appendSlice(shape, range, range, shape.beats.lo, shape.beats.lo);
        else
        {
            if (range.lo < covered.lo)
                appendSlice(shape, {range.lo, covered.lo}, {range.lo, covered.lo}, shape.beats.lo, shape.beats.lo);
            if (covered.hi < range.hi)
                appendSlice(shape, {covered.hi, range.hi}, {covered.hi, range.hi}, shape.beats.lo, shape.beats.lo);
        }
        return shape;
    }

    for (qsizetype i = 1; i < knots.size(); ++i)
    {
        const double t0 = knots[i - 1];
        const double t1 = knots[i];
        const double mid = t0 + (t1 - t0) / 2;
        const Interval a = outer.positionsAt(t0);
        const Interval b = outer.positionsAt(t1);
        const Interval middle = outer.positionsAt(mid);
        if (a.empty() || b.empty() || middle.empty())
            continue;

        const double y0 = result.beatAtTime(t0);
        const double y1 = result.beatAtTime(t1);
        // The input regions are nested solutions of the same ordered
        // base-Dash model. The time knots include changes in both boundaries.
        const Interval covered = inner ? middle.intersect(inner->positionsAt(mid)) : Interval{};
        if (covered.empty())
        {
            appendSlice(shape, a, b, y0, y1);
            continue;
        }

        const Interval cutA = a.intersect(inner->positionsAt(t0));
        const Interval cutB = b.intersect(inner->positionsAt(t1));
        if (cutA.empty() || cutB.empty())
            continue;
        if (middle.lo < covered.lo)
            appendSlice(shape, {a.lo, cutA.lo}, {b.lo, cutB.lo}, y0, y1);
        if (covered.hi < middle.hi)
            appendSlice(shape, {cutA.hi, a.hi}, {cutB.hi, b.hi}, y0, y1);
    }
    return shape;
}

Shape envelope(const Result &result, int groupIndex)
{
    const auto &left = result.groups[groupIndex];
    const auto &right = result.groups[groupIndex + 1];
    auto knots = envelopeBreaks(result, groupIndex, {left.firstMs, right.firstMs});
    orderedUnique(knots);
    Shape shape;
    if (knots.isEmpty())
        return shape;
    shape.beats = {result.beatAtTime(knots.front()), result.beatAtTime(knots.back())};
    for (qsizetype i = 1; i < knots.size(); ++i)
        appendSlice(shape, baseEnvelopeAt(left, right, knots[i - 1]), baseEnvelopeAt(left, right, knots[i]),
                    result.beatAtTime(knots[i - 1]), result.beatAtTime(knots[i]));
    return shape;
}

Bottleneck bottleneck(const Result &result, int groupIndex, double rate, int lowSlackMs, bool hasHyper)
{
    const auto &group = result.groups[groupIndex];
    const auto &transition = group.incoming;
    if (group.raw.empty())
        return Bottleneck::EmptyFixedStep;
    if (group.hyperAmbiguous || transition.conservative)
        return Bottleneck::Unknown;
    // A negative upper bound proves a movement conflict only when the
    // tested windows belong to single mandatory notes and boost cannot help.
    if (!result.conservative && !hasHyper && groupIndex > 0 && group.noteIndices.size() == 1
        && result.groups[groupIndex - 1].noteIndices.size() == 1
        && transition.windowUpperSlackMs && *transition.windowUpperSlackMs < 0)
        return Bottleneck::InsufficientMovement;
    if (transition.movement == Movement::Hyper)
        return Bottleneck::Hyper;
    if (transition.slackMs && transition.movement != Movement::SharedStep
        && *transition.slackMs / rate <= lowSlackMs)
        return Bottleneck::LowSlack;
    double width = 0;
    for (const Interval range : group.joint)
        width += range.width();
    if (!group.joint.isEmpty() && width <= 12)
        return Bottleneck::Narrow;
    return Bottleneck::None;
}

QColor gradeColor(int index)
{
    static const std::array<QColor, 3> colors{QColor(45, 174, 120), QColor(217, 151, 55), QColor(221, 107, 79)};
    return colors[index];
}

void addCoverage(QPainterPath &batch, const QPainterPath &shape)
{
    if (!shape.isEmpty())
    {
        batch.addPath(shape);
        batch.setFillRule(Qt::WindingFill);
    }
}
}

