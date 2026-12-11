#include "NoteInspector.h"
#include "analysis/catch/CatchAnalysisService.h"
#include "ui/CustomWidgets/ChartCanvas/CatchOverlayGeometry.h"
#include "ui/CustomWidgets/ChartCanvas/PeApGeometry.h"

#include "controller/ChartController.h"
#include "controller/SelectionController.h"
#include "model/BeatPosition.h"
#include "model/Chart.h"

#include <QComboBox>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalBlocker>
#include <QStringList>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace CceReviewUi
{
namespace
{
QString typeName(NoteType type)
{
    switch (type)
    {
        case NoteType::NORMAL:
            return QObject::tr("Normal");
        case NoteType::RAIN:
            return QObject::tr("Rain");
        case NoteType::SOUND:
            return QObject::tr("Sound");
    }
    return QObject::tr("Unknown");
}

bool parseBeatTriplet(const QString &text, int *whole, int *numerator, int *denominator)
{
    static const QRegularExpression expression(QStringLiteral("^\\s*(-?\\d+)\\s*:\\s*(-?\\d+)\\s*/\\s*(-?\\d+)\\s*$"));
    const auto match = expression.match(text);
    if (!match.hasMatch())
        return false;
    bool wholeOk = false;
    bool numeratorOk = false;
    bool denominatorOk = false;
    *whole = match.captured(1).toInt(&wholeOk);
    *numerator = match.captured(2).toInt(&numeratorOk);
    *denominator = match.captured(3).toInt(&denominatorOk);
    return wholeOk && numeratorOk && denominatorOk && *numerator >= 0 && *denominator > 0;
}

QString beatText(int whole, int numerator, int denominator)
{
    return QStringLiteral("%1:%2/%3").arg(whole).arg(numerator).arg(denominator);
}

QString aggregate(const QVector<QString> &values)
{
    if (values.isEmpty())
        return {};
    const QString first = values.first();
    for (const QString &value : values)
    {
        if (value != first)
            return QObject::tr("Mixed");
    }
    return first;
}

bool anyType(const QVector<Note> &notes, NoteType type)
{
    return std::any_of(notes.cbegin(), notes.cend(), [type](const Note &note) {
        return note.type == type;
    });
}

QString pairValues(const QVector<QPair<Note, Note>> &pairs, bool before,
                   const std::function<QString(const Note &)> &valueForNote)
{
    QStringList values;
    values.reserve(pairs.size());
    for (const auto &pair : pairs)
        values.append(valueForNote(before ? pair.first : pair.second));
    return values.join(QStringLiteral(", "));
}
using CatchAnalysis::Interval;

QString rangeText(Interval range, double scale = 1, bool endpoints = false)
{
    if (range.empty())
        return QStringLiteral("—");
    if (range.lo == range.hi)
        return QString::number(range.lo / scale, 'f', 1);
    if (endpoints)
        return QStringLiteral("%1%2, %3%4").arg(range.loOpen ? QLatin1Char('(') : QLatin1Char('['))
            .arg(range.lo / scale, 0, 'f', 1).arg(range.hi / scale, 0, 'f', 1)
            .arg(range.hiOpen ? QLatin1Char(')') : QLatin1Char(']'));
    return QStringLiteral("%1–%2").arg(range.lo / scale, 0, 'f', 1).arg(range.hi / scale, 0, 'f', 1);
}

QLabel *wrappedLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    // The sidebar determines the width, including for localized labels and disjoint intervals.
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    label->setWordWrap(true);
    return label;
}

QGridLayout *analysisSection(QVBoxLayout *layout, const QString &title)
{
    auto *parent = layout->parentWidget();
    auto *heading = wrappedLabel(title, parent);
    QFont font = heading->font();
    font.setBold(true);
    heading->setFont(font);
    layout->addWidget(heading);
    auto *rows = new QGridLayout;
    rows->setHorizontalSpacing(8);
    rows->setVerticalSpacing(2);
    rows->setColumnStretch(0, 4);
    rows->setColumnStretch(1, 5);
    layout->addLayout(rows);
    return rows;
}

QLabel *analysisRow(QGridLayout *rows, QWidget *parent, const QString &key, const QString &value,
                   const QColor &color = {})
{
    auto *label = wrappedLabel(key, parent);
    auto *number = wrappedLabel(value, parent);
    number->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    const int row = rows->rowCount();
    if (color.isValid())
    {
        auto *keyWidget = new QWidget(parent);
        auto *keyLayout = new QHBoxLayout(keyWidget);
        keyLayout->setContentsMargins(0, 0, 0, 0);
        keyLayout->setSpacing(4);
        auto *swatch = new QWidget(keyWidget);
        swatch->setFixedSize(7, 9);
        swatch->setStyleSheet(QStringLiteral("background-color: %1; border-radius: 2px;").arg(color.name()));
        keyLayout->addWidget(swatch);
        keyLayout->addWidget(label, 1);
        rows->addWidget(keyWidget, row, 0);
    }
    else
        rows->addWidget(label, row, 0);
    rows->addWidget(number, row, 1);
    return number;
}
} // namespace

NoteInspector::NoteInspector(ChartController *chartController, SelectionController *selectionController,
                             QWidget *parent)
    : QGroupBox(tr("Note Properties"), parent), m_chartController(chartController), m_selectionController(selectionController)
{
    setObjectName(QStringLiteral("reviewNoteInspector"));
    buildUi();
    if (m_selectionController)
        connect(m_selectionController, &SelectionController::selectionChanged, this, &NoteInspector::refresh);
    if (m_chartController)
    {
        connect(m_chartController, &ChartController::chartChangeCommitted, this, [this](const ChartChange &) {
            if (comparisonMode())
                clearComparison();
            else
                refresh();
        });
        connect(m_chartController, &ChartController::chartLoaded, this, [this] {
            clearComparison();
            refresh();
        });
    }
    refresh();
}

void NoteInspector::changeEvent(QEvent *event)
{
    QGroupBox::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
    {
        setTitle(tr("Note Properties"));
        retranslateCatchScope();
        refreshCatchAnalysis();
    }
}

void NoteInspector::setCatchAnalysisService(CatchAnalysis::Service *service)
{
    m_catchService = service;
    m_catchScopeRow = new QWidget(this);
    auto *scopeLayout = new QHBoxLayout(m_catchScopeRow);
    scopeLayout->setContentsMargins(0, 0, 0, 0);
    m_catchScopeLabel = new QLabel(m_catchScopeRow);
    m_catchScope = new QComboBox(m_catchScopeRow);
    m_catchScope->setObjectName(QStringLiteral("catchOverlayScope"));
    m_catchScopeLabel->setBuddy(m_catchScope);
    scopeLayout->addWidget(m_catchScopeLabel);
    scopeLayout->addWidget(m_catchScope, 1);
    layout()->addWidget(m_catchScopeRow);
    retranslateCatchScope();
    connect(m_catchScope, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (!m_catchService || index < 0)
            return;
        auto display = m_catchService->display();
        display.scope = static_cast<CatchAnalysis::Scope>(index);
        m_catchService->setOptions(m_catchService->config(), display);
    });

    m_catchAnalysis = new QLabel(this);
    m_catchAnalysis->setObjectName(QStringLiteral("catchAnalysisNoteSummary"));
    m_catchAnalysis->setTextFormat(Qt::PlainText);
    m_catchAnalysis->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_catchAnalysis->setWordWrap(true);
    layout()->addWidget(m_catchAnalysis);

    m_catchToggle = new QToolButton(this);
    m_catchToggle->setObjectName(QStringLiteral("catchAnalysisToggle"));
    m_catchToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_catchToggle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_catchToggle->setCheckable(true);
    m_catchToggle->setChecked(true);
    m_catchToggle->setArrowType(Qt::DownArrow);
    layout()->addWidget(m_catchToggle);
    m_catchDetails = new QWidget(this);
    m_catchDetails->setObjectName(QStringLiteral("catchAnalysisDetails"));
    auto detailsPolicy = QSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailsPolicy.setHeightForWidth(true);
    m_catchDetails->setSizePolicy(detailsPolicy);
    m_catchRows = new QVBoxLayout(m_catchDetails);
    m_catchRows->setContentsMargins(0, 0, 0, 0);
    layout()->addWidget(m_catchDetails);
    connect(m_catchToggle, &QToolButton::toggled, this, [this](bool expanded) {
        m_catchToggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        refreshCatchAnalysis();
    });
    retranslateCatchScope();
    connect(service, &CatchAnalysis::Service::changed, this, &NoteInspector::refreshCatchAnalysis);
    refreshCatchAnalysis();
}

void NoteInspector::retranslateCatchScope()
{
    if (!m_catchScope)
        return;
    const QSignalBlocker block(m_catchScope);
    m_catchScopeLabel->setText(QObject::tr("Overlay scope"));
    m_catchScope->clear();
    m_catchScope->addItems(CatchAnalysis::scopeLabels());
    if (m_catchToggle)
        m_catchToggle->setText(tr("Catch analysis"));
}

void NoteInspector::showEvent(QShowEvent *event)
{
    QGroupBox::showEvent(event);
    refreshCatchAnalysis();
}

void NoteInspector::hideEvent(QHideEvent *event)
{
    QGroupBox::hideEvent(event);
    if (m_catchService)
        m_catchService->setConsumer(CatchAnalysis::Service::Consumer::Inspector, false);
}

void NoteInspector::refreshCatchAnalysis()
{
    if (!m_catchService)
        return;
    const auto selected = m_selectionController ? m_selectionController->selectedIndices() : QSet<int>{};
    const auto &display = m_catchService->display();
    const bool liveChart = !comparisonMode() && !m_displayNotes;
    const bool analyzeSelection = liveChart && (display.overlay || display.inspector) && !selected.isEmpty();
    m_catchService->setConsumer(CatchAnalysis::Service::Consumer::Inspector, analyzeSelection && isVisible());

    const bool showOverlayHelp = liveChart && display.overlay;
    m_catchScopeRow->setVisible(showOverlayHelp);
    if (showOverlayHelp)
    {
        const QSignalBlocker block(m_catchScope);
        m_catchScope->setCurrentIndex(int(display.scope));
        m_catchScope->setToolTip(CatchAnalysis::scopeHelp(display.scope));
    }
    const auto result = analyzeSelection ? m_catchService->result() : CatchAnalysis::ResultPtr{};
    const bool available = result && result->params.valid && result->timingValid;
    m_catchToggle->setVisible(available);
    const bool expanded = available && m_catchToggle->isChecked();
    m_catchDetails->setVisible(expanded);
    m_catchAnalysis->setVisible(!available && (analyzeSelection || showOverlayHelp));
    if (expanded)
        showCatchDetails(*result, selected, m_catchService->config().playbackRate());
    else if (analyzeSelection && !available)
        m_catchAnalysis->setText(result ? CatchAnalysis::statusText(*result) : tr("Catch analysis pending"));
    else if (showOverlayHelp)
        m_catchAnalysis->setText(display.scope == CatchAnalysis::Scope::Selection
            ? CatchAnalysis::scopeHelp(display.scope) : tr("Select a note to see its catch analysis."));
}

void NoteInspector::showCatchDetails(const CatchAnalysis::Result &result, const QSet<int> &selection, double rate)
{
    using namespace CatchAnalysis;
    // Replace the one content widget so sections, rows and their layouts are released together.
    delete m_catchDetails->findChild<QWidget *>(QStringLiteral("catchAnalysisContent"), Qt::FindDirectChildrenOnly);
    auto *content = new QWidget(m_catchDetails);
    content->setObjectName(QStringLiteral("catchAnalysisContent"));
    auto *sections = new QVBoxLayout(content);
    sections->setContentsMargins(0, 0, 0, 0);
    m_catchRows->addWidget(content);

    const auto row = [content](QGridLayout *layout, const QString &key, const QString &value) {
        return analysisRow(layout, content, key, value);
    };
    const bool malody = result.config.ruleset == Ruleset::Malody;
    auto *configuration = analysisSection(sections, tr("Current configuration"));
    row(configuration, tr("Model"), statusText(result));
    const auto &config = m_catchService->config();
    QString mod = tr("Normal");
    if (malody && config.malodyMod == MalodyMod::PlusDash)
        mod = QStringLiteral("+Dash");
    else if (malody && config.malodyMod == MalodyMod::PlusRush)
        mod = QStringLiteral("+Rush");
    else if (!malody && config.osuMod == OsuMod::Easy)
        mod = QStringLiteral("+EZ");
    else if (!malody && config.osuMod == OsuMod::HardRockCs)
        mod = QObject::tr("+HR (CS only)");
    row(configuration, tr("Playback"), QStringLiteral("×%1").arg(rate));
    row(configuration, tr("Mod"), mod);
    if (malody)
    {
        row(configuration, tr("Malody Speed"), QString::number(result.params.speed));
        const QString judge = QString(QChar(QLatin1Char('A').unicode() + int(config.judge)));
        row(configuration, tr("Judge"), config.pro ? judge + QStringLiteral(" · Pro") : judge);
    }
    row(configuration, tr("Catcher width"), QString::number(result.params.width, 'f', 1));

    const int index = *selection.cbegin();
    if (selection.size() != 1 || index < 0 || index >= result.byIndex.size() || result.byIndex[index].group < 0)
    {
        auto *stats = analysisSection(sections, tr("Selection statistics"));
        QSet<int> steps;
        int notes = 0, hyper = 0, empty = 0, unknown = 0, rewards = 0, collected = 0;
        std::optional<double> minimumSlack;
        for (int selected : selection)
        {
            if (selected < 0 || selected >= result.byIndex.size())
                continue;
            const auto &note = result.byIndex[selected];
            if (note.group < 0)
                continue;
            ++notes;
            hyper += note.hyper.enabled();
            steps.insert(note.group);
        }
        for (int step : steps)
        {
            const auto &group = result.groups[step];
            const auto &edge = group.incoming;
            empty += group.joint.isEmpty();
            unknown += step > 0 && (edge.movement == Movement::Unknown || edge.conservative);
            if (edge.slackMs && !edge.conservative && edge.movement != Movement::SharedStep)
                minimumSlack = std::min(minimumSlack.value_or(*edge.slackMs), *edge.slackMs);
        }
        row(stats, tr("Normal notes"), QString::number(notes))->setObjectName(QStringLiteral("catchSelectionCount"));
        row(stats, tr("Judgement steps"), QString::number(steps.size()));
        row(stats, tr("Empty fixed-step ranges"), QString::number(empty));
        row(stats, tr("Unknown transitions"), QString::number(unknown));
        row(stats, tr("Hyper activations"), QString::number(hyper));
        row(stats, tr("Minimum incoming slack (real ms)"),
            minimumSlack ? QString::number(*minimumSlack / rate, 'f', 1) : QStringLiteral("—"));
        if (result.config.rain)
        {
            for (const auto &reward : result.rewards)
            {
                if (!selection.contains(reward.rainIndex))
                    continue;
                ++rewards;
                collected += reward.collected;
            }
            if (rewards)
            {
                row(stats, tr("Rain rewards"), QString::number(rewards));
                row(stats, tr("Collected on modeled path"), result.rainSolved
                    ? QString::number(collected) : tr("Unknown"));
            }
        }
        content->show();
        return;
    }

    const auto &note = result.byIndex[index];
    const auto &group = result.groups[note.group];
    const bool pe = malody && result.config.control == Control::Pe;
    const auto formatPositions = [](const QVector<Interval> &positions) {
        QStringList ranges;
        for (const Interval interval : positions)
            ranges.append(rangeText(interval));
        return ranges.isEmpty() ? QStringLiteral("—") : ranges.join(QStringLiteral(" ∪ "));
    };
    auto *ranges = analysisSection(sections, tr("Judgement ranges"));
    row(ranges, tr("Raw X"), rangeText(note.raw));
    if (malody && result.config.control == Control::Ctb)
        row(ranges, tr("Ordered CTB X"), rangeText(group.graded[static_cast<int>(result.config.target)].positions));
    QStringList joint;
    for (const Interval interval : group.joint)
        joint.append(rangeText(interval));
    row(ranges, tr("Joint fixed-step X"), joint.isEmpty() ? tr("Empty") : joint.join(QStringLiteral(" ∪ ")));
    if (group.hyperAmbiguous)
        row(ranges, tr("Hyper state"), tr("Conservative"));
    if (group.noteIndices.size() > 1)
        row(ranges, tr("Notes at this step"), QString::number(group.noteIndices.size()));
    if (note.hyper.enabled() && !note.raw.empty())
    {
        row(ranges, tr("Hyper target X"), QString::number(note.hyper.targetX, 'f', 1));
        const Interval multiplier = malody ? Interval{note.hyper.multiplier, note.hyper.multiplier}
            : Interval{note.hyper.multiplierAt(std::clamp(note.hyper.targetX, note.raw.lo, note.raw.hi)),
                       std::max(note.hyper.multiplierAt(note.raw.lo), note.hyper.multiplierAt(note.raw.hi))};
        row(ranges, tr("Hyper multiplier"), QStringLiteral("×%1").arg(rangeText(multiplier)));
    }

    if (pe)
    {
        auto *ap = analysisSection(sections, tr("Best / AP"));
        const auto fixed = PeApGeometry::anchor(group);
        row(ap, tr("Best fixed-step X"), formatPositions(fixed.positions));
        if (fixed.state != PeApGeometry::StepState::Available)
            row(ap, tr("Step status"), fixed.state == PeApGeometry::StepState::Empty ? tr("Empty") : tr("Unknown"));
        else if (group.joint.isEmpty())
            row(ap, tr("Step status"), tr("Local fixed-step range"));
    }
    else if (malody)
    {
        auto *ap = analysisSection(sections, tr("Best / AP"));
        row(ap, tr("Best ordered X (base Dash)"), rangeText(group.graded.front().positions));
    }

    const std::array<QString, 3> gradeNames{tr("Best"), tr("Cool"), tr("Good")};
    const auto addBands = [&](QGridLayout *rows, QWidget *parent, double scale) {
        for (int grade = 0; grade < 3; ++grade)
        {
            auto band = result.params.bands[grade];
            if (grade > 0)
                band.loOpen = true;
            const QString value = band.empty() ? QStringLiteral("—")
                : QStringLiteral("%1 · %2").arg(rangeText(band, scale, true)).arg(band.width() / scale, 0, 'f', 1);
            analysisRow(rows, parent, gradeNames[grade], value, CatchOverlayGeometry::gradeColor(grade));
        }
    };
    if (malody)
        addBands(analysisSection(sections, tr("Grades · window and duration (real ms)")), content, rate);

    const Transition *previous = note.group > 0 ? &group.incoming : nullptr;
    const Transition *next = note.group + 1 < result.groups.size() ? &result.groups[note.group + 1].incoming : nullptr;
    const auto addTransition = [&](const QString &title, const Transition *edge, int adjacentGroup) {
        auto *rows = analysisSection(sections, title);
        if (!edge)
        {
            row(rows, tr("Movement"), QStringLiteral("—"));
            return;
        }
        row(rows, tr("Movement"), movementText(edge->movement));
        if (pe)
        {
            const auto here = PeApGeometry::anchor(group);
            const auto adjacent = PeApGeometry::anchor(result.groups[adjacentGroup]);
            if (here.state == PeApGeometry::StepState::Available && adjacent.state == PeApGeometry::StepState::Available)
            {
                const auto common = PeApGeometry::commonPositions(here, adjacent);
                if (common.isEmpty())
                    row(rows, tr("Fixed-step position"), tr("Switch required"));
                else
                {
                    double width = 0;
                    for (const Interval interval : common)
                        width += interval.width();
                    row(rows, tr("Common Best X"), formatPositions(common));
                    row(rows, tr("Common Best width"), QString::number(width, 'f', 1));
                }
            }
        }
        if (edge->slackMs && !edge->conservative && edge->movement != Movement::SharedStep)
            row(rows, tr("Slack (real ms)"), QString::number(*edge->slackMs / rate, 'f', 1))
                ->setObjectName(QStringLiteral("catchOperationSlack"));
        else if (edge->windowUpperSlackMs && edge->movement != Movement::SharedStep)
            row(rows, tr("Window upper bound (real ms)"), QString::number(*edge->windowUpperSlackMs / rate, 'f', 1));
        if (edge->conservative)
            row(rows, tr("Confidence"), tr("Conservative"));
    };
    addTransition(tr("Previous → Current"), previous, note.group - 1);
    addTransition(tr("Current → Next"), next, note.group + 1);

    auto *toggle = new QToolButton(content);
    toggle->setObjectName(QStringLiteral("catchAnalysisTimingToggle"));
    toggle->setText(tr("Chart times"));
    toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggle->setCheckable(true);
    toggle->setChecked(m_catchTimingExpanded);
    toggle->setArrowType(m_catchTimingExpanded ? Qt::DownArrow : Qt::RightArrow);
    sections->addWidget(toggle);
    auto *timing = new QWidget(content);
    timing->setObjectName(QStringLiteral("catchAnalysisTimingDetails"));
    auto *timingSections = new QVBoxLayout(timing);
    timingSections->setContentsMargins(0, 0, 0, 0);
    auto *absolute = analysisSection(timingSections, tr("Absolute time (chart ms)"));
    analysisRow(absolute, timing, tr("Note time"), QString::number(note.noteMs, 'f', 1));
    const auto addSwitch = [&](const QString &title, const Transition *edge) {
        if (!edge || edge->peSwitchMs.empty())
            return;
        Interval interval = edge->peSwitchMs;
        interval.loOpen = true;
        interval.hiOpen = edge->peSwitchEndOpen;
        analysisRow(absolute, timing, title, rangeText(interval, 1, true));
    };
    addSwitch(tr("Previous PE switch"), previous);
    addSwitch(tr("Next PE switch"), next);
    if (malody && rate != 1)
        addBands(analysisSection(timingSections, tr("Grades · window and duration (chart ms)")), timing, 1);
    sections->addWidget(timing);
    timing->setVisible(m_catchTimingExpanded);
    connect(toggle, &QToolButton::toggled, timing, [this, toggle, timing](bool expanded) {
        m_catchTimingExpanded = expanded;
        toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        timing->setVisible(expanded);
    });
    content->show();
}

void NoteInspector::buildUi()
{
    auto *layout = new QVBoxLayout(this);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_typeValue = new QLabel(this);
    m_typeValue->setObjectName(QStringLiteral("reviewNoteTypeValue"));
    form->addRow(tr("Type:"), m_typeValue);

    const auto addField = [this, form](FieldWidgets *field, const QString &label, const QString &objectName) {
        field->label = new QLabel(label, this);
        field->label->setWordWrap(true);
        field->editor = new QLineEdit(this);
        field->editor->setObjectName(objectName);
        field->editor->setClearButtonEnabled(true);
        form->addRow(field->label, field->editor);
    };
    addField(&m_startBeat, tr("Beat (whole:numerator/denominator):"), QStringLiteral("reviewNoteBeatEdit"));
    addField(&m_x, tr("X (0–512):"), QStringLiteral("reviewNoteXEdit"));
    addField(&m_endBeat, tr("Rain end beat:"), QStringLiteral("reviewNoteRainEndEdit"));
    addField(&m_sound, tr("Sound file:"), QStringLiteral("reviewNoteSoundEdit"));
    addField(&m_volume, tr("Sound volume (0–100):"), QStringLiteral("reviewNoteVolumeEdit"));
    addField(&m_offset, tr("Sound offset (ms):"), QStringLiteral("reviewNoteOffsetEdit"));
    layout->addLayout(form);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("reviewNoteInspectorStatus"));
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #b42318"));
    layout->addWidget(m_statusLabel);

    m_applyButton = new QPushButton(tr("Apply"), this);
    m_applyButton->setObjectName(QStringLiteral("reviewNoteApplyButton"));
    connect(m_applyButton, &QPushButton::clicked, this, &NoteInspector::applyChanges);
    layout->addWidget(m_applyButton);
}

QVector<Note> NoteInspector::selectedNotes() const
{
    QVector<Note> result;
    if (!m_chartController || !m_selectionController || !m_chartController->chart())
        return result;
    const QVector<Note> &notes = m_displayNotes ? *m_displayNotes : m_chartController->chart()->notes();
    QList<int> indices = m_selectionController->selectedIndices().values();
    std::sort(indices.begin(), indices.end());
    for (int index : indices)
    {
        if (index >= 0 && index < notes.size())
            result.append(notes.at(index));
    }
    return result;
}

QString NoteInspector::valueFor(Field field, const Note &note) const
{
    switch (field)
    {
        case Field::StartBeat:
            return beatText(note.beatNum, note.numerator, note.denominator);
        case Field::X:
            return note.isSound() || note.isRainNote() ? tr("—") : QString::number(note.x);
        case Field::EndBeat:
            return note.isRainNote() ? beatText(note.endBeatNum, note.endNumerator, note.endDenominator) : tr("—");
        case Field::Sound:
            return note.isSound() ? note.sound : tr("—");
        case Field::Volume:
            return note.isSound() ? QString::number(note.vol) : tr("—");
        case Field::Offset:
            return note.isSound() ? QString::number(note.offset) : tr("—");
    }
    return {};
}

QString NoteInspector::commonValue(Field field, const QVector<Note> &notes) const
{
    QVector<QString> values;
    values.reserve(notes.size());
    for (const Note &note : notes)
        values.append(valueFor(field, note));
    return aggregate(values);
}

void NoteInspector::updateEditor(Field field, const QVector<Note> &notes, bool supported)
{
    FieldWidgets *widgets = nullptr;
    switch (field)
    {
        case Field::StartBeat:
            widgets = &m_startBeat;
            break;
        case Field::X:
            widgets = &m_x;
            break;
        case Field::EndBeat:
            widgets = &m_endBeat;
            break;
        case Field::Sound:
            widgets = &m_sound;
            break;
        case Field::Volume:
            widgets = &m_volume;
            break;
        case Field::Offset:
            widgets = &m_offset;
            break;
    }
    if (!widgets)
        return;

    widgets->label->setVisible(supported);
    widgets->editor->setVisible(supported);
    widgets->editor->setEnabled(supported && !isReadOnly());
    widgets->editor->setStyleSheet(QString());
    if (!supported)
    {
        widgets->editor->clear();
        widgets->editor->setPlaceholderText(tr("Not applicable to all selected notes"));
        widgets->editor->setProperty("reviewInitialText", QString());
        return;
    }

    const QString value = commonValue(field, notes);
    const bool mixed = value == tr("Mixed");
    widgets->editor->setText(mixed ? QString() : value);
    widgets->editor->setPlaceholderText(mixed ? tr("Mixed") : QString());
    widgets->editor->setProperty("reviewInitialText", mixed ? QString() : value);
    widgets->editor->setProperty("reviewWasMixed", mixed);
    widgets->editor->setReadOnly(isReadOnly());
}

void NoteInspector::refresh()
{
    if (m_refreshing)
        return;
    m_refreshing = true;
    m_statusLabel->clear();
    refreshCatchAnalysis();

    if (comparisonMode())
    {
        QVector<Note> before;
        QVector<Note> after;
        before.reserve(m_comparison.size());
        after.reserve(m_comparison.size());
        for (const auto &pair : m_comparison)
        {
            before.append(pair.first);
            after.append(pair.second);
        }
        QVector<QString> beforeTypes;
        for (const Note &note : before)
            beforeTypes.append(typeName(note.type));
        const QString beforeType = aggregate(beforeTypes);
        const QString afterType = [&] {
            QVector<QString> types;
            for (const Note &note : after)
                types.append(typeName(note.type));
            return aggregate(types);
        }();
        m_typeValue->setText(tr("Before: %1   After: %2").arg(beforeType, afterType));

        const auto setComparisonField = [this](FieldWidgets *widgets, Field field, const QString &name, bool relevant) {
            widgets->label->setVisible(relevant);
            widgets->editor->setVisible(relevant);
            if (!relevant)
                return;
            const QString beforeValue = pairValues(m_comparison, true, [this, field](const Note &note) {
                return valueFor(field, note);
            });
            const QString afterValue = pairValues(m_comparison, false, [this, field](const Note &note) {
                return valueFor(field, note);
            });
            widgets->label->setText(name);
            widgets->editor->setReadOnly(true);
            widgets->editor->setEnabled(false);
            widgets->editor->setPlaceholderText(QString());
            widgets->editor->setText(tr("Before: %1    After: %2").arg(beforeValue, afterValue));
            const bool changed =
                std::any_of(m_comparison.cbegin(), m_comparison.cend(), [this, field](const auto &pair) {
                    return valueFor(field, pair.first) != valueFor(field, pair.second);
                });
            widgets->editor->setStyleSheet(changed ? QStringLiteral("font-weight: bold; color: #b54708") : QString());
        };
        setComparisonField(&m_startBeat, Field::StartBeat, tr("Beat"), true);
        setComparisonField(&m_x, Field::X, tr("X"),
                           anyType(before, NoteType::NORMAL) || anyType(before, NoteType::RAIN)
                               || anyType(after, NoteType::NORMAL) || anyType(after, NoteType::RAIN));
        setComparisonField(&m_endBeat, Field::EndBeat, tr("Rain end beat"),
                           anyType(before, NoteType::RAIN) || anyType(after, NoteType::RAIN));
        setComparisonField(&m_sound, Field::Sound, tr("Sound file"),
                           anyType(before, NoteType::SOUND) || anyType(after, NoteType::SOUND));
        setComparisonField(&m_volume, Field::Volume, tr("Volume"),
                           anyType(before, NoteType::SOUND) || anyType(after, NoteType::SOUND));
        setComparisonField(&m_offset, Field::Offset, tr("Offset"),
                           anyType(before, NoteType::SOUND) || anyType(after, NoteType::SOUND));
        m_applyButton->hide();
        m_statusLabel->clear();
        m_refreshing = false;
        return;
    }

    const QVector<Note> notes = selectedNotes();
    if (notes.isEmpty())
    {
        m_typeValue->setText(tr("No notes selected"));
        updateEditor(Field::StartBeat, notes, false);
        updateEditor(Field::X, notes, false);
        updateEditor(Field::EndBeat, notes, false);
        updateEditor(Field::Sound, notes, false);
        updateEditor(Field::Volume, notes, false);
        updateEditor(Field::Offset, notes, false);
    }
    else
    {
        QVector<QString> types;
        for (const Note &note : notes)
            types.append(typeName(note.type));
        m_typeValue->setText(aggregate(types));
        updateEditor(Field::StartBeat, notes, true);
        const bool allSound = std::all_of(notes.cbegin(), notes.cend(), [](const Note &note) {
            return note.isSound();
        });
        const bool allSpatial = std::all_of(notes.cbegin(), notes.cend(), [](const Note &note) {
            return !note.isSound() && !note.isRainNote();
        });
        const bool allRain = std::all_of(notes.cbegin(), notes.cend(), [](const Note &note) {
            return note.isRainNote();
        });
        updateEditor(Field::X, notes, allSpatial);
        updateEditor(Field::EndBeat, notes, allRain);
        updateEditor(Field::Sound, notes, allSound);
        updateEditor(Field::Volume, notes, allSound);
        updateEditor(Field::Offset, notes, allSound);
    }
    m_applyButton->setVisible(!isReadOnly());
    m_applyButton->setEnabled(!notes.isEmpty() && !isReadOnly());
    m_refreshing = false;
}

void NoteInspector::setComparison(const QVector<QPair<Note, Note>> &comparison)
{
    m_comparison = comparison;
    refresh();
}

void NoteInspector::clearComparison()
{
    m_comparison.clear();
    refresh();
}

void NoteInspector::setReadOnly(bool readOnly)
{
    m_localReadOnly = readOnly;
    refresh();
}

void NoteInspector::setDisplayNotes(const QVector<Note> *notes)
{
    m_displayNotes = notes;
    refresh();
}

bool NoteInspector::isReadOnly() const
{
    return m_localReadOnly || comparisonMode() || (m_chartController && m_chartController->isReadOnly());
}

void NoteInspector::showError(const QString &message)
{
    m_statusLabel->setText(message);
}

void NoteInspector::applyChanges()
{
    if (comparisonMode() || isReadOnly())
    {
        showError(tr("This inspector is read-only."));
        return;
    }
    if (!m_chartController || !m_selectionController || !m_chartController->chart())
    {
        showError(tr("No chart is available."));
        return;
    }

    const QVector<Note> originalNotes = selectedNotes();
    if (originalNotes.isEmpty())
    {
        showError(tr("Select one or more notes first."));
        return;
    }

    struct Changes
    {
        bool beat = false;
        bool x = false;
        bool endBeat = false;
        bool sound = false;
        bool volume = false;
        bool offset = false;
        int beatNum = 0, numerator = 0, denominator = 0;
        int endBeatNum = 0, endNumerator = 0, endDenominator = 0;
        int xValue = 0, volumeValue = 0, offsetValue = 0;
        QString soundValue;
    } changes;

    const auto changedText = [](const FieldWidgets &widgets) {
        return widgets.editor->text() != widgets.editor->property("reviewInitialText").toString();
    };
    if (changedText(m_startBeat))
    {
        changes.beat = true;
        if (!parseBeatTriplet(m_startBeat.editor->text(), &changes.beatNum, &changes.numerator, &changes.denominator))
        {
            showError(tr(
                "Beat must use whole:numerator/denominator with a non-negative numerator and positive denominator."));
            return;
        }
    }
    if (changedText(m_x))
    {
        changes.x = true;
        bool ok = false;
        changes.xValue = m_x.editor->text().toInt(&ok);
        if (!ok || changes.xValue < 0 || changes.xValue > 512)
        {
            showError(tr("X must be an integer from 0 to 512."));
            return;
        }
    }
    if (changedText(m_endBeat))
    {
        changes.endBeat = true;
        if (!parseBeatTriplet(m_endBeat.editor->text(), &changes.endBeatNum, &changes.endNumerator,
                              &changes.endDenominator))
        {
            showError(tr("Rain end beat must use whole:numerator/denominator with a non-negative numerator and "
                         "positive denominator."));
            return;
        }
    }
    if (changedText(m_sound))
    {
        changes.sound = true;
        changes.soundValue = m_sound.editor->text().trimmed();
        if (changes.soundValue.isEmpty())
        {
            showError(tr("Sound file cannot be empty."));
            return;
        }
    }
    if (changedText(m_volume))
    {
        changes.volume = true;
        bool ok = false;
        changes.volumeValue = m_volume.editor->text().toInt(&ok);
        if (!ok || changes.volumeValue < 0 || changes.volumeValue > 100)
        {
            showError(tr("Sound volume must be an integer from 0 to 100."));
            return;
        }
    }
    if (changedText(m_offset))
    {
        changes.offset = true;
        bool ok = false;
        changes.offsetValue = m_offset.editor->text().toInt(&ok);
        if (!ok)
        {
            showError(tr("Sound offset must be an integer number of milliseconds."));
            return;
        }
    }
    if (!changes.beat && !changes.x && !changes.endBeat && !changes.sound && !changes.volume && !changes.offset)
    {
        showError(QString());
        return;
    }

    QList<QPair<Note, Note>> moved;
    moved.reserve(originalNotes.size());
    for (const Note &original : originalNotes)
    {
        if ((changes.x && (original.isSound() || original.isRainNote())) || (changes.endBeat && original.isSound()))
        {
            showError(tr("X and Rain end beat can only be edited when every selected note supports them."));
            return;
        }
        if ((changes.sound || changes.volume || changes.offset) && !original.isSound())
        {
            showError(tr("Sound properties can only be edited when every selected note is a Sound note."));
            return;
        }
        Note updated = original;
        if (changes.beat)
        {
            updated.beatNum = changes.beatNum;
            updated.numerator = changes.numerator;
            updated.denominator = changes.denominator;
        }
        if (changes.x)
            updated.x = changes.xValue;
        if (changes.endBeat)
        {
            if (!original.isRainNote())
            {
                showError(tr("Rain end beat can only be edited when every selected note is Rain."));
                return;
            }
            updated.endBeatNum = changes.endBeatNum;
            updated.endNumerator = changes.endNumerator;
            updated.endDenominator = changes.endDenominator;
        }
        if (changes.sound)
            updated.sound = changes.soundValue;
        if (changes.volume)
            updated.vol = changes.volumeValue;
        if (changes.offset)
            updated.offset = changes.offsetValue;
        if (!updated.isValid())
        {
            showError(tr("The proposed values would make at least one selected note invalid."));
            return;
        }
        if (updated != original)
            moved.append(qMakePair(original, updated));
    }

    if (moved.isEmpty())
    {
        showError(QString());
        return;
    }
    const quint64 revisionBeforeApply = m_chartController->revision();
    m_chartController->moveNotes(moved);
    if (m_chartController->revision() == revisionBeforeApply)
    {
        showError(tr("The chart rejected this edit."));
        return;
    }
    showError(QString());
    refresh();
}
} // namespace CceReviewUi
