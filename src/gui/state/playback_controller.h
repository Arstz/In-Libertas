#pragma once

#include "gui/state/playback_rates.h"
#include "gui/state/hitsound_bank.h"
#include "core/chart_project.h"

#include <QtCore/QBuffer>
#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtMultimedia/QAudioDecoder>
#include <QtMultimedia/QAudioSink>
#include <QtMultimedia/QMediaDevices>

#include <chrono>
#include <memory>

class AudioPlaybackStream;
struct AudioPlaybackData;

class PlaybackController final : public QObject {
    Q_OBJECT

public:
    struct ClockSample {
        double chartMilliseconds;
        double monotonicSeconds;
    };
    explicit PlaybackController(QObject* parent = nullptr);
    ~PlaybackController() override;

    [[nodiscard]] qint64 position() const;
    [[nodiscard]] ClockSample sampleClock() const;
    [[nodiscard]] bool isPlaying() const;
    [[nodiscard]] qreal playbackRate() const;
    [[nodiscard]] qreal volume() const;
    [[nodiscard]] qreal effectsVolume() const;
    [[nodiscard]] const QAudioFormat& audioFormat() const;

    void setHitsoundMix(std::shared_ptr<AudioMixData> mix);
    void setHitObjects(const ChartData& chart);
    void setTimingPoints(QVector<infalsus::TimingPoint> timingPoints);
    void setMetronomeEnabled(bool enabled);
    void setManualPlaytest(bool enabled);
    void setHeldHitsounds(bool hold, bool sky);
    void previewHitsound(const QByteArray& samples);
    void stopHitsoundPreview();
    void setChartDuration(qint64 durationMilliseconds);
    void setAudioSource(const QUrl& source);
    void setAudioData(QByteArray audioData, const QUrl& sourceHint);
    void setPosition(qint64 positionMilliseconds);
    void setPlaybackRate(qreal playbackRate);
    void setVolume(qreal volume);
    void setEffectsVolume(qreal volume);
    void togglePlayback();
    void scrubBy(qint64 offsetMilliseconds);
    void increasePlaybackRate();
    void decreasePlaybackRate();

signals:
    void audioError(const QString& message);
    void audioOutputRecovered();
    void audioSourceChanged();
    void audioDecoded(const QByteArray& samples, const QAudioFormat& format);
    void mediaDurationChanged(qint64 durationMilliseconds);
    void positionChanged(qint64 positionMilliseconds);
    void playbackChanged(bool isPlaying);
    void playbackRateChanged(qreal playbackRate);

private slots:
    void updateClock();
    void appendDecodedAudio();
    void finishDecoding();

private:
    friend struct PlaybackControllerTestAccess;

    [[nodiscard]] qint64 clockPosition() const;
    void resetAudioSource();
    void resetAudioPlayback();
    void createAudioDecoder();
    void startAudioPlayback();
    void handleAudioError(const QString& message);
    void handleAudioOutputError(const QString& message);
    void useFallbackClock(const QString& message);
    void handleAudioOutputsChanged();
    void recoverAudioOutput();
    void changePlaybackRate(int direction);
    void restartClock(qint64 positionMilliseconds);
    void stopClock();
    void publishPosition(qint64 positionMilliseconds);

    QBuffer m_audioBuffer;
    QAudioFormat m_audioFormat;
    std::chrono::steady_clock::time_point m_clockAnchor = std::chrono::steady_clock::now();
    std::unique_ptr<QAudioDecoder> m_audioDecoder;
    std::unique_ptr<AudioPlaybackStream> m_audioStream;
    std::unique_ptr<QAudioSink> m_audioSink;
    std::unique_ptr<AudioPlaybackStream> m_previewStream;
    std::unique_ptr<QAudioSink> m_previewSink;
    std::shared_ptr<AudioMixData> m_mix = std::make_shared<AudioMixData>();
    QVector<HitsoundEvent> m_hitsoundEvents;
    QVector<infalsus::TimingPoint> m_timingPoints;
    QTimer m_clockUpdateTimer;
    QTimer m_audioRecoveryTimer;
    QElapsedTimer m_audioProgressTimer;
    QMediaDevices m_mediaDevices;
    QByteArray m_audioOutputId;
    QByteArray m_audioData;
    std::shared_ptr<AudioPlaybackData> m_decodedAudio;
    qint64 m_chartDurationMilliseconds = 0;
    qint64 m_clockAnchorPositionMilliseconds = 0;
    qint64 m_audioStartPositionMilliseconds = 0;
    qint64 m_lastAudioProcessedMicroseconds = 0;
    qint64 m_positionMilliseconds = 0;
    qreal m_playbackRate = infalsus::gui::kFullPlaybackRate;
    bool m_playbackActive = false;
    bool m_hasAudioSource = false;
    bool m_usingFallbackClock = false;
    bool m_audioFailed = false;
    bool m_manualPlaytest = false;
    bool m_holdSound = false;
    bool m_skySound = false;
};
