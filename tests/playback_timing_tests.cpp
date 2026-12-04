#include "audio/AudioPlayer.h"
#include "audio/PlaybackDsp.h"
#include "audio/NoteSoundPlayer.h"
#include "audio/PlaybackTiming.h"
#include "controller/ChartController.h"
#include "controller/PlaybackController.h"
#include "model/Chart.h"
#include "ui/CustomWidgets/ChartCanvas/ChartCanvas.h"
#include <QAudioDevice>
#include <QAudioBuffer>
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QAudioBufferOutput>
#endif
#include <QDataStream>
#include <QFile>
#include <QMediaDevices>
#include "isolated_settings.h"
#include <QSignalSpy>
#include <QScopeGuard>
#include <QSoundEffect>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QWheelEvent>
#include <cmath>

class PlaybackTimingTests : public QObject
{
    Q_OBJECT
    QTemporaryDir m_temp;
    QString m_music, m_hit;

    bool writeWav(const QString &path, int frames)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return false;
        QDataStream out(&file);
        out.setByteOrder(QDataStream::LittleEndian);
        out.writeRawData("RIFF", 4);
        out << quint32(36 + frames * 4);
        out.writeRawData("WAVEfmt ", 8);
        out << quint32(16) << quint16(1) << quint16(2) << quint32(48000)
            << quint32(192000) << quint16(4) << quint16(16);
        out.writeRawData("data", 4);
        out << quint32(frames * 4);
        const QByteArray silence(frames * 4, '\0');
        out.writeRawData(silence.constData(), silence.size());
        return out.status() == QDataStream::Ok;
    }

    Chart chartWithNotes() const
    {
        Chart chart;
        chart.meta().offset = 0;
        chart.bpmList().clear();
        chart.addBpm(BpmEntry(0, 0, 1, 120));
        for (int i = 1; i <= 30; ++i)
            chart.addNote(Note(i / 5, i % 5, 5, 256)); // every 100 ms
        return chart;
    }

    bool loadLegacyAudio(AudioPlayer &audio)
    {
        const auto previous = qgetenv("CCE_LEGACY_AUDIO");
        const auto restore = qScopeGuard([&] {
            if (previous.isNull())
                qunsetenv("CCE_LEGACY_AUDIO");
            else
                qputenv("CCE_LEGACY_AUDIO", previous);
        });
        qputenv("CCE_LEGACY_AUDIO", "1");
        return audio.load(m_music);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_temp.isValid());
        QVERIFY(initializeIsolatedSettings());
        m_music = m_temp.filePath("timeline.wav");
        m_hit = m_temp.filePath("hit.wav");
        // Long enough for FFmpeg stream probing to consume several seconds.
        QVERIFY(writeWav(m_music, 48000 * 12));
        QVERIFY(writeWav(m_hit, 480));
    }

    void filePlaybackPreservesFirstDecodedSamples()
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        AudioPlayer audio;
        audio.setAudioCorrectionEnabled(false);
        auto *media = audio.findChild<QMediaPlayer *>();
        QVERIFY(media);
        auto *output = audio.findChild<QAudioBufferOutput *>();
        QVERIFY(output);
        qint64 firstStartUs = -1;
        connect(output, &QAudioBufferOutput::audioBufferReceived, this, [&](const QAudioBuffer &buffer) {
            if (buffer.isValid() && firstStartUs < 0) firstStartUs = buffer.startTime();
        });
        // This assertion targets Qt's file playback intent specifically.
        QVERIFY(loadLegacyAudio(audio));
        QTRY_VERIFY_WITH_TIMEOUT(audio.canPlay(), 6000);
        audio.play();
        QTRY_VERIFY_WITH_TIMEOUT(firstStartUs >= 0, 7000);
        audio.stop();
        QCOMPARE(firstStartUs, qint64(0));
        QVERIFY(audio.positionGranularityMs() > 80);
#else
        QSKIP("Decoded-buffer timestamps require Qt 6.8");
#endif
    }

    void coarseAudioFramesDoNotCauseClockResync()
    {
        for (double rate : {.1, .25, 1., 2., 10.}) {
            // Captured PCM frame PTS=170 at wall time ~2500 ms at 0.1x.
            // Treating this 80 ms media discrepancy as exact caused a seek-
            // sized clock jump even though decoded audio was progressing.
            const auto adjustment = PlaybackTiming::adjustClockTowardObservation(
                250, 170, rate, 0, true, 4096.0 / 48000 * 1000);
            QVERIFY(!adjustment.hardResync);
            QCOMPARE(adjustment.anchorTimeMs, 250.0);
            QCOMPARE(adjustment.rateCorrection, 0.0);
        }
        // Real discontinuities outside the uncertainty window still resync.
        const auto discontinuity = PlaybackTiming::adjustClockTowardObservation(
            1000, 2000, 1, 0, true, 85);
        QVERIFY(discontinuity.hardResync);
        QCOMPARE(discontinuity.anchorTimeMs, 1915.0);
    }

    void outputClockReanchorsAfterPauseAndSeek()
    {
#ifdef _WIN32
        if (QMediaDevices::defaultAudioOutput().isNull())
            QSKIP("No audio output device");
        if (qEnvironmentVariableIntValue("CCE_LEGACY_AUDIO"))
            QSKIP("Legacy audio backend requested");
        AudioPlayer audio;
        audio.setAudioCorrectionEnabled(false);
        audio.setMuted(true);
        PlaybackController playback(&audio);
        QVERIFY(audio.load(m_music));
        QTRY_VERIFY_WITH_TIMEOUT(audio.canPlay(), 6000);
        QVERIFY(audio.hasOutputClock());

        playback.playFromTime(1000);
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= 1050, 1500);
        QVERIFY(audio.hasOutputClock());
        playback.pause();
        const double paused = playback.currentTime();
        QTest::qWait(80);
        QCOMPARE(playback.currentTime(), paused);

        playback.play();
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= paused + 50, 1500);
        playback.seekTo(2900);
        playback.seekTo(4100);
        QVERIFY(playback.currentTime() >= 4100);
        QVERIFY(playback.currentTime() < 4150);
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= 4150, 1500);
        QVERIFY(audio.hasOutputClock());

        playback.setSpeed(0.25);
        const double slowStart = playback.currentTime();
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= slowStart + 20, 1500);
        playback.setSpeed(2);
        const double fastStart = playback.currentTime();
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= fastStart + 80, 1500);
        QVERIFY(audio.hasOutputClock());
        playback.pause();
        playback.seekTo(999.5);
        QCOMPARE(playback.currentTime(), 999.5);
        playback.setSpeed(1.5);
        QCOMPARE(playback.currentTime(), 999.5);
        playback.stop();
        QCOMPARE(playback.currentTime(), 0.0);

        // The final partial device period must drain and report end-of-media.
        playback.setSpeed(1);
        playback.playFromTime(audio.duration() - 137);
        QTRY_VERIFY_WITH_TIMEOUT(playback.autoPausedAtEnd(), 1500);
        playback.play();
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= 50, 1500);
        QVERIFY(playback.currentTime() < 500);
        playback.stop();
#else
        QSKIP("WASAPI is available on Windows");
#endif
    }

    void canvasScrollsImmediatelyFromAudioStart_data()
    {
        QTest::addColumn<double>("bpm");
        QTest::addColumn<int>("offset");
        QTest::addColumn<bool>("flipped");
        QTest::addColumn<double>("scale");
        for (double bpm : {60., 240.})
            for (int offset : {-1500, 0, 4501})
                for (bool flipped : {false, true})
                    for (double scale : {.2, 1., 10.})
                        QTest::newRow(qPrintable(QString("bpm%1-offset%2-flip%3-scale%4")
                            .arg(bpm).arg(offset).arg(flipped).arg(scale))) << bpm << offset << flipped << scale;
    }

    void canvasScrollsImmediatelyFromAudioStart()
    {
        QFETCH(double, bpm);
        QFETCH(int, offset);
        QFETCH(bool, flipped);
        QFETCH(double, scale);
        Chart chart;
        chart.bpmList().clear();
        chart.addBpm(BpmEntry(0, 0, 1, bpm));
        chart.meta().offset = offset;
        ChartController charts;
        QVERIFY(charts.loadChartFromData(m_temp.filePath("start.mc"), chart));
        AudioPlayer audio;
        PlaybackController playback(&audio);
        ChartCanvas canvas;
        QSignalSpy times(&canvas, &ChartCanvas::currentTimeChanged);
        canvas.resize(640, 480);
        canvas.setChartController(&charts);
        canvas.setPlaybackController(&playback);
        canvas.setVerticalFlip(flipped);
        canvas.setTimeScale(scale);
        canvas.setScrollPos(0);
        const double startBeat = offset * bpm / 60000.;
        const double referenceY = canvas.height() * .8;
        QVERIFY(std::abs(canvas.chartBeatToY(startBeat) - referenceY) < 1e-6);

        // Drive the real visual slots without waiting on an audio device.
        playback.stateChanged(PlaybackController::Playing);
        const double initialScroll = canvas.scrollBeat();
        playback.playbackFrameTick(20, 1);
        QVERIFY(canvas.scrollBeat() > initialScroll);
        QVERIFY(std::abs(canvas.chartBeatToY(startBeat + 20 * bpm / 60000.) - referenceY) < 1e-6);
        QCOMPARE(canvas.currentPlayTime(), 20.);
        playback.stateChanged(PlaybackController::Stopped);

        // Returning to the beginning, changing zoom/direction, and navigating
        // into the visual padding must never expose a negative audio time.
        canvas.setScrollPos(-1000);
        QCOMPARE(canvas.currentPlayTime(), 0.);
        canvas.setTimeScale(scale == 10. ? .2 : 10.);
        QVERIFY(std::abs(canvas.chartBeatToY(startBeat) - referenceY) < 1e-6);
        canvas.setVerticalFlip(!flipped);
        QVERIFY(std::abs(canvas.chartBeatToY(startBeat) - referenceY) < 1e-6);
        canvas.scrollByDivision(1, true);
        QVERIFY(canvas.currentPlayTime() > 0);
        for (int i = 0; i < 4; ++i)
            canvas.scrollByDivision(-1, true);
        QCOMPARE(canvas.currentPlayTime(), 0.);
        QWheelEvent wheel(QPointF(320, 240), QPointF(320, 240), QPoint(), QPoint(0, -12000),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&canvas, &wheel);
        QCOMPARE(canvas.currentPlayTime(), 0.);
        QVERIFY(std::abs(canvas.chartBeatToY(startBeat) - referenceY) < 1e-6);
        // The delayed grid snap after wheel scrolling must preserve audio 0,
        // including when beat 0 occurs before/after the beginning of the file.
        QTest::qWait(330);
        QCOMPARE(canvas.currentPlayTime(), 0.);
        for (const auto &event : times)
            QVERIFY(event[0].toDouble() >= 0.);
    }

    void canvasFollowsTempoChangesNearAudioStart()
    {
        for (int offset : {-750, 750})
            for (bool flipped : {false, true})
            {
                Chart chart;
                chart.bpmList().clear();
                chart.addBpm(BpmEntry(0, 0, 1, 120));
                chart.addBpm(BpmEntry(1, 0, 1, 240));
                chart.meta().offset = offset;
                ChartController charts;
                QVERIFY(charts.loadChartFromData(m_temp.filePath("tempo-start.mc"), chart));
                AudioPlayer audio;
                PlaybackController playback(&audio);
                ChartCanvas canvas;
                canvas.resize(640, 480);
                canvas.setChartController(&charts);
                canvas.setPlaybackController(&playback);
                canvas.setVerticalFlip(flipped);
                canvas.setTimeScale(1);
                canvas.setScrollPos(0);
                playback.stateChanged(PlaybackController::Playing);
                qint64 seq = 0;
                double previousScroll = canvas.scrollBeat();
                for (double time : {20., 740., 760., 1240., 1260.})
                {
                    playback.playbackFrameTick(time, ++seq);
                    const double chartMs = time + offset;
                    const double beat = chartMs < 500 ? chartMs / 500. : 1 + (chartMs - 500) / 250.;
                    QVERIFY(canvas.scrollBeat() > previousScroll);
                    QVERIFY(std::abs(canvas.chartBeatToY(beat) - canvas.height() * .8) < 1e-6);
                    previousScroll = canvas.scrollBeat();
                }
                playback.stateChanged(PlaybackController::Stopped);
            }
    }

    void mixerPlacesCuesAcrossBufferAndTransportBoundaries()
    {
        const double seekCue = std::nextafter(999.5, 0.0);
        const QVector<double> times{998.5, seekCue, seekCue, 999.625, 1000.0};
        const float hit[] = {0, .25f, 0, .25f, 0, .25f, 0, .25f};
        const double startFrame = 999.5 * 48;
        NoteSoundMixer mixer;
        float samples[12] = {};
        mixer.mix(samples, 0, 2, startFrame, 2, times, hit, 4, 1);
        mixer.mix(samples + 4, 2, 4, startFrame, 2, times, hit, 4, 1);
        // The duplicate at the seek point sounds once. The next cue begins
        // three output frames later, sharing one sample with the first.
        const float levels[] = {.25f, .25f, .25f, .5f, .25f, .25f};
        for (int frame = 0; frame < 6; ++frame)
        {
            QCOMPARE(samples[frame * 2], 0.0f);
            QCOMPARE(samples[frame * 2 + 1], levels[frame]);
        }

        mixer.reset();
        float resumed[6] = {};
        mixer.mix(resumed, 0, 3, 999.75 * 48, 6, times, hit, 4, .5f);
        QCOMPARE(resumed[1], 0.0f);
        QCOMPARE(resumed[3], 0.0f);
        QCOMPARE(resumed[5], .125f);

        mixer.reset();
        float justAfterCue[2] = {};
        mixer.mix(justAfterCue, 0, 1, 999.64 * 48, 10, times, hit, 4, 1);
        QCOMPARE(justAfterCue[1], 0.0f);

        // Schedule a late cue after a long uninterrupted span using its
        // absolute position, even at a rate with fractional frame spacing.
        const QVector<double> lateCue{180000.137};
        const auto onset = qint64(std::llround(180000.137 * 48 / 1.7));
        mixer.reset();
        float late[4] = {};
        mixer.mix(late, onset - 1, 2, 0, 1.7, lateCue, hit, 4, 1);
        QCOMPARE(late[1], 0.0f);
        QCOMPARE(late[3], .25f);
    }

    void nativeMixLimitsPeaksAcrossOutputBuffers()
    {
        constexpr int frames = 600;
        QVector<float> mix(frames * 2, .25f);
        const float hit[] = {2.0f, -.5f};
        NoteSoundMixer mixer;
        mixer.mix(mix.data(), 0, frames, 0, 1, {300.0 / 48}, hit, 1, 1);
        QCOMPARE(mix[600], 2.25f);
        QCOMPARE(mix[601], -.25f);
        mix[590] = 2.20f;
        mix[592] = 2.21f;

        QVector<float> output(frames * 2);
        PlaybackLimiter limiter;
        limiter.setBufferCapacity(frames);
        limiter.render(output.data(), mix.data(), frames, 0);
        QCOMPARE(output[0], .25f);
        QVERIFY(output[590] < output[592]);
        QVERIFY(output[592] < 1.0f);
        QVERIFY(output[299 * 2] < .15f);
        QCOMPARE(output[600], 1.0f);
        QCOMPARE(output[601], -.25f / 2.25f);
        QVERIFY(output[301 * 2] < .15f);
        QVERIFY(output[510 * 2] > output[301 * 2]);

        QVector<float> split(frames * 2);
        limiter.reset();
        for (int start = 0; start < frames; start += 100)
        {
            const auto preview = std::min(PlaybackLimiter::lookAheadFrames, frames - start - 100);
            limiter.render(split.data() + start * 2, mix.constData() + start * 2, 100, preview);
        }
        QCOMPARE(split, output);
    }

    void nativeResamplerPreservesUnityAndRejectsAliases()
    {
        constexpr int frames = 4800;
        constexpr double radiansPerHz = 6.283185307179586 / NoteSoundMixer::sampleRate;
        QVector<float> source(frames * 12 * 2);
        for (qsizetype i = 0; i < source.size() / 2; ++i)
        {
            source[i * 2] = float(.25 * std::sin(i * 3000 * radiansPerHz) +
                                  .5 * std::sin(i * 18000 * radiansPerHz));
            source[i * 2 + 1] = -source[i * 2];
        }

        PlaybackResampler resampler;
        QVector<float> output(frames * 2);
        constexpr double seekFrame = 4800.48;
        resampler.render(output.data(), source.constData(), source.size() / 2, seekFrame, 0, frames, 1);
        QVERIFY(std::equal(output.cbegin(), output.cend(), source.cbegin() + 4800 * 2));

        const auto amplitude = [&](double frequency) {
            double real = 0, imaginary = 0;
            for (int i = 0; i < frames; ++i)
            {
                real += output[i * 2] * std::cos(i * frequency * radiansPerHz);
                imaginary += output[i * 2] * std::sin(i * frequency * radiansPerHz);
            }
            return 2 * std::hypot(real, imaginary) / frames;
        };
        resampler.setRate(2);
        resampler.render(output.data(), source.constData(), source.size() / 2, seekFrame, 0, frames, 1);
        QVERIFY(std::abs(amplitude(6000) - .25) < .001);
        QVERIFY(amplitude(12000) < .0005);

        resampler.setRate(.5);
        resampler.render(output.data(), source.constData(), source.size() / 2, seekFrame, 0, frames, 1);
        QVERIFY(std::abs(amplitude(9000) - .5) < .001);
        QVERIFY(amplitude(15000) < .0005);
    }

    void notesContinueWhilePaintIsNotAcknowledged()
    {
        if (QMediaDevices::defaultAudioOutput().isNull()) QSKIP("No audio output device");
        AudioPlayer audio;
        audio.setAudioCorrectionEnabled(false);
        PlaybackController playback(&audio);
        playback.setFrameRateCap(60);
        playback.setDisplayRefreshRate(60);
        ChartController charts;
        QVERIFY(charts.loadChartFromData(m_temp.filePath("test.mc"), chartWithNotes()));
        ChartCanvas canvas;
        canvas.setChartController(&charts);
        canvas.setPlaybackController(&playback);
        canvas.setNoteSoundFile(m_hit);
        canvas.setNoteSoundEnabled(true);
        auto *sounds = canvas.findChild<NoteSoundPlayer *>();
        QVERIFY(sounds);
        QTRY_VERIFY_WITH_TIMEOUT(canvas.findChild<QSoundEffect *>()->status() == QSoundEffect::Ready, 5000);
        QSignalSpy hits(sounds, &NoteSoundPlayer::hitSoundTriggered);
        QSignalSpy frames(&playback, &PlaybackController::playbackFrameTick);
        QVERIFY(loadLegacyAudio(audio));
        QTRY_VERIFY_WITH_TIMEOUT(audio.canPlay(), 6000);
        playback.play();
        // Canvas stays hidden, so its first frame never acknowledges paint.
        QTRY_VERIFY_WITH_TIMEOUT(hits.size() >= 3, 2000);
        QCOMPARE(frames.size(), 1);
        playback.pause();
        const auto pausedCount = hits.size();
        QTest::qWait(180);
        QCOMPARE(hits.size(), pausedCount);
    }

    void seekDoesNotPlaySkippedNotes()
    {
        if (QMediaDevices::defaultAudioOutput().isNull()) QSKIP("No audio output device");
        AudioPlayer audio;
        audio.setAudioCorrectionEnabled(false);
        PlaybackController playback(&audio);
        ChartController charts;
        QVERIFY(charts.loadChartFromData(m_temp.filePath("seek.mc"), chartWithNotes()));
        ChartCanvas canvas;
        canvas.setChartController(&charts);
        canvas.setPlaybackController(&playback);
        canvas.setNoteSoundFile(m_hit);
        canvas.setNoteSoundEnabled(true);
        auto *sounds = canvas.findChild<NoteSoundPlayer *>();
        QTRY_VERIFY_WITH_TIMEOUT(canvas.findChild<QSoundEffect *>()->status() == QSoundEffect::Ready, 5000);
        QSignalSpy hits(sounds, &NoteSoundPlayer::hitSoundTriggered);
        QVERIFY(loadLegacyAudio(audio));
        QTRY_VERIFY_WITH_TIMEOUT(audio.canPlay(), 6000);
        playback.play();
        QTRY_VERIFY_WITH_TIMEOUT(hits.size() >= 1, 2000);
        playback.seekTo(2050);
        hits.clear();
        // No note is due before 2100. A catch-up sweep would submit 19 hits.
        QTest::qWait(20);
        QCOMPARE(hits.size(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(hits.size() >= 1, 1500);
        QVERIFY(hits.size() < 5);
        playback.pause();
        playback.seekTo(0);
        hits.clear();
        playback.play();
        QTRY_VERIFY_WITH_TIMEOUT(hits.size() >= 1, 1500);
        playback.stop();
    }

    void noteAtPlaybackStartAfterChangingSpeed_data()
    {
        QTest::addColumn<int>("numerator");
        QTest::addColumn<double>("startMs");
        QTest::newRow("whole-millisecond") << 0 << 500.0;
        QTest::newRow("fractional-millisecond") << 999 << 999.5;
    }

    void noteAtPlaybackStartAfterChangingSpeed()
    {
        if (QMediaDevices::defaultAudioOutput().isNull())
            QSKIP("No audio output device");
        QFETCH(int, numerator);
        QFETCH(double, startMs);
        AudioPlayer audio;
        audio.setAudioCorrectionEnabled(false);
        audio.setMuted(true);
        PlaybackController playback(&audio);
        Chart chart = chartWithNotes();
        chart.notes().clear();
        chart.addNote(Note(1, numerator, 1000, 256));
        ChartController charts;
        QVERIFY(charts.loadChartFromData(m_temp.filePath("rate-start.mc"), chart));
        ChartCanvas canvas;
        canvas.setChartController(&charts);
        canvas.setPlaybackController(&playback);
        canvas.setNoteSoundFile(m_hit);
        canvas.setNoteSoundEnabled(true);
        auto *sounds = canvas.findChild<NoteSoundPlayer *>();
        for (auto *voice : sounds->findChildren<QSoundEffect *>())
            QTRY_VERIFY_WITH_TIMEOUT(voice->isLoaded(), 5000);
        QSignalSpy hits(sounds, &NoteSoundPlayer::hitSoundTriggered);
        QVERIFY(loadLegacyAudio(audio));
        QTRY_VERIFY_WITH_TIMEOUT(audio.canPlay(), 6000);
        playback.setSpeed(2.0);
        playback.playFromTime(startMs);
        QTRY_COMPARE_WITH_TIMEOUT(hits.size(), 1, 1000);
        playback.seekTo(startMs);
        QTRY_COMPARE_WITH_TIMEOUT(hits.size(), 2, 1000);
        playback.pause();

        // The navigation panel resumes via play() after a paused seek.
        playback.seekTo(startMs);
        playback.setSpeed(1.5);
        playback.play();
        QTRY_COMPARE_WITH_TIMEOUT(hits.size(), 3, 1000);
        playback.pause();
    }

    void noteSoundChoosesLoadedVoice()
    {
        if (QMediaDevices::defaultAudioOutput().isNull())
            QSKIP("No audio output device");
        NoteSoundPlayer sounds;
        sounds.setSoundFile(m_hit);
        sounds.setEnabled(true);
        const auto voices = sounds.findChildren<QSoundEffect *>();
        QVERIFY(voices.size() > 1);
        for (auto *voice : voices)
            QTRY_VERIFY_WITH_TIMEOUT(voice->isLoaded(), 5000);

        QSignalSpy hits(&sounds, &NoteSoundPlayer::hitSoundTriggered);
        voices.first()->setSource(QUrl());
        QVERIFY(sounds.playHitSound());
        QVERIFY(voices[1]->isPlaying());
        QCOMPARE(hits.size(), 1);

        sounds.setSoundFile({});
        QVERIFY(!sounds.playHitSound());
        QCOMPARE(hits.size(), 1);
    }

    void notesContinueAcrossLiveSpeedChanges()
    {
        if (QMediaDevices::defaultAudioOutput().isNull())
            QSKIP("No audio output device");
        AudioPlayer audio;
        audio.setAudioCorrectionEnabled(false);
        audio.setMuted(true);
        PlaybackController playback(&audio);
        ChartController charts;
        QVERIFY(charts.loadChartFromData(m_temp.filePath("rate-playing.mc"), chartWithNotes()));
        ChartCanvas canvas;
        canvas.setChartController(&charts);
        canvas.setPlaybackController(&playback);
        canvas.setNoteSoundFile(m_hit);
        canvas.setNoteSoundEnabled(true);
        auto *sounds = canvas.findChild<NoteSoundPlayer *>();
        for (auto *voice : sounds->findChildren<QSoundEffect *>())
            QTRY_VERIFY_WITH_TIMEOUT(voice->isLoaded(), 5000);
        QSignalSpy hits(sounds, &NoteSoundPlayer::hitSoundTriggered);
        QVERIFY(loadLegacyAudio(audio));
        QTRY_VERIFY_WITH_TIMEOUT(audio.canPlay(), 6000);
        playback.playFromTime(0.0);
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= 440, 1500);
        playback.setSpeed(2.0);
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= 1140, 1500);
        playback.setSpeed(0.5);
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= 1540, 2000);
        playback.setSpeed(1.5);
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentTime() >= 3120, 2000);
        playback.pause();
        QCOMPARE(hits.size(), 30);
    }

    void overdueDenseNotesDoNotStackOnRecovery()
    {
        if (QMediaDevices::defaultAudioOutput().isNull()) QSKIP("No audio output device");
        AudioPlayer audio;
        audio.setAudioCorrectionEnabled(false);
        PlaybackController playback(&audio);
        Chart dense = chartWithNotes();
        dense.notes().clear();
        for (int i = 1; i <= 100; ++i)
            dense.addNote(Note(i / 25, i % 25, 25, 256)); // every 20 ms
        ChartController charts;
        QVERIFY(charts.loadChartFromData(m_temp.filePath("dense.mc"), dense));
        ChartCanvas canvas;
        canvas.setChartController(&charts);
        canvas.setPlaybackController(&playback);
        canvas.setNoteSoundFile(m_hit);
        canvas.setNoteSoundEnabled(true);
        auto *sounds = canvas.findChild<NoteSoundPlayer *>();
        QTRY_VERIFY_WITH_TIMEOUT(canvas.findChild<QSoundEffect *>()->status() == QSoundEffect::Ready, 5000);
        QSignalSpy hits(sounds, &NoteSoundPlayer::hitSoundTriggered);
        QVERIFY(loadLegacyAudio(audio));
        QTRY_VERIFY_WITH_TIMEOUT(audio.canPlay(), 6000);
        playback.play();
        QTRY_VERIFY_WITH_TIMEOUT(hits.size() >= 2, 1500);
        hits.clear();
        // The music continues while this event loop is unavailable. Its
        // seven-or-more expired cues must not become one stacked attack.
        QThread::msleep(170);
        QCoreApplication::processEvents();
        playback.pause();
        QCOMPARE(hits.size(), 1);
    }
};

QTEST_MAIN(PlaybackTimingTests)
#include "playback_timing_tests.moc"
