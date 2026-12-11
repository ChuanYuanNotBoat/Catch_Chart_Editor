#pragma once

#include "analysis/catch/CatchAnalysisService.h"
#include "CatchOverlayGeometry.h"
#include "PeApGeometry.h"

#include <QRectF>

class QLabel;
class QPainter;
class QTransform;
class ChartCanvas;

class ChartToleranceOverlay final : public QObject
{
    Q_OBJECT

public:
    ChartToleranceOverlay(ChartCanvas *canvas, CatchAnalysis::Service *service, QLabel *legend = nullptr);
    void paint(QPainter &painter, const QRectF &field, const QSet<int> &selection, bool markers);
    QSet<int> hyperIndices() const;
    bool followsHyper() const;
    bool updateDemand(bool hyperOutline, bool liveChart);

private:
    struct GroupGeometry
    {
        double firstBeat;
        double noteBeat;
        std::array<CatchAnalysis::Interval, 3> rawBands;
        std::optional<CatchOverlayGeometry::Shape> effective;
        std::optional<std::array<CatchOverlayGeometry::Shape, 3>> graded;
        std::optional<CatchOverlayGeometry::Shape> envelope;
    };
    GroupGeometry &geometry(const CatchAnalysis::Result &result, int index);
    void paintAp(QPainter &p, const QRectF &field, const QTransform &project, const CatchAnalysis::Result &result,
                 CatchAnalysis::Interval visible, CatchAnalysis::Interval local, bool markers);
    static QString legendText(const CatchAnalysis::Config &config, const CatchAnalysis::Display &display);
    ChartCanvas *m_canvas;
    QPointer<CatchAnalysis::Service> m_service;
    QPointer<QLabel> m_legend;
    CatchAnalysis::ResultPtr m_outlineResult;
    CatchAnalysis::ResultPtr m_geometryResult;
    QVector<std::optional<GroupGeometry>> m_geometry;
    QVector<std::optional<PeApGeometry::Segment>> m_apSegments;
    int m_apMaxGap = 0;
    int m_apSmoothing = -1;
    QSet<int> m_selection;
    QSet<int> m_focus;
    bool m_hasHyper = false;
    bool m_outlineFollowsAnalysis = false;
};

