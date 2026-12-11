#pragma once

#include "analysis/catch/CatchAnalysis.h"

#include <QPainterPath>

namespace PeApGeometry
{
enum class StepState { Available, Empty, Unknown };

struct Anchor
{
    StepState state = StepState::Unknown;
    QVector<CatchAnalysis::Interval> positions;
};

Anchor anchor(const CatchAnalysis::Group &group);
QVector<CatchAnalysis::Interval> commonPositions(const Anchor &left, const Anchor &right);
std::optional<double> switchSlackMs(const CatchAnalysis::Transition &transition, double rate);

struct Sample
{
    double timeMs;
    CatchAnalysis::Interval positions;
};

struct Segment
{
    bool connected = false;
    bool needsSwitch = false;
    CatchAnalysis::Interval common;
    double middleBeat = 0;
    QVector<Sample> samples;
    QPainterPath fill;
    QPainterPath rails;
    QPainterPath center;
};

Segment connect(const CatchAnalysis::Result &result, int leftGroup, int maxGapMs, int smoothing);
}

