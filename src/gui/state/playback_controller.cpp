#include "gui/state/playback_controller.h"

#include "gui/state/audio_playback_stream.h"

#include <QtMultimedia/QMediaDevices>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace {

constexpr int kClockUpdateIntervalMilliseconds = 4;
constexpr int kAudioRecoveryIntervalMilliseconds = 1000;
constexpr int kAudioStallTimeoutMilliseconds = 250;
constexpr int kOutputBufferMicroseconds = 30000;
constexpr int kDefaultSampleRate = 48000;
constexpr int kDefaultChannelCount = 2;
using infalsus::gui::kFullPlaybackRate;
using infalsus::gui::kPlaybackRates;

} // namespace

PlaybackController::PlaybackController(QObject* parent)
    : QObject(parent) {
    const QAudioDevice output = QMediaDevices::defaultAudioOutput();
    m_audioOutputId = output.id();
    m_audioFormat = output.preferredFormat();
    if (!m_audioFormat.isValid()) {
        m_audioFormat.setSampleRate(kDefaultSampleRate);
        m_audioFormat.setChannelCount(kDefaultChannelCount);
    }
    m_audioFormat.setSampleFormat(QAudioFormat::Float);
    m_clockUpdateTimer.setInterval(kClockUpdateIntervalMilliseconds);
    m_clockUpdateTimer.setTimerType(Qt::PreciseTimer);
    m_audioRecoveryTimer.setInterval(kAudioRecoveryIntervalMilliseconds);

    connect(&m_clockUpdateTimer, &QTimer::timeout, this, &PlaybackController::updateClock);
    connect(&m_audioRecoveryTimer, &QTimer::timeout, this, &PlaybackController::recoverAudioOutput);
    connect(&m_mediaDevices, &QMediaDevices::audioOutputsChanged, this, &PlaybackController::handleAudioOutputsChanged);
}

PlaybackController::~PlaybackController() {
    stopHitsoundPreview();
    m_audioDecoder.reset();
    resetAudioPlayback();
}

qint64 PlaybackController::position() const {
    return m_positionMilliseconds;
}

PlaybackController::ClockSample PlaybackController::sampleClock() const {
    const auto now = std::chrono::steady_clock::now();
    double position = m_positionMilliseconds;
    if (m_playbackActive) {
        if (m_usingFallbackClock) {
            position = m_clockAnchorPositionMilliseconds
                + std::chrono::duration<double, std::milli>(now - m_clockAnchor).count() * m_playbackRate;
        } else if (m_audioSink) {
            position = m_audioStartPositionMilliseconds + m_audioSink->processedUSecs() * m_playbackRate / 1000.0;
        }
    }
    return {position, std::chrono::duration<double>(now.time_since_epoch()).count()};
}

void PlaybackController::setManualPlaytest(const bool enabled) {
    m_manualPlaytest = enabled;
    setHeldHitsounds(false, false);
    resetAudioPlayback();
}

void PlaybackController::setHeldHitsounds(const bool hold, const bool sky) {
    if (m_holdSound == hold && m_skySound == sky) {
        return;
    }
    m_holdSound = hold;
    m_skySound = sky;
    if (m_audioStream) {
        m_audioStream->setLiveLoop(HitsoundKind::HoldHeld, hold);
        m_audioStream->setLiveLoop(HitsoundKind::FieldHeld, sky);
    }
}

bool PlaybackController::isPlaying() const {
    return m_playbackActive;
}

qreal PlaybackController::playbackRate() const {
    return m_playbackRate;
}

qreal PlaybackController::volume() const {
    return m_mix->songVolume.load();
}

qreal PlaybackController::effectsVolume() const {
    return m_mix->effectsVolume.load();
}

const QAudioFormat& PlaybackController::audioFormat() const {
    return m_audioFormat;
}

void PlaybackController::setHitsoundMix(std::shared_ptr<AudioMixData> mix) {
    mix->songVolume = volume();
    mix->effectsVolume = effectsVolume();
    mix->metronomeEnabled = m_mix->metronomeEnabled.load();
    m_mix = std::move(mix);
}

void PlaybackController::setHitObjects(const ChartData& chart) {
    m_hitsoundEvents = hitsoundEventsForChart(chart);
    if (m_audioStream) {
        m_audioStream->setHitsoundEvents(m_manualPlaytest ? QVector<HitsoundEvent>{} : m_hitsoundEvents);
    }
}

void PlaybackController::setTimingPoints(QVector<infalsus::TimingPoint> timingPoints) {
    m_timingPoints = std::move(timingPoints);
    if (m_audioStream) {
        m_audioStream->setTimingPoints(m_timingPoints);
    }
}

void PlaybackController::setMetronomeEnabled(const bool enabled) {
    m_mix->metronomeEnabled = enabled;
    if (enabled) {
        stopHitsoundPreview();
    }
}

void PlaybackController::previewHitsound(const QByteArray& samples) {
    if (samples.isEmpty() || m_mix->metronomeEnabled.load()) {
        return;
    }
    if (m_playbackActive && m_audioStream) {
        m_audioStream->preview(samples);
        return;
    }
    stopHitsoundPreview();
    const qint64 duration = (m_audioFormat.durationForBytes(samples.size()) + 999) / 1000;
    m_previewStream = std::make_unique<AudioPlaybackStream>(QByteArray(), m_audioFormat, 0, duration, kFullPlaybackRate);
    m_previewStream->setMix(m_mix, {});
    m_previewStream->preview(samples);
    m_previewSink = std::make_unique<QAudioSink>(m_audioFormat);
    m_previewSink->start(m_previewStream.get());
}

void PlaybackController::stopHitsoundPreview() {
    if (m_previewSink) {
        m_previewSink->reset();
        m_previewSink.reset();
    }
    m_previewStream.reset();
}

void PlaybackController::setChartDuration(const qint64 durationMilliseconds) {
    const qint64 clampedDuration = std::max<qint64>(durationMilliseconds, 0);
    const qint64 currentPosition = m_playbackActive ? clockPosition() : m_positionMilliseconds;

    if (m_chartDurationMilliseconds == clampedDuration) {
        return;
    }
    m_chartDurationMilliseconds = clampedDuration;
    resetAudioPlayback();
    publishPosition(currentPosition);
    if (m_playbackActive) {
        if (m_usingFallbackClock) {
            restartClock(m_positionMilliseconds);
        } else {
            startAudioPlayback();
        }
    }
}

void PlaybackController::setAudioSource(const QUrl& source) {
    resetAudioSource();
    m_hasAudioSource = !source.isEmpty();
    if (!m_hasAudioSource) {
        return;
    }

    createAudioDecoder();
    m_audioDecoder->setSource(source);
    m_audioDecoder->start();
}

void PlaybackController::setAudioData(QByteArray audioData, const QUrl& sourceHint) {
    Q_UNUSED(sourceHint)

    resetAudioSource();
    m_audioData = std::move(audioData);
    m_hasAudioSource = !m_audioData.isEmpty();
    if (!m_hasAudioSource) {
        return;
    }

    m_audioBuffer.setBuffer(&m_audioData);
    m_audioBuffer.open(QIODevice::ReadOnly);
    createAudioDecoder();
    m_audioDecoder->setSourceDevice(&m_audioBuffer);
    m_audioDecoder->start();
}

void PlaybackController::setPosition(const qint64 positionMilliseconds) {
    const qint64 clampedPosition = std::clamp(positionMilliseconds, qint64(0), m_chartDurationMilliseconds);

    if (m_positionMilliseconds == clampedPosition) {
        return;
    }
    m_positionMilliseconds = clampedPosition;
    resetAudioPlayback();
    if (m_playbackActive) {
        if (m_usingFallbackClock) {
            restartClock(clampedPosition);
        } else {
            startAudioPlayback();
        }
    }
    emit positionChanged(m_positionMilliseconds);
}

void PlaybackController::setPlaybackRate(const qreal playbackRate) {
    const qreal clampedRate = std::clamp(playbackRate, kPlaybackRates.back(), kPlaybackRates.front());
    const qint64 currentPosition = m_playbackActive ? clockPosition() : m_positionMilliseconds;

    if (!std::isfinite(clampedRate) || qFuzzyCompare(m_playbackRate, clampedRate)) {
        return;
    }
    m_playbackRate = clampedRate;
    resetAudioPlayback();
    publishPosition(currentPosition);
    if (m_playbackActive) {
        if (m_usingFallbackClock) {
            restartClock(m_positionMilliseconds);
        } else {
            startAudioPlayback();
        }
    }
    emit playbackRateChanged(m_playbackRate);
}

void PlaybackController::setVolume(const qreal volume) {
    m_mix->songVolume = std::clamp(volume, qreal(0.0), qreal(1.0));
}

void PlaybackController::setEffectsVolume(const qreal volume) {
    m_mix->effectsVolume = std::clamp(volume, qreal(0.0), qreal(1.0));
}

void PlaybackController::togglePlayback() {
    if (isPlaying()) {
        if (m_audioSink) {
            m_audioSink->suspend();
        }
        const qint64 currentPosition = clockPosition();

        m_playbackActive = false;
        m_audioRecoveryTimer.stop();
        stopClock();
        publishPosition(currentPosition);
        emit playbackChanged(false);
        return;
    }

    if (m_positionMilliseconds >= m_chartDurationMilliseconds) {
        setPosition(0);
    }
    m_playbackActive = true;
    stopHitsoundPreview();
    if (m_audioFailed) {
        m_usingFallbackClock = true;
        restartClock(m_positionMilliseconds);
    } else if (m_audioSink) {
        m_audioSink->resume();
        m_audioProgressTimer.start();
        m_clockUpdateTimer.start();
    } else {
        if (m_usingFallbackClock) {
            restartClock(m_positionMilliseconds);
        }
        startAudioPlayback();
    }
    emit playbackChanged(true);
}

void PlaybackController::scrubBy(const qint64 offsetMilliseconds) {
    setPosition(m_positionMilliseconds + offsetMilliseconds);
}

void PlaybackController::increasePlaybackRate() {
    changePlaybackRate(-1);
}

void PlaybackController::decreasePlaybackRate() {
    changePlaybackRate(1);
}

void PlaybackController::updateClock() {
    if (!m_playbackActive) {
        stopClock();
        return;
    }
    bool audioFinished = false;
    if (m_audioSink) {
        const auto error = m_audioSink->error();
        const auto state = m_audioSink->state();
        if (error != QAudio::NoError && error != QAudio::UnderrunError) {
            handleAudioOutputError(QStringLiteral("Audio output failed (%1).").arg(static_cast<int>(error)));
            return;
        }
        if (state == QAudio::StoppedState) {
            handleAudioOutputError(QStringLiteral("Audio output stopped unexpectedly."));
            return;
        }
        audioFinished = state == QAudio::IdleState && m_audioStream->atEnd();
    }

    const qint64 updatedPosition = clockPosition();
    if ((!m_audioSink && updatedPosition >= m_chartDurationMilliseconds) || audioFinished) {
        m_playbackActive = false;
        m_audioRecoveryTimer.stop();
        resetAudioPlayback();
        stopClock();
        publishPosition(m_chartDurationMilliseconds);
        emit playbackChanged(false);
        return;
    }
    if (m_audioSink) {
        const qint64 processedMicroseconds = m_audioSink->processedUSecs();
        const bool waitingForDecodedAudio = !m_audioStream->atEnd() && m_audioStream->bytesAvailable() == 0
            && m_audioSink->bytesFree() >= m_audioSink->bufferSize();
        if (processedMicroseconds != m_lastAudioProcessedMicroseconds || waitingForDecodedAudio) {
            m_lastAudioProcessedMicroseconds = processedMicroseconds;
            m_audioProgressTimer.restart();
        } else if (m_audioProgressTimer.hasExpired(kAudioStallTimeoutMilliseconds)) {
            handleAudioOutputError(QStringLiteral("Audio output stopped advancing."));
            return;
        }
    }
    publishPosition(updatedPosition);
}

void PlaybackController::appendDecodedAudio() {
    if (m_audioFailed) {
        return;
    }
    while (m_audioDecoder->bufferAvailable()) {
        const QAudioBuffer buffer = m_audioDecoder->read();

        if (!buffer.isValid()) {
            continue;
        }
        if (buffer.format() != m_audioFormat) {
            handleAudioError(QStringLiteral("The audio decoder returned an unsupported playback format."));
            return;
        }
        m_decodedAudio->samples.append(buffer.constData<char>(), buffer.byteCount());
    }
    if (m_audioStream) {
        m_audioStream->sourceUpdated();
    }
    if (m_playbackActive && !m_usingFallbackClock) {
        startAudioPlayback();
    }
}

void PlaybackController::finishDecoding() {
    appendDecodedAudio();
    if (m_audioFailed) {
        return;
    }
    if (m_decodedAudio->samples.isEmpty()) {
        handleAudioError(QStringLiteral("The song contains no decodable audio."));
        return;
    }

    m_decodedAudio->complete = true;
    if (m_audioStream) {
        m_audioStream->sourceUpdated();
    }
    emit mediaDurationChanged(m_audioFormat.durationForBytes(m_decodedAudio->samples.size()) / 1000);
    emit audioDecoded(m_decodedAudio->samples, m_audioFormat);
    if (m_playbackActive && !m_usingFallbackClock) {
        startAudioPlayback();
    }
}

qint64 PlaybackController::clockPosition() const {
    if (!m_usingFallbackClock) {
        if (!m_audioSink) {
            return m_positionMilliseconds;
        }

        return m_audioStartPositionMilliseconds
            + static_cast<qint64>(std::llround(m_audioSink->processedUSecs() * m_playbackRate / 1000.0));
    }
    const auto elapsed = std::chrono::steady_clock::now() - m_clockAnchor;
    const qreal elapsedMilliseconds = std::chrono::duration<qreal, std::milli>(elapsed).count();

    return m_clockAnchorPositionMilliseconds
        + static_cast<qint64>(std::llround(elapsedMilliseconds * m_playbackRate));
}

void PlaybackController::resetAudioSource() {
    const bool wasPlaying = m_playbackActive;

    m_playbackActive = false;
    m_audioRecoveryTimer.stop();
    stopClock();
    m_audioDecoder.reset();
    resetAudioPlayback();
    m_audioBuffer.close();
    m_audioBuffer.setBuffer(nullptr);
    m_audioData.clear();
    m_decodedAudio.reset();
    m_hasAudioSource = false;
    m_usingFallbackClock = false;
    m_audioFailed = false;
    emit audioSourceChanged();
    if (wasPlaying) {
        emit playbackChanged(false);
    }
}

void PlaybackController::resetAudioPlayback() {
    if (m_audioSink) {
        m_audioSink->reset();
        m_audioSink.reset();
    }
    m_audioStream.reset();
}

void PlaybackController::createAudioDecoder() {
    m_decodedAudio = std::make_shared<AudioPlaybackData>();
    m_decodedAudio->complete = false;
    m_audioDecoder = std::make_unique<QAudioDecoder>();
    m_audioDecoder->setAudioFormat(m_audioFormat);
    connect(m_audioDecoder.get(), &QAudioDecoder::bufferReady, this, &PlaybackController::appendDecodedAudio);
    connect(m_audioDecoder.get(), &QAudioDecoder::finished, this, &PlaybackController::finishDecoding);
    connect(m_audioDecoder.get(), &QAudioDecoder::durationChanged, this, &PlaybackController::mediaDurationChanged);
    connect(m_audioDecoder.get(), qOverload<QAudioDecoder::Error>(&QAudioDecoder::error), this,
        [this](QAudioDecoder::Error) { handleAudioError(m_audioDecoder->errorString()); });
}

void PlaybackController::startAudioPlayback() {
    if (m_playbackActive && m_usingFallbackClock && !m_audioFailed) {
        m_audioRecoveryTimer.start();
    }
    if (m_audioSink || (m_hasAudioSource && (!m_decodedAudio || m_decodedAudio->samples.isEmpty())) || m_audioFailed
        || m_chartDurationMilliseconds <= m_positionMilliseconds) {
        return;
    }

    m_audioStartPositionMilliseconds = m_positionMilliseconds;
    if (!m_audioStream) {
        const auto source = m_hasAudioSource ? m_decodedAudio : std::make_shared<AudioPlaybackData>();
        m_audioStream = std::make_unique<AudioPlaybackStream>(source, m_audioFormat,
            m_positionMilliseconds, m_chartDurationMilliseconds, m_playbackRate);
        m_audioStream->setMix(m_mix, m_manualPlaytest ? QVector<HitsoundEvent>{} : m_hitsoundEvents);
        m_audioStream->setTimingPoints(m_timingPoints);
        m_audioStream->setLiveLoop(HitsoundKind::HoldHeld, m_holdSound);
        m_audioStream->setLiveLoop(HitsoundKind::FieldHeld, m_skySound);
    }
    if (m_audioStream->bytesAvailable() == 0) {
        return;
    }
    const QAudioDevice output = QMediaDevices::defaultAudioOutput();
    m_audioOutputId = output.id();
    if (output.isNull()) {
        handleAudioOutputError(QStringLiteral("No audio output device is available."));
        return;
    }
    m_audioSink = std::make_unique<QAudioSink>(output, m_audioFormat);
    m_audioSink->setBufferSize(m_audioFormat.bytesForDuration(kOutputBufferMicroseconds));
    m_audioSink->start(m_audioStream.get());
    if (m_audioSink->error() != QAudio::NoError) {
        handleAudioOutputError(QStringLiteral("Could not start audio output (%1).").arg(static_cast<int>(m_audioSink->error())));
        return;
    }
    if (m_audioSink->state() == QAudio::StoppedState) {
        handleAudioOutputError(QStringLiteral("Audio output did not start."));
        return;
    }
    const bool recovered = m_usingFallbackClock;
    m_usingFallbackClock = false;
    m_audioRecoveryTimer.stop();
    m_lastAudioProcessedMicroseconds = m_audioSink->processedUSecs();
    m_audioProgressTimer.start();
    m_clockUpdateTimer.start();
    if (recovered) {
        emit audioOutputRecovered();
    }
}

void PlaybackController::handleAudioError(const QString& message) {
    if (m_audioFailed) {
        return;
    }
    m_audioFailed = true;
    m_audioRecoveryTimer.stop();
    useFallbackClock(message);
}

void PlaybackController::handleAudioOutputError(const QString& message) {
    const bool alreadyUsingFallback = m_usingFallbackClock;
    useFallbackClock(alreadyUsingFallback ? QString() : message);
    if (m_playbackActive && !m_audioFailed) {
        m_audioRecoveryTimer.start();
    }
}

void PlaybackController::useFallbackClock(const QString& message) {
    const qint64 currentPosition = m_playbackActive
        ? std::max(m_positionMilliseconds, clockPosition()) : m_positionMilliseconds;

    resetAudioPlayback();
    m_usingFallbackClock = true;
    if (m_playbackActive) {
        publishPosition(currentPosition);
        restartClock(m_positionMilliseconds);
    }
    if (!message.isEmpty()) {
        emit audioError(message);
    }
}

void PlaybackController::handleAudioOutputsChanged() {
    const QByteArray outputId = QMediaDevices::defaultAudioOutput().id();
    if (outputId == m_audioOutputId && !m_audioRecoveryTimer.isActive()) {
        return;
    }
    m_audioOutputId = outputId;
    recoverAudioOutput();
}

void PlaybackController::recoverAudioOutput() {
    const qint64 currentPosition = m_playbackActive
        ? std::max(m_positionMilliseconds, clockPosition()) : m_positionMilliseconds;

    stopHitsoundPreview();
    resetAudioPlayback();
    publishPosition(currentPosition);
    if (m_playbackActive) {
        if (m_usingFallbackClock) {
            restartClock(m_positionMilliseconds);
        }
        startAudioPlayback();
    }
}

void PlaybackController::changePlaybackRate(const int direction) {
    const auto current = std::find(kPlaybackRates.cbegin(), kPlaybackRates.cend(), m_playbackRate);
    const int currentIndex = current == kPlaybackRates.cend()
        ? 0
        : static_cast<int>(std::distance(kPlaybackRates.cbegin(), current));
    const int requestedIndex = std::clamp(currentIndex + direction, 0, static_cast<int>(kPlaybackRates.size()) - 1);

    setPlaybackRate(kPlaybackRates.at(static_cast<std::size_t>(requestedIndex)));
}

void PlaybackController::restartClock(const qint64 positionMilliseconds) {
    m_clockAnchorPositionMilliseconds = positionMilliseconds;
    m_clockAnchor = std::chrono::steady_clock::now();
    m_clockUpdateTimer.start();
}

void PlaybackController::stopClock() {
    m_clockUpdateTimer.stop();
}

void PlaybackController::publishPosition(const qint64 positionMilliseconds) {
    const qint64 clampedPosition = std::clamp(positionMilliseconds, qint64(0), m_chartDurationMilliseconds);

    if (m_positionMilliseconds == clampedPosition) {
        return;
    }
    m_positionMilliseconds = clampedPosition;
    emit positionChanged(m_positionMilliseconds);
}
