#pragma once

#include "gui/state/editor_state.h"
#include "gui/app/handling_settings.h"
#include "gui/app/visual_settings.h"
#include "core/field_groups.h"
#include "core/waveform.h"

#include <QtCore/QByteArray>
#include <QtCore/QFutureWatcher>
#include <QtCore/QSet>
#include <QtGui/QColor>
#include <QtGui/QPainterPath>
#include <QtOpenGLWidgets/QOpenGLWidget>

#include <optional>

class QPainter;
class QMouseEvent;
class QResizeEvent;
class QWheelEvent;

namespace infalsus::gui {

class FlatView final : public QOpenGLWidget {
    Q_OBJECT

public:
    static constexpr double kDefaultWaveformWidth = 184.0;

    explicit FlatView(QWidget* parent = nullptr);
    ~FlatView() override;

    void setChart(const ChartData& chart);
    void setPlaybackPosition(qint64 positionMilliseconds);
    void setPlayheadColor(const QColor& color);
    void setMinimumNoteSizePixels(int size);
    void setInvertMousewheelScroll(bool inverted);
    void setConvertNoteHoldOnResize(bool enabled);
    void setMode(FlatViewMode mode);
    void setSkyGridEnabled(bool enabled);
    void setSkyGridDivisor(int divisor);
    void setTool(EditorTool tool);
    void setGridDuration(qint64 durationMilliseconds);
    void setDivisor(int divisor);
    void setTimingPoints(QVector<TimingPoint> timingPoints);
    void setSpeedEvents(QVector<SpeedEvent> speedEvents);
    void setLaneEvents(QVector<LaneEvent> laneEvents);
    void setBookmarks(QVector<BookmarkEvent> bookmarks);
    void setSelectedHitObjects(QVector<int> indexes);
    void clearWaveform();
    void setWaveformWidth(double width);
    [[nodiscard]] double waveformWidth() const;
    void setDecodedAudio(QByteArray samples, const QAudioFormat& format);
    void zoom(double steps);
    [[nodiscard]] int playheadViewportY() const;
    void addHitObject(int index, const ChartNote& hitObject);
    void removeHitObject(int index);
    void updateHitObject(int index, const ChartNote& hitObject);
    void updateHitObjects(const QVector<int>& indexes, const QVector<ChartNote>& hitObjects);

signals:
    void playbackPositionRequested(qint64 positionMilliseconds);
    void divisorSeekRequested(int direction);
    void measureSeekRequested(int direction);
    void divisorIncreaseRequested();
    void divisorDecreaseRequested();
    void hitObjectAddRequested(const ChartNote& hitObject);
    void hitObjectRemoveRequested(int index);
    void hitObjectCreationCancelled(int index);
    void hitObjectMoveStarted(int index);
    void hitObjectMoveRequested(int index, const ChartNote& hitObject);
    void hitObjectMoveFinished();
    void hitObjectBatchMoveStarted(QVector<int> indexes);
    void hitObjectBatchMoveRequested(QVector<int> indexes, QVector<ChartNote> hitObjects);
    void hitObjectBatchMoveFinished();
    void hitObjectSelectionRequested(QVector<int> indexes);
    void hitObjectsCopyRequested(QVector<ChartNote> hitObjects);
    void waveformError(const QString& message);

protected:
    bool event(QEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void paintGL() override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    enum class FieldControlKind {
        None,
        StartLeft,
        StartRight,
        EndLeft,
        EndRight,
        StartTime,
        EndTime,
        LeftSide,
        RightSide,
    };

    struct FieldControl {
        FieldControlKind kind = FieldControlKind::None;
        int hitObjectIndex = -1;
    };

    struct FieldSegmentAnchor {
        int hitObjectIndex = -1;
        bool atStart = true;
    };

    enum class FlickControlKind {
        None,
        Left,
        Right,
    };

    struct FlickControl {
        FlickControlKind kind = FlickControlKind::None;
        int hitObjectIndex = -1;
    };

    struct PlaceTarget {
        int hitObjectIndex = -1;
        FieldControl fieldControl;
        FlickControl flickControl;
        FieldSegmentAnchor segmentAnchor;
        bool floorEnd = false;
    };

    struct TransformBounds {
        double left = 0.0;
        double right = 0.0;
        qint64 start = 0;
        qint64 end = 0;
        double visibleEnd = 0.0;
        bool hasGround = false;
        bool hasSky = false;
        bool canResizeWidth = true;
    };

    [[nodiscard]] QRectF groundArea() const;
    [[nodiscard]] QRectF waveformArea() const;
    void updateWaveformDividerGeometry();
    [[nodiscard]] qint64 timeAtY(double y) const;
    [[nodiscard]] qint64 snappedTimeAtY(double y) const;
    [[nodiscard]] double snappedSkyCoordinate(double coordinate, double minimum, double maximum) const;
    [[nodiscard]] double snappedSkyMoveOffset(const QVector<double>& edges, double requestedOffset) const;
    [[nodiscard]] int laneAt(const QPointF& position) const;
    [[nodiscard]] int hitObjectAt(const QPointF& position) const;
    [[nodiscard]] int floorEndHitObjectAt(const QPointF& position) const;
    [[nodiscard]] int fieldHitObjectAt(const QPointF& position) const;
    [[nodiscard]] int flickHitObjectAt(const QPointF& position) const;
    [[nodiscard]] QVector<int> hitObjectsAt(const QPointF& position) const;
    [[nodiscard]] QVector<int> hitObjectsInRect(const QRectF& rectangle, Qt::KeyboardModifiers modifiers) const;
    [[nodiscard]] QVector<int> selectionForClick(int hitObjectIndex, Qt::KeyboardModifiers modifiers) const;
    [[nodiscard]] double hitObjectEndCap(const ChartNote& hitObject) const;
    [[nodiscard]] TransformBounds selectionTransformBounds() const;
    [[nodiscard]] QRectF transformRectangle(const TransformBounds& bounds) const;
    [[nodiscard]] std::optional<Qt::Edges> transformEdgesAt(const QPointF& position,
        const TransformBounds& bounds) const;
    [[nodiscard]] QVector<ChartNote> transformedSelection(const QPointF& position, bool snapTime) const;
    void transformSelectionHorizontally(QVector<ChartNote>& hitObjects, double requestedOffset) const;
    void transformSelectionTime(QVector<ChartNote>& hitObjects, qint64 requestedOffset, bool snapTime) const;
    void finishSelectionTransform();
    [[nodiscard]] FlickControl flickControlAt(const QPointF& position) const;
    [[nodiscard]] FieldControl fieldControlAt(const QPointF& position) const;
    [[nodiscard]] FieldSegmentAnchor fieldSegmentAnchorAt(const QPointF& position) const;
    [[nodiscard]] PlaceTarget placeTargetAt(const QPointF& position, Qt::KeyboardModifiers modifiers) const;
    [[nodiscard]] ChartNote hitObjectForPlacement(const QPointF& position, bool snapToGrid) const;
    [[nodiscard]] ChartNote floorHitObjectForDrag(const QPointF& position, bool snapToGrid) const;
    [[nodiscard]] ChartNote floorHitObjectForMove(const QPointF& position, bool snapToGrid) const;
    [[nodiscard]] ChartNote floorHitObjectForEndMove(const QPointF& position, bool snapToGrid) const;
    [[nodiscard]] ChartNote flickHitObjectForDrag(const QPointF& position) const;
    [[nodiscard]] ChartNote flickHitObjectForMove(const QPointF& position, bool snapToGrid) const;
    [[nodiscard]] ChartNote flickHitObjectForControlMove(const QPointF& position) const;
    [[nodiscard]] ChartNote fieldHitObjectForDrag(const QPointF& position, bool snapToGrid) const;
    [[nodiscard]] ChartNote fieldHitObjectForMove(const QPointF& position, bool snapToGrid) const;
    [[nodiscard]] ChartNote fieldHitObjectForControlMove(const QPointF& position) const;
    [[nodiscard]] QVector<int> linkedFieldIndexes() const;
    [[nodiscard]] QVector<ChartNote> fieldHitObjectsForControlMove(const QPointF& position, bool snapToGrid) const;
    [[nodiscard]] bool fieldExtensionExists(const QPointF& position, bool snapToGrid) const;
    [[nodiscard]] ChartNote snapFieldToAdjacentSegment(ChartNote hitObject, bool* snapped) const;
    [[nodiscard]] bool canInteractGround() const;
    [[nodiscard]] bool canInteractSky() const;
    [[nodiscard]] bool canPlaceGround() const;
    [[nodiscard]] bool canPlaceSky() const;
    void invalidateFieldGroups();
    void invalidateFieldGroup(int index, const ChartNote& hitObject);
    void ensureFieldGroups() const;
    void rebuildFieldGroupGeometry(int groupIndex) const;
    void updateToolCursor();
    void updateToolCursor(const QPointF& position, Qt::KeyboardModifiers modifiers);
    void beginDragNavigation(const QPointF& position);
    void updateDragNavigation(const QPointF& position);
    void finishDragNavigation();
    [[nodiscard]] double timeToY(qint64 timeMilliseconds) const;
    [[nodiscard]] double playheadY() const;
    [[nodiscard]] double floorHitObjectEndY(const ChartNote& hitObject, double startY) const;
    [[nodiscard]] double flickTriangleHeight() const;
    void drawWaveform(QPainter& painter, const QRectF& area) const;
    void drawWaveformEvents(QPainter& painter, const QRectF& area) const;
    void drawDividers(QPainter& painter, const QRectF& area) const;
    void drawGround(QPainter& painter, const QRectF& area, int opacity) const;
    void drawSkyGrid(QPainter& painter, const QRectF& area) const;
    void drawSky(QPainter& painter, const QRectF& area, int opacity) const;
    void drawFlickControls(QPainter& painter, const QRectF& area, const ChartNote& hitObject) const;
    void drawFieldControls(QPainter& painter, const QRectF& area, const ChartNote& hitObject) const;
    void drawSelectionRectangle(QPainter& painter) const;
    void drawTransformRectangle(QPainter& painter) const;
    [[nodiscard]] bool shouldDrawFieldControls(int hitObjectIndex) const;
    [[nodiscard]] bool shouldDrawFlickControls(int hitObjectIndex) const;

    ChartData m_chart;
    QColor m_playheadColor;
    qint64 m_playbackPositionMilliseconds = 0;
    qint64 m_gridDurationMilliseconds = 500;
    double m_pixelsPerSecond = 120.0;
    int m_minimumNoteSizePixels = kDefaultMinimumNoteSizePixels;
    FlatViewMode m_mode = FlatViewMode::Both;
    EditorTool m_tool = EditorTool::Place;
    QVector<TimingPoint> m_timingPoints;
    QVector<SpeedEvent> m_speedEvents;
    QVector<BookmarkEvent> m_bookmarks;
    QVector<LaneEvent> m_laneEvents;
    QVector<int> m_selectedHitObjects;
    QSet<int> m_selectedHitObjectIndexes;
    mutable QVector<FieldGroup> m_fieldGroups;
    mutable QVector<QPainterPath> m_fieldGroupContours;
    mutable QVector<QPainterPath> m_fieldGroupJoints;
    mutable QVector<int> m_fieldGroupIndexes;
    mutable QSet<int> m_dirtyFieldGroups;
    mutable bool m_fieldGroupsDirty = true;
    QVector<QPointF> m_waveformPeaks;
    QWidget* m_waveformDivider = nullptr;
    double m_waveformWidth = kDefaultWaveformWidth;
    ChartNote m_dragOriginal;
    QFutureWatcher<WaveformData>* m_waveformWatcher = nullptr;
    QPointF m_pressPosition;
    qint64 m_placementStartMilliseconds = 0;
    QPointF m_navigationLastPosition;
    double m_navigationPositionMilliseconds = 0.0;
    double m_waveformMillisecondsPerPeak = 0.0;
    Qt::KeyboardModifiers m_pressModifiers = Qt::NoModifier;
    int m_dragHitObjectIndex = -1;
    int m_divisor = 4;
    int m_skyGridDivisor = 1;
    FieldControl m_dragFieldControl;
    FlickControl m_dragFlickControl;
    FieldSegmentAnchor m_fieldSegmentAnchor;
    QVector<int> m_dragLinkedFieldIndexes;
    QVector<ChartNote> m_dragLinkedFieldOriginals;
    QVector<int> m_transformIndexes;
    QVector<ChartNote> m_transformOriginals;
    TransformBounds m_transformBounds;
    std::optional<Qt::Edges> m_transformDragEdges;
    QVector<int> m_clickCycleIndexes;
    QPointF m_clickCyclePosition;
    int m_clickCycleIndex = -1;
    bool m_dragMoved = false;
    bool m_skyGridEnabled = false;
    bool m_draggingFloorEnd = false;
    bool m_draggingHitObject = false;
    bool m_placingHitObject = false;
    bool m_selectionOnlyClick = false;
    bool m_marqueeSelecting = false;
    bool m_invertMousewheelScroll = kDefaultInvertMousewheelScroll;
    bool m_convertNoteHoldOnResize = kDefaultConvertNoteHoldOnResize;
    bool m_dragNavigating = false;
};

} // namespace infalsus::gui
