#pragma once

#include "analysis/catch/CatchAnalysis.h"

#include <QColor>
#include <QPainterPath>

namespace CatchOverlayGeometry
{
// Geometry uses lane X and chart beats. All fills have the same winding so
// overlapping patches of one display layer can be painted at one opacity.
struct Shape
{
    QPainterPath fill;
    QPainterPath rails;
    QVector<QPointF> points;
    CatchAnalysis::Interval beats;
};

Shape contactBand(const CatchAnalysis::Result &result, const CatchAnalysis::ContactRegion &outer,
                  const CatchAnalysis::ContactRegion *subtract = nullptr);
Shape envelope(const CatchAnalysis::Result &result, int groupIndex);

enum class Bottleneck { None, Narrow, LowSlack, Hyper, Unknown, EmptyFixedStep, InsufficientMovement, PositionSwitch, TightSwitch };
Bottleneck bottleneck(const CatchAnalysis::Result &result, int groupIndex, double rate, int lowSlackMs, bool hasHyper);

QColor gradeColor(int index);
void addCoverage(QPainterPath &batch, const QPainterPath &shape);
}

