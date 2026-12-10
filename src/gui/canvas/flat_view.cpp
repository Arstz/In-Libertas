#include "gui/canvas/flat_view.h"

#include "core/field_easing.h"

#include "core/timing_grid.h"
#include "gui/app/game_palette.h"
#include "gui/widgets/splitter_grip.h"

#include <QtGui/QPaintEvent>
#include <QtGui/QFontMetricsF>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QCursor>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QResizeEvent>
#include <QtGui/QWheelEvent>
#include <QtCore/QLineF>
#include <QtCore/QHash>
#include <QtCore/QMap>
#include <QtCore/QEvent>
#include <QtCore/QSet>
#include <QtCore/QThreadPool>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <functional>
#include <limits>
#include <numbers>
#include <utility>

namespace infalsus::gui {

namespace {

constexpr double kMinimumPixelsPerSecond = 48.0;
constexpr double kMaximumPixelsPerSecond = kWaveformPointsPerSecond;
constexpr double kZoomStepFactor = 1.35;
constexpr double kWaveformDividerWidth = 6.0;
constexpr double kMinimumChartWidth = 120.0;
constexpr double kWaveformDividerOpacity = 0.35;
constexpr double kWaveformEventLineWidth = 2.0;
constexpr double kWaveformEventLabelPadding = 3.0;
constexpr double kWaveformEventLabelLineGap = 3.0;
constexpr double kWaveformEventLabelSpacing = 6.0;
constexpr int kWaveformEventValuePrecision = 12;
constexpr double kMargin = 0.0;
constexpr double kPlayheadWidth = 6.0;
constexpr qint64 kTapDurationMilliseconds = 30;
constexpr qint64 kHoldPlacementThresholdMilliseconds = 80;
constexpr double kFloorEndEdgeHitDistance = 8.0;
constexpr double kDefaultFieldWidth = 0.18;
constexpr double kMouseDragDistance = 4.0;
constexpr int kFieldSamples = 18;
constexpr int kFieldFillAlpha = 105;
constexpr double kFieldContourWidth = 1.5;
constexpr double kMillisecondsPerSecond = 1000.0;
constexpr double kFieldControlRadius = 5.0;
constexpr double kFieldEdgeHitDistance = 10.0;
constexpr double kFieldSnapCoordinateDistance = 0.035;
constexpr double kSkyGridSnapDistancePixels = 8.0;
constexpr int kFloorLaneCount = 6;
constexpr qint64 kFieldSnapTimeDistanceMilliseconds = 32;
constexpr std::uint32_t kFieldLinear = 0x24U;
constexpr int kFlickTrailSamples = 18;
constexpr double kFlickTriangleHeight = 45.0;
constexpr double kMinimumFlickTrailWidth = 0.06;
constexpr auto kCenterSineOut = fieldEasingFlag(FieldEasing::SineOut, false);
constexpr auto kCenterSineIn = fieldEasingFlag(FieldEasing::SineIn, false);
constexpr auto kWidthSineOut = fieldEasingFlag(FieldEasing::SineOut, true);
constexpr auto kWidthSineIn = fieldEasingFlag(FieldEasing::SineIn, true);
constexpr int kInactiveOpacity = 50;

struct WaveformEventLabel {
    QString text;
    QColor color;
};

[[nodiscard]] double drawWaveformEvent(QPainter& painter, const QRectF& area, const double y,
    const WaveformEventLabel& label, const double labelLeft, const int lineIndex) {
    const QFontMetricsF metrics(painter.font());
    const double labelHeight = metrics.height() + kWaveformEventLabelPadding * 2.0;
    const QRectF labelArea(labelLeft, y - labelHeight - kWaveformEventLabelLineGap,
        metrics.horizontalAdvance(label.text) + kWaveformEventLabelPadding * 2.0, labelHeight);
    const double lineY = y + lineIndex * kWaveformEventLineWidth;

    painter.setPen(QPen(label.color, kWaveformEventLineWidth));
    painter.drawLine(QPointF(area.left(), lineY), QPointF(area.right(), lineY));
    painter.fillRect(labelArea, palette::panel);
    painter.setPen(label.color);
    painter.drawText(labelArea.adjusted(kWaveformEventLabelPadding, 0.0, -kWaveformEventLabelPadding, 0.0),
        Qt::AlignLeft | Qt::AlignVCenter, label.text);

    return labelArea.width();
}

class WaveformDivider final : public QWidget {
public:
    WaveformDivider(QWidget* parent, std::function<void(double)> resize)
        : QWidget(parent), m_resize(std::move(resize)) {
        setCursor(Qt::SplitHCursor);
        setToolTip(QStringLiteral("Drag to resize or fold the waveform"));
    }

protected:
    bool event(QEvent* event) override {
        if (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::UngrabMouse
            || event->type() == QEvent::Hide) {
            m_dragging = false;
        }
        return QWidget::event(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (m_dragging) {
            event->accept();
            return;
        }
        if (event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }
        m_pressOffset = event->position().x();
        m_pressGlobalX = event->globalPosition().x();
        m_dragging = true;
        m_dragMoved = false;
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (!m_dragging || !(event->buttons() & Qt::LeftButton)) {
            m_dragging = false;
            event->ignore();
            return;
        }
        m_dragMoved = m_dragMoved || event->globalPosition().x() != m_pressGlobalX;
        if (m_dragMoved) {
            resizeAt(event->globalPosition());
        }
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (!m_dragging) {
            event->ignore();
            return;
        }
        if (event->button() != Qt::LeftButton) {
            event->accept();
            return;
        }
        if (m_dragMoved || event->globalPosition().x() != m_pressGlobalX) {
            resizeAt(event->globalPosition());
        }
        m_dragging = false;
        event->accept();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), palette::panel);
        painter.setPen(palette::gridLine);
        painter.drawLine(width() / 2, 0, width() / 2, height());
        painter.setPen(palette::text);
        const int gripY = splitterGripY(this, rect());
        for (const int offset : {-4, 0, 4}) {
            painter.drawLine(1, gripY + offset, width() - 2, gripY + offset);
        }
    }

private:
    void resizeAt(const QPointF& globalPosition) {
        m_resize(parentWidget()->mapFromGlobal(globalPosition.toPoint()).x() - m_pressOffset);
    }

    std::function<void(double)> m_resize;
    double m_pressOffset = 0.0;
    double m_pressGlobalX = 0.0;
    bool m_dragging = false;
    bool m_dragMoved = false;
};

[[nodiscard]] std::uint64_t nextFieldGroupId(const ChartData& chart) {
    QSet<std::uint64_t> usedIds;
    std::uint64_t groupId = 0;
    for (const ChartNote& note : chart.notes) {
        if (note.kind == NoteKind::Sky) {
            usedIds.insert(note.groupId);
        }
    }
    while (usedIds.contains(groupId)) {
        ++groupId;
    }

    return groupId;
}

struct LaneSpan {
    double left = 0.0;
    double right = 1.0;
};

struct SkySpan {
    double left = 0.0;
    double right = 1.0;
};

struct TransformCornerHandle {
    QRectF rectangle;
    Qt::Edges edges;
};

[[nodiscard]] std::array<TransformCornerHandle, 4> transformCornerHandles(const QRectF& bounds) {
    constexpr double size = kFieldControlRadius * 2.0;
    const double insetX = std::min(kFieldControlRadius, bounds.width() / 3.0);
    const double insetY = std::min(kFieldControlRadius, bounds.height() / 3.0);
    const double left = bounds.left() + insetX - size;
    const double right = bounds.right() - insetX;
    const double top = bounds.top() + insetY - size;
    const double bottom = bounds.bottom() - insetY;
    return {{
        {QRectF(left, top, size, size), Qt::LeftEdge | Qt::TopEdge},
        {QRectF(right, top, size, size), Qt::RightEdge | Qt::TopEdge},
        {QRectF(left, bottom, size, size), Qt::LeftEdge | Qt::BottomEdge},
        {QRectF(right, bottom, size, size), Qt::RightEdge | Qt::BottomEdge},
    }};
}

[[nodiscard]] bool isMultiLane(const ChartNote& note) {
    constexpr double kSingleLaneWidth = 0.25;

    return note.side == FloorSide::Central
        && std::max(note.startWidth, note.endWidth) > kSingleLaneWidth;
}

[[nodiscard]] QColor groundColor(const ChartNote& note, const int opacity) {
    if (note.side == FloorSide::LeftOuter) {
        return palette::withAlpha(palette::outerNotePurple, opacity);
    }
    if (note.side == FloorSide::RightOuter) {
        return palette::withAlpha(palette::outerNoteRed, opacity);
    }
    if (note.kind == NoteKind::Hold) {
        return palette::withAlpha(palette::floorNoteBlue, opacity);
    }
    if (!isMultiLane(note)) {
        return palette::withAlpha(palette::floorNoteBlue, opacity);
    }

    return palette::withAlpha(palette::white, opacity);
}

[[nodiscard]] LaneSpan laneSpan(const ChartNote& note, const double firstLaneCenter, const double width) {
    switch (note.side) {
    case FloorSide::LeftOuter:
        return {.left = 0.0, .right = 1.0};
    case FloorSide::RightOuter:
        return {.left = 5.0, .right = 6.0};
    case FloorSide::Central: {
        const int firstLane = std::clamp(static_cast<int>(std::lround(firstLaneCenter * 4.0)), 1, 4);
        const int laneCount = std::clamp(static_cast<int>(std::lround(width * 4.0)), 1, 5 - firstLane);

        return {.left = static_cast<double>(firstLane), .right = static_cast<double>(firstLane + laneCount)};
    }
    default:
        return {};
    }
}

[[nodiscard]] FloorSide floorSideForLane(const int lane) {
    if (lane == 0) {
        return FloorSide::LeftOuter;
    }
    if (lane == 5) {
        return FloorSide::RightOuter;
    }

    return FloorSide::Central;
}

[[nodiscard]] bool isGroundHitObject(const ChartNote& hitObject) {
    return hitObject.kind != NoteKind::Sky && hitObject.kind != NoteKind::Flick;
}

[[nodiscard]] qint64 transformEndTime(const ChartNote& hitObject) {
    return hitObject.kind == NoteKind::Tap || hitObject.kind == NoteKind::Flick
        ? hitObject.startMilliseconds : std::max(hitObject.startMilliseconds, hitObject.endMilliseconds);
}

void translateFloorHitObject(ChartNote& hitObject, const int lanes) {
    const LaneSpan start = laneSpan(hitObject, hitObject.startX, hitObject.startWidth);
    const LaneSpan end = laneSpan(hitObject, hitObject.endX, hitObject.endWidth);
    hitObject.side = floorSideForLane(static_cast<int>(start.left) + lanes);
    if (hitObject.side == FloorSide::Central) {
        hitObject.startX = (start.left + lanes) / 4.0;
        hitObject.endX = (end.left + lanes) / 4.0;
        hitObject.startWidth = (start.right - start.left) / 4.0;
        hitObject.endWidth = (end.right - end.left) / 4.0;
    } else {
        hitObject.startX = 0.0;
        hitObject.endX = 0.0;
        hitObject.startWidth = 1.0;
        hitObject.endWidth = 1.0;
    }
}

[[nodiscard]] double easingFor(const std::uint32_t auxiliary, const bool rightSide, const double progress) {
    return fieldEdgeProgress(auxiliary, rightSide, progress);
}

[[nodiscard]] double fieldLeftEdge(const ChartNote& hitObject, const bool atStart) {
    const double center = atStart ? hitObject.startX : hitObject.endX;
    const double width = atStart ? hitObject.startWidth : hitObject.endWidth;

    return center - width * 0.5;
}

[[nodiscard]] double fieldRightEdge(const ChartNote& hitObject, const bool atStart) {
    const double center = atStart ? hitObject.startX : hitObject.endX;
    const double width = atStart ? hitObject.startWidth : hitObject.endWidth;

    return center + width * 0.5;
}

void setFieldEndpoint(ChartNote& hitObject, const bool atStart, const double left, const double right) {
    const double clampedLeft = std::clamp(left, 0.0, 1.0 - kMinimumFieldWidth);
    const double clampedRight = std::clamp(right, clampedLeft + kMinimumFieldWidth, 1.0);
    const double center = (clampedLeft + clampedRight) * 0.5;
    const double width = clampedRight - clampedLeft;
    if (atStart) {
        hitObject.startX = center;
        hitObject.startWidth = width;
    } else {
        hitObject.endX = center;
        hitObject.endWidth = width;
    }
}

[[nodiscard]] SkySpan flickSpan(const ChartNote& hitObject) {
    const double width = std::clamp(
        hitObject.startWidth > 0.0 ? hitObject.startWidth : hitObject.endWidth,
        kMinimumFlickTrailWidth,
        1.0);

    return {
        .left = hitObject.startX - width * 0.5,
        .right = hitObject.startX + width * 0.5,
    };
}

void setFlickSpan(ChartNote& hitObject, const double left, const double right) {
    const double clampedLeft = std::clamp(left, 0.0, 1.0 - kMinimumFlickWidth);
    const double clampedRight = std::clamp(right, clampedLeft + kMinimumFlickWidth, 1.0);
    const double center = (clampedLeft + clampedRight) * 0.5;
    const double width = clampedRight - clampedLeft;
    hitObject.startX = center;
    hitObject.endX = center;
    hitObject.startWidth = width;
    hitObject.endWidth = width;
}

} // namespace

FlatView::FlatView(QWidget* parent)
    : QOpenGLWidget(parent) {
    setMinimumSize(180, 300);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    m_waveformDivider = new WaveformDivider(this, [this](const double position) {
        const double maximumWidth = std::max(0.0,
            width() - 2.0 * kMargin - kWaveformDividerWidth - kMinimumChartWidth);
        setWaveformWidth(std::clamp(position - kMargin, 0.0, maximumWidth));
    });
    updateWaveformDividerGeometry();
}

FlatView::~FlatView() {
    if (m_waveformWatcher) {
        m_waveformWatcher->cancel();
    }
}

void FlatView::setChart(const ChartData& chart) {
    finishSelectionTransform();
    m_chart = chart;
    invalidateFieldGroups();
    updateToolCursor();
    update();
}

void FlatView::setPlaybackPosition(const qint64 positionMilliseconds) {
    if (m_playbackPositionMilliseconds == positionMilliseconds) {
        return;
    }

    m_playbackPositionMilliseconds = positionMilliseconds;
    updateToolCursor();
    update();
}

void FlatView::setPlayheadColor(const QColor& color) {
    if (m_playheadColor == color) {
        return;
    }

    m_playheadColor = color;
    update();
}

void FlatView::setMinimumNoteSizePixels(const int size) {
    if (m_minimumNoteSizePixels == size) {
        return;
    }

    m_minimumNoteSizePixels = size;
    updateToolCursor();
    update();
}

void FlatView::setInvertMousewheelScroll(const bool inverted) {
    if (m_invertMousewheelScroll == inverted) {
        return;
    }

    m_invertMousewheelScroll = inverted;
}

void FlatView::setConvertNoteHoldOnResize(const bool enabled) {
    m_convertNoteHoldOnResize = enabled;
    updateToolCursor();
}

void FlatView::setMode(const FlatViewMode mode) {
    m_mode = mode;
    updateToolCursor();
    update();
}

void FlatView::setSkyGridEnabled(const bool enabled) {
    if (m_skyGridEnabled == enabled) {
        return;
    }
    m_skyGridEnabled = enabled;
    update();
}

void FlatView::setSkyGridDivisor(const int divisor) {
    const int clampedDivisor = std::clamp(divisor, 1, 4);
    if (m_skyGridDivisor == clampedDivisor) {
        return;
    }
    m_skyGridDivisor = clampedDivisor;
    update();
}

void FlatView::setTool(const EditorTool tool) {
    if (m_tool == tool) {
        return;
    }

    finishSelectionTransform();
    m_tool = tool;
    updateToolCursor();
    update();
}

void FlatView::setGridDuration(const qint64 durationMilliseconds) {
    m_gridDurationMilliseconds = std::max<qint64>(1, durationMilliseconds);
}

void FlatView::setDivisor(const int divisor) {
    if (m_divisor == divisor) {
        return;
    }

    m_divisor = divisor;
    update();
}

void FlatView::setTimingPoints(QVector<TimingPoint> timingPoints) {
    std::sort(timingPoints.begin(), timingPoints.end(), [](const TimingPoint& first, const TimingPoint& second) {
        return first.timeMilliseconds < second.timeMilliseconds;
    });
    m_timingPoints = std::move(timingPoints);
    update();
}

void FlatView::setSpeedEvents(QVector<SpeedEvent> speedEvents) {
    std::stable_sort(speedEvents.begin(), speedEvents.end(), [](const SpeedEvent& first, const SpeedEvent& second) {
        return first.timeMilliseconds < second.timeMilliseconds;
    });
    m_speedEvents = std::move(speedEvents);
    update();
}

void FlatView::setLaneEvents(QVector<LaneEvent> laneEvents) {
    std::stable_sort(laneEvents.begin(), laneEvents.end(), [](const LaneEvent& first, const LaneEvent& second) {
        return first.timeMilliseconds < second.timeMilliseconds;
    });
    m_laneEvents = std::move(laneEvents);
    update();
}

void FlatView::setBookmarks(QVector<BookmarkEvent> bookmarks) {
    m_bookmarks = std::move(bookmarks);
    update();
}

void FlatView::setSelectedHitObjects(QVector<int> indexes) {
    indexes.erase(std::remove_if(indexes.begin(), indexes.end(), [this](const int index) {
        return index < 0 || index >= m_chart.notes.size();
    }), indexes.end());
    std::sort(indexes.begin(), indexes.end());
    indexes.erase(std::unique(indexes.begin(), indexes.end()), indexes.end());
    if (m_selectedHitObjects == indexes) {
        return;
    }

    finishSelectionTransform();
    m_selectedHitObjects = std::move(indexes);
    m_selectedHitObjectIndexes.clear();
    m_selectedHitObjectIndexes.reserve(m_selectedHitObjects.size());
    for (const int index : m_selectedHitObjects) {
        m_selectedHitObjectIndexes.insert(index);
    }
    updateToolCursor();
    update();
}

void FlatView::clearWaveform() {
    if (m_waveformWatcher) {
        m_waveformWatcher->cancel();
        delete m_waveformWatcher;
        m_waveformWatcher = nullptr;
    }
    m_waveformPeaks.clear();
    m_waveformMillisecondsPerPeak = 0.0;
    update();
}

void FlatView::setDecodedAudio(QByteArray samples, const QAudioFormat& format) {
    QPromise<WaveformData> promise;

    clearWaveform();
    m_waveformWatcher = new QFutureWatcher<WaveformData>(this);
    connect(m_waveformWatcher, &QFutureWatcher<WaveformData>::finished, this, [this] {
        if (m_waveformWatcher->isCanceled()) {
            return;
        }
        try {
            WaveformData waveform = m_waveformWatcher->result();
            m_waveformPeaks = std::move(waveform.peaks);
            m_waveformMillisecondsPerPeak = waveform.millisecondsPerPeak;
            update();
        } catch (const std::exception& error) {
            emit waveformError(QString::fromUtf8(error.what()));
        }
    });
    m_waveformWatcher->setFuture(promise.future());
    QThreadPool::globalInstance()->start(
        [promise = std::move(promise), samples = std::move(samples), format]() mutable {
        promise.start();
        try {
            buildWaveform(promise, samples, format);
        } catch (...) {
            promise.setException(std::current_exception());
        }
        promise.finish();
    });
}

void FlatView::addHitObject(const int index, const ChartNote& hitObject) {
    const int insertionIndex = std::clamp(index, 0, static_cast<int>(m_chart.notes.size()));
    if (hitObject.kind == NoteKind::Sky || insertionIndex != m_chart.notes.size()) {
        invalidateFieldGroups();
    } else if (!m_fieldGroupsDirty) {
        m_fieldGroupIndexes.append(-1);
    }
    m_chart.notes.insert(insertionIndex, hitObject);
    updateToolCursor();
    update();
}

void FlatView::removeHitObject(const int index) {
    if (index < 0 || index >= m_chart.notes.size()) {
        return;
    }

    if (m_chart.notes.at(index).kind == NoteKind::Sky || index != m_chart.notes.size() - 1) {
        invalidateFieldGroups();
    } else if (!m_fieldGroupsDirty) {
        m_fieldGroupIndexes.removeLast();
    }
    m_chart.notes.removeAt(index);
    updateToolCursor();
    update();
}

void FlatView::updateHitObject(const int index, const ChartNote& hitObject) {
    if (index < 0 || index >= m_chart.notes.size()) {
        return;
    }

    invalidateFieldGroup(index, hitObject);
    m_chart.notes[index] = hitObject;
    updateToolCursor();
    update();
}

void FlatView::updateHitObjects(const QVector<int>& indexes, const QVector<ChartNote>& hitObjects) {
    if (indexes.size() != hitObjects.size()) {
        return;
    }

    bool changed = false;
    for (int itemIndex = 0; itemIndex < indexes.size(); ++itemIndex) {
        const int index = indexes.at(itemIndex);
        if (index < 0 || index >= m_chart.notes.size()) {
            continue;
        }
        invalidateFieldGroup(index, hitObjects.at(itemIndex));
        m_chart.notes[index] = hitObjects.at(itemIndex);
        changed = true;
    }
    if (changed) {
        updateToolCursor();
        update();
    }
}

void FlatView::zoom(const double steps) {
    if (std::abs(steps) < 0.001) {
        return;
    }

    m_pixelsPerSecond = std::clamp(
        m_pixelsPerSecond * std::pow(kZoomStepFactor, steps),
        kMinimumPixelsPerSecond,
        kMaximumPixelsPerSecond);
    updateToolCursor();
    update();
}

int FlatView::playheadViewportY() const {
    return static_cast<int>(std::lround(playheadY()));
}

void FlatView::setWaveformWidth(const double width) {
    if (!std::isfinite(width)) {
        return;
    }
    const double requestedWidth = std::max(0.0, width);
    if (m_waveformWidth == requestedWidth) {
        return;
    }
    m_waveformWidth = requestedWidth;
    updateWaveformDividerGeometry();
    updateToolCursor();
    update();
}

double FlatView::waveformWidth() const {
    return m_waveformWidth;
}

QRectF FlatView::waveformArea() const {
    const QRectF content = rect().adjusted(kMargin, kMargin, -kMargin, -kMargin);
    const double maximumWidth = std::max(0.0,
        content.width() - kWaveformDividerWidth - kMinimumChartWidth);
    return QRectF(content.left(), content.top(), std::min(m_waveformWidth, maximumWidth), content.height());
}

QRectF FlatView::groundArea() const {
    const QRectF content = rect().adjusted(kMargin, kMargin, -kMargin, -kMargin);
    const double waveformWidth = waveformArea().width();

    return QRectF(
        content.left() + waveformWidth + kWaveformDividerWidth,
        content.top(),
        content.width() - waveformWidth - kWaveformDividerWidth,
        content.height());
}

void FlatView::updateWaveformDividerGeometry() {
    if (m_waveformDivider) {
        const QRectF area = waveformArea();
        m_waveformDivider->setGeometry(QRectF(area.right(), area.top(), kWaveformDividerWidth, area.height()).toRect());
    }
}

void FlatView::resizeEvent(QResizeEvent* event) {
    QOpenGLWidget::resizeEvent(event);
    updateWaveformDividerGeometry();
    updateToolCursor();
}

qint64 FlatView::timeAtY(const double y) const {
    const double offsetMilliseconds = (playheadY() - y) * 1000.0 / m_pixelsPerSecond;

    return m_playbackPositionMilliseconds + static_cast<qint64>(std::llround(offsetMilliseconds));
}

double FlatView::snappedSkyCoordinate(const double coordinate, double minimum, double maximum) const {
    minimum = std::clamp(minimum, 0.0, 1.0);
    maximum = std::clamp(maximum, minimum, 1.0);
    const double clampedCoordinate = std::clamp(coordinate, minimum, maximum);
    const double width = groundArea().width();
    if (!m_skyGridEnabled || !canInteractSky() || width <= 0.0) {
        return clampedCoordinate;
    }
    const int subdivisions = kFloorLaneCount * m_skyGridDivisor;
    const int firstLine = std::max(1, static_cast<int>(std::ceil(minimum * subdivisions)));
    const int lastLine = std::min(subdivisions - 1, static_cast<int>(std::floor(maximum * subdivisions)));
    if (firstLine > lastLine) {
        return clampedCoordinate;
    }
    const int nearestLine = std::clamp(static_cast<int>(std::lround(clampedCoordinate * subdivisions)),
        firstLine, lastLine);
    const double snappedCoordinate = static_cast<double>(nearestLine) / subdivisions;
    return std::abs(snappedCoordinate - clampedCoordinate) * width <= kSkyGridSnapDistancePixels
        ? snappedCoordinate : clampedCoordinate;
}

double FlatView::snappedSkyMoveOffset(const QVector<double>& edges, const double requestedOffset) const {
    if (edges.isEmpty()) {
        return requestedOffset;
    }
    const auto [left, right] = std::minmax_element(edges.cbegin(), edges.cend());
    const double minimumOffset = -*left;
    const double maximumOffset = 1.0 - *right;
    if (minimumOffset > maximumOffset) {
        return 0.0;
    }
    const double offset = std::clamp(requestedOffset, minimumOffset, maximumOffset);
    if (!m_skyGridEnabled || !canInteractSky()) {
        return offset;
    }
    double closestCorrection = std::numeric_limits<double>::infinity();
    for (const double edge : edges) {
        const double coordinate = edge + offset;
        const double snapped = snappedSkyCoordinate(coordinate, edge + minimumOffset, edge + maximumOffset);
        const double correction = snapped - coordinate;
        const double gridCoordinate = coordinate * kFloorLaneCount * m_skyGridDivisor;
        const bool onGrid = coordinate > 0.0 && coordinate < 1.0
            && std::abs(gridCoordinate - std::round(gridCoordinate)) < 1e-9;
        if ((snapped != coordinate || onGrid) && std::abs(correction) < std::abs(closestCorrection)) {
            closestCorrection = correction;
        }
    }
    return std::isfinite(closestCorrection) ? offset + closestCorrection : offset;
}

qint64 FlatView::snappedTimeAtY(const double y) const {
    const qint64 time = std::max<qint64>(0, timeAtY(y));
    if (m_timingPoints.isEmpty()) {
        return static_cast<qint64>(std::llround(
            static_cast<double>(time) / m_gridDurationMilliseconds)) * m_gridDurationMilliseconds;
    }

    return closestDivisorTime(m_timingPoints, time, m_divisor);
}

int FlatView::laneAt(const QPointF& position) const {
    const QRectF area = groundArea();
    const double laneWidth = area.width() / 6.0;
    const int lane = static_cast<int>(std::floor((position.x() - area.left()) / laneWidth));

    return std::clamp(lane, 0, 5);
}

int FlatView::hitObjectAt(const QPointF& position) const {
    const QRectF area = groundArea();
    const double laneWidth = area.width() / 6.0;
    for (int index = m_chart.notes.size() - 1; index >= 0; --index) {
        const ChartNote& hitObject = m_chart.notes.at(index);
        if (hitObject.kind != NoteKind::Tap && hitObject.kind != NoteKind::Hold) {
            continue;
        }
        const double startY = timeToY(hitObject.startMilliseconds);
        const double endY = floorHitObjectEndY(hitObject, startY);
        const LaneSpan startSpan = laneSpan(hitObject, hitObject.startX, hitObject.startWidth);
        const LaneSpan endSpan = laneSpan(hitObject, hitObject.endX, hitObject.endWidth);
        const QPolygonF object{
            QPointF(area.left() + startSpan.left * laneWidth + 1.0, startY),
            QPointF(area.left() + startSpan.right * laneWidth - 1.0, startY),
            QPointF(area.left() + endSpan.right * laneWidth - 1.0, endY),
            QPointF(area.left() + endSpan.left * laneWidth + 1.0, endY),
        };
        if (object.containsPoint(position, Qt::OddEvenFill)) {
            return index;
        }
    }

    return -1;
}

int FlatView::floorEndHitObjectAt(const QPointF& position) const {
    const QRectF area = groundArea();
    const double laneWidth = area.width() / 6.0;
    for (int index = m_chart.notes.size() - 1; index >= 0; --index) {
        const ChartNote& hitObject = m_chart.notes.at(index);
        const bool canResizeTap = m_convertNoteHoldOnResize && hitObject.kind == NoteKind::Tap
            && m_selectedHitObjectIndexes.contains(index);
        if (hitObject.kind != NoteKind::Hold && !canResizeTap) {
            continue;
        }
        const LaneSpan endSpan = laneSpan(hitObject, hitObject.endX, hitObject.endWidth);
        const double startY = timeToY(hitObject.startMilliseconds);
        const double endY = floorHitObjectEndY(hitObject, startY);
        const double hitDistance = canResizeTap
            ? std::min(kFloorEndEdgeHitDistance, (startY - endY) / 2.0)
            : kFloorEndEdgeHitDistance;
        if (std::abs(position.y() - endY) <= hitDistance
            && position.x() >= area.left() + endSpan.left * laneWidth + 1.0 - hitDistance
            && position.x() <= area.left() + endSpan.right * laneWidth - 1.0 + hitDistance) {
            return index;
        }
    }

    return -1;
}

int FlatView::fieldHitObjectAt(const QPointF& position) const {
    const QRectF area = groundArea();
    const auto skyX = [&area](const double coordinate) {
        return area.left() + std::clamp(coordinate, 0.0, 1.0) * area.width();
    };

    for (int index = m_chart.notes.size() - 1; index >= 0; --index) {
        const ChartNote& hitObject = m_chart.notes.at(index);
        if (hitObject.kind != NoteKind::Sky) {
            continue;
        }
        const qint64 duration = std::max(hitObject.endMilliseconds - hitObject.startMilliseconds, qint64(1));
        QPolygonF leftSide;
        QPolygonF rightSide;
        leftSide.reserve(kFieldSamples + 1);
        rightSide.reserve(kFieldSamples + 1);
        for (int sampleIndex = 0; sampleIndex <= kFieldSamples; ++sampleIndex) {
            const double progress = static_cast<double>(sampleIndex) / kFieldSamples;
            const double left = fieldLeftEdge(hitObject, true)
                + (fieldLeftEdge(hitObject, false) - fieldLeftEdge(hitObject, true))
                    * easingFor(hitObject.auxiliary, false, progress);
            const double right = fieldRightEdge(hitObject, true)
                + (fieldRightEdge(hitObject, false) - fieldRightEdge(hitObject, true))
                    * easingFor(hitObject.auxiliary, true, progress);
            const qint64 time = hitObject.startMilliseconds + static_cast<qint64>(duration * progress);
            leftSide.append(QPointF(skyX(left), timeToY(time)));
            rightSide.append(QPointF(skyX(right), timeToY(time)));
        }
        QPolygonF field = leftSide;
        for (auto iterator = rightSide.crbegin(); iterator != rightSide.crend(); ++iterator) {
            field.append(*iterator);
        }
        if (field.containsPoint(position, Qt::OddEvenFill)) {
            return index;
        }
    }

    return -1;
}

int FlatView::flickHitObjectAt(const QPointF& position) const {
    const QRectF area = groundArea();
    const auto skyX = [&area](const double coordinate) {
        return area.left() + std::clamp(coordinate, 0.0, 1.0) * area.width();
    };

    for (int index = m_chart.notes.size() - 1; index >= 0; --index) {
        const ChartNote& hitObject = m_chart.notes.at(index);
        if (hitObject.kind != NoteKind::Flick) {
            continue;
        }
        const bool pointsRight = (hitObject.auxiliary & kFlickRight) != 0
            || (hitObject.auxiliary & kFlickLeft) == 0;
        const double direction = pointsRight ? 1.0 : -1.0;
        const double width = std::clamp(
            hitObject.startWidth > 0.0 ? hitObject.startWidth : hitObject.endWidth,
            kMinimumFlickTrailWidth,
            1.0);
        const double leadingCoordinate = hitObject.startX + direction * width * 0.5;
        const QPointF leadingPoint(skyX(leadingCoordinate), timeToY(hitObject.startMilliseconds));
        const QPointF fullTrailingPoint(skyX(leadingCoordinate - direction * width), leadingPoint.y());
        const double headLegLength = std::min(flickTriangleHeight(), std::abs(leadingPoint.x() - fullTrailingPoint.x()));
        const double triangleLength = headLegLength / area.width();
        const double trailingCoordinate = leadingCoordinate - direction * triangleLength;
        const QPointF trailingPoint(skyX(trailingCoordinate), leadingPoint.y());
        const QPolygonF triangle{
            trailingPoint,
            leadingPoint,
            trailingPoint + QPointF(0.0, -headLegLength),
        };
        if (triangle.containsPoint(position, Qt::OddEvenFill)) {
            return index;
        }

        const double trailLength = std::max(0.0, width - triangleLength);
        QPolygonF trail;
        trail.reserve(kFlickTrailSamples + 3);
        for (int sampleIndex = 0; sampleIndex <= kFlickTrailSamples; ++sampleIndex) {
            const double progress = static_cast<double>(sampleIndex) / kFlickTrailSamples;
            const double coordinate = trailingCoordinate - direction * trailLength * progress;
            trail.append(QPointF(skyX(coordinate), leadingPoint.y())
                + QPointF(0.0, -headLegLength * (1.0 - std::sqrt(progress))));
        }
        trail.append(trailingPoint);
        if (trail.containsPoint(position, Qt::OddEvenFill)) {
            return index;
        }
    }

    return -1;
}

QVector<int> FlatView::hitObjectsAt(const QPointF& position) const {
    QVector<int> indexes;
    if (canInteractSky()) {
        const int flickIndex = flickHitObjectAt(position);
        const int fieldIndex = fieldHitObjectAt(position);
        if (flickIndex >= 0) {
            indexes.append(flickIndex);
        }
        if (fieldIndex >= 0) {
            indexes.append(fieldIndex);
        }
    }
    if (canInteractGround()) {
        const int groundIndex = hitObjectAt(position);
        if (groundIndex >= 0) {
            indexes.append(groundIndex);
        }
    }

    return indexes;
}

QVector<int> FlatView::hitObjectsInRect(const QRectF& rectangle, const Qt::KeyboardModifiers modifiers) const {
    Q_UNUSED(modifiers)

    const QRectF normalizedRectangle = rectangle.normalized();
    const QRectF area = groundArea();
    const double laneWidth = area.width() / 6.0;
    QVector<int> indexes;

    for (int index = 0; index < m_chart.notes.size(); ++index) {
        const ChartNote& hitObject = m_chart.notes.at(index);
        const bool isSkyObject = hitObject.kind == NoteKind::Sky || hitObject.kind == NoteKind::Flick;
        if ((isSkyObject && !canInteractSky()) || (!isSkyObject && !canInteractGround())) {
            continue;
        }

        QRectF hitObjectBounds;
        if (isSkyObject) {
            const SkySpan span = hitObject.kind == NoteKind::Flick
                ? flickSpan(hitObject)
                : SkySpan{
                    .left = std::min(fieldLeftEdge(hitObject, true), fieldLeftEdge(hitObject, false)),
                    .right = std::max(fieldRightEdge(hitObject, true), fieldRightEdge(hitObject, false)),
                };
            const double top = hitObject.kind == NoteKind::Flick
                ? timeToY(hitObject.startMilliseconds) - flickTriangleHeight()
                : timeToY(hitObject.endMilliseconds);
            const double bottom = timeToY(hitObject.startMilliseconds);
            hitObjectBounds = QRectF(
                area.left() + span.left * area.width(),
                std::min(top, bottom),
                (span.right - span.left) * area.width(),
                std::abs(bottom - top));
        } else {
            const LaneSpan startSpan = laneSpan(hitObject, hitObject.startX, hitObject.startWidth);
            const LaneSpan endSpan = laneSpan(hitObject, hitObject.endX, hitObject.endWidth);
            const double left = area.left() + std::min(startSpan.left, endSpan.left) * laneWidth;
            const double right = area.left() + std::max(startSpan.right, endSpan.right) * laneWidth;
            const double bottom = timeToY(hitObject.startMilliseconds);
            const double top = floorHitObjectEndY(hitObject, bottom);
            hitObjectBounds = QRectF(left, std::min(top, bottom), right - left, std::abs(bottom - top));
        }
        if (normalizedRectangle.intersects(hitObjectBounds)) {
            indexes.append(index);
        }
    }

    return indexes;
}

QVector<int> FlatView::selectionForClick(const int hitObjectIndex, const Qt::KeyboardModifiers modifiers) const {
    QVector<int> indexes = m_selectedHitObjects;
    if (hitObjectIndex < 0) {
        if ((modifiers & (Qt::ControlModifier | Qt::ShiftModifier)) == 0) {
            indexes.clear();
        }

        return indexes;
    }

    if (modifiers & Qt::ControlModifier) {
        if (indexes.contains(hitObjectIndex)) {
            indexes.removeAll(hitObjectIndex);
        } else {
            indexes.append(hitObjectIndex);
        }

        return indexes;
    }
    if (modifiers & Qt::ShiftModifier) {
        const int anchor = indexes.isEmpty() ? hitObjectIndex : indexes.constLast();
        const int first = std::min(anchor, hitObjectIndex);
        const int last = std::max(anchor, hitObjectIndex);
        for (int index = first; index <= last; ++index) {
            const ChartNote& hitObject = m_chart.notes.at(index);
            const bool isSkyObject = hitObject.kind == NoteKind::Sky || hitObject.kind == NoteKind::Flick;
            if ((isSkyObject ? canInteractSky() : canInteractGround()) && !indexes.contains(index)) {
                indexes.append(index);
            }
        }

        return indexes;
    }

    return {hitObjectIndex};
}

double FlatView::hitObjectEndCap(const ChartNote& hitObject) const {
    if (hitObject.kind == NoteKind::Tap) {
        return std::max(static_cast<double>(kTapDurationMilliseconds),
            m_minimumNoteSizePixels * kMillisecondsPerSecond / m_pixelsPerSecond);
    }
    if (hitObject.kind == NoteKind::Flick) {
        const SkySpan span = flickSpan(hitObject);
        const double width = (span.right - span.left) * groundArea().width();
        return std::min(flickTriangleHeight(), width) * kMillisecondsPerSecond / m_pixelsPerSecond;
    }
    return 0.0;
}

FlatView::TransformBounds FlatView::selectionTransformBounds() const {
    TransformBounds bounds{
        .left = std::numeric_limits<double>::infinity(),
        .right = -std::numeric_limits<double>::infinity(),
        .start = std::numeric_limits<qint64>::max(),
    };
    for (const int index : m_selectedHitObjects) {
        if (index < 0 || index >= m_chart.notes.size()) {
            continue;
        }

        const ChartNote& hitObject = m_chart.notes.at(index);
        const qint64 endTime = transformEndTime(hitObject);
        bounds.start = std::min(bounds.start, hitObject.startMilliseconds);
        bounds.end = std::max(bounds.end, endTime);
        bounds.visibleEnd = std::max(bounds.visibleEnd, endTime + hitObjectEndCap(hitObject));
        bounds.hasSky = bounds.hasSky || !isGroundHitObject(hitObject);
        if (hitObject.kind == NoteKind::Sky) {
            bounds.left = std::min({bounds.left, fieldLeftEdge(hitObject, true), fieldLeftEdge(hitObject, false)});
            bounds.right = std::max({bounds.right, fieldRightEdge(hitObject, true), fieldRightEdge(hitObject, false)});
        } else if (hitObject.kind == NoteKind::Flick) {
            const SkySpan span = flickSpan(hitObject);
            bounds.left = std::min(bounds.left, span.left);
            bounds.right = std::max(bounds.right, span.right);
            bounds.canResizeWidth = false;
        } else {
            const LaneSpan start = laneSpan(hitObject, hitObject.startX, hitObject.startWidth);
            const LaneSpan end = laneSpan(hitObject, hitObject.endX, hitObject.endWidth);
            bounds.left = std::min(bounds.left, std::min(start.left, end.left) / kFloorLaneCount);
            bounds.right = std::max(bounds.right, std::max(start.right, end.right) / kFloorLaneCount);
            bounds.hasGround = true;
            bounds.canResizeWidth = false;
        }
    }
    return bounds;
}

QRectF FlatView::transformRectangle(const TransformBounds& bounds) const {
    if (bounds.left >= bounds.right) {
        return {};
    }

    const QRectF area = groundArea();
    const double bottom = timeToY(bounds.start);
    const double height = (bounds.visibleEnd - bounds.start) * m_pixelsPerSecond / kMillisecondsPerSecond;
    return QRectF(area.left() + bounds.left * area.width(), bottom - height,
        (bounds.right - bounds.left) * area.width(), height);
}

std::optional<Qt::Edges> FlatView::transformEdgesAt(const QPointF& position, const TransformBounds& bounds) const {
    if (!(bounds.hasGround && canInteractGround()) && !(bounds.hasSky && canInteractSky())) {
        return std::nullopt;
    }

    const QRectF rectangle = transformRectangle(bounds);
    if (rectangle.isEmpty() || !groundArea().contains(position)) {
        return std::nullopt;
    }
    if (bounds.canResizeWidth && bounds.end > bounds.start) {
        for (const auto& [handle, edges] : transformCornerHandles(rectangle)) {
            if (handle.contains(position)) {
                return edges;
            }
        }
    }

    constexpr double edgeDistance = 6.0;
    if (!rectangle.adjusted(-edgeDistance, -edgeDistance, edgeDistance, edgeDistance).contains(position)) {
        return std::nullopt;
    }

    const double horizontalInset = std::min(edgeDistance, rectangle.width() / 3.0);
    const double verticalInset = std::min(edgeDistance, rectangle.height() / 3.0);
    Qt::Edges edges;
    if (bounds.canResizeWidth) {
        if (position.x() <= rectangle.left() + horizontalInset) {
            edges |= Qt::LeftEdge;
        } else if (position.x() >= rectangle.right() - horizontalInset) {
            edges |= Qt::RightEdge;
        }
    }
    if (bounds.end > bounds.start) {
        if (position.y() <= rectangle.top() + verticalInset) {
            edges |= Qt::TopEdge;
        } else if (position.y() >= rectangle.bottom() - verticalInset) {
            edges |= Qt::BottomEdge;
        }
    }
    if (!edges && !rectangle.contains(position)) {
        return std::nullopt;
    }
    return edges;
}

QVector<ChartNote> FlatView::transformedSelection(const QPointF& position, const bool snapTime) const {
    QVector<ChartNote> hitObjects = m_transformOriginals;
    const double width = groundArea().width();
    if (width > 0.0) {
        transformSelectionHorizontally(hitObjects, (position.x() - m_pressPosition.x()) / width);
    }
    transformSelectionTime(hitObjects, timeAtY(position.y()) - timeAtY(m_pressPosition.y()), snapTime);
    return hitObjects;
}

void FlatView::transformSelectionHorizontally(QVector<ChartNote>& hitObjects, const double requestedOffset) const {
    const Qt::Edges edges = *m_transformDragEdges;
    const TransformBounds& bounds = m_transformBounds;
    if (requestedOffset == 0.0 || (edges && !(edges & (Qt::LeftEdge | Qt::RightEdge)))) {
        return;
    }

    if (bounds.hasGround) {
        const auto toLane = [](const double coordinate) { return coordinate * kFloorLaneCount; };
        constexpr double roundingTolerance = 1e-9;
        int minimum = std::min(0, static_cast<int>(std::ceil(-toLane(bounds.left) - roundingTolerance)));
        int maximum = std::max(0, static_cast<int>(std::floor(toLane(1.0 - bounds.right) + roundingTolerance)));
        for (const ChartNote& hitObject : hitObjects) {
            if (!isGroundHitObject(hitObject)) {
                continue;
            }
            const LaneSpan start = laneSpan(hitObject, hitObject.startX, hitObject.startWidth);
            const LaneSpan end = laneSpan(hitObject, hitObject.endX, hitObject.endWidth);
            const int left = static_cast<int>(std::min(start.left, end.left));
            const int right = static_cast<int>(std::max(start.right, end.right));
            if (right - left > 1) {
                minimum = std::max(minimum, 1 - left);
                maximum = std::min(maximum, kFloorLaneCount - 1 - right);
            }
        }
        const int lanes = std::clamp(static_cast<int>(std::lround(toLane(requestedOffset))), minimum, maximum);
        if (lanes == 0) {
            return;
        }
        const double offset = static_cast<double>(lanes) / kFloorLaneCount;
        for (ChartNote& hitObject : hitObjects) {
            if (isGroundHitObject(hitObject)) {
                translateFloorHitObject(hitObject, lanes);
            } else {
                hitObject.startX += offset;
                hitObject.endX += offset;
            }
        }
        return;
    }

    if (!edges) {
        const double offset = snappedSkyMoveOffset({bounds.left, bounds.right}, requestedOffset);
        for (ChartNote& hitObject : hitObjects) {
            hitObject.startX += offset;
            hitObject.endX += offset;
        }
        return;
    }

    double minimumScale = 0.0;
    for (const ChartNote& hitObject : hitObjects) {
        const double width = std::min(hitObject.startWidth, hitObject.endWidth);
        minimumScale = std::max(minimumScale, kMinimumFieldWidth / std::max(width, kMinimumFieldWidth));
    }
    const bool resizeLeft = edges.testFlag(Qt::LeftEdge);
    const double width = bounds.right - bounds.left;
    const double pivot = resizeLeft ? bounds.right : bounds.left;
    const double moving = resizeLeft ? bounds.left : bounds.right;
    const double minimum = resizeLeft ? std::min(0.0, moving) : pivot + width * minimumScale;
    const double maximum = resizeLeft ? pivot - width * minimumScale : std::max(1.0, moving);
    const double target = std::clamp(snappedSkyCoordinate(moving + requestedOffset, minimum, maximum), minimum, maximum);
    const double scale = (target - pivot) / (moving - pivot);
    for (ChartNote& hitObject : hitObjects) {
        hitObject.startWidth *= scale;
        hitObject.endWidth *= scale;
        hitObject.startX = pivot + (hitObject.startX - pivot) * scale;
        hitObject.endX = pivot + (hitObject.endX - pivot) * scale;
    }
}

void FlatView::transformSelectionTime(QVector<ChartNote>& hitObjects, const qint64 requestedOffset,
    const bool snapTime) const {
    const Qt::Edges edges = *m_transformDragEdges;
    const TransformBounds& bounds = m_transformBounds;
    if (requestedOffset == 0 || (edges && !(edges & (Qt::TopEdge | Qt::BottomEdge)))) {
        return;
    }

    const auto targetTime = [&](const double time) {
        const qint64 target = std::max<qint64>(0, qRound64(time) + requestedOffset);
        return snapTime ? snappedTimeAtY(timeToY(target)) : target;
    };
    if (!edges) {
        const qint64 offset = targetTime(bounds.start) - bounds.start;
        for (ChartNote& hitObject : hitObjects) {
            hitObject.startMilliseconds += offset;
            hitObject.endMilliseconds += offset;
        }
        return;
    }

    double minimumScale = 1.0 / (bounds.end - bounds.start);
    for (const ChartNote& hitObject : hitObjects) {
        const qint64 duration = transformEndTime(hitObject) - hitObject.startMilliseconds;
        if (duration > 0) {
            minimumScale = std::max(minimumScale,
                std::min(1.0, static_cast<double>(kMinimumSustainedDurationMilliseconds) / duration));
        }
    }
    double minimumSpan = 0.0;
    for (const ChartNote& hitObject : hitObjects) {
        const qint64 distance = transformEndTime(hitObject) - bounds.start;
        minimumSpan = std::max(minimumSpan, distance * minimumScale + hitObjectEndCap(hitObject));
    }
    const bool resizeStart = edges.testFlag(Qt::BottomEdge);
    qint64 start = bounds.start;
    if (resizeStart) {
        const auto latestStart = static_cast<qint64>(std::floor(bounds.visibleEnd - minimumSpan));
        start = std::clamp(targetTime(bounds.start), qint64(0), std::max<qint64>(0, latestStart));
    }
    const double end = resizeStart ? bounds.visibleEnd : targetTime(bounds.visibleEnd);
    const double span = std::max(minimumSpan, end - start);
    double scale = std::numeric_limits<double>::infinity();
    for (const ChartNote& hitObject : hitObjects) {
        const qint64 distance = transformEndTime(hitObject) - bounds.start;
        if (distance > 0) {
            scale = std::min(scale, (span - hitObjectEndCap(hitObject)) / distance);
        }
    }
    for (ChartNote& hitObject : hitObjects) {
        hitObject.endMilliseconds = start + qRound64((transformEndTime(hitObject) - bounds.start) * scale);
        hitObject.startMilliseconds = start + qRound64((hitObject.startMilliseconds - bounds.start) * scale);
    }
}

void FlatView::finishSelectionTransform() {
    if (!m_transformDragEdges) {
        return;
    }

    m_transformDragEdges.reset();
    m_transformIndexes.clear();
    m_transformOriginals.clear();
    m_dragMoved = false;
    emit hitObjectBatchMoveFinished();
}

FlatView::FlickControl FlatView::flickControlAt(const QPointF& position) const {
    const QRectF area = groundArea();
    for (int index = m_chart.notes.size() - 1; index >= 0; --index) {
        const ChartNote& hitObject = m_chart.notes.at(index);
        if (hitObject.kind != NoteKind::Flick || !shouldDrawFlickControls(index)) {
            continue;
        }
        const SkySpan span = flickSpan(hitObject);
        const double y = timeToY(hitObject.startMilliseconds);
        const std::array<std::pair<FlickControlKind, QPointF>, 2> controls{{
            {FlickControlKind::Left, QPointF(area.left() + span.left * area.width(), y)},
            {FlickControlKind::Right, QPointF(area.left() + span.right * area.width(), y)},
        }};
        for (const auto& [kind, controlPosition] : controls) {
            if (QLineF(position, controlPosition).length() <= kFieldControlRadius * 1.5) {
                return {.kind = kind, .hitObjectIndex = index};
            }
        }
    }

    return {};
}

FlatView::FieldControl FlatView::fieldControlAt(const QPointF& position) const {
    const QRectF area = groundArea();
    const auto skyX = [&area](const double coordinate) {
        return area.left() + std::clamp(coordinate, 0.0, 1.0) * area.width();
    };

    for (int index = m_chart.notes.size() - 1; index >= 0; --index) {
        const ChartNote& hitObject = m_chart.notes.at(index);
        if (hitObject.kind != NoteKind::Sky || !shouldDrawFieldControls(index)) {
            continue;
        }
        const qint64 duration = std::max(hitObject.endMilliseconds - hitObject.startMilliseconds, qint64(1));
        const double middleProgress = 0.5;
        const double middleLeft = fieldLeftEdge(hitObject, true)
            + (fieldLeftEdge(hitObject, false) - fieldLeftEdge(hitObject, true))
                * easingFor(hitObject.auxiliary, false, middleProgress);
        const double middleRight = fieldRightEdge(hitObject, true)
            + (fieldRightEdge(hitObject, false) - fieldRightEdge(hitObject, true))
                * easingFor(hitObject.auxiliary, true, middleProgress);
        const qint64 middleTime = hitObject.startMilliseconds + duration / 2;
        const std::array<std::pair<FieldControlKind, QPointF>, 6> controls{{
            {FieldControlKind::StartLeft, QPointF(skyX(fieldLeftEdge(hitObject, true)), timeToY(hitObject.startMilliseconds))},
            {FieldControlKind::StartRight, QPointF(skyX(fieldRightEdge(hitObject, true)), timeToY(hitObject.startMilliseconds))},
            {FieldControlKind::EndLeft, QPointF(skyX(fieldLeftEdge(hitObject, false)), timeToY(hitObject.endMilliseconds))},
            {FieldControlKind::EndRight, QPointF(skyX(fieldRightEdge(hitObject, false)), timeToY(hitObject.endMilliseconds))},
            {FieldControlKind::LeftSide, QPointF(skyX(middleLeft), timeToY(middleTime))},
            {FieldControlKind::RightSide, QPointF(skyX(middleRight), timeToY(middleTime))},
        }};
        for (const auto& [kind, controlPosition] : controls) {
            if (QLineF(position, controlPosition).length() <= kFieldControlRadius * 1.5) {
                return {.kind = kind, .hitObjectIndex = index};
            }
        }
    }

    return {};
}

FlatView::FieldSegmentAnchor FlatView::fieldSegmentAnchorAt(const QPointF& position) const {
    const QRectF area = groundArea();
    const auto skyX = [&area](const double coordinate) {
        return area.left() + std::clamp(coordinate, 0.0, 1.0) * area.width();
    };

    for (const bool selected : {true, false}) {
        for (int index = m_chart.notes.size() - 1; index >= 0; --index) {
            const ChartNote& hitObject = m_chart.notes.at(index);
            if (hitObject.kind != NoteKind::Sky || m_selectedHitObjectIndexes.contains(index) != selected) {
                continue;
            }
            for (const bool atStart : {true, false}) {
                const double left = skyX(fieldLeftEdge(hitObject, atStart));
                const double right = skyX(fieldRightEdge(hitObject, atStart));
                const qint64 time = atStart ? hitObject.startMilliseconds : hitObject.endMilliseconds;
                const double y = timeToY(time);
                if (std::abs(position.y() - y) <= kFieldEdgeHitDistance
                    && position.x() >= left - kFieldEdgeHitDistance
                    && position.x() <= right + kFieldEdgeHitDistance) {
                    return {.hitObjectIndex = index, .atStart = atStart};
                }
            }
        }
    }

    return {};
}

FlatView::PlaceTarget FlatView::placeTargetAt(const QPointF& position, const Qt::KeyboardModifiers modifiers) const {
    PlaceTarget target;
    if (canInteractSky()) {
        target.fieldControl = fieldControlAt(position);
        target.flickControl = flickControlAt(position);
        if (modifiers & Qt::AltModifier) {
            target.segmentAnchor = fieldSegmentAnchorAt(position);
        }
        if (target.segmentAnchor.hitObjectIndex >= 0) {
            target.fieldControl = {};
        } else if (target.fieldControl.kind == FieldControlKind::None) {
            const FieldSegmentAnchor timeAnchor = fieldSegmentAnchorAt(position);
            if (timeAnchor.hitObjectIndex >= 0) {
                target.fieldControl = {
                    .kind = timeAnchor.atStart ? FieldControlKind::StartTime : FieldControlKind::EndTime,
                    .hitObjectIndex = timeAnchor.hitObjectIndex,
                };
            }
        }
    }
    if (target.flickControl.kind != FlickControlKind::None) {
        target.fieldControl = {};
        target.segmentAnchor = {};
    }
    const QVector<int> clickedIndexes = hitObjectsAt(position);
    const bool continuesClickCycle = QLineF(position, m_clickCyclePosition).length() <= kMouseDragDistance
        && clickedIndexes == m_clickCycleIndexes;
    const int nextCycleIndex = continuesClickCycle ? m_clickCycleIndex + 1 : 0;
    const int cycledIndex = clickedIndexes.isEmpty() ? -1
        : clickedIndexes.at(nextCycleIndex % clickedIndexes.size());
    const int fieldIndex = target.fieldControl.kind == FieldControlKind::None
            && target.segmentAnchor.hitObjectIndex < 0 && !(modifiers & Qt::AltModifier)
            && cycledIndex >= 0 && m_chart.notes.at(cycledIndex).kind == NoteKind::Sky
        ? cycledIndex : -1;
    const int flickIndex = target.fieldControl.kind == FieldControlKind::None
            && target.flickControl.kind == FlickControlKind::None && fieldIndex < 0
            && target.segmentAnchor.hitObjectIndex < 0 && !(modifiers & Qt::AltModifier)
            && cycledIndex >= 0 && m_chart.notes.at(cycledIndex).kind == NoteKind::Flick
        ? cycledIndex : -1;
    const int floorEndIndex = target.fieldControl.kind == FieldControlKind::None
            && target.flickControl.kind == FlickControlKind::None && fieldIndex < 0 && flickIndex < 0
            && target.segmentAnchor.hitObjectIndex < 0 && canInteractGround()
        ? floorEndHitObjectAt(position) : -1;
    target.hitObjectIndex = target.flickControl.kind != FlickControlKind::None ? target.flickControl.hitObjectIndex
        : target.fieldControl.kind != FieldControlKind::None ? target.fieldControl.hitObjectIndex
        : fieldIndex >= 0 ? fieldIndex
        : flickIndex >= 0 ? flickIndex
        : target.segmentAnchor.hitObjectIndex >= 0 ? -1
        : floorEndIndex >= 0 ? floorEndIndex
        : cycledIndex >= 0 ? cycledIndex
        : canInteractGround() ? hitObjectAt(position) : -1;
    target.floorEnd = floorEndIndex >= 0;
    return target;
}

ChartNote FlatView::hitObjectForPlacement(const QPointF& position, const bool snapToGrid) const {
    if (m_pressModifiers & Qt::ShiftModifier) {
        return flickHitObjectForDrag(position);
    }
    if (m_pressModifiers & Qt::AltModifier) {
        return fieldHitObjectForDrag(position, snapToGrid);
    }

    return floorHitObjectForDrag(position, snapToGrid);
}

ChartNote FlatView::floorHitObjectForDrag(const QPointF& position, const bool snapToGrid) const {
    const int pressLane = laneAt(m_pressPosition);
    const int releaseLane = laneAt(position);
    const qint64 releaseTime = snapToGrid ? snappedTimeAtY(position.y()) : timeAtY(position.y());
    const qint64 startTime = m_placementStartMilliseconds;
    const qint64 endTime = std::max(startTime, releaseTime);
    ChartNote hitObject;

    hitObject.kind = endTime - startTime >= kHoldPlacementThresholdMilliseconds ? NoteKind::Hold : NoteKind::Tap;
    hitObject.startMilliseconds = startTime;
    hitObject.endMilliseconds = hitObject.kind == NoteKind::Hold ? endTime : startTime;
    if (pressLane == 0 || pressLane == 5 || releaseLane == 0 || releaseLane == 5) {
        // An outer lane cannot form a multi-lane floor span. When a drag
        // crosses from a central lane into an outer lane, use the outer lane
        // rather than retaining the central side with outer co-ordinates.
        // The latter serializes as central X=0, which the game indexes before
        // the first central lane.
        const int outerLane = pressLane == 0 || pressLane == 5 ? pressLane : releaseLane;
        hitObject.side = floorSideForLane(outerLane);
        hitObject.startX = 0.0;
        hitObject.endX = 0.0;
        hitObject.startWidth = 1.0;
        hitObject.endWidth = 1.0;

        return hitObject;
    }

    const int firstLane = std::min(pressLane, releaseLane);
    const int laneCount = std::max(1, std::abs(releaseLane - pressLane) + 1);
    hitObject.side = FloorSide::Central;
    hitObject.startX = static_cast<double>(firstLane) / 4.0;
    hitObject.endX = hitObject.startX;
    hitObject.startWidth = static_cast<double>(laneCount) / 4.0;
    hitObject.endWidth = hitObject.startWidth;

    return hitObject;
}

ChartNote FlatView::floorHitObjectForMove(const QPointF& position, const bool snapToGrid) const {
    ChartNote hitObject = m_dragOriginal;
    const qint64 timeOffset = timeAtY(position.y()) - timeAtY(m_pressPosition.y());
    const int targetLane = laneAt(position);
    const LaneSpan originalSpan = laneSpan(m_dragOriginal, m_dragOriginal.startX, m_dragOriginal.startWidth);
    const int laneCount = std::max(1, static_cast<int>(std::lround(originalSpan.right - originalSpan.left)));

    hitObject.startMilliseconds = std::max<qint64>(0, m_dragOriginal.startMilliseconds + timeOffset);
    if (snapToGrid) {
        hitObject.startMilliseconds = snappedTimeAtY(timeToY(hitObject.startMilliseconds));
    }
    const qint64 duration = hitObject.kind == NoteKind::Hold
        ? m_dragOriginal.endMilliseconds - m_dragOriginal.startMilliseconds : 0;
    hitObject.endMilliseconds = hitObject.startMilliseconds + duration;
    if (laneCount == 1 && (targetLane == 0 || targetLane == 5)) {
        hitObject.side = floorSideForLane(targetLane);
        hitObject.startX = 0.0;
        hitObject.endX = 0.0;
        hitObject.startWidth = 1.0;
        hitObject.endWidth = 1.0;

        return hitObject;
    }

    const int firstLane = std::clamp(targetLane, 1, 5 - laneCount);
    hitObject.side = FloorSide::Central;
    hitObject.startX = static_cast<double>(firstLane) / 4.0;
    hitObject.endX = hitObject.startX;
    hitObject.startWidth = static_cast<double>(laneCount) / 4.0;
    hitObject.endWidth = hitObject.startWidth;

    return hitObject;
}

ChartNote FlatView::floorHitObjectForEndMove(const QPointF& position, const bool snapToGrid) const {
    ChartNote hitObject = m_dragOriginal;
    const qint64 requestedEnd = snapToGrid ? snappedTimeAtY(position.y()) : timeAtY(position.y());

    if (m_convertNoteHoldOnResize) {
        hitObject.kind = requestedEnd > hitObject.startMilliseconds ? NoteKind::Hold : NoteKind::Tap;
        if (hitObject.kind != m_dragOriginal.kind) {
            hitObject.endX = hitObject.startX;
            hitObject.endWidth = hitObject.startWidth;
        }
    }
    hitObject.endMilliseconds = std::max(hitObject.startMilliseconds, requestedEnd);

    return hitObject;
}

ChartNote FlatView::flickHitObjectForDrag(const QPointF& position) const {
    const QRectF area = groundArea();
    const double pressCoordinate = snappedSkyCoordinate((m_pressPosition.x() - area.left()) / area.width(), 0.0, 1.0);
    const double releaseCoordinate = snappedSkyCoordinate((position.x() - area.left()) / area.width(), 0.0, 1.0);
    const bool pointsRight = releaseCoordinate >= pressCoordinate;
    ChartNote hitObject;

    hitObject.kind = NoteKind::Flick;
    hitObject.side = FloorSide::Sky;
    hitObject.startMilliseconds = m_placementStartMilliseconds;
    hitObject.endMilliseconds = hitObject.startMilliseconds;
    hitObject.startX = (pressCoordinate + releaseCoordinate) * 0.5;
    hitObject.endX = hitObject.startX;
    hitObject.startWidth = std::max(kMinimumFlickWidth, std::abs(releaseCoordinate - pressCoordinate));
    hitObject.endWidth = hitObject.startWidth;
    hitObject.auxiliary = pointsRight ? kFlickRight : kFlickLeft;

    return hitObject;
}

ChartNote FlatView::flickHitObjectForMove(const QPointF& position, const bool snapToGrid) const {
    ChartNote hitObject = m_dragOriginal;
    const QRectF area = groundArea();
    const qint64 timeOffset = timeAtY(position.y()) - timeAtY(m_pressPosition.y());
    const double requestedCoordinateOffset = (position.x() - m_pressPosition.x()) / area.width();
    const SkySpan originalSpan = flickSpan(hitObject);
    const double coordinateOffset = snappedSkyMoveOffset(
        {originalSpan.left, originalSpan.right}, requestedCoordinateOffset);

    hitObject.startMilliseconds = std::max<qint64>(0, hitObject.startMilliseconds + timeOffset);
    hitObject.endMilliseconds = hitObject.startMilliseconds;
    if (snapToGrid) {
        hitObject.startMilliseconds = snappedTimeAtY(timeToY(hitObject.startMilliseconds));
        hitObject.endMilliseconds = hitObject.startMilliseconds;
    }
    hitObject.startX += coordinateOffset;
    hitObject.endX += coordinateOffset;

    return hitObject;
}

ChartNote FlatView::flickHitObjectForControlMove(const QPointF& position) const {
    ChartNote hitObject = m_dragOriginal;
    const QRectF area = groundArea();
    const double coordinate = std::clamp((position.x() - area.left()) / area.width(), 0.0, 1.0);
    const SkySpan originalSpan = flickSpan(m_dragOriginal);
    const double left = m_dragFlickControl.kind == FlickControlKind::Left
        ? snappedSkyCoordinate(coordinate, 0.0, originalSpan.right - kMinimumFlickWidth)
        : originalSpan.left;
    const double right = m_dragFlickControl.kind == FlickControlKind::Right
        ? snappedSkyCoordinate(coordinate, originalSpan.left + kMinimumFlickWidth, 1.0)
        : originalSpan.right;
    setFlickSpan(hitObject, left, right);

    return hitObject;
}

ChartNote FlatView::fieldHitObjectForDrag(const QPointF& position, const bool snapToGrid) const {
    const QRectF area = groundArea();
    const double pressCoordinate = std::clamp((m_pressPosition.x() - area.left()) / area.width(), 0.0, 1.0);
    const double releaseCoordinate = std::clamp((position.x() - area.left()) / area.width(), 0.0, 1.0);
    const qint64 pressTime = m_placementStartMilliseconds;
    const qint64 releaseTime = snapToGrid ? snappedTimeAtY(position.y()) : timeAtY(position.y());
    ChartNote hitObject;

    hitObject.kind = NoteKind::Sky;
    hitObject.side = FloorSide::Sky;
    hitObject.groupId = m_placingHitObject && m_dragHitObjectIndex >= 0 && m_dragHitObjectIndex < m_chart.notes.size()
        ? m_chart.notes.at(m_dragHitObjectIndex).groupId : nextFieldGroupId(m_chart);
    const bool forward = pressTime <= releaseTime;
    hitObject.startMilliseconds = std::min(pressTime, releaseTime);
    hitObject.endMilliseconds = std::max(pressTime, releaseTime);
    hitObject.startX = forward ? pressCoordinate : releaseCoordinate;
    hitObject.endX = forward ? releaseCoordinate : pressCoordinate;
    hitObject.startWidth = kDefaultFieldWidth;
    hitObject.endWidth = kDefaultFieldWidth;
    hitObject.auxiliary = kFieldLinear;

    if (m_fieldSegmentAnchor.hitObjectIndex >= 0
        && m_fieldSegmentAnchor.hitObjectIndex < m_chart.notes.size()) {
        const ChartNote& source = m_chart.notes.at(m_fieldSegmentAnchor.hitObjectIndex);
        const qint64 anchorTime = m_fieldSegmentAnchor.atStart
            ? source.startMilliseconds
            : source.endMilliseconds;
        const double anchorX = m_fieldSegmentAnchor.atStart ? source.startX : source.endX;
        const double anchorWidth = m_fieldSegmentAnchor.atStart ? source.startWidth : source.endWidth;
        const bool anchorIsStart = anchorTime <= releaseTime;
        hitObject.startMilliseconds = std::min(anchorTime, releaseTime);
        hitObject.endMilliseconds = std::max(anchorTime, releaseTime);
        hitObject.startX = anchorIsStart ? anchorX : releaseCoordinate;
        hitObject.endX = anchorIsStart ? releaseCoordinate : anchorX;
        hitObject.startWidth = anchorWidth;
        hitObject.endWidth = anchorWidth;
        hitObject.groupId = source.groupId;
    }

    for (const bool atStart : {true, false}) {
        if (m_fieldSegmentAnchor.hitObjectIndex >= 0
            && m_fieldSegmentAnchor.hitObjectIndex < m_chart.notes.size()) {
            const ChartNote& source = m_chart.notes.at(m_fieldSegmentAnchor.hitObjectIndex);
            const qint64 anchorTime = m_fieldSegmentAnchor.atStart ? source.startMilliseconds : source.endMilliseconds;
            if (atStart == (hitObject.startMilliseconds == anchorTime)) {
                continue;
            }
        }
        const double left = fieldLeftEdge(hitObject, atStart);
        const double right = fieldRightEdge(hitObject, atStart);
        const double offset = snappedSkyMoveOffset({left, right}, 0.0);
        setFieldEndpoint(hitObject, atStart, left + offset, right + offset);
    }
    return hitObject;
}

bool FlatView::fieldExtensionExists(const QPointF& position, const bool snapToGrid) const {
    if (m_fieldSegmentAnchor.hitObjectIndex < 0
        || m_fieldSegmentAnchor.hitObjectIndex >= m_chart.notes.size()) {
        return false;
    }

    const ChartNote& source = m_chart.notes.at(m_fieldSegmentAnchor.hitObjectIndex);
    const qint64 anchorTime = m_fieldSegmentAnchor.atStart ? source.startMilliseconds : source.endMilliseconds;
    const qint64 releaseTime = snapToGrid ? snappedTimeAtY(position.y()) : timeAtY(position.y());
    const bool extendsForward = releaseTime > anchorTime;
    const double anchorLeft = fieldLeftEdge(source, m_fieldSegmentAnchor.atStart);
    const double anchorRight = fieldRightEdge(source, m_fieldSegmentAnchor.atStart);
    constexpr qint64 kTimeToleranceMilliseconds = 1;
    constexpr double kEdgeTolerance = 0.0001;

    for (int index = 0; index < m_chart.notes.size(); ++index) {
        if (index == m_dragHitObjectIndex) {
            continue;
        }
        const ChartNote& candidate = m_chart.notes.at(index);
        if (candidate.kind != NoteKind::Sky || candidate.groupId != source.groupId) {
            continue;
        }
        const bool candidateStartsAtJoint = std::abs(candidate.startMilliseconds - anchorTime) <= kTimeToleranceMilliseconds
            && std::abs(fieldLeftEdge(candidate, true) - anchorLeft) <= kEdgeTolerance
            && std::abs(fieldRightEdge(candidate, true) - anchorRight) <= kEdgeTolerance;
        const bool candidateEndsAtJoint = std::abs(candidate.endMilliseconds - anchorTime) <= kTimeToleranceMilliseconds
            && std::abs(fieldLeftEdge(candidate, false) - anchorLeft) <= kEdgeTolerance
            && std::abs(fieldRightEdge(candidate, false) - anchorRight) <= kEdgeTolerance;
        if ((extendsForward && candidateStartsAtJoint && candidate.endMilliseconds > anchorTime)
            || (!extendsForward && candidateEndsAtJoint && candidate.startMilliseconds < anchorTime)) {
            return true;
        }
    }

    return false;
}

ChartNote FlatView::fieldHitObjectForMove(const QPointF& position, const bool snapToGrid) const {
    ChartNote hitObject = m_dragOriginal;
    const QRectF area = groundArea();
    const qint64 timeOffset = timeAtY(position.y()) - timeAtY(m_pressPosition.y());
    const double requestedCoordinateOffset = (position.x() - m_pressPosition.x()) / area.width();
    const double coordinateOffset = snappedSkyMoveOffset(
        {fieldLeftEdge(hitObject, true), fieldRightEdge(hitObject, true),
            fieldLeftEdge(hitObject, false), fieldRightEdge(hitObject, false)}, requestedCoordinateOffset);

    hitObject.startMilliseconds = std::max<qint64>(0, hitObject.startMilliseconds + timeOffset);
    hitObject.endMilliseconds = std::max(hitObject.startMilliseconds + 1, hitObject.endMilliseconds + timeOffset);
    hitObject.startX += coordinateOffset;
    hitObject.endX += coordinateOffset;
    bool snappedToField = false;
    hitObject = snapFieldToAdjacentSegment(hitObject, &snappedToField);
    if (snappedToField) {
        return hitObject;
    }
    if (snapToGrid) {
        const qint64 snappedStart = snappedTimeAtY(timeToY(hitObject.startMilliseconds));
        const qint64 snapOffset = snappedStart - hitObject.startMilliseconds;
        hitObject.startMilliseconds = snappedStart;
        hitObject.endMilliseconds = std::max(hitObject.startMilliseconds + 1, hitObject.endMilliseconds + snapOffset);
    }

    return hitObject;
}

ChartNote FlatView::snapFieldToAdjacentSegment(ChartNote hitObject, bool* snapped) const {
    struct Endpoint {
        qint64 timeMilliseconds = 0;
        double left = 0.0;
        double right = 0.0;
        bool atStart = true;
    };

    *snapped = false;
    const std::array<Endpoint, 2> endpoints{{
        {hitObject.startMilliseconds, fieldLeftEdge(hitObject, true), fieldRightEdge(hitObject, true), true},
        {hitObject.endMilliseconds, fieldLeftEdge(hitObject, false), fieldRightEdge(hitObject, false), false},
    }};
    for (int candidateIndex = 0; candidateIndex < m_chart.notes.size(); ++candidateIndex) {
        if (candidateIndex == m_dragHitObjectIndex) {
            continue;
        }
        const ChartNote& candidate = m_chart.notes.at(candidateIndex);
        if (candidate.kind != NoteKind::Sky) {
            continue;
        }
        for (const bool candidateAtStart : {true, false}) {
            const qint64 candidateTime = candidateAtStart ? candidate.startMilliseconds : candidate.endMilliseconds;
            const double candidateLeft = fieldLeftEdge(candidate, candidateAtStart);
            const double candidateRight = fieldRightEdge(candidate, candidateAtStart);
            for (const Endpoint& endpoint : endpoints) {
                if (std::abs(endpoint.timeMilliseconds - candidateTime) > kFieldSnapTimeDistanceMilliseconds
                    || std::abs(endpoint.left - candidateLeft) > kFieldSnapCoordinateDistance
                    || std::abs(endpoint.right - candidateRight) > kFieldSnapCoordinateDistance) {
                    continue;
                }
                const qint64 timeOffset = candidateTime - endpoint.timeMilliseconds;
                const double coordinateOffset = (candidateLeft + candidateRight - endpoint.left - endpoint.right) * 0.5;
                hitObject.startMilliseconds = std::max<qint64>(0, hitObject.startMilliseconds + timeOffset);
                hitObject.endMilliseconds = std::max(hitObject.startMilliseconds + 1, hitObject.endMilliseconds + timeOffset);
                hitObject.startX += coordinateOffset;
                hitObject.endX += coordinateOffset;
                setFieldEndpoint(hitObject, endpoint.atStart, candidateLeft, candidateRight);
                hitObject.groupId = candidate.groupId;
                *snapped = true;

                return hitObject;
            }
        }
    }

    return hitObject;
}

ChartNote FlatView::fieldHitObjectForControlMove(const QPointF& position) const {
    const QVector<ChartNote> hitObjects = fieldHitObjectsForControlMove(position, false);

    return hitObjects.isEmpty() ? m_dragOriginal : hitObjects.front();
}

QVector<int> FlatView::linkedFieldIndexes() const {
    const bool controlsStart = m_dragFieldControl.kind == FieldControlKind::StartLeft
        || m_dragFieldControl.kind == FieldControlKind::StartRight
        || m_dragFieldControl.kind == FieldControlKind::StartTime;
    const bool controlsTime = m_dragFieldControl.kind == FieldControlKind::StartTime
        || m_dragFieldControl.kind == FieldControlKind::EndTime;

    if (m_dragFieldControl.kind == FieldControlKind::None
        || m_dragHitObjectIndex < 0) {
        return {m_dragHitObjectIndex};
    }
    if (m_dragFieldControl.kind == FieldControlKind::LeftSide
        || m_dragFieldControl.kind == FieldControlKind::RightSide) {
        return {m_dragHitObjectIndex};
    }

    return linkedFieldEndpointIndexes(m_chart, m_dragHitObjectIndex, controlsStart, !controlsTime);
}

QVector<ChartNote> FlatView::fieldHitObjectsForControlMove(const QPointF& position, const bool snapToGrid) const {
    QVector<ChartNote> hitObjects = m_dragLinkedFieldOriginals;
    if (hitObjects.isEmpty()) {
        hitObjects.append(m_dragOriginal);
    }
    const QRectF area = groundArea();
    const double coordinate = std::clamp((position.x() - area.left()) / area.width(), 0.0, 1.0);
    const bool controlsStart = m_dragFieldControl.kind == FieldControlKind::StartLeft
        || m_dragFieldControl.kind == FieldControlKind::StartRight
        || m_dragFieldControl.kind == FieldControlKind::StartTime;
    const bool controlsLeft = m_dragFieldControl.kind == FieldControlKind::StartLeft
        || m_dragFieldControl.kind == FieldControlKind::EndLeft;

    switch (m_dragFieldControl.kind) {
    case FieldControlKind::StartLeft:
    case FieldControlKind::StartRight:
    case FieldControlKind::EndLeft:
    case FieldControlKind::EndRight: {
        const double oldLeft = fieldLeftEdge(m_dragOriginal, controlsStart);
        const double oldRight = fieldRightEdge(m_dragOriginal, controlsStart);
        const double newLeft = controlsLeft
            ? snappedSkyCoordinate(coordinate, 0.0, oldRight - kMinimumFieldWidth)
            : oldLeft;
        const double newRight = controlsLeft
            ? oldRight
            : snappedSkyCoordinate(coordinate, oldLeft + kMinimumFieldWidth, 1.0);
        for (int index = 0; index < hitObjects.size(); ++index) {
            const bool targetIsPrimary = m_dragLinkedFieldIndexes.isEmpty()
                || m_dragLinkedFieldIndexes.value(index) == m_dragHitObjectIndex;
            setFieldEndpoint(hitObjects[index], targetIsPrimary ? controlsStart : !controlsStart, newLeft, newRight);
        }
        break;
    }
    case FieldControlKind::StartTime:
    case FieldControlKind::EndTime: {
        QVector<bool> endpointStarts;
        const qint64 requestedTime = snapToGrid ? snappedTimeAtY(position.y()) : timeAtY(position.y());
        endpointStarts.reserve(hitObjects.size());
        for (int index = 0; index < hitObjects.size(); ++index) {
            const bool targetIsPrimary = m_dragLinkedFieldIndexes.isEmpty()
                || m_dragLinkedFieldIndexes.value(index) == m_dragHitObjectIndex;
            endpointStarts.append(targetIsPrimary ? controlsStart : !controlsStart);
        }
        hitObjects = moveFieldJointTime(std::move(hitObjects), endpointStarts, requestedTime);
        break;
    }
    case FieldControlKind::LeftSide:
    case FieldControlKind::RightSide: {
        const bool rightSide = m_dragFieldControl.kind == FieldControlKind::RightSide;
        const std::uint32_t mask = rightSide ? 0xE0U : 0x1CU;
        const std::uint32_t linear = rightSide ? kFieldLinear & mask : kFieldLinear & mask;
        const std::uint32_t sineOut = rightSide ? kWidthSineOut : kCenterSineOut;
        const std::uint32_t sineIn = rightSide ? kWidthSineIn : kCenterSineIn;
        const double startEdge = rightSide
            ? fieldRightEdge(m_dragOriginal, true)
            : fieldLeftEdge(m_dragOriginal, true);
        const double endEdge = rightSide
            ? fieldRightEdge(m_dragOriginal, false)
            : fieldLeftEdge(m_dragOriginal, false);
        const double midpoint = area.left() + (startEdge + endEdge) * area.width() * 0.5;
        const double edgeDirection = endEdge - startEdge;
        const double cursorOffset = position.x() - midpoint;
        std::uint32_t mode = m_dragOriginal.auxiliary & mask;
        if (m_dragMoved) {
            if (std::abs(cursorOffset) < kMouseDragDistance
                || std::abs(edgeDirection * area.width()) < kMouseDragDistance) {
                mode = linear;
            } else {
                mode = cursorOffset * edgeDirection > 0.0 ? sineOut : sineIn;
            }
        }
        for (ChartNote& hitObject : hitObjects) {
            hitObject.auxiliary = (hitObject.auxiliary & ~mask) | mode;
        }
        break;
    }
    case FieldControlKind::None:
        break;
    }

    return hitObjects;
}

bool FlatView::canInteractGround() const {
    return m_mode != FlatViewMode::Sky;
}

bool FlatView::canInteractSky() const {
    return m_mode != FlatViewMode::Ground;
}

bool FlatView::canPlaceGround() const {
    return m_tool == EditorTool::Place && canInteractGround();
}

bool FlatView::canPlaceSky() const {
    return m_tool == EditorTool::Place && canInteractSky();
}

void FlatView::updateToolCursor() {
    updateToolCursor(mapFromGlobal(QCursor::pos()), QGuiApplication::keyboardModifiers());
}

void FlatView::updateToolCursor(const QPointF& position, const Qt::KeyboardModifiers modifiers) {
    if (m_dragNavigating) {
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    const auto interactionCursor = [](const bool floorEnd, const FieldControlKind fieldControl,
                                      const FlickControlKind flickControl) {
        if (flickControl != FlickControlKind::None
            || fieldControl == FieldControlKind::StartLeft || fieldControl == FieldControlKind::StartRight
            || fieldControl == FieldControlKind::EndLeft || fieldControl == FieldControlKind::EndRight
            || fieldControl == FieldControlKind::LeftSide || fieldControl == FieldControlKind::RightSide) {
            return Qt::SizeHorCursor;
        }
        return floorEnd || fieldControl != FieldControlKind::None ? Qt::SizeVerCursor : Qt::SizeAllCursor;
    };
    switch (m_tool) {
    case EditorTool::Select:
        setCursor(Qt::CrossCursor);
        break;
    case EditorTool::Transform: {
        const auto edges = m_transformDragEdges ? m_transformDragEdges
            : transformEdgesAt(position, selectionTransformBounds());
        if (!edges) {
            unsetCursor();
        } else if (!*edges) {
            setCursor(Qt::SizeAllCursor);
        } else if (!(*edges & (Qt::LeftEdge | Qt::RightEdge))) {
            setCursor(Qt::SizeVerCursor);
        } else if (!(*edges & (Qt::TopEdge | Qt::BottomEdge))) {
            setCursor(Qt::SizeHorCursor);
        } else {
            const bool sameDiagonal = edges->testFlag(Qt::LeftEdge) == edges->testFlag(Qt::TopEdge);
            setCursor(sameDiagonal ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
        }
        break;
    }
    case EditorTool::Place:
        if (m_draggingHitObject) {
            if (!m_selectionOnlyClick && (m_draggingFloorEnd || m_dragOriginal.kind == NoteKind::Hold
                || m_dragOriginal.kind == NoteKind::Sky
                || m_dragFlickControl.kind != FlickControlKind::None)) {
                setCursor(interactionCursor(m_draggingFloorEnd, m_dragFieldControl.kind, m_dragFlickControl.kind));
                break;
            }
        } else if (!m_placingHitObject && groundArea().contains(position)
            && !((modifiers & (Qt::AltModifier | Qt::ShiftModifier)) && canPlaceSky())) {
            const PlaceTarget target = placeTargetAt(position, modifiers);
            if (target.hitObjectIndex >= 0 && m_selectedHitObjectIndexes.contains(target.hitObjectIndex)) {
                const NoteKind kind = m_chart.notes.at(target.hitObjectIndex).kind;
                if (target.floorEnd || kind == NoteKind::Hold || kind == NoteKind::Sky
                    || target.flickControl.kind != FlickControlKind::None) {
                    setCursor(interactionCursor(target.floorEnd, target.fieldControl.kind, target.flickControl.kind));
                    break;
                }
            }
        }
        unsetCursor();
        break;
    }
}

void FlatView::beginDragNavigation(const QPointF& position) {
    m_navigationLastPosition = position;
    m_navigationPositionMilliseconds = static_cast<double>(m_playbackPositionMilliseconds);
    m_dragNavigating = true;
    setCursor(Qt::ClosedHandCursor);
}

void FlatView::updateDragNavigation(const QPointF& position) {
    const double offsetMilliseconds = (position.y() - m_navigationLastPosition.y()) * 1000.0 / m_pixelsPerSecond;
    m_navigationLastPosition = position;
    if (offsetMilliseconds == 0.0) {
        return;
    }
    m_navigationPositionMilliseconds = std::clamp(m_navigationPositionMilliseconds + offsetMilliseconds,
        0.0, static_cast<double>(m_chart.durationMilliseconds));
    emit playbackPositionRequested(static_cast<qint64>(std::llround(m_navigationPositionMilliseconds)));
}

void FlatView::finishDragNavigation() {
    if (!m_dragNavigating) {
        return;
    }
    m_dragNavigating = false;
    updateToolCursor();
}

bool FlatView::event(QEvent* event) {
    if (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::UngrabMouse
        || event->type() == QEvent::Hide) {
        finishDragNavigation();
        finishSelectionTransform();
    }
    if (event->type() == QEvent::Enter || event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
        updateToolCursor();
    } else if (event->type() == QEvent::Leave && m_tool == EditorTool::Place
        && !m_draggingHitObject && !m_dragNavigating) {
        unsetCursor();
    }

    return QOpenGLWidget::event(event);
}

void FlatView::mousePressEvent(QMouseEvent* event) {
    if (m_dragNavigating) {
        event->accept();
        return;
    }
    if (event->button() == Qt::MiddleButton) {
        if (!(event->buttons() & Qt::LeftButton) && !m_marqueeSelecting && !m_transformDragEdges
            && !m_draggingHitObject && !m_placingHitObject) {
            beginDragNavigation(event->globalPosition());
        }
        event->accept();
        return;
    }
    if (!groundArea().contains(event->position())) {
        event->ignore();
        return;
    }

    if (m_tool == EditorTool::Select) {
        if (event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }

        const QVector<int> candidates = hitObjectsAt(event->position());
        m_pressPosition = event->position();
        m_pressModifiers = event->modifiers();
        m_dragHitObjectIndex = candidates.isEmpty() ? -1 : candidates.front();
        m_dragMoved = false;
        m_marqueeSelecting = true;
        event->accept();
        return;
    }

    if (m_tool == EditorTool::Transform) {
        if (event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }

        const TransformBounds bounds = selectionTransformBounds();
        const auto edges = transformEdgesAt(event->position(), bounds);
        if (!edges) {
            event->accept();
            return;
        }

        m_pressPosition = event->position();
        m_pressModifiers = event->modifiers();
        m_dragMoved = false;
        m_transformBounds = bounds;
        if (!*edges && (m_pressModifiers & Qt::AltModifier)) {
            QVector<ChartNote> originals;
            originals.reserve(m_selectedHitObjects.size());
            for (const int index : m_selectedHitObjects) {
                if (index >= 0 && index < m_chart.notes.size()) {
                    originals.append(m_chart.notes.at(index));
                }
            }
            emit hitObjectsCopyRequested(std::move(originals));
            m_transformBounds = selectionTransformBounds();
        }
        for (const int index : m_selectedHitObjects) {
            if (index >= 0 && index < m_chart.notes.size()) {
                m_transformIndexes.append(index);
                m_transformOriginals.append(m_chart.notes.at(index));
            }
        }
        m_transformDragEdges = edges;
        emit hitObjectBatchMoveStarted(m_transformIndexes);
        updateToolCursor(event->position(), event->modifiers());
        event->accept();
        return;
    }

    const int groundHitObjectIndex = canInteractGround() ? hitObjectAt(event->position()) : -1;
    if (event->button() == Qt::RightButton) {
        if (m_tool != EditorTool::Place) {
            event->ignore();
            return;
        }
        const int flickHitObjectIndex = canInteractSky() ? flickHitObjectAt(event->position()) : -1;
        const int fieldHitObjectIndex = canInteractSky() ? fieldHitObjectAt(event->position()) : -1;
        const int skyHitObjectIndex = flickHitObjectIndex >= 0 ? flickHitObjectIndex : fieldHitObjectIndex;
        if (canInteractSky() && skyHitObjectIndex >= 0) {
            emit hitObjectRemoveRequested(skyHitObjectIndex);
        } else if (canInteractGround() && groundHitObjectIndex >= 0) {
            emit hitObjectRemoveRequested(groundHitObjectIndex);
        }
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }

    m_pressPosition = event->position();
    m_pressModifiers = event->modifiers();
    m_dragMoved = false;
    m_draggingFloorEnd = false;
    m_selectionOnlyClick = false;
    m_placementStartMilliseconds = snappedTimeAtY(m_pressPosition.y());
    if (m_tool == EditorTool::Place && (m_pressModifiers & (Qt::AltModifier | Qt::ShiftModifier))
        && canPlaceSky()) {
        m_dragHitObjectIndex = m_chart.notes.size();
        m_draggingHitObject = false;
        m_placingHitObject = true;
        m_dragFieldControl = {};
        m_dragFlickControl = {};
        m_fieldSegmentAnchor = (m_pressModifiers & Qt::AltModifier) && !(m_pressModifiers & Qt::ShiftModifier)
            ? fieldSegmentAnchorAt(m_pressPosition)
            : FieldSegmentAnchor{};
        emit hitObjectAddRequested(hitObjectForPlacement(m_pressPosition, true));
        if (m_dragHitObjectIndex < m_chart.notes.size()) {
            m_dragOriginal = m_chart.notes.at(m_dragHitObjectIndex);
            emit hitObjectMoveStarted(m_dragHitObjectIndex);
        }
        event->accept();
        return;
    }
    const QVector<int> clickedIndexes = hitObjectsAt(event->position());
    const bool continuesClickCycle = QLineF(event->position(), m_clickCyclePosition).length() <= kMouseDragDistance
        && clickedIndexes == m_clickCycleIndexes;
    if (!continuesClickCycle) {
        m_clickCycleIndexes = clickedIndexes;
        m_clickCyclePosition = event->position();
        m_clickCycleIndex = -1;
    }
    const PlaceTarget target = placeTargetAt(event->position(), m_pressModifiers);
    m_dragFieldControl = target.fieldControl;
    m_dragFlickControl = target.flickControl;
    m_fieldSegmentAnchor = target.segmentAnchor;
    m_dragHitObjectIndex = target.hitObjectIndex;
    m_draggingFloorEnd = target.floorEnd;
    m_draggingHitObject = m_dragHitObjectIndex >= 0;
    m_placingHitObject = m_dragHitObjectIndex < 0;
    if (m_draggingHitObject) {
        if (m_dragFieldControl.kind == FieldControlKind::None && m_dragFlickControl.kind == FlickControlKind::None) {
            m_clickCycleIndex = m_clickCycleIndexes.indexOf(m_dragHitObjectIndex);
        }
        m_selectionOnlyClick = !m_selectedHitObjects.contains(m_dragHitObjectIndex);
        emit hitObjectSelectionRequested({m_dragHitObjectIndex});
        m_dragOriginal = m_chart.notes.at(m_dragHitObjectIndex);
        if (m_selectionOnlyClick || m_tool == EditorTool::Select) {
            m_selectionOnlyClick = true;
            updateToolCursor(event->position(), event->modifiers());
            event->accept();
            return;
        }
        if (m_dragFieldControl.kind != FieldControlKind::None) {
            m_dragLinkedFieldIndexes = linkedFieldIndexes();
            m_dragLinkedFieldOriginals.clear();
            m_dragLinkedFieldOriginals.reserve(m_dragLinkedFieldIndexes.size());
            for (const int index : m_dragLinkedFieldIndexes) {
                m_dragLinkedFieldOriginals.append(m_chart.notes.at(index));
            }
            emit hitObjectBatchMoveStarted(m_dragLinkedFieldIndexes);
        } else {
            emit hitObjectMoveStarted(m_dragHitObjectIndex);
        }
    } else if (m_tool == EditorTool::Place
        && ((m_pressModifiers & (Qt::AltModifier | Qt::ShiftModifier)) ? canPlaceSky() : canPlaceGround())) {
        m_dragHitObjectIndex = m_chart.notes.size();
        emit hitObjectAddRequested(hitObjectForPlacement(m_pressPosition, true));
        if (m_dragHitObjectIndex < m_chart.notes.size()) {
            m_dragOriginal = m_chart.notes.at(m_dragHitObjectIndex);
            emit hitObjectMoveStarted(m_dragHitObjectIndex);
        }
    } else {
        event->ignore();
        return;
    }
    updateToolCursor(event->position(), event->modifiers());
    event->accept();
}

void FlatView::mouseMoveEvent(QMouseEvent* event) {
    updateToolCursor(event->position(), event->modifiers());
    if (m_dragNavigating) {
        if (event->buttons() & Qt::MiddleButton) {
            updateDragNavigation(event->globalPosition());
        } else {
            finishDragNavigation();
        }
        event->accept();
        return;
    }
    if (m_marqueeSelecting) {
        if (!(event->buttons() & Qt::LeftButton)) {
            event->ignore();
            return;
        }
        m_dragMoved = (event->position() - m_pressPosition).manhattanLength() >= kMouseDragDistance;
        update();
        event->accept();
        return;
    }

    if (m_transformDragEdges) {
        if (!(event->buttons() & Qt::LeftButton)) {
            event->ignore();
            return;
        }
        m_dragMoved = m_dragMoved || (event->position() - m_pressPosition).manhattanLength() >= kMouseDragDistance;
        if (m_dragMoved) {
            emit hitObjectBatchMoveRequested(m_transformIndexes, transformedSelection(event->position(), false));
        }
        event->accept();
        return;
    }

    if (!(event->buttons() & Qt::LeftButton) || (!m_draggingHitObject && !m_placingHitObject)) {
        event->ignore();
        return;
    }

    if (m_selectionOnlyClick) {
        event->accept();
        return;
    }

    const QPointF dragOffset = event->position() - m_pressPosition;
    const double dragDistance = m_draggingFloorEnd ? std::abs(dragOffset.y()) : dragOffset.manhattanLength();
    if (dragDistance >= kMouseDragDistance) {
        m_dragMoved = true;
    }
    if (m_draggingHitObject && m_dragFieldControl.kind != FieldControlKind::None) {
        emit hitObjectBatchMoveRequested(m_dragLinkedFieldIndexes, fieldHitObjectsForControlMove(event->position(), false));
    } else if (m_draggingHitObject && m_dragFlickControl.kind != FlickControlKind::None) {
        emit hitObjectMoveRequested(m_dragHitObjectIndex, flickHitObjectForControlMove(event->position()));
    } else if (m_draggingHitObject && m_draggingFloorEnd && m_dragMoved) {
        emit hitObjectMoveRequested(m_dragHitObjectIndex, floorHitObjectForEndMove(event->position(), false));
    } else if (m_draggingHitObject && m_dragOriginal.kind == NoteKind::Sky && m_dragMoved) {
        emit hitObjectMoveRequested(m_dragHitObjectIndex, fieldHitObjectForMove(event->position(), false));
    } else if (m_draggingHitObject && m_dragOriginal.kind == NoteKind::Flick && m_dragMoved) {
        emit hitObjectMoveRequested(m_dragHitObjectIndex, flickHitObjectForMove(event->position(), false));
    } else if (m_draggingHitObject && m_dragMoved) {
        emit hitObjectMoveRequested(m_dragHitObjectIndex, floorHitObjectForMove(event->position(), false));
    } else if (m_placingHitObject) {
        ChartNote hitObject = hitObjectForPlacement(event->position(), false);
        hitObject.id = m_dragOriginal.id;
        updateHitObject(m_dragHitObjectIndex, hitObject);
    }
    event->accept();
}

void FlatView::mouseReleaseEvent(QMouseEvent* event) {
    if (m_dragNavigating) {
        if (event->button() == Qt::MiddleButton) {
            updateDragNavigation(event->globalPosition());
            finishDragNavigation();
        }
        event->accept();
        return;
    }
    if (m_marqueeSelecting) {
        if (event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }

        if (m_dragMoved) {
            QVector<int> indexes = hitObjectsInRect(QRectF(m_pressPosition, event->position()), m_pressModifiers);
            if (m_pressModifiers & Qt::ControlModifier) {
                QVector<int> combined = m_selectedHitObjects;
                for (const int index : indexes) {
                    if (combined.contains(index)) {
                        combined.removeAll(index);
                    } else {
                        combined.append(index);
                    }
                }
                indexes = combined;
            } else if (m_pressModifiers & Qt::ShiftModifier) {
                indexes += m_selectedHitObjects;
            }
            emit hitObjectSelectionRequested(indexes);
        } else {
            emit hitObjectSelectionRequested(selectionForClick(m_dragHitObjectIndex, m_pressModifiers));
        }
        m_dragHitObjectIndex = -1;
        m_marqueeSelecting = false;
        m_dragMoved = false;
        update();
        event->accept();
        return;
    }

    if (m_transformDragEdges) {
        if (event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }

        if (m_dragMoved || (event->position() - m_pressPosition).manhattanLength() >= kMouseDragDistance) {
            emit hitObjectBatchMoveRequested(m_transformIndexes, transformedSelection(event->position(), true));
        }
        finishSelectionTransform();
        updateToolCursor(event->position(), event->modifiers());
        event->accept();
        return;
    }

    if (event->button() != Qt::LeftButton || (!m_draggingHitObject && !m_placingHitObject)) {
        event->ignore();
        return;
    }

    if (m_draggingHitObject) {
        if (m_selectionOnlyClick) {
            // The initial press only establishes selection.
        } else if (m_dragFieldControl.kind != FieldControlKind::None) {
            emit hitObjectBatchMoveRequested(m_dragLinkedFieldIndexes, fieldHitObjectsForControlMove(event->position(), true));
            emit hitObjectBatchMoveFinished();
        } else if (m_dragFlickControl.kind != FlickControlKind::None) {
            emit hitObjectMoveRequested(m_dragHitObjectIndex, flickHitObjectForControlMove(event->position()));
            emit hitObjectMoveFinished();
        } else if (m_draggingFloorEnd && m_dragMoved) {
            emit hitObjectMoveRequested(m_dragHitObjectIndex, floorHitObjectForEndMove(event->position(), true));
            emit hitObjectMoveFinished();
        } else if (m_dragOriginal.kind == NoteKind::Sky && m_dragMoved) {
            emit hitObjectMoveRequested(m_dragHitObjectIndex, fieldHitObjectForMove(event->position(), true));
            emit hitObjectMoveFinished();
        } else if (m_dragOriginal.kind == NoteKind::Flick && m_dragMoved) {
            emit hitObjectMoveRequested(m_dragHitObjectIndex, flickHitObjectForMove(event->position(), true));
            emit hitObjectMoveFinished();
        } else if (m_dragMoved) {
            emit hitObjectMoveRequested(m_dragHitObjectIndex, floorHitObjectForMove(event->position(), true));
            emit hitObjectMoveFinished();
        }
        if (m_dragFieldControl.kind == FieldControlKind::None && !m_dragMoved) {
            emit hitObjectMoveFinished();
        }
    } else {
        const ChartNote hitObject = hitObjectForPlacement(event->position(), true);
        if (hitObject.kind == NoteKind::Sky
            && (hitObject.endMilliseconds <= hitObject.startMilliseconds
                || fieldExtensionExists(event->position(), true))) {
            emit hitObjectCreationCancelled(m_dragHitObjectIndex);
        } else {
            updateHitObject(m_dragHitObjectIndex, m_dragOriginal);
            emit hitObjectMoveRequested(m_dragHitObjectIndex, hitObject);
            emit hitObjectMoveFinished();
        }
    }
    m_dragHitObjectIndex = -1;
    m_draggingHitObject = false;
    m_placingHitObject = false;
    m_selectionOnlyClick = false;
    m_draggingFloorEnd = false;
    m_dragFieldControl = {};
    m_dragFlickControl = {};
    m_fieldSegmentAnchor = {};
    m_dragLinkedFieldIndexes.clear();
    m_dragLinkedFieldOriginals.clear();
    updateToolCursor(event->position(), event->modifiers());
    event->accept();
}

void FlatView::paintGL() {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), palette::canvasBackground);

    const QRectF content = rect().adjusted(kMargin, kMargin, -kMargin, -kMargin);
    const QRectF laneArea = groundArea();
    drawWaveform(painter, waveformArea());
    drawWaveformEvents(painter, waveformArea());

    const int groundOpacity = m_mode == FlatViewMode::Sky ? kInactiveOpacity : 255;
    const int skyOpacity = m_mode == FlatViewMode::Ground ? kInactiveOpacity : 255;
    drawGround(painter, laneArea, groundOpacity);
    drawSkyGrid(painter, laneArea);
    drawSky(painter, laneArea, skyOpacity);

    painter.setPen(QPen(m_playheadColor.isValid() ? m_playheadColor : palette::guideGreen, kPlayheadWidth));
    painter.drawLine(QPointF(content.left(), playheadY()), QPointF(content.right(), playheadY()));
    painter.setPen(palette::text);
    painter.drawText(
        QRectF(content.left(), content.top(), content.width(), 18.0),
        Qt::AlignRight | Qt::AlignTop,
        QStringLiteral("%1 px/s").arg(m_pixelsPerSecond, 0, 'f', 0));
    drawSelectionRectangle(painter);
    drawTransformRectangle(painter);
}

void FlatView::wheelEvent(QWheelEvent* event) {
    double steps = static_cast<double>(event->angleDelta().y()) / 120.0;
    if (std::abs(steps) < 0.001 && !event->pixelDelta().isNull()) {
        steps = static_cast<double>(event->pixelDelta().y()) / 120.0;
    }
    if (std::abs(steps) < 0.001) {
        event->ignore();
        return;
    }

    if ((event->modifiers() & Qt::ControlModifier) != 0) {
        if (steps > 0.0) {
            emit divisorIncreaseRequested();
        } else {
            emit divisorDecreaseRequested();
        }
    } else if ((event->modifiers() & Qt::AltModifier) != 0) {
        zoom(steps);
    } else {
        const int direction = (steps > 0.0 ? -1 : 1) * (m_invertMousewheelScroll ? -1 : 1);
        const int count = std::max(1, static_cast<int>(std::lround(std::abs(steps))));
        if ((event->modifiers() & Qt::ShiftModifier) != 0) {
            emit measureSeekRequested(direction * count);
        } else {
            emit divisorSeekRequested(direction * count);
        }
    }
    event->accept();
}

double FlatView::timeToY(const qint64 timeMilliseconds) const {
    return playheadY() - static_cast<double>(timeMilliseconds - m_playbackPositionMilliseconds) * m_pixelsPerSecond / 1000.0;
}

double FlatView::playheadY() const {
    return kMargin + static_cast<double>(height() - 2.0 * kMargin) * 0.74;
}

double FlatView::floorHitObjectEndY(const ChartNote& hitObject, const double startY) const {
    return hitObject.kind == NoteKind::Tap
        ? startY - hitObjectEndCap(hitObject) * m_pixelsPerSecond / kMillisecondsPerSecond
        : timeToY(hitObject.endMilliseconds);
}

double FlatView::flickTriangleHeight() const {
    return kFlickTriangleHeight * m_pixelsPerSecond / kMaximumPixelsPerSecond;
}

void FlatView::drawSelectionRectangle(QPainter& painter) const {
    if (!m_marqueeSelecting || !m_dragMoved) {
        return;
    }

    painter.setPen(QPen(palette::guideYellow, 1.0, Qt::DashLine));
    painter.setBrush(palette::withAlpha(palette::guideYellow, 28));
    painter.drawRect(QRectF(m_pressPosition, mapFromGlobal(QCursor::pos())).normalized());
}

void FlatView::drawTransformRectangle(QPainter& painter) const {
    if (m_tool != EditorTool::Transform) {
        return;
    }

    const TransformBounds bounds = selectionTransformBounds();
    const QRectF rectangle = transformRectangle(bounds);
    if (!rectangle.isEmpty()) {
        painter.save();
        painter.setClipRect(groundArea());
        painter.setPen(QPen(palette::guideYellow, 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(rectangle);
        if (bounds.canResizeWidth && bounds.end > bounds.start && canInteractSky()) {
            painter.setPen(QPen(palette::white, 1.0));
            painter.setBrush(palette::floorNoteBlue);
            for (const TransformCornerHandle& handle : transformCornerHandles(rectangle)) {
                painter.drawRect(handle.rectangle);
            }
        }
        painter.restore();
    }
}

void FlatView::drawWaveform(QPainter& painter, const QRectF& area) const {
    if (area.isEmpty()) {
        return;
    }
    painter.setPen(QPen(palette::gridLine, 1.0));
    painter.setBrush(palette::panel);
    painter.drawRect(area);
    painter.save();
    painter.setClipRect(area, Qt::IntersectClip);
    painter.setOpacity(kWaveformDividerOpacity);
    drawDividers(painter, area);
    painter.restore();
    if (m_waveformPeaks.isEmpty()) {
        return;
    }

    const qint64 visibleStartMilliseconds = std::max<qint64>(0, timeAtY(area.bottom()));
    const qint64 visibleEndMilliseconds = std::max<qint64>(0, timeAtY(area.top()));
    const double millisecondsPerScreenPixel = 1000.0 / m_pixelsPerSecond;
    const int waveformPeakCount = static_cast<int>(m_waveformPeaks.size());
    const int peaksPerEnvelope = std::max(1, static_cast<int>(std::floor(
        millisecondsPerScreenPixel / m_waveformMillisecondsPerPeak)));
    const double envelopeDurationMilliseconds = peaksPerEnvelope * m_waveformMillisecondsPerPeak;
    const int firstEnvelope = std::max(0, static_cast<int>(std::floor(
        visibleStartMilliseconds / envelopeDurationMilliseconds)));
    const int lastEnvelope = std::min(
        (waveformPeakCount - 1) / peaksPerEnvelope,
        static_cast<int>(std::ceil(visibleEndMilliseconds / envelopeDurationMilliseconds)));

    const double centerX = area.center().x();
    painter.setPen(QPen(palette::floorNoteBlue, 1.0));
    QVector<QLineF> lines;
    lines.reserve(std::max(0, lastEnvelope - firstEnvelope + 1));
    for (int envelopeIndex = firstEnvelope; envelopeIndex <= lastEnvelope; ++envelopeIndex) {
        const int firstPeak = envelopeIndex * peaksPerEnvelope;
        const int lastPeak = std::min(firstPeak + peaksPerEnvelope, waveformPeakCount);
        const qint64 envelopeMiddleMilliseconds = static_cast<qint64>(std::llround(
            (firstPeak + lastPeak) * m_waveformMillisecondsPerPeak * 0.5));
        const double y = timeToY(envelopeMiddleMilliseconds);
        if (y < area.top() - 1.0 || y > area.bottom() + 1.0) {
            continue;
        }

        double minimumAmplitude = 1.0;
        double maximumAmplitude = -1.0;
        for (int peakIndex = firstPeak; peakIndex < lastPeak; ++peakIndex) {
            const QPointF peak = m_waveformPeaks.at(peakIndex);
            minimumAmplitude = std::min(minimumAmplitude, peak.x());
            maximumAmplitude = std::max(maximumAmplitude, peak.y());
        }
        lines.append(QLineF(
            QPointF(centerX + minimumAmplitude * area.width() * 0.42, y),
            QPointF(centerX + maximumAmplitude * area.width() * 0.42, y)));
    }
    painter.drawLines(lines);
}

void FlatView::drawWaveformEvents(QPainter& painter, const QRectF& area) const {
    if (area.isEmpty()) {
        return;
    }
    QMap<qint64, QVector<WaveformEventLabel>> labels;
    const qint64 visibleStart = timeAtY(area.bottom());
    const qint64 visibleEnd = timeAtY(area.top());

    auto timing = std::lower_bound(m_timingPoints.cbegin(), m_timingPoints.cend(), visibleStart,
        [](const TimingPoint& point, const qint64 time) { return point.timeMilliseconds < time; });
    for (; timing != m_timingPoints.cend() && timing->timeMilliseconds <= visibleEnd; ++timing) {
        const TimingPoint& point = *timing;
        labels[point.timeMilliseconds].append({QStringLiteral("%1 | %2/%3")
            .arg(point.beatsPerMinute, 0, 'g', kWaveformEventValuePrecision)
            .arg(point.timeSignatureNumerator).arg(point.timeSignatureDenominator), palette::outerNoteRed});
    }
    auto speed = std::lower_bound(m_speedEvents.cbegin(), m_speedEvents.cend(), visibleStart,
        [](const SpeedEvent& event, const qint64 time) { return event.timeMilliseconds < time; });
    for (; speed != m_speedEvents.cend() && speed->timeMilliseconds <= visibleEnd; ++speed) {
        const SpeedEvent& event = *speed;
        labels[event.timeMilliseconds].append({QString::number(event.speed, 'g', kWaveformEventValuePrecision),
            palette::guideGreen});
    }
    auto bookmark = std::lower_bound(m_bookmarks.cbegin(), m_bookmarks.cend(), visibleStart,
        [](const BookmarkEvent& event, const qint64 time) { return event.timeMilliseconds < time; });
    for (; bookmark != m_bookmarks.cend() && bookmark->timeMilliseconds <= visibleEnd; ++bookmark) {
        const auto index = bookmark - m_bookmarks.cbegin();
        labels[bookmark->timeMilliseconds].append({bookmark->displayLabel(index), palette::outerNotePurple});
    }
    painter.save();
    painter.setClipRect(area, Qt::IntersectClip);
    for (auto position = labels.cbegin(); position != labels.cend(); ++position) {
        const QVector<WaveformEventLabel>& eventLabels = position.value();
        const double y = timeToY(position.key());
        double labelLeft = area.left();
        for (int index = 0; index < eventLabels.size(); ++index) {
            labelLeft += drawWaveformEvent(painter, area, y, eventLabels[index], labelLeft, index)
                + kWaveformEventLabelSpacing;
        }
    }
    painter.restore();
}

void FlatView::drawDividers(QPainter& painter, const QRectF& area) const {
    if (m_timingPoints.isEmpty()) {
        return;
    }

    const qint64 visibleStart = timeAtY(area.bottom());
    const qint64 visibleEnd = timeAtY(area.top());
    const auto nextPoint = std::upper_bound(m_timingPoints.cbegin(), m_timingPoints.cend(), visibleStart,
        [](const qint64 time, const TimingPoint& point) { return time < point.timeMilliseconds; });
    const int firstPoint = std::max(0, static_cast<int>(nextPoint - m_timingPoints.cbegin()) - 1);
    for (int pointIndex = firstPoint; pointIndex < m_timingPoints.size(); ++pointIndex) {
        const TimingPoint& point = m_timingPoints.at(pointIndex);
        const qint64 sectionStart = point.timeMilliseconds;
        if (sectionStart > visibleEnd) {
            break;
        }
        const qint64 sectionEnd = pointIndex + 1 < m_timingPoints.size()
            ? m_timingPoints.at(pointIndex + 1).timeMilliseconds : std::numeric_limits<qint64>::max();
        const TimingGrid grid(point, m_divisor);
        for (qint64 tick = std::max<qint64>(0, grid.firstTickAtOrAfter(visibleStart));; ++tick) {
            const qint64 time = grid.roundedTimeAtTick(tick);
            if (time > visibleEnd || time >= sectionEnd) {
                break;
            }

            const qint64 subdivision = grid.subdivisionAtTick(tick);
            QColor color = palette::text;
            if (subdivision == 0) {
                color = palette::white;
            } else if (m_divisor % 2 == 0 && subdivision % (m_divisor / 2) == 0) {
                color = palette::outerNoteRed;
            } else if (m_divisor % 4 == 0 && subdivision % (m_divisor / 4) == 0) {
                color = palette::floorNoteBlue;
            } else if (m_divisor % 3 == 0 && subdivision % (m_divisor / 3) == 0) {
                color = palette::guideYellow;
            } else if (m_divisor % 6 == 0 && subdivision % (m_divisor / 6) == 0) {
                color = palette::outerNotePurple;
            }
            const double thickness = subdivision == 0 ? 2.0 : 1.0;
            const double alignedY = std::floor(timeToY(time)) + 0.5;
            painter.fillRect(QRectF(area.left(), alignedY - thickness * 0.5, area.width(), thickness), color);
        }
    }
}

void FlatView::drawGround(QPainter& painter, const QRectF& area, const int opacity) const {
    const double laneWidth = area.width() / 6.0;
    painter.setPen(QPen(palette::gridLine, 1.0));
    painter.setBrush(palette::withAlpha(palette::chrome, opacity));
    painter.drawRect(area);
    // An OFF event opens a lane-dimming field and the next ON event for that
    // lane closes it. Draw the chart-time span, rather than treating it as an
    // immediate full-view state, so the field reads like a Hold in the editor.
    painter.setPen(Qt::NoPen);
    painter.setBrush(palette::withAlpha(palette::canvasBackground.darker(180), std::min(210, opacity + 90)));
    for (int lane = 0; lane < 6; ++lane) {
        bool dimming = false;
        qint64 fieldStart = 0;
        for (const LaneEvent& event : m_laneEvents) {
            if (event.lane != lane) {
                continue;
            }
            if (!event.enabled && !dimming) {
                fieldStart = event.timeMilliseconds;
                dimming = true;
            } else if (event.enabled && dimming) {
                const double firstY = timeToY(fieldStart);
                const double lastY = timeToY(event.timeMilliseconds);
                painter.drawRect(QRectF(area.left() + lane * laneWidth, std::min(firstY, lastY), laneWidth,
                    std::abs(lastY - firstY)));
                dimming = false;
            }
        }
        if (dimming) {
            const double firstY = timeToY(fieldStart);
            const double lastY = timeToY(m_chart.durationMilliseconds);
            painter.drawRect(QRectF(area.left() + lane * laneWidth, std::min(firstY, lastY), laneWidth,
                std::abs(lastY - firstY)));
        }
    }
    painter.setPen(QPen(palette::gridLine, 1.0));
    for (int lane = 1; lane < 6; ++lane) {
        const double x = area.left() + laneWidth * lane;
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
    }
    drawDividers(painter, area);

    for (int index = 0; index < m_chart.notes.size(); ++index) {
        const ChartNote& note = m_chart.notes.at(index);
        if (note.kind != NoteKind::Tap && note.kind != NoteKind::Hold) {
            continue;
        }
        const double startY = timeToY(note.startMilliseconds);
        const double endY = floorHitObjectEndY(note, startY);
        if (std::max(startY, endY) < area.top() || std::min(startY, endY) > area.bottom()) {
            continue;
        }
        const LaneSpan startSpan = laneSpan(note, note.startX, note.startWidth);
        const LaneSpan endSpan = laneSpan(note, note.endX, note.endWidth);
        const QPolygonF object{
            QPointF(area.left() + startSpan.left * laneWidth + 1.0, startY),
            QPointF(area.left() + startSpan.right * laneWidth - 1.0, startY),
            QPointF(area.left() + endSpan.right * laneWidth - 1.0, endY),
            QPointF(area.left() + endSpan.left * laneWidth + 1.0, endY),
        };
        const QColor color = groundColor(note, opacity);
        const QColor contour = palette::withAlpha(palette::floorNoteContour, opacity);
        painter.setPen(QPen(contour, 1.0));
        painter.setBrush(color);
        painter.drawPolygon(object);
        if (m_selectedHitObjectIndexes.contains(index)) {
            painter.setPen(QPen(palette::guideYellow, 2.0));
            painter.setBrush(Qt::NoBrush);
            painter.drawPolygon(object);
        }
    }
}

void FlatView::drawSkyGrid(QPainter& painter, const QRectF& area) const {
    if (!m_skyGridEnabled || !canInteractSky() || area.width() <= 0.0) {
        return;
    }
    const int subdivisions = kFloorLaneCount * m_skyGridDivisor;
    QVector<QLineF> lines;
    QVector<QLineF> laneLines;
    lines.reserve(subdivisions - kFloorLaneCount);
    laneLines.reserve(kFloorLaneCount - 1);
    for (int index = 1; index < subdivisions; ++index) {
        const double x = area.left() + area.width() * index / subdivisions;
        (index % m_skyGridDivisor == 0 ? laneLines : lines).append(QLineF(x, area.top(), x, area.bottom()));
    }
    painter.save();
    painter.setClipRect(area, Qt::IntersectClip);
    painter.setPen(QPen(palette::white, 1.0));
    painter.drawLines(lines);
    painter.setPen(QPen(palette::white, 2.0));
    painter.drawLines(laneLines);
    painter.restore();
}

void FlatView::drawSky(QPainter& painter, const QRectF& area, const int opacity) const {
    const auto skyX = [&area](const double coordinate) {
        return area.left() + std::clamp(coordinate, 0.0, 1.0) * area.width();
    };
    const QTransform transform(area.width(), 0.0, 0.0, -m_pixelsPerSecond, area.left(), timeToY(0));
    const QColor contourColor = palette::withAlpha(palette::skyArea.lighter(115), opacity);
    const QColor fill = palette::withAlpha(palette::skyArea, std::min(opacity, kFieldFillAlpha));

    ensureFieldGroups();
    painter.save();
    painter.setClipRect(area, Qt::IntersectClip);
    for (int groupIndex = 0; groupIndex < m_fieldGroups.size(); ++groupIndex) {
        const QPainterPath contour = transform.map(m_fieldGroupContours.at(groupIndex));
        if (!contour.boundingRect().intersects(area)) {
            continue;
        }
        painter.setPen(QPen(contourColor, kFieldContourWidth));
        painter.setBrush(fill);
        painter.drawPath(contour);
        painter.setPen(QPen(contourColor, kFieldContourWidth, Qt::DashLine));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(transform.map(m_fieldGroupJoints.at(groupIndex)));
    }
    for (int index = 0; index < m_chart.notes.size(); ++index) {
        const ChartNote& note = m_chart.notes.at(index);
        if (note.kind != NoteKind::Sky || !shouldDrawFieldControls(index)) {
            continue;
        }
        const double startY = timeToY(note.startMilliseconds);
        const double endY = timeToY(note.endMilliseconds);
        if (std::max(startY, endY) < area.top() || std::min(startY, endY) > area.bottom()) {
            continue;
        }
        drawFieldControls(painter, area, note);
    }
    painter.restore();

    for (int index = 0; index < m_chart.notes.size(); ++index) {
        const ChartNote& note = m_chart.notes.at(index);
        if (note.kind != NoteKind::Flick) {
            continue;
        }
        const double noteY = timeToY(note.startMilliseconds);
        const double triangleHeight = flickTriangleHeight();
        if (noteY + triangleHeight < area.top() || noteY - triangleHeight > area.bottom()) {
            continue;
        }
        const bool pointsRight = (note.auxiliary & kFlickRight) != 0 || (note.auxiliary & kFlickLeft) == 0;
        const double direction = pointsRight ? 1.0 : -1.0;
        const double width = std::clamp(
            note.startWidth > 0.0 ? note.startWidth : note.endWidth,
            kMinimumFlickTrailWidth,
            1.0);
        const double leadingCoordinate = note.startX + direction * width * 0.5;
        const QPointF leadingPoint(skyX(leadingCoordinate), noteY);
        const QPointF fullTrailingPoint(skyX(leadingCoordinate - direction * width), noteY);
        const double headLegLength = std::min(triangleHeight, std::abs(leadingPoint.x() - fullTrailingPoint.x()));
        const double triangleLength = headLegLength / area.width();
        const double trailingCoordinate = leadingCoordinate - direction * triangleLength;
        const QPointF trailingPoint(skyX(trailingCoordinate), noteY);
        const QPointF trailingCorner = trailingPoint + QPointF(0.0, -headLegLength);
        const QColor color = palette::withAlpha(pointsRight ? palette::guideGreen : palette::guideYellow, opacity);
        const QColor fillColor(color.red(), color.green(), color.blue(), std::min(opacity, 180));
        const double trailLength = std::max(0.0, width - triangleLength);
        QPolygonF trail;
        trail.reserve(kFlickTrailSamples + 3);
        for (int sampleIndex = 0; sampleIndex <= kFlickTrailSamples; ++sampleIndex) {
            const double progress = static_cast<double>(sampleIndex) / kFlickTrailSamples;
            const double coordinate = trailingCoordinate - direction * trailLength * progress;
            const QPointF baselinePoint(skyX(coordinate), noteY);
            trail.append(baselinePoint + QPointF(0.0, -headLegLength * (1.0 - std::sqrt(progress))));
        }
        trail.append(trailingPoint);
        painter.setPen(QPen(color, 1.5));
        painter.setBrush(fillColor);
        painter.drawPolygon(trail);
        painter.drawPolygon(QPolygonF{trailingPoint, leadingPoint, trailingCorner});
        if (shouldDrawFlickControls(index)) {
            drawFlickControls(painter, area, note);
        }
    }
}

void FlatView::invalidateFieldGroups() {
    m_fieldGroupsDirty = true;
    m_dirtyFieldGroups.clear();
}

void FlatView::invalidateFieldGroup(const int index, const ChartNote& hitObject) {
    const ChartNote& before = m_chart.notes.at(index);
    if (m_fieldGroupsDirty || (before.kind != NoteKind::Sky && hitObject.kind != NoteKind::Sky)) {
        return;
    }
    if (before.kind != hitObject.kind || before.groupId != hitObject.groupId) {
        invalidateFieldGroups();
    } else {
        m_dirtyFieldGroups.insert(m_fieldGroupIndexes.at(index));
    }
}

void FlatView::ensureFieldGroups() const {
    if (m_fieldGroupsDirty) {
        m_fieldGroups = analyzeFieldGroups(m_chart);
        m_fieldGroupContours.resize(m_fieldGroups.size());
        m_fieldGroupJoints.resize(m_fieldGroups.size());
        m_fieldGroupIndexes.fill(-1, m_chart.notes.size());
        for (int groupIndex = 0; groupIndex < m_fieldGroups.size(); ++groupIndex) {
            for (const int index : m_fieldGroups.at(groupIndex).indexes) {
                m_fieldGroupIndexes[index] = groupIndex;
            }
            rebuildFieldGroupGeometry(groupIndex);
        }
        m_fieldGroupsDirty = false;
    } else {
        for (const int groupIndex : m_dirtyFieldGroups) {
            m_fieldGroups[groupIndex] = analyzeFieldGroup(m_chart, m_fieldGroups.at(groupIndex).indexes);
            rebuildFieldGroupGeometry(groupIndex);
        }
    }
    m_dirtyFieldGroups.clear();
}

void FlatView::rebuildFieldGroupGeometry(const int groupIndex) const {
    const FieldGroup& group = m_fieldGroups.at(groupIndex);
    QHash<int, ChartNote> drawingNotes;
    QMap<qint64, QVector<FieldSegment>> sharedSegments;
    QPainterPath contour;
    QPainterPath joints;
    contour.setFillRule(Qt::WindingFill);
    for (const int index : group.indexes) {
        drawingNotes.insert(index, m_chart.notes.at(index));
    }
    for (const FieldJoint& joint : group.joints) {
        const ChartNote& source = m_chart.notes.at(joint.firstAtStart ? joint.secondIndex : joint.firstIndex);
        ChartNote& target = drawingNotes[joint.firstAtStart ? joint.firstIndex : joint.secondIndex];
        target.startMilliseconds = source.endMilliseconds;
        if (joint.fullyShared) {
            target.startX = source.endX;
            target.startWidth = source.endWidth;
        }
        sharedSegments[source.endMilliseconds].append(joint.segment);
    }
    for (auto iterator = sharedSegments.cbegin(); iterator != sharedSegments.cend(); ++iterator) {
        const double time = iterator.key() / kMillisecondsPerSecond;
        for (const FieldSegment& segment : mergeFieldSegments(iterator.value())) {
            joints.moveTo(std::clamp(segment.left, 0.0, 1.0), time);
            joints.lineTo(std::clamp(segment.right, 0.0, 1.0), time);
        }
    }
    for (const int index : group.indexes) {
        const ChartNote& note = drawingNotes[index];
        QPolygonF leftSide;
        QPolygonF rightSide;
        const qint64 duration = std::max(note.endMilliseconds - note.startMilliseconds, qint64(1));
        for (int sampleIndex = 0; sampleIndex <= kFieldSamples; ++sampleIndex) {
            const double progress = static_cast<double>(sampleIndex) / kFieldSamples;
            const double left = fieldLeftEdge(note, true)
                + (fieldLeftEdge(note, false) - fieldLeftEdge(note, true)) * easingFor(note.auxiliary, false, progress);
            const double right = fieldRightEdge(note, true)
                + (fieldRightEdge(note, false) - fieldRightEdge(note, true)) * easingFor(note.auxiliary, true, progress);
            const double time = (note.startMilliseconds + static_cast<qint64>(duration * progress)) / kMillisecondsPerSecond;
            leftSide.append(QPointF(std::clamp(left, 0.0, 1.0), time));
            rightSide.append(QPointF(std::clamp(right, 0.0, 1.0), time));
        }
        QPolygonF field = leftSide;
        for (auto iterator = rightSide.crbegin(); iterator != rightSide.crend(); ++iterator) {
            field.append(*iterator);
        }
        contour.addPolygon(field);
        contour.closeSubpath();
    }
    m_fieldGroupContours[groupIndex] = contour.simplified();
    m_fieldGroupJoints[groupIndex] = std::move(joints);
}

bool FlatView::shouldDrawFieldControls(const int hitObjectIndex) const {
    if (m_tool == EditorTool::Transform || hitObjectIndex < 0 || hitObjectIndex >= m_chart.notes.size()
        || m_chart.notes.at(hitObjectIndex).kind != NoteKind::Sky) {
        return false;
    }

    return m_selectedHitObjectIndexes.contains(hitObjectIndex);
}

bool FlatView::shouldDrawFlickControls(const int hitObjectIndex) const {
    if (m_tool == EditorTool::Transform || hitObjectIndex < 0 || hitObjectIndex >= m_chart.notes.size()
        || m_chart.notes.at(hitObjectIndex).kind != NoteKind::Flick) {
        return false;
    }
    return m_selectedHitObjectIndexes.contains(hitObjectIndex);
}

void FlatView::drawFlickControls(QPainter& painter, const QRectF& area, const ChartNote& hitObject) const {
    const SkySpan span = flickSpan(hitObject);
    const double y = timeToY(hitObject.startMilliseconds);
    const std::array<QPointF, 2> controls{{
        QPointF(area.left() + span.left * area.width(), y),
        QPointF(area.left() + span.right * area.width(), y),
    }};

    painter.setPen(QPen(palette::white, 1.0));
    painter.setBrush(palette::floorNoteBlue);
    for (const QPointF& control : controls) {
        painter.drawRect(QRectF(control.x() - kFieldControlRadius, control.y() - kFieldControlRadius,
            kFieldControlRadius * 2.0, kFieldControlRadius * 2.0));
    }
}

void FlatView::drawFieldControls(QPainter& painter, const QRectF& area, const ChartNote& hitObject) const {
    const auto skyX = [&area](const double coordinate) {
        return area.left() + std::clamp(coordinate, 0.0, 1.0) * area.width();
    };
    const qint64 duration = std::max(hitObject.endMilliseconds - hitObject.startMilliseconds, qint64(1));
    const double middleProgress = 0.5;
    const double middleLeft = fieldLeftEdge(hitObject, true)
        + (fieldLeftEdge(hitObject, false) - fieldLeftEdge(hitObject, true))
            * easingFor(hitObject.auxiliary, false, middleProgress);
    const double middleRight = fieldRightEdge(hitObject, true)
        + (fieldRightEdge(hitObject, false) - fieldRightEdge(hitObject, true))
            * easingFor(hitObject.auxiliary, true, middleProgress);
    const qint64 middleTime = hitObject.startMilliseconds + duration / 2;
    const std::array<QPointF, 4> edgeControls{{
        QPointF(skyX(fieldLeftEdge(hitObject, true)), timeToY(hitObject.startMilliseconds)),
        QPointF(skyX(fieldRightEdge(hitObject, true)), timeToY(hitObject.startMilliseconds)),
        QPointF(skyX(fieldLeftEdge(hitObject, false)), timeToY(hitObject.endMilliseconds)),
        QPointF(skyX(fieldRightEdge(hitObject, false)), timeToY(hitObject.endMilliseconds)),
    }};
    const std::array<QPointF, 2> sideControls{{
        QPointF(skyX(middleLeft), timeToY(middleTime)),
        QPointF(skyX(middleRight), timeToY(middleTime)),
    }};

    painter.setPen(QPen(palette::white, 1.0));
    painter.setBrush(palette::skyArea);
    for (const QPointF& control : edgeControls) {
        painter.drawRect(QRectF(control.x() - kFieldControlRadius, control.y() - kFieldControlRadius,
            kFieldControlRadius * 2.0, kFieldControlRadius * 2.0));
    }
    painter.setBrush(palette::guideYellow);
    for (const QPointF& control : sideControls) {
        painter.drawEllipse(control, kFieldControlRadius, kFieldControlRadius);
    }
}

} // namespace infalsus::gui
