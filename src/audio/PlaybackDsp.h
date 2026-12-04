#pragma once

#include "NoteSoundMixer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

class PlaybackResampler
{
public:
    void setRate(double rate)
    {
        if (m_rate == rate)
            return;
        m_rate = rate;
        if (rate == 1.0)
            return;

        // A Blackman-windowed sinc limits the source bandwidth to the
        // output Nyquist frequency when playback consumes multiple frames.
        const double scale = std::max(1.0, rate);
        const double cutoff = 0.94 / scale;
        m_radius = static_cast<int>(std::ceil(24 * scale));
        const int taps = 2 * m_radius;
        m_coefficients.resize((phaseCount + 1) * taps);
        constexpr double pi = 3.14159265358979323846;
        for (int phase = 0; phase <= phaseCount; ++phase)
        {
            float *weights = m_coefficients.data() + phase * taps;
            const double fraction = double(phase) / phaseCount;
            double total = 0;
            for (int tap = 0; tap < taps; ++tap)
            {
                const double distance = tap - m_radius + 1 - fraction;
                const double angle = pi * cutoff * distance;
                const double windowAngle = pi * distance / m_radius;
                const double window = 0.42 + 0.5 * std::cos(windowAngle) +
                                      0.08 * std::cos(2 * windowAngle);
                const double weight = cutoff * window * (angle == 0 ? 1.0 : std::sin(angle) / angle);
                weights[tap] = static_cast<float>(weight);
                total += weight;
            }
            for (int tap = 0; tap < taps; ++tap)
                weights[tap] /= static_cast<float>(total);
        }
    }

    void render(float *output, const float *source, qint64 sourceFrames,
                double startFrame, qint64 firstFrame, qint64 count, float gain) const
    {
        constexpr int channels = NoteSoundMixer::channels;
        if (m_rate == 1.0)
        {
            // Round the PCM address once. The playback clock and note cues
            // still use the exact media position.
            const qint64 start = std::llround(startFrame) + firstFrame;
            for (qint64 frame = 0; frame < count; ++frame)
            {
                const float *input = source + std::min(start + frame, sourceFrames - 1) * channels;
                for (int channel = 0; channel < channels; ++channel)
                    *output++ = gain * input[channel];
            }
            return;
        }

        const int taps = 2 * m_radius;
        for (qint64 frame = 0; frame < count; ++frame)
        {
            const double position = startFrame + (firstFrame + frame) * m_rate;
            const auto base = static_cast<qint64>(position);
            const double phase = (position - base) * phaseCount;
            const int phaseIndex = std::min(static_cast<int>(phase), phaseCount - 1);
            const auto blend = static_cast<float>(phase - phaseIndex);
            const float *weights = m_coefficients.data() + phaseIndex * taps;
            const qint64 start = base - m_radius + 1;
            float sum[channels] = {};
            for (int tap = 0; tap < taps; ++tap)
            {
                const float weight = weights[tap] + blend * (weights[tap + taps] - weights[tap]);
                const float *input = source + std::clamp(start + tap, qint64(0), sourceFrames - 1) * channels;
                for (int channel = 0; channel < channels; ++channel)
                    sum[channel] += weight * input[channel];
            }
            for (const float value : sum)
                *output++ = gain * value;
        }
    }

private:
    static constexpr int phaseCount = 128;
    double m_rate = 1.0;
    int m_radius = 0;
    std::vector<float> m_coefficients;
};

class PlaybackLimiter
{
    static constexpr int attackFrames = NoteSoundMixer::sampleRate / 200;
    static constexpr int peakHoldFrames = NoteSoundMixer::sampleRate / 1000;

public:
    static constexpr int lookAheadFrames = attackFrames + peakHoldFrames;

    void setBufferCapacity(qint64 frames) { m_attackLimits.resize(frames); }
    void reset() { m_gain = 1.0f; }

    void render(float *output, const float *mix, qint64 count, qint64 previewFrames)
    {
        constexpr int channels = NoteSoundMixer::channels;
        constexpr float attackStep = 1.0f / attackFrames;
        constexpr float releaseStep = 1.0f / (NoteSoundMixer::sampleRate * 0.05f);

        // Bound the gain using upcoming peaks already available to the
        // render thread. Submit the current frames at their original times.
        // Keep the strongest peak in a short window so the gain does not
        // track consecutive samples on the same rising edge.
        struct Peak
        {
            qint64 frame;
            float level;
        };
        std::array<Peak, peakHoldFrames + 1> peaks;
        std::size_t head = 0;
        std::size_t tail = 0;
        float attackLimit = 1.0f;
        for (qint64 frame = count + previewFrames; frame-- > 0;)
        {
            const float *input = mix + frame * channels;
            const float peak = std::max(std::abs(input[0]), std::abs(input[1]));
            if (head < tail && peaks[head % peaks.size()].frame > frame + peakHoldFrames)
                ++head;
            while (head < tail && peaks[(tail - 1) % peaks.size()].level <= peak)
                --tail;
            peaks[tail++ % peaks.size()] = {frame, peak};
            const float windowPeak = peaks[head % peaks.size()].level;
            const float peakLimit = windowPeak > 1.0f ? 1.0f / windowPeak : 1.0f;
            attackLimit = std::min(peakLimit, attackLimit + attackStep);
            if (frame < count)
                m_attackLimits[frame] = attackLimit;
        }
        for (qint64 frame = 0; frame < count; ++frame)
        {
            m_gain = std::min(m_attackLimits[frame], m_gain + (1.0f - m_gain) * releaseStep);
            for (int channel = 0; channel < channels; ++channel)
                *output++ = m_gain * *mix++;
        }
    }

private:
    std::vector<float> m_attackLimits;
    float m_gain = 1.0f;
};
