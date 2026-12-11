#include "CatchAnalysisDialog.h"
#include "analysis/catch/CatchAnalysisService.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>

using namespace CatchAnalysis;

void editCatchAnalysisOptions(QWidget *parent, Service &service, int metaSpeed)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("Catch Analysis"));
    auto *outer = new QVBoxLayout(&dialog);
    auto *scroll = new QScrollArea(&dialog);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto *panel = new QWidget(scroll);
    scroll->setWidget(panel);
    outer->addWidget(scroll, 1);
    auto *form = new QFormLayout(panel);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    const auto heading = [&](const QString &title) {
        auto *label = new QLabel(title, panel);
        QFont font = label->font();
        font.setBold(true);
        label->setFont(font);
        form->addRow(label);
    };
    const auto combo = [&](const QString &label, const QStringList &items, int value) {
        auto *box = new QComboBox(&dialog);
        box->addItems(items);
        box->setCurrentIndex(value);
        form->addRow(label, box);
        return box;
    };
    const auto check = [&](const QString &label, bool on) {
        auto *box = new QCheckBox(label, &dialog);
        box->setChecked(on);
        form->addRow(box);
        return box;
    };
    const Config original = service.config();
    const Display display = service.display();
    Display draft = display;
    auto shownRules = original.ruleset;
    const auto &initialLayers = display.interval(shownRules);
    bool restoringLayers = false;
    heading(QObject::tr("Ruleset and controls"));
    auto *rules = combo(QObject::tr("Ruleset"), {QObject::tr("Malody"), QObject::tr("osu!catch reference")}, int(original.ruleset));
    auto *control = combo(QObject::tr("Controls"), {QObject::tr("CTB keyboard"), QObject::tr("PE ideal touch")}, int(original.control));
    heading(QObject::tr("Judgement parameters"));
    auto *judge = combo(QObject::tr("Judge / late cutoff"), {"A", "B", "C", "D", "E"}, int(original.judge));
    auto *pro = check(QObject::tr("Pro"), original.pro);
    auto *custom = check(QObject::tr("Use custom Malody CS"), original.customCs.has_value());
    auto *csRow = new QWidget(&dialog);
    auto *csLayout = new QHBoxLayout(csRow);
    csLayout->setContentsMargins(0, 0, 0, 0);
    auto *cs = new QLineEdit(csRow);
    auto *slider = new QSlider(Qt::Horizontal, csRow);
    slider->setRange(0, 200);
    slider->setSingleStep(1);
    slider->setPageStep(10);
    csLayout->addWidget(slider, 2);
    csLayout->addWidget(cs, 1);
    form->addRow(QObject::tr("CS"), csRow);
    auto *target = combo(QObject::tr("Minimum grade"), {QObject::tr("Best"), QObject::tr("Cool+"), QObject::tr("Good+")}, int(original.target));
    heading(QObject::tr("Speed and Mod"));
    auto *osuMod = combo(QObject::tr("osu! Mod"), {QObject::tr("Normal"), QObject::tr("+EZ"), QObject::tr("+HR (CS only)")}, int(original.osuMod));
    auto *malodyMod = combo(QObject::tr("Playback Mod"), {QObject::tr("Normal"), QObject::tr("+Dash (1.2×)"), QObject::tr("+Rush (1.5×)")}, int(original.malodyMod));
    auto *speed = new QLineEdit(&dialog);
    speed->setClearButtonEnabled(true);
    speed->setPlaceholderText(QObject::tr("Follow Meta (%1)").arg(metaSpeed));
    if (original.speedOverride)
        speed->setText(QString::number(*original.speedOverride, 'g', 17));
    form->addRow(QObject::tr("Temporary Speed"), speed);
    heading(QObject::tr("Analysis range"));
    auto *rain = check(QObject::tr("Optimize CCE preview Rain rewards"), original.rain);
    rain->setToolTip(QObject::tr("Mixed model with CCE preview drops and a fixed normal-note schedule. Show the route in Global scope."));

    auto *scope = combo(QObject::tr("Overlay scope"), scopeLabels(), int(display.scope));
    scope->setObjectName(QStringLiteral("catchAnalysisSettingsScope"));
    scope->setToolTip(scopeHelp(display.scope));
    QObject::connect(scope, &QComboBox::currentIndexChanged, &dialog, [scope](int index) {
        scope->setToolTip(scopeHelp(static_cast<Scope>(index)));
    });
    heading(QObject::tr("Overlay display"));
    auto *view = combo(QObject::tr("Visualization mode"),
        {QObject::tr("V1 · Judgement intervals"), QObject::tr("V2 · AP operation envelope")}, int(display.view));
    view->setObjectName(QStringLiteral("catchAnalysisViewMode"));
    auto *preset = combo(QObject::tr("Display preset"),
        {QObject::tr("Clean"), QObject::tr("Graded"), QObject::tr("Detailed"), QObject::tr("Custom")}, int(initialLayers.preset()));
    preset->setObjectName(QStringLiteral("catchAnalysisDisplayPreset"));
    auto *opacity = new QSlider(Qt::Horizontal, &dialog);
    opacity->setRange(1, 20);
    opacity->setValue(initialLayers.opacity / 5);
    form->addRow(QObject::tr("Overlay opacity"), opacity);
    auto *raw = check(QObject::tr("Raw judgement range"), initialLayers.raw);
    auto *rawBands = check(QObject::tr("Raw grade contact bands"), initialLayers.rawBands);
    auto *grades = check(QObject::tr("Graded tolerance (CTB base Dash)"), initialLayers.grades);
    auto *joint = check(QObject::tr("Effective tolerance"), initialLayers.joint);
    auto *peSwitches = check(QObject::tr("PE switch windows"), initialLayers.peSwitches);
    auto *envelope = check(QObject::tr("Continuous keyboard Dash envelope"), initialLayers.envelope);
    auto *bottlenecks = check(QObject::tr("Bottleneck markers"), initialLayers.bottlenecks);
    auto *tightOnly = check(QObject::tr("Show bottlenecks only"), initialLayers.tightOnly);
    const QStringList slackLabelChoices{QObject::tr("Off"), QObject::tr("Selected transitions"),
        QObject::tr("Visible at high zoom")};
    auto *labels = combo(QObject::tr("Operation slack labels"), slackLabelChoices, int(initialLayers.labels));
    auto *lowSlack = new QSpinBox(&dialog);
    lowSlack->setRange(0, 500);
    lowSlack->setValue(initialLayers.lowSlackMs);
    form->addRow(QObject::tr("Low slack (real ms)"), lowSlack);
    const auto number = [&](const QString &label, int low, int high, int value, const QString &suffix) {
        auto *box = new QSpinBox(&dialog);
        box->setRange(low, high);
        box->setSuffix(suffix);
        box->setValue(value);
        form->addRow(label, box);
        return box;
    };
    auto *apSmoothing = number(QObject::tr("Smoothing"), 0, 100, display.ap.smoothing, QStringLiteral("%"));
    apSmoothing->setObjectName(QStringLiteral("catchApSmoothing"));
    auto *apGap = number(QObject::tr("Maximum gap (chart ms)"), 1, 1000, display.ap.maxGapMs, {});
    auto *apOpacity = number(QObject::tr("AP overlay opacity"), 5, 100, display.ap.opacity, QStringLiteral("%"));
    auto *apBand = check(QObject::tr("AP trend band"), display.ap.band);
    auto *apAnchors = check(QObject::tr("Best fixed-step anchors"), display.ap.anchors);
    auto *apCommon = check(QObject::tr("Common Best position"), display.ap.common);
    auto *apCenter = check(QObject::tr("Trend center"), display.ap.center);
    auto *apBottlenecks = check(QObject::tr("AP bottlenecks and position switches"), display.ap.bottlenecks);
    auto *apSwitches = check(QObject::tr("PE switch windows"), display.ap.switches);
    auto *apLowSlack = number(QObject::tr("Low slack (real ms)"), 0, 500, display.ap.lowSlackMs, {});
    apLowSlack->setObjectName(QStringLiteral("catchApLowSlackMs"));
    auto *apLabels = combo(QObject::tr("Operation slack labels"), slackLabelChoices, int(display.ap.labels));
    apLabels->setObjectName(QStringLiteral("catchApSlackLabels"));
    auto *inspector = check(QObject::tr("Show analysis in Note Properties when overlay is off"), display.inspector);
    auto *hyper = check(QObject::tr("Hyperfruit Outline follows analysis"), display.followHyper);
    const auto readLayers = [&] {
        IntervalDisplay layers;
        layers.opacity = opacity->value() * 5;
        layers.raw = raw->isChecked();
        layers.rawBands = rawBands->isChecked();
        layers.grades = grades->isChecked();
        layers.joint = joint->isChecked();
        layers.peSwitches = peSwitches->isChecked();
        layers.envelope = envelope->isChecked();
        layers.bottlenecks = bottlenecks->isChecked();
        layers.tightOnly = tightOnly->isChecked();
        layers.labels = static_cast<SlackLabels>(labels->currentIndex());
        layers.lowSlackMs = lowSlack->value();
        return layers;
    };
    const auto readDisplay = [&] {
        Display updated = draft;
        updated.interval(shownRules) = readLayers();
        updated.scope = static_cast<Scope>(scope->currentIndex());
        updated.view = static_cast<OverlayView>(view->currentIndex());
        updated.ap = {apSmoothing->value(), apGap->value(), apOpacity->value(), apBand->isChecked(),
            apAnchors->isChecked(), apCommon->isChecked(), apCenter->isChecked(), apBottlenecks->isChecked(),
            apSwitches->isChecked(), apLowSlack->value(), static_cast<SlackLabels>(apLabels->currentIndex())};
        updated.inspector = inspector->isChecked();
        updated.followHyper = hyper->isChecked();
        return updated;
    };
    const auto syncPreset = [&] {
        const QSignalBlocker block(preset);
        preset->setCurrentIndex(int(readLayers().preset()));
    };
    const auto showLayers = [&](const IntervalDisplay &updated) {
        restoringLayers = true;
        opacity->setValue(updated.opacity / 5);
        lowSlack->setValue(updated.lowSlackMs);
        raw->setChecked(updated.raw);
        rawBands->setChecked(updated.rawBands);
        grades->setChecked(updated.grades);
        joint->setChecked(updated.joint);
        peSwitches->setChecked(updated.peSwitches);
        envelope->setChecked(updated.envelope);
        bottlenecks->setChecked(updated.bottlenecks);
        tightOnly->setChecked(updated.tightOnly);
        labels->setCurrentIndex(int(updated.labels));
        syncPreset();
        restoringLayers = false;
    };
    QObject::connect(preset, &QComboBox::activated, &dialog, [&](int index) {
        auto updated = readLayers();
        updated.applyPreset(static_cast<DisplayPreset>(index));
        showLayers(updated);
        service.previewDisplay(readDisplay());
    });
    for (auto *layer : {raw, rawBands, grades, joint, peSwitches, envelope, bottlenecks, tightOnly})
        QObject::connect(layer, &QCheckBox::toggled, &dialog, syncPreset);
    QObject::connect(labels, &QComboBox::currentIndexChanged, &dialog, syncPreset);
    auto *preview = new QLabel(&dialog);
    preview->setWordWrap(true);
    outer->addWidget(preview);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    outer->addWidget(buttons);

    QString malodyCs = QString::number(original.customCs.value_or(5), 'g', 17);
    QString osuCs = QString::number(original.osuCs, 'g', 17);
    cs->setText(original.ruleset == Ruleset::Malody ? malodyCs : osuCs);
    const auto read = [&] {
        Config config = original;
        config.ruleset = static_cast<Ruleset>(rules->currentIndex());
        config.control = static_cast<Control>(control->currentIndex());
        config.judge = static_cast<Judge>(judge->currentIndex());
        config.pro = pro->isChecked();
        config.target = static_cast<Grade>(target->currentIndex());
        config.rain = rain->isChecked();
        config.osuMod = static_cast<OsuMod>(osuMod->currentIndex());
        config.malodyMod = static_cast<MalodyMod>(malodyMod->currentIndex());
        bool ok = false;
        const double value = QLocale::c().toDouble(cs->text().trimmed(), &ok);
        const double parsed = ok ? value : qQNaN();
        if (config.ruleset == Ruleset::Malody)
        {
            config.customCs = custom->isChecked() ? std::optional<double>{parsed} : std::nullopt;
            config.osuCs = QLocale::c().toDouble(osuCs, &ok);
            if (!ok || !csWidth(config.osuCs))
                config.osuCs = original.osuCs;
        }
        else
        {
            config.osuCs = parsed;
            const double saved = QLocale::c().toDouble(malodyCs, &ok);
            if (custom->isChecked() && ok && csWidth(saved))
                config.customCs = saved;
            else if (!custom->isChecked())
                config.customCs.reset();
        }
        const QString overrideText = speed->text().trimmed();
        const double overrideSpeed = QLocale::c().toDouble(overrideText, &ok);
        config.speedOverride = overrideText.isEmpty() ? std::nullopt : std::optional<double>{ok ? overrideSpeed : qQNaN()};
        if (config.ruleset == Ruleset::Osu && config.speedOverride && !validSpeed(*config.speedOverride))
            config.speedOverride = original.speedOverride;
        return config;
    };
    const auto refresh = [&] {
        const Config config = read();
        const bool malody = config.ruleset == Ruleset::Malody;
        const bool ctb = !malody || config.control == Control::Ctb;
        const bool apAvailable = malody && !ctb;
        const bool ap = apAvailable && view->currentIndex() == int(OverlayView::ApEnvelope);
        for (QWidget *widget : QList<QWidget *>{control, judge, pro, custom, malodyMod, speed, target})
            form->setRowVisible(widget, malody);
        form->setRowVisible(rain, malody && ctb);
        form->setRowVisible(osuMod, !malody);
        form->setRowVisible(view, apAvailable);
        form->setRowVisible(hyper, ctb);
        csRow->setEnabled(!malody || custom->isChecked());
        for (QWidget *widget : QList<QWidget *>{preset, opacity, raw, joint, bottlenecks, tightOnly, labels, lowSlack})
            form->setRowVisible(widget, !ap);
        form->setRowVisible(rawBands, !ap && malody);
        form->setRowVisible(peSwitches, !ap && apAvailable);
        form->setRowVisible(grades, !ap && malody && ctb);
        form->setRowVisible(envelope, !ap && ctb);
        for (QWidget *widget : QList<QWidget *>{apSmoothing, apGap, apOpacity, apBand, apAnchors,
             apCommon, apCenter, apBottlenecks, apSwitches, apLabels})
            form->setRowVisible(widget, ap);
        form->setRowVisible(apLowSlack, ap && apBottlenecks->isChecked());
        raw->setToolTip(malody ? QObject::tr("Raw per-note geometry before movement constraints") : QString());
        const auto params = parameters(config, metaSpeed);
        if (!params.valid)
            preview->setText(QObject::tr("Enter a finite CS and a Speed with positive fall time."));
        else
        {
            QString text = QObject::tr("Effective width %1 · playback ×%2")
                .arg(params.width, 0, 'g', 7).arg(config.playbackRate());
            if (params.nonstandard)
                text += QObject::tr(" · nonstandard CS");
            if (malody)
                text += QObject::tr(" · fall %1 chart ms").arg(params.fallMs);
            preview->setText(text);
        }
        const bool speedOk = !config.speedOverride || validSpeed(*config.speedOverride);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(speedOk &&
            (params.valid || (malody && !config.speedOverride && !validSpeed(metaSpeed)
                             && (!config.customCs || csWidth(*config.customCs)))));
        bool ok = false;
        const double entered = QLocale::c().toDouble(cs->text(), &ok);
        if (ok && std::isfinite(entered))
        {
            const QSignalBlocker block(slider);
            slider->setValue(qRound(qBound(0.0, entered, 10.0) * 20));
        }
    };
    QObject::connect(rules, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
        draft.interval(shownRules) = readLayers();
        shownRules = static_cast<Ruleset>(index);
        showLayers(draft.interval(shownRules));
        service.previewDisplay(readDisplay());
        if (index == int(Ruleset::Malody))
        {
            osuCs = cs->text();
            cs->setText(malodyCs);
        }
        else
        {
            malodyCs = cs->text();
            cs->setText(osuCs);
        }
        refresh();
    });
    for (QComboBox *box : {control, judge, osuMod, malodyMod, target})
        QObject::connect(box, &QComboBox::currentIndexChanged, &dialog, refresh);
    for (QCheckBox *box : {custom, pro, rain})
        QObject::connect(box, &QCheckBox::toggled, &dialog, refresh);
    for (QLineEdit *edit : {cs, speed})
        QObject::connect(edit, &QLineEdit::textChanged, &dialog, refresh);
    QObject::connect(slider, &QSlider::valueChanged, &dialog, [cs](int value) {
        cs->setText(QString::number(value / 20.0, 'f', 2));
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(view, &QComboBox::currentIndexChanged, &dialog, refresh);
    const auto previewDisplay = [&] {
        if (!restoringLayers)
            service.previewDisplay(readDisplay());
    };
    QObject::connect(apBottlenecks, &QCheckBox::toggled, &dialog, refresh);
    for (auto *box : {view, scope, labels, apLabels})
        QObject::connect(box, &QComboBox::currentIndexChanged, &dialog, previewDisplay);
    for (auto *box : {raw, rawBands, grades, joint, peSwitches, envelope, bottlenecks, tightOnly, inspector, hyper, apBand,
                      apAnchors, apCommon, apCenter, apBottlenecks, apSwitches})
        QObject::connect(box, &QCheckBox::toggled, &dialog, previewDisplay);
    for (auto *spin : {lowSlack, apSmoothing, apGap, apOpacity, apLowSlack})
        QObject::connect(spin, &QSpinBox::valueChanged, &dialog, previewDisplay);
    QObject::connect(opacity, &QSlider::valueChanged, &dialog, previewDisplay);
    refresh();
    dialog.resize(540, 700);
    if (dialog.exec() == QDialog::Accepted)
        service.setOptions(read(), readDisplay());
    else
        service.previewDisplay(display);
}

