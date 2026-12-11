#pragma once

#include "CatchAnalysis.h"

#include <QVarLengthArray>

namespace CatchAnalysis::MalodyMotion
{
// At a fixed event, live Hyper always refers to the latest mandatory
// activation. Only its live/cleared state can differ between candidate paths.
using Positions = std::array<QVector<Interval>, 2>;

void append(QVector<Interval> &ranges, Interval range);
void normalize(QVector<Interval> &ranges);
bool covers(const QVector<Interval> &ranges, Interval range);
std::optional<double> nearestPoint(Interval range, double preferred);

enum class Kind { Base, Retain, TouchTarget, Expire };

struct Motion
{
    Kind kind;
    double duration;
    double remaining = 0;
    Hyper hyper;
    bool activateAfter = false;

    bool startsActive() const { return kind != Kind::Base; }
    bool endsActive() const { return activateAfter || kind == Kind::Retain; }

    Interval destinations(Interval from, double speed = 1, bool useBoost = true) const;
    Interval sources(Interval to) const;
    double minimumTime(Interval from, Interval to) const;
    void appendBendsReverse(QVector<RoutePoint> &route, double endTime, double from, double to) const;
};

using Leg = QVarLengthArray<Motion, 3>;
QVector<Leg> makeLegs(const QVector<FixedEvent> &events);
QVector<FixedEvent> normalEvents(const QVector<Group> &groups);
void solveNormalSteps(QVector<Group> &groups);
} // namespace CatchAnalysis::MalodyMotion

