#include "ChartToleranceOverlay.h"
#include "ChartCanvas.h"

#include <QLabel>
#include <QPainter>
#include <QRegion>
#include <QSet>
#include <QStringList>
#include <algorithm>
#include <cmath>

using namespace CatchAnalysis;
using CatchOverlayGeometry::Bottleneck;
using CatchOverlayGeometry::Shape;

namespace
{
const QColor RawColor(143, 155, 178, 150);
const QColor JointColor(56, 210, 233);
const QColor UnknownColor(218, 170, 90);
const QColor ConflictColor(233, 108, 91);
const QColor HyperColor(249, 143, 108);
const QColor PeColor(178, 135, 255);
const QColor EnvelopeColor(50, 204, 210, 44);
const QColor RainColor(245, 211, 94);
const int MinRawBandHeight = 5;
const int MinLabelBeatHeight = 118;
const int MaxLabels = 14;

QColor translucent(QColor color, int alpha)
{
    color.setAlpha(alpha);
    return color;
}

void drawMarker(QPainter &p, QPointF at, Bottleneck kind, int darken = 100)
{
    const auto line = [&](double x0, double y0, double x1, double y1) {
        p.drawLine(at + QPointF(x0, y0), at + QPointF(x1, y1));
    };
    p.setBrush(Qt::NoBrush);
    switch (kind)
    {
        case Bottleneck::EmptyFixedStep:
            p.setPen(QPen(ConflictColor.darker(darken), 1.5));
            line(-3, -3, 3, 3);
            line(-3, 3, 3, -3);
            break;
        case Bottleneck::InsufficientMovement:
            p.setPen(QPen(ConflictColor.darker(darken), 1.5));
            p.drawEllipse(at, 4, 4);
            line(-2.5, 2.5, 2.5, -2.5);
            break;
        case Bottleneck::Hyper:
            p.setPen(QPen(HyperColor, 1.5));
            p.drawPolygon(QPolygonF{at + QPointF(0, -4), at + QPointF(4, 3), at + QPointF(-4, 3)});
            break;
        case Bottleneck::LowSlack:
        case Bottleneck::Narrow:
            p.setPen(QPen(UnknownColor.darker(darken), 1.5));
            p.drawPolygon(QPolygonF{at + QPointF(0, -4), at + QPointF(4, 0),
                                      at + QPointF(0, 4), at + QPointF(-4, 0)});
            break;
        case Bottleneck::Unknown:
            p.setPen(QPen(UnknownColor.darker(darken), 1.5));
            p.drawText(QRectF(at - QPointF(6, 8), QSizeF(12, 16)), Qt::AlignCenter, QStringLiteral("?"));
            break;
        case Bottleneck::PositionSwitch:
            p.setPen(QPen(PeColor.darker(darken), 1.5));
            line(-4, 0, 4, 0);
            line(-4, 0, -2, -2);
            line(-4, 0, -2, 2);
            line(4, 0, 2, -2);
            line(4, 0, 2, 2);
            break;
        case Bottleneck::TightSwitch:
            p.setPen(QPen(UnknownColor.darker(darken), 1.5));
            line(-3, -4, 3, -4);
            line(-3, 4, 3, 4);
            line(-2.5, -4, 2.5, 4);
            line(2.5, -4, -2.5, 4);
            break;
        case Bottleneck::None:
            break;
    }
}

struct SlackLabel
{
    QPointF at;
    double realMs;
    bool focused;
};

void drawSlackLabels(QPainter &p, const QRectF &field, const QPalette &palette, QVector<SlackLabel> &labels,
                     const QString &format, QRegion occupied = {})
{
    std::stable_sort(labels.begin(), labels.end(), [](const SlackLabel &a, const SlackLabel &b) {
        return a.focused == b.focused ? a.realMs < b.realMs : a.focused;
    });
    const auto metrics = p.fontMetrics();
    const double height = metrics.height() + 2;
    const QRectF bounds = field.adjusted(2, 2, -2, -2);
    int drawn = 0;
    for (const auto &label : std::as_const(labels))
    {
        if (drawn >= MaxLabels)
            break;
        const QString text = format.arg(label.realMs, 0, 'f', 1);
        const double width = metrics.horizontalAdvance(text) + 8;
        for (double x : {label.at.x() + 7, label.at.x() - 7 - width})
        {
            const QRectF box(x, label.at.y() - height / 2, width, height);
            const QRect reservation = box.adjusted(-3, -2, 3, 2).toAlignedRect();
            if (!bounds.contains(box) || occupied.intersects(reservation))
                continue;
            occupied += reservation;
            p.setOpacity(.90);
            p.setPen(Qt::NoPen);
            p.setBrush(palette.color(QPalette::Window));
            p.drawRoundedRect(box, 2, 2);
            p.setPen(palette.color(QPalette::WindowText));
            p.drawText(box, Qt::AlignCenter, text);
            ++drawn;
            break;
        }
    }
}

struct PaintBand
{
    QPainterPath fill;
    QPainterPath rails;
    QVector<QPointF> points;

    void append(const Shape &shape)
    {
        CatchOverlayGeometry::addCoverage(fill, shape.fill);
        if (!shape.rails.isEmpty())
            rails.addPath(shape.rails);
        if (!shape.points.isEmpty())
            points += shape.points;
    }

    void draw(QPainter &p, const QTransform &project, QColor color, bool showRails) const
    {
        if (!fill.isEmpty())
            p.fillPath(project.map(fill), color);
        if (!showRails)
            return;
        p.setPen(QPen(translucent(color, 135), 1.25, Qt::SolidLine, Qt::FlatCap));
        p.setBrush(Qt::NoBrush);
        if (!rails.isEmpty())
            p.drawPath(project.map(rails));
        for (const QPointF point : points)
            p.drawEllipse(project.map(point), 2.25, 2.25);
    }
};
} // namespace

ChartToleranceOverlay::ChartToleranceOverlay(ChartCanvas *canvas, Service *service, QLabel *legend)
    : QObject(canvas), m_canvas(canvas), m_service(service), m_legend(legend)
{}

bool ChartToleranceOverlay::followsHyper() const
{
    return bool(m_outlineResult);
}

QSet<int> ChartToleranceOverlay::hyperIndices() const
{
    QSet<int> indices;
    if (m_outlineResult)
        for (const auto &note : m_outlineResult->byIndex)
            if (note.hyper.enabled())
                indices.insert(note.noteIndex);
    return indices;
}

bool ChartToleranceOverlay::updateDemand(bool hyperOutline, bool liveChart)
{
    const bool follows = liveChart && hyperOutline && m_service && m_service->display().followHyper
        && (m_service->config().ruleset == Ruleset::Osu || m_service->config().control != Control::Pe);
    if (m_service)
    {
        m_service->setConsumer(Service::Consumer::Overlay, liveChart && m_service->display().overlay
            && m_service->display().hasOverlayLayers(m_service->config()));
        m_service->setConsumer(Service::Consumer::HyperOutline, follows);
    }

    if (m_legend)
    {
        QString text = liveChart && m_service ? legendText(m_service->config(), m_service->display()) : QString();
        if (!text.isEmpty() && (m_service->display().showsAp(m_service->config())
            ? m_service->display().ap.band || m_service->display().ap.anchors
            : m_service->display().interval(m_service->config().ruleset).joint))
        {
            const auto result = m_service->result();
            if (result && !result->groups.isEmpty() && result->groups.front().joint.isEmpty())
                text += QStringLiteral(" · ") + tr("No complete fixed-step route").toHtmlEscaped();
        }
        m_legend->setText(text);
        m_legend->setVisible(!text.isEmpty());
    }

    auto result = follows ? m_service->result() : nullptr;
    if (result && (!result->params.valid || !result->timingValid))
        result.reset();
    const bool outlinesChanged = m_outlineFollowsAnalysis != follows || m_outlineResult != result;
    m_outlineFollowsAnalysis = follows;
    m_outlineResult = std::move(result);
    return outlinesChanged;
}

QString ChartToleranceOverlay::legendText(const Config &config, const Display &display)
{
    if (!display.overlay)
        return {};

    const bool malody = config.ruleset == Ruleset::Malody;
    const bool ctb = !malody || config.control == Control::Ctb;
    const auto &layers = display.interval(config.ruleset);
    QStringList entries;
    const auto swatch = [&entries](const QString &symbol, const QColor &color, const QString &label) {
        entries.append(QStringLiteral("<span style=\"color:%1\">%2</span>&nbsp;%3")
                           .arg(color.name(), symbol, label.toHtmlEscaped()));
    };
    if (display.showsAp(config))
    {
        if (display.ap.band)
            swatch(QStringLiteral("■"), JointColor, tr("V2 · PE AP trend"));
        if (display.ap.anchors)
            swatch(QStringLiteral("━"), JointColor, tr("Best fixed-step anchors"));
        if (display.ap.common)
            swatch(QStringLiteral("━"), CatchOverlayGeometry::gradeColor(0), tr("Common Best position"));
        if (display.ap.center)
            swatch(QStringLiteral("┄"), JointColor, tr("Trend center"));
        if (display.ap.bottlenecks)
        {
            swatch(QStringLiteral("◇"), UnknownColor, tr("Narrow or point overlap"));
            swatch(QStringLiteral("↔"), PeColor, tr("Position switch required"));
            swatch(QStringLiteral("⧖"), UnknownColor, tr("Tight switch"));
            swatch(QStringLiteral("×"), ConflictColor, tr("Empty fixed step"));
            swatch(QStringLiteral("?"), UnknownColor, tr("Unresolved first contact"));
        }
        if (display.ap.switches)
            swatch(QStringLiteral("┆"), PeColor, tr("PE switch window"));
        if (display.ap.labels != SlackLabels::Off)
            entries.append(tr("Slack in real ms").toHtmlEscaped());
        if (entries.isEmpty())
            entries.append(tr("No overlay layers enabled").toHtmlEscaped());
        return entries.join(QStringLiteral(" · "));
    }
    if (layers.joint)
    {
        swatch(QStringLiteral("━"), JointColor, tr("First-contact range"));
        if (ctb && malody && !layers.grades)
            swatch(QStringLiteral("■"), JointColor, tr("CTB contact region (base Dash)"));
    }
    if (layers.grades && malody && ctb)
    {
        swatch(QStringLiteral("■"), CatchOverlayGeometry::gradeColor(0), tr("Best"));
        swatch(QStringLiteral("■"), CatchOverlayGeometry::gradeColor(1), tr("Cool+ only"));
        swatch(QStringLiteral("■"), CatchOverlayGeometry::gradeColor(2), tr("Good+ only (base Dash)"));
    }
    if (!ctb && layers.peSwitches)
        swatch(QStringLiteral("┆"), PeColor, tr("PE switch window"));
    if (layers.raw)
        swatch(QStringLiteral("□"), RawColor, tr("Raw range"));
    if (layers.rawBands && malody)
        swatch(QStringLiteral("■"), RawColor, tr("Raw grade contact bands"));
    if (layers.envelope && ctb)
        swatch(QStringLiteral("■"), EnvelopeColor, tr("Dash envelope"));
    if (layers.bottlenecks)
    {
        swatch(QStringLiteral("◇"), UnknownColor, tr("Tight or narrow"));
        if (ctb)
            swatch(QStringLiteral("△"), HyperColor, tr("Hyper required"));
        swatch(QStringLiteral("×"), ConflictColor, tr("Empty fixed step"));
        if (ctb)
            swatch(QStringLiteral("⊘"), ConflictColor, tr("Insufficient movement"));
        swatch(QStringLiteral("?"), UnknownColor, tr("Unresolved first contact"));
    }
    if (layers.labels != SlackLabels::Off)
        entries.append(tr("Slack in real ms").toHtmlEscaped());
    if (config.rain && malody && ctb)
        swatch(QStringLiteral("○"), RainColor, tr("Rain rewards"));

    if (entries.isEmpty())
        entries.append(tr("No overlay layers enabled").toHtmlEscaped());
    entries.prepend(QStringLiteral("<b>%1</b>").arg(tr("Catch overlay").toHtmlEscaped()));
    return entries.join(QStringLiteral(" · "));
}

ChartToleranceOverlay::GroupGeometry &ChartToleranceOverlay::geometry(const Result &result, int index)
{
    auto &cached = m_geometry[index];
    if (!cached)
    {
        const Group &group = result.groups[index];
        GroupGeometry item{};
        item.firstBeat = result.beatAtTime(group.firstMs);
        const auto &note = result.byIndex[group.noteIndices.front()];
        item.noteBeat = result.beatAtTime(note.noteMs);
        for (int grade = 0; grade < 3; ++grade)
        {
            const Interval band = result.params.bands[grade];
            if (!band.empty())
                item.rawBands[grade] = {result.beatAtTime(note.noteMs + band.lo), result.beatAtTime(note.noteMs + band.hi)};
        }
        cached = std::move(item);
    }
    return *cached;
}

void ChartToleranceOverlay::paintAp(QPainter &p, const QRectF &field, const QTransform &project,
                                   const Result &result, Interval visible, Interval local, bool markers)
{
    const auto &display = m_service->display();
    const auto &options = display.ap;
    const auto &groups = result.groups;
    if (groups.isEmpty())
        return;

    if (m_apSegments.size() != groups.size() || m_apMaxGap != options.maxGapMs || m_apSmoothing != options.smoothing)
    {
        m_apSegments.clear();
        m_apSegments.resize(groups.size());
        m_apMaxGap = options.maxGapMs;
        m_apSmoothing = options.smoothing;
    }
    const auto segment = [&](int index) -> const PeApGeometry::Segment & {
        auto &geometry = m_apSegments[index];
        if (!geometry)
            geometry = PeApGeometry::connect(result, index, m_apMaxGap, m_apSmoothing);
        return *geometry;
    };
    const auto inScope = [&](int i) {
        if (display.scope == Scope::Global || m_focus.contains(i))
            return true;
        if (display.scope == Scope::Selection)
            return false;
        if (!m_focus.isEmpty())
            return m_focus.contains(i - 1) || m_focus.contains(i + 1);
        return groups[i].firstMs >= local.lo && groups[i].firstMs <= local.hi;
    };

    const QColor base = m_canvas->palette().color(QPalette::Window).lightness() < 128
        ? JointColor : QColor("#007c89");
    const auto map = [&](double x, double beat) { return project.map(QPointF(x, beat)); };
    const auto rangeLine = [&](Interval bounds, double beat, QColor color, double width) {
        p.setPen(QPen(color, width, Qt::SolidLine, Qt::FlatCap));
        p.setBrush(Qt::NoBrush);
        const QPointF left = map(bounds.lo, beat);
        if (bounds.width() == 0)
            p.drawEllipse(left, 2.6, 2.6);
        else
            p.drawLine(left, map(bounds.hi, beat));
    };
    p.setOpacity(options.opacity / 100.0);
    auto first = std::lower_bound(groups.cbegin(), groups.cend(), visible.lo,
        [](const Group &group, double time) { return group.firstMs < time; });
    if (first != groups.cbegin())
        --first;
    const double rate = m_service->config().playbackRate();
    QPainterPath coverage, edges, center;
    struct Marker { QPointF at; Bottleneck kind; bool focused; };
    QVector<Marker> glyphs;
    QVector<SlackLabel> labels;
    const bool localTimeOnly = display.scope == Scope::Local && m_focus.isEmpty();
    const bool needsSegments = markers ? options.common || options.bottlenecks : options.band || options.center;
    const bool showUnselectedLabels = options.labels == SlackLabels::Visible
        && std::abs(project.m22()) >= MinLabelBeatHeight;
    const int markerDarken = m_canvas->palette().color(QPalette::Window).lightness() < 128 ? 100 : 170;
    for (int i = int(first - groups.cbegin()); i < groups.size(); ++i)
    {
        const auto &group = groups[i];
        const bool included = inScope(i);
        const bool selected = m_focus.contains(i);
        const bool connectNext = i + 1 < groups.size() && included && inScope(i + 1);
        const auto *next = needsSegments && connectNext ? &segment(i) : nullptr;
        const bool focusedTransition = selected || m_focus.contains(i - 1);

        // Exact switch timing has its own scope and survives gaps in the trend.
        const bool edgeInScope = display.scope == Scope::Selection ? focusedTransition : included || localTimeOnly;
        if (markers && i > 0 && edgeInScope)
        {
            const auto &edge = group.incoming;
            const auto slack = PeApGeometry::switchSlackMs(edge, rate);
            if (slack)
            {
                const auto destination = group.joint.front();
                const double lane = groups[i - 1].joint.front().hi < destination.lo ? destination.lo : destination.hi;
                const double stepBeat = result.beatAtTime(group.firstMs);
                const QPointF atStep = map(lane, stepBeat);
                auto clipped = edge.bestPeSwitchMs.intersect(visible);
                if (localTimeOnly)
                    clipped = clipped.intersect(local);
                if (options.switches && clipped.width() > 0)
                {
                    const auto start = map(lane, result.beatAtTime(clipped.lo));
                    const auto end = map(lane, result.beatAtTime(clipped.hi));
                    const auto color = PeColor.darker(markerDarken);
                    p.setPen(QPen(color, focusedTransition ? 1.75 : 1.25, Qt::DashLine));
                    p.drawLine(start, end);
                    p.setPen(QPen(color, 1.25));
                    p.setBrush(Qt::NoBrush);
                    if (clipped.lo == edge.bestPeSwitchMs.lo)
                        p.drawEllipse(start, 2, 2);
                    if (clipped.hi == edge.bestPeSwitchMs.hi)
                    {
                        if (edge.bestPeSwitchMs.hiOpen)
                            p.drawEllipse(end, 2, 2);
                        else
                            p.drawLine(end - QPointF(3, 0), end + QPointF(3, 0));
                    }
                }

                if (visible.contains(group.firstMs) && (!localTimeOnly || local.contains(group.firstMs)))
                {
                    if (options.bottlenecks && *slack <= options.lowSlackMs)
                        glyphs.append({atStep, Bottleneck::TightSwitch, focusedTransition});
                    if (options.labels != SlackLabels::Off && (focusedTransition || showUnselectedLabels))
                        labels.append({atStep, *slack, focusedTransition});
                }
            }
        }

        if (group.firstMs > visible.hi)
            break;
        if (!included)
            continue;
        if (!markers && next && next->connected)
        {
            if (options.band)
            {
                CatchOverlayGeometry::addCoverage(coverage, next->fill);
                edges.addPath(next->rails);
            }
            if (options.center)
                center.addPath(next->center);
        }
        if (markers && next && next->connected)
        {
            if (options.common && !next->common.empty())
                rangeLine(next->common, next->middleBeat, CatchOverlayGeometry::gradeColor(0), 1.5);
            const bool focusedPair = selected || m_focus.contains(i + 1);
            if (options.bottlenecks && next->needsSwitch)
            {
                const auto slack = PeApGeometry::switchSlackMs(groups[i + 1].incoming, rate);
                if (!slack || *slack > options.lowSlackMs)
                {
                    const auto at = map((next->samples.front().positions.lo + next->samples.back().positions.hi) / 2,
                                        next->middleBeat);
                    glyphs.append({at, Bottleneck::PositionSwitch, focusedPair});
                }
            }
            else if (options.bottlenecks && !next->common.empty() && next->common.width() <= 12)
                glyphs.append({map(next->common.hi, next->middleBeat), Bottleneck::Narrow, focusedPair});
        }
        if (group.firstMs < visible.lo)
            continue;
        const auto fixed = PeApGeometry::anchor(group);
        const double beat = result.beatAtTime(group.firstMs);
        if (markers)
        {
            if (options.bottlenecks && fixed.state != PeApGeometry::StepState::Available)
                glyphs.append({map(256, beat), fixed.state == PeApGeometry::StepState::Empty
                    ? Bottleneck::EmptyFixedStep : Bottleneck::Unknown, selected});
        }
        else
        {
            const bool prevConnected = options.band && i > 0 && inScope(i - 1) && segment(i - 1).connected;
            for (const auto interval : fixed.positions)
                if (options.anchors || (options.band && ((!prevConnected && (!next || !next->connected))
                    || interval.width() == 0 || selected)))
                    rangeLine(interval, beat, base, selected ? 2.2 : 1.25);
        }
    }
    if (!markers)
    {
        if (!coverage.isEmpty())
            p.fillPath(project.map(coverage), translucent(base, 63));
        if (!edges.isEmpty())
        {
            p.setPen(QPen(translucent(base, 155), 1, Qt::SolidLine, Qt::FlatCap));
            p.setBrush(Qt::NoBrush);
            p.drawPath(project.map(edges));
        }
        if (!center.isEmpty())
        {
            p.setPen(QPen(translucent(base, 220), 1, Qt::DashLine, Qt::FlatCap));
            p.setBrush(Qt::NoBrush);
            p.drawPath(project.map(center));
        }
    }
    else
    {
        const auto priority = [](Bottleneck kind) {
            switch (kind)
            {
                case Bottleneck::EmptyFixedStep: return 0;
                case Bottleneck::Unknown: return 1;
                case Bottleneck::TightSwitch: return 2;
                case Bottleneck::Narrow: return 3;
                default: return 4;
            }
        };
        std::stable_sort(glyphs.begin(), glyphs.end(), [&](const Marker &a, const Marker &b) {
            return a.kind == b.kind ? a.focused && !b.focused : priority(a.kind) < priority(b.kind);
        });
        QRegion occupied;
        for (const auto &glyph : std::as_const(glyphs))
        {
            if (glyph.at.y() < field.top() || glyph.at.y() > field.bottom())
                continue;
            const double x = std::clamp(glyph.at.x(), field.left() + 6, std::max(field.left() + 6, field.right() - 6));
            const QPointF at(x, glyph.at.y());
            const QRect bounds = QRectF(at - QPointF(8, 8), QSizeF(16, 16)).toAlignedRect();
            if (occupied.intersects(bounds))
                continue;
            occupied += bounds;
            drawMarker(p, at, glyph.kind, markerDarken);
        }
        if (!labels.isEmpty())
            drawSlackLabels(p, field, m_canvas->palette(), labels, tr("%1 ms"), occupied);
    }
}

void ChartToleranceOverlay::paint(QPainter &p, const QRectF &field, const QSet<int> &selection, bool markers)
{
    if (!m_service || !m_service->display().overlay || !m_service->display().hasOverlayLayers(m_service->config()))
        return;
    const auto result = m_service->result();
    const auto &display = m_service->display();
    const auto &layers = display.interval(m_service->config().ruleset);
    p.save();
    p.setClipRect(field, Qt::IntersectClip);
    p.setOpacity(layers.opacity / 100.0);
    if (!result || !result->params.valid || !result->timingValid)
    {
        if (markers)
        {
            p.setPen(m_canvas->palette().color(QPalette::WindowText));
            p.drawText(field.adjusted(8, 8, -8, 0), Qt::AlignTop | Qt::AlignLeft,
                result ? statusText(*result) : tr("Catch analysis pending"));
        }
        p.restore();
        return;
    }

    const auto &groups = result->groups;
    const bool fresh = result != m_geometryResult;
    if (fresh)
    {
        m_geometryResult = result;
        m_geometry.clear();
        m_geometry.resize(groups.size());
        m_apSegments.clear();
        m_hasHyper = std::any_of(groups.cbegin(), groups.cend(), [](const Group &group) {
            return group.hyper.enabled() || group.hyperAmbiguous;
        });
    }
    if (fresh || m_selection != selection)
    {
        m_selection = selection;
        m_focus.clear();
        for (int index : selection)
            if (index >= 0 && index < result->byIndex.size() && result->byIndex[index].group >= 0)
                m_focus.insert(result->byIndex[index].group);
    }

    const bool malody = result->config.ruleset == Ruleset::Malody;
    const bool ctb = !malody || result->config.control == Control::Ctb;
    const double rate = m_service->config().playbackRate();
    const double y0 = m_canvas->chartBeatToY(0);
    const double beatScale = m_canvas->chartBeatToY(1) - y0;
    const QTransform project(field.width() / 512, 0, 0, beatScale, field.left(), y0);
    const auto x = [&](double lane) { return field.left() + field.width() * lane / 512.0; };
    const auto y = [&](double beat) { return y0 + beatScale * beat; };
    const auto timeY = [&](double ms) { return y(result->beatAtTime(ms)); };
    const double topBeat = m_canvas->chartYToBeat(field.top());
    const double bottomBeat = m_canvas->chartYToBeat(field.bottom());
    const Interval visible{result->timeAtBeat(std::min(topBeat, bottomBeat)),
                           result->timeAtBeat(std::max(topBeat, bottomBeat))};
    const bool localTimeOnly = display.scope == Scope::Local && m_focus.isEmpty();
    const double playBeat = result->beatAtTime(m_canvas->currentPlayTime());
    const Interval local{result->timeAtBeat(playBeat - 8), result->timeAtBeat(playBeat + 8)};
    if (display.showsAp(result->config))
    {
        paintAp(p, field, project, *result, visible, local, markers);
        p.restore();
        return;
    }
    const auto included = [&](int index) {
        if (display.scope == Scope::Global || m_focus.contains(index))
            return true;
        if (display.scope == Scope::Selection)
            return false;
        if (m_focus.isEmpty())
            return local.contains(groups[index].firstMs);
        return m_focus.contains(index - 1) || m_focus.contains(index + 1);
    };

    std::array<PaintBand, 3> grades;
    std::array<QPainterPath, 3> rawBands;
    PaintBand effective, envelope;
    QVector<SlackLabel> labels;
    const auto &bands = result->params.bands;
    const double tail = std::max({bands[0].width(), bands[1].empty() ? 0 : bands[1].hi - bands[0].lo,
                                  bands[2].empty() ? 0 : bands[2].hi - bands[0].lo});
    auto start = std::lower_bound(groups.cbegin(), groups.cend(), visible.lo - tail,
        [](const Group &group, double time) { return group.firstMs < time; });
    if (start != groups.cbegin())
        --start;

    const bool graded = ctb && malody && layers.grades;
    for (int i = int(start - groups.cbegin()); i < groups.size(); ++i)
    {
        const Group &group = groups[i];
        const bool focused = m_focus.contains(i);
        const bool focusedTransition = focused || m_focus.contains(i - 1);
        auto kind = CatchOverlayGeometry::bottleneck(*result, i, rate, layers.lowSlackMs, m_hasHyper);
        if (kind == Bottleneck::None && focused && group.joint.isEmpty())
            kind = Bottleneck::Unknown;
        const bool anyBottleneck = kind != Bottleneck::None;
        const bool inScope = included(i) && (!layers.tightOnly || anyBottleneck);
        const double opacity = layers.opacity / 100.0 * (m_focus.isEmpty() || focusedTransition ? 1.0 : .66);
        if (markers && !ctb && layers.peSwitches && (inScope || (localTimeOnly && !layers.tightOnly)) && i > 0)
        {
            const auto &switchTime = group.incoming.peSwitchMs;
            auto clipped = switchTime.intersect(visible);
            if (localTimeOnly)
                clipped = clipped.intersect(local);
            if (clipped.width() > 0)
            {
                const auto source = groups[i - 1].joint.front();
                const auto dest = group.joint.front();
                const double side = x(source.hi < dest.lo ? dest.lo : dest.hi);
                const double startY = timeY(clipped.lo);
                const double endY = timeY(clipped.hi);
                p.setOpacity(opacity);
                p.setPen(QPen(PeColor, focusedTransition ? 2 : 1, Qt::DashLine));
                p.drawLine(QPointF(side, startY), QPointF(side, endY));
                p.setPen(QPen(PeColor, 1));
                if (clipped.lo == switchTime.lo)
                    p.drawLine(QPointF(side - 3, startY), QPointF(side + 3, startY));
                if (clipped.hi == switchTime.hi)
                    p.drawLine(QPointF(side - 3, endY), QPointF(side + 3, endY));
            }
        }
        if (group.firstMs > visible.hi)
            break;
        if (!inScope)
            continue;

        auto &geo = geometry(*result, i);
        if (!markers)
        {
            if (layers.envelope && ctb && i + 1 < groups.size())
            {
                if (!geo.envelope)
                    geo.envelope = CatchOverlayGeometry::envelope(*result, i);
                if (geo.envelope->beats.width() * std::abs(beatScale) >= 2)
                    envelope.append(*geo.envelope);
            }
            if (layers.rawBands && malody)
                for (int index : group.noteIndices)
                {
                    if (display.scope == Scope::Selection && !selection.contains(index))
                        continue;
                    const auto lane = result->byIndex[index].raw;
                    if (lane.width() <= 0)
                        continue;
                    for (int grade = 0; grade < 3; ++grade)
                    {
                        const auto time = geo.rawBands[grade];
                        if (time.width() * std::abs(beatScale) >= MinRawBandHeight)
                        {
                            rawBands[grade].setFillRule(Qt::WindingFill);
                            rawBands[grade].addRect(QRectF(QPointF(lane.lo, time.lo), QPointF(lane.hi, time.hi)));
                        }
                    }
                }
            if (graded)
            {
                if (!geo.graded)
                {
                    geo.graded.emplace();
                    for (int grade = 0; grade < 3; ++grade)
                        (*geo.graded)[grade] = CatchOverlayGeometry::contactBand(*result, group.graded[grade],
                            grade == 0 ? nullptr : &group.graded[grade - 1]);
                }
                for (int grade = 0; grade < 3; ++grade)
                {
                    const Shape &shape = (*geo.graded)[grade];
                    if (focused || shape.beats.width() * std::abs(beatScale) >= 3)
                        grades[grade].append(shape);
                }
            }
            else if (ctb && malody && layers.joint)
            {
                if (!geo.effective)
                    geo.effective = CatchOverlayGeometry::contactBand(*result, group.graded[static_cast<int>(result->config.target)]);
                if (focused || geo.effective->beats.width() * std::abs(beatScale) >= 2)
                    effective.append(*geo.effective);
            }
            continue;
        }

        p.setOpacity(opacity);
        const double stepY = y(geo.firstBeat);
        if (layers.raw)
        {
            p.setPen(QPen(RawColor, 1, Qt::SolidLine, Qt::FlatCap));
            for (int index : group.noteIndices)
            {
                if (display.scope == Scope::Selection && !selection.contains(index))
                    continue;
                const auto range = result->byIndex[index].raw;
                if (range.empty())
                    continue;
                const QPointF start(x(range.lo), y(geo.noteBeat));
                if (range.width() == 0)
                    p.drawEllipse(start, 2.5, 2.5);
                else
                    p.drawLine(start, QPointF(x(range.hi), start.y()));
            }
        }
        if (layers.joint)
        {
            p.setPen(QPen(JointColor, focused ? 2.4 : 1.4, Qt::SolidLine, Qt::FlatCap));
            p.setBrush(Qt::NoBrush);
            for (const Interval range : group.joint)
            {
                if (range.width() == 0)
                    p.drawEllipse(QPointF(x(range.lo), stepY), 2.5, 2.5);
                else
                    p.drawLine(QPointF(x(range.lo), stepY), QPointF(x(range.hi), stepY));
            }
        }
        const auto &note = result->byIndex[group.noteIndices.front()];
        const auto range = group.joint.isEmpty() ? note.raw : group.joint.front();
        const double anchor = x(range.empty() ? 256 : range.hi) + 6;
        if (layers.bottlenecks && anyBottleneck)
            drawMarker(p, QPointF(std::clamp(anchor, field.left() + 6,
                std::max(field.left() + 6, field.right() - 6)), stepY), kind);

        const auto &edge = group.incoming;
        const bool labelsVisible = layers.labels != SlackLabels::Off
            && (focusedTransition || (layers.labels == SlackLabels::Visible && std::abs(beatScale) >= MinLabelBeatHeight));
        if (labelsVisible && edge.slackMs && !edge.conservative && edge.movement != Movement::SharedStep
            && stepY >= field.top() && stepY <= field.bottom())
            labels.append({QPointF(anchor + (anyBottleneck ? 1 : 0), stepY), *edge.slackMs / rate, focusedTransition});
    }

    p.setOpacity(layers.opacity / 100.0);
    if (!markers)
    {
        for (int index = 0; index < 3; ++index)
            if (!rawBands[index].isEmpty())
                p.fillPath(project.map(rawBands[index]), translucent(CatchOverlayGeometry::gradeColor(index), 27));
        envelope.draw(p, project, EnvelopeColor, false);
        effective.draw(p, project, translucent(JointColor, 46), true);
        for (int index = 2; index >= 0; --index)
            grades[index].draw(p, project, translucent(CatchOverlayGeometry::gradeColor(index), 48), true);
    }
    else if (!labels.isEmpty())
        drawSlackLabels(p, field, m_canvas->palette(), labels, tr("%1 ms"));

    // Rain remains a separate mixed preview layer.
    p.setOpacity(layers.opacity / 100.0);
    if (!markers && result->rainSolved && display.scope == Scope::Global && !layers.tightOnly)
    {
        const auto &route = result->rainRoute;
        auto next = std::lower_bound(route.cbegin(), route.cend(), visible.lo,
            [](const RoutePoint &point, double time) { return point.timeMs < time; });
        if (next != route.cbegin() && next != route.cend())
            --next;
        p.setPen(QPen(RainColor, 1.25));
        for (; next != route.cend() && next->timeMs <= visible.hi; ++next)
        {
            const auto end = next + 1;
            if (end == route.cend() || end->timeMs <= next->timeMs)
                continue;
            const auto segment = Interval{next->timeMs, end->timeMs}.intersect(visible);
            if (segment.empty())
                continue;
            const auto at = [&](double ms) {
                const double progress = (ms - next->timeMs) / (end->timeMs - next->timeMs);
                return QPointF(x(next->x + (end->x - next->x) * progress), timeY(ms));
            };
            auto bpm = std::upper_bound(result->timing.cbegin(), result->timing.cend(), segment.lo,
                [](double time, const auto &entry) { return time < entry.accumulatedMs; });
            QPointF a = at(segment.lo);
            for (; bpm != result->timing.cend() && bpm->accumulatedMs < segment.hi; ++bpm)
            {
                const QPointF b = at(bpm->accumulatedMs);
                p.drawLine(a, b);
                a = b;
            }
            p.drawLine(a, at(segment.hi));
        }
    }
    if (markers && result->rainSolved && !layers.tightOnly)
    {
        auto reward = std::lower_bound(result->rewards.cbegin(), result->rewards.cend(), visible.lo,
            [](const Reward &entry, double time) { return entry.timeMs < time; });
        for (; reward != result->rewards.cend() && reward->timeMs <= visible.hi; ++reward)
        {
            if (display.scope == Scope::Selection && !selection.contains(reward->rainIndex))
                continue;
            if (display.scope == Scope::Local && !selection.contains(reward->rainIndex) && !local.contains(reward->timeMs))
                continue;
            p.setPen(QPen(reward->collected ? RainColor : RawColor, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(QPointF(x(reward->x), y(reward->beat)), reward->collected ? 4 : 2.5, reward->collected ? 4 : 2.5);
        }
    }
    p.restore();
}

