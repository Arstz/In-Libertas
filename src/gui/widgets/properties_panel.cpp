#include "gui/widgets/properties_panel.h"
#include "gui/app/game_palette.h"

#include <QtCore/QVariant>
#include <QtCore/QSignalBlocker>
#include <QtGui/QValidator>
#include <QtGui/QFocusEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSpinBox>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <type_traits>

namespace infalsus::gui {

namespace {

constexpr int kMaximumOffsetMilliseconds = 36'000'000;
constexpr int kMaximumAuxiliaryValue = std::numeric_limits<int>::max();
constexpr int kFirstCentralLane = 1;
constexpr int kLastCentralLane = 4;
constexpr int kLastFloorLane = 5;
constexpr int kCoordinateDecimals = 3;
constexpr double kCoordinateMinimum = 0.0;
constexpr double kCoordinateMaximum = 1.0;
constexpr double kCoordinateStep = 0.025;
constexpr double kMinimumSkyWidth = 0.01;
constexpr double kMaximumSkyWidth = 1.0;
constexpr double kMinimumBpm = 1.0;
constexpr double kMaximumBpm = 100000.0;
constexpr double kBpmStep = 0.5;
constexpr double kMinimumSpeed = -1000.0;
constexpr double kMaximumSpeed = 1000.0;
constexpr double kSpeedStep = 0.05;
constexpr int kMinimumSignatureNumerator = 1;
constexpr int kMaximumSignatureNumerator = 32;

class GroupIdValidator final : public QValidator {
public:
    using QValidator::QValidator;

    State validate(QString& input, int& position) const override {
        Q_UNUSED(position);
        if (input.isEmpty()) {
            return Intermediate;
        }
        if (!std::all_of(input.cbegin(), input.cend(), [](const QChar character) {
            return character >= QLatin1Char('0') && character <= QLatin1Char('9');
        })) {
            return Invalid;
        }
        bool valid = false;
        input.toULongLong(&valid);

        return valid ? Acceptable : Invalid;
    }
};

template <typename Value>
[[nodiscard]] bool hasMixedValues(const QVector<Value>& values) {
    return std::any_of(values.cbegin(), values.cend(), [&values](const Value& value) {
        return value != values.front();
    });
}

void setMixedStyle(QWidget* editor, const bool mixed) {
    if (editor->property("mixed").isValid() && editor->property("mixed").toBool() == mixed) {
        return;
    }
    editor->setProperty("mixed", mixed);
    editor->setStyleSheet(mixed
        ? QStringLiteral("QAbstractSpinBox, QLineEdit, QComboBox { color: %1; }")
            .arg(palette::mixedValue.name()) : QString());
    editor->setToolTip(mixed ? QStringLiteral("Mixed values. Editing overrides this property for the selection.") : QString());
}

template <typename SpinBox>
class RangeSpinBox final : public SpinBox {
public:
    using Number = std::conditional_t<std::is_same_v<SpinBox, QDoubleSpinBox>, double, int>;

    explicit RangeSpinBox(QWidget* parent) : SpinBox(parent) {
        QObject::connect(this->lineEdit(), &QLineEdit::textEdited, this, [this] { startEditing(); });
    }

    void setValues(const QVector<Number>& values) {
        if (this->hasFocus() && this->property("edited").toBool()) {
            return;
        }
        const double average = std::accumulate(values.cbegin(), values.cend(), 0.0) / values.size();
        const Number value = [&] {
            if constexpr (std::is_integral_v<Number>) {
                return static_cast<Number>(std::lround(average));
            } else {
                return average;
            }
        }();
        const bool mixed = hasMixedValues(values);
        QString range;
        if (mixed) {
            const auto [first, last] = std::minmax_element(values.cbegin(), values.cend());
            range = SpinBox::textFromValue(*first) + QStringLiteral(" \u2013 ") + SpinBox::textFromValue(*last);
        }
        if (m_initialized && m_mixed == mixed && m_range == range
            && SpinBox::textFromValue(this->value()) == SpinBox::textFromValue(value)) {
            return;
        }
        const QSignalBlocker blocker(this);
        const bool rangeChanged = m_mixed != mixed || m_range != range;
        m_initialized = true;
        m_mixed = mixed;
        m_range = range;
        this->setValue(value);
        this->setProperty("edited", false);
        setMixedStyle(this, mixed);
        if (rangeChanged) {
            this->updateGeometry();
        }
    }

protected:
    QString textFromValue(const Number value) const override {
        return m_mixed ? m_range : SpinBox::textFromValue(value);
    }

    Number valueFromText(const QString& text) const override {
        return m_mixed && text == rangeText() ? this->value() : SpinBox::valueFromText(text);
    }

    QValidator::State validate(QString& text, int& position) const override {
        return m_mixed && text == rangeText() ? QValidator::Acceptable : SpinBox::validate(text, position);
    }

    void focusInEvent(QFocusEvent* event) override {
        SpinBox::focusInEvent(event);
        if (m_mixed) {
            this->selectAll();
        }
    }

    void keyPressEvent(QKeyEvent* event) override {
        const bool replacing = event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete
            || (!event->text().isEmpty() && event->text().front().isPrint()
                && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier)));
        if (m_mixed && replacing) {
            startEditing();
            this->selectAll();
        }
        SpinBox::keyPressEvent(event);
    }

    void stepBy(const int steps) override {
        if (m_mixed) {
            startEditing();
            this->setValue(this->value());
        }
        SpinBox::stepBy(steps);
    }

private:
    QString rangeText() const {
        return this->prefix() + m_range + this->suffix();
    }

    void startEditing() {
        if (m_mixed) {
            m_mixed = false;
            setMixedStyle(this, false);
        }
    }

    QString m_range;
    bool m_initialized = false;
    bool m_mixed = false;
};

template <typename Object, typename Getter>
[[nodiscard]] auto propertyValues(const QVector<Object>& objects, Getter getter) {
    QVector<std::decay_t<decltype(getter(objects.front()))>> values;
    values.reserve(objects.size());
    for (const Object& object : objects) {
        values.append(getter(object));
    }

    return values;
}

template <typename SpinBox, typename Value, typename Apply>
void addNumberField(QFormLayout* layout, const QString& label, const QVector<Value>& values,
    const Value minimum, const Value maximum, const Value step, const QString& suffix, Apply apply,
    QWidget* button = nullptr) {
    auto* existing = layout->parentWidget()->findChild<SpinBox*>(label);
    if (existing != nullptr) {
        static_cast<RangeSpinBox<SpinBox>*>(existing)->setValues(values);
        return;
    }
    auto* editor = new RangeSpinBox<SpinBox>(layout->parentWidget());

    editor->setObjectName(label);
    editor->setRange(minimum, maximum);
    editor->setSingleStep(step);
    editor->setSuffix(suffix);
    editor->setKeyboardTracking(false);
    editor->setAlignment(Qt::AlignLeft);
    if constexpr (std::is_same_v<SpinBox, QDoubleSpinBox>) {
        editor->setDecimals(kCoordinateDecimals);
    }
    editor->setValues(values);
    if (button) {
        auto* row = new QWidget(layout->parentWidget());
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->addWidget(editor, 1);
        rowLayout->addWidget(button);
        layout->addRow(label, row);
    } else {
        layout->addRow(label, editor);
    }
    const auto markEdited = [editor] { editor->setProperty("edited", true); };
    QObject::connect(editor, &SpinBox::valueChanged, editor, markEdited);
    QObject::connect(editor->template findChild<QLineEdit*>(), &QLineEdit::textEdited, editor, markEdited);
    QObject::connect(editor, &SpinBox::editingFinished, editor, [editor, apply] {
        if (!editor->property("edited").toBool() || !editor->hasAcceptableInput()) {
            return;
        }
        editor->setProperty("edited", false);
        setMixedStyle(editor, false);
        apply(editor->value());
    });
}

template <typename Apply>
void addChoiceField(QFormLayout* layout, const QString& label, const QVector<int>& values,
    const QVector<QPair<QString, int>>& choices, Apply apply) {
    auto* editor = new QComboBox(layout->parentWidget());
    const bool mixed = hasMixedValues(values);

    editor->setObjectName(label);
    editor->setPlaceholderText(QStringLiteral("Mixed"));
    for (const auto& [text, value] : choices) {
        editor->addItem(text, value);
    }
    if (!mixed && editor->findData(values.front()) < 0) {
        editor->addItem(QString::number(values.front()), values.front());
    }
    editor->setCurrentIndex(mixed ? -1 : editor->findData(values.front()));
    setMixedStyle(editor, mixed);
    layout->addRow(label, editor);
    QObject::connect(editor, &QComboBox::activated, editor, [editor, apply](const int index) {
        setMixedStyle(editor, false);
        apply(editor->itemData(index).toInt());
    });
}

[[nodiscard]] QString hitObjectName(const ChartNote& hitObject) {
    switch (hitObject.kind) {
    case NoteKind::Tap: return QStringLiteral("Note");
    case NoteKind::Hold: return QStringLiteral("Hold");
    case NoteKind::Flick: return QStringLiteral("Flick");
    case NoteKind::Sky: return QStringLiteral("Field");
    case NoteKind::Unknown: return QStringLiteral("Unknown");
    }

    return QStringLiteral("Unknown");
}

[[nodiscard]] int floorLane(const FloorSide side, const double coordinate) {
    if (side == FloorSide::LeftOuter) {
        return 0;
    }
    if (side == FloorSide::RightOuter) {
        return kLastFloorLane;
    }

    return std::clamp(static_cast<int>(std::lround(coordinate * kLastCentralLane)), kFirstCentralLane, kLastCentralLane);
}

[[nodiscard]] int lastFloorLane(const ChartNote& hitObject) {
    const int firstLane = floorLane(hitObject.side, hitObject.startX);

    return hitObject.side == FloorSide::Central
        ? std::clamp(firstLane + static_cast<int>(std::lround(hitObject.startWidth * kLastCentralLane)) - 1,
            kFirstCentralLane, kLastCentralLane)
        : firstLane;
}

void setFloorSpan(ChartNote& hitObject, const int firstLane, const int lastLane) {
    const int clampedFirstLane = std::clamp(firstLane, 0, kLastFloorLane);

    if (clampedFirstLane == 0 || clampedFirstLane == kLastFloorLane) {
        hitObject.side = clampedFirstLane == 0 ? FloorSide::LeftOuter : FloorSide::RightOuter;
        hitObject.startX = 0.0;
        hitObject.endX = 0.0;
        hitObject.startWidth = 1.0;
        hitObject.endWidth = 1.0;
        return;
    }
    const int clampedLastLane = std::clamp(lastLane, clampedFirstLane, kLastCentralLane);
    const int laneCount = clampedLastLane - clampedFirstLane + 1;
    const double coordinate = static_cast<double>(clampedFirstLane) / kLastCentralLane;
    const double normalizedWidth = static_cast<double>(laneCount) / kLastCentralLane;
    hitObject.side = FloorSide::Central;
    hitObject.startX = coordinate;
    hitObject.endX = coordinate;
    hitObject.startWidth = normalizedWidth;
    hitObject.endWidth = normalizedWidth;
}

[[nodiscard]] int displayedTime(const qint64 time) {
    return static_cast<int>(std::clamp<qint64>(time, 0, kMaximumOffsetMilliseconds));
}

} // namespace

PropertiesPanel::PropertiesPanel(QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("propertiesForm"));
    m_layout = new QFormLayout(this);
    addReadOnlyRow(QStringLiteral("Selection"), QStringLiteral("No selection"));
}

void PropertiesPanel::setSelection(const EditorState& state) {
    const bool reuseRows = !m_hitObjects.isEmpty() && m_hitObjectIndexes == state.selectedHitObjects()
        && std::equal(m_hitObjects.cbegin(), m_hitObjects.cend(), m_hitObjectIndexes.cbegin(),
            [&state](const ChartNote& previous, const int index) {
                const ChartNote& current = state.chart().notes.at(index);
                return previous.kind == current.kind && previous.side == current.side;
            });
    const bool updatesWereEnabled = updatesEnabled();
    m_populating = true;
    if (reuseRows) {
        m_hitObjects.clear();
    } else {
        setUpdatesEnabled(false);
        clearRows();
    }
    m_hitObjectIndexes = state.selectedHitObjects();
    for (const int index : m_hitObjectIndexes) {
        m_hitObjects.append(state.chart().notes.at(index));
    }
    for (const int index : state.selectedTimingPoints()) {
        m_timingPoints.append(state.timingPoints().at(index));
    }
    for (const int index : state.selectedLaneEvents()) {
        m_laneEvents.append(state.laneEvents().at(index));
    }
    for (const int index : state.selectedSpeedEvents()) {
        m_speedEvents.append(state.speedEvents().at(index));
    }
    for (const int index : state.selectedBookmarks()) {
        m_bookmarks.append(state.bookmarks().at(index));
    }
    if (!m_hitObjects.isEmpty()) {
        showHitObjects();
    } else if (!m_timingPoints.isEmpty() || !m_laneEvents.isEmpty() || !m_speedEvents.isEmpty() || !m_bookmarks.isEmpty()) {
        showEvents(state.selectedBookmarks());
    } else {
        addReadOnlyRow(QStringLiteral("Selection"), QStringLiteral("No selection"));
    }
    m_populating = false;
    if (!reuseRows && updatesWereEnabled) {
        setUpdatesEnabled(true);
    }
}

void PropertiesPanel::clearRows() {
    while (m_layout->rowCount() > 0) {
        m_layout->removeRow(0);
    }
    m_hitObjectIndexes.clear();
    m_hitObjects.clear();
    m_timingPoints.clear();
    m_laneEvents.clear();
    m_speedEvents.clear();
    m_bookmarks.clear();
}

void PropertiesPanel::setEventOffset(const qint64 offsetMilliseconds) {
    applyEventProperty(EventProperty::Offset, displayedTime(offsetMilliseconds));
}

void PropertiesPanel::addReadOnlyRow(const QString& label, const QString& value) {
    const QString objectName = QStringLiteral("propertyValue_%1").arg(label);
    if (auto* existing = findChild<QLabel*>(objectName)) {
        if (existing->text() != value) {
            existing->setText(value);
        }
        return;
    }
    auto* valueLabel = new QLabel(value, this);
    valueLabel->setObjectName(objectName);
    valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_layout->addRow(label, valueLabel);
}

void PropertiesPanel::showHitObjects() {
    const QVector<QString> types = propertyValues(m_hitObjects, hitObjectName);
    QVector<ChartNote> fields;
    QVector<ChartNote> skyObjects;
    QVector<ChartNote> floorObjects;

    addReadOnlyRow(QStringLiteral("Type"), hasMixedValues(types) ? QStringLiteral("Mixed") : types.front());
    if (m_hitObjects.size() == 1) {
        addReadOnlyRow(QStringLiteral("ID"), QString::number(m_hitObjects.front().id));
    }
    for (const ChartNote& hitObject : m_hitObjects) {
        if (hitObject.kind == NoteKind::Sky) {
            fields.append(hitObject);
        }
        (hitObject.side == FloorSide::Sky ? skyObjects : floorObjects).append(hitObject);
    }
    if (!fields.isEmpty()) {
        const auto values = propertyValues(fields, [](const ChartNote& hitObject) { return hitObject.groupId; });
        auto* editor = findChild<QLineEdit*>(QStringLiteral("Group ID"));
        const bool mixed = hasMixedValues(values);
        const bool createEditor = editor == nullptr;

        if (createEditor) {
            editor = new QLineEdit(this);
            editor->setObjectName(QStringLiteral("Group ID"));
            editor->setValidator(new GroupIdValidator(editor));
            editor->setPlaceholderText(QStringLiteral("Mixed"));
            m_layout->addRow(QStringLiteral("Group ID"), editor);
            connect(editor, &QLineEdit::textEdited, editor, [editor] { editor->setProperty("edited", true); });
            connect(editor, &QLineEdit::editingFinished, editor, [this, editor] {
                if (!editor->property("edited").toBool() || !editor->hasAcceptableInput()) {
                    return;
                }
                editor->setProperty("edited", false);
                setMixedStyle(editor, false);
                applyHitObjectProperty(HitObjectProperty::GroupId, editor->text().toULongLong());
            });
        }
        if (!editor->hasFocus() || !editor->property("edited").toBool()) {
            const QSignalBlocker blocker(editor);
            const QString text = mixed ? QString() : QString::number(values.front());
            if (editor->text() != text) {
                editor->setText(text);
            }
            editor->setProperty("edited", false);
            setMixedStyle(editor, mixed);
        }
    }
    const auto apply = [this](const HitObjectProperty property) {
        return [this, property](const auto value) { applyHitObjectProperty(property, QVariant(value)); };
    };
    const auto addTime = [&](const QString& label, const HitObjectProperty property, auto getter) {
        addNumberField<QSpinBox>(m_layout, label, propertyValues(m_hitObjects, getter),
            0, kMaximumOffsetMilliseconds, 1, QStringLiteral(" ms"), apply(property));
    };
    addTime(QStringLiteral("Offset"), HitObjectProperty::Offset,
        [](const ChartNote& hitObject) { return displayedTime(hitObject.startMilliseconds); });
    addTime(QStringLiteral("End"), HitObjectProperty::End,
        [](const ChartNote& hitObject) { return displayedTime(hitObject.endMilliseconds); });
    if (!skyObjects.isEmpty()) {
        const auto addCoordinate = [&](const QString& label, const HitObjectProperty property,
            auto getter, const bool width) {
            addNumberField<QDoubleSpinBox>(m_layout, label, propertyValues(skyObjects, getter),
                width ? kMinimumSkyWidth : kCoordinateMinimum, width ? kMaximumSkyWidth : kCoordinateMaximum,
                kCoordinateStep, QString(), apply(property));
        };
        addCoordinate(QStringLiteral("Start position"), HitObjectProperty::StartPosition,
            [](const ChartNote& hitObject) { return hitObject.startX; }, false);
        addCoordinate(QStringLiteral("Start width"), HitObjectProperty::StartWidth,
            [](const ChartNote& hitObject) { return hitObject.startWidth; }, true);
        addCoordinate(QStringLiteral("End position"), HitObjectProperty::EndPosition,
            [](const ChartNote& hitObject) { return hitObject.endX; }, false);
        addCoordinate(QStringLiteral("End width"), HitObjectProperty::EndWidth,
            [](const ChartNote& hitObject) { return hitObject.endWidth; }, true);
    }
    if (!floorObjects.isEmpty()) {
        addNumberField<QSpinBox>(m_layout, QStringLiteral("First lane"), propertyValues(floorObjects,
            [](const ChartNote& hitObject) { return floorLane(hitObject.side, hitObject.startX); }),
            0, kLastFloorLane, 1, QString(), apply(HitObjectProperty::FirstLane));
        addNumberField<QSpinBox>(m_layout, QStringLiteral("Last lane"), propertyValues(floorObjects, lastFloorLane),
            0, kLastFloorLane, 1, QString(), apply(HitObjectProperty::LastLane));
    }
    addNumberField<QSpinBox>(m_layout, QStringLiteral("Encoding"), propertyValues(m_hitObjects,
        [](const ChartNote& hitObject) {
            return static_cast<int>(std::min<std::uint32_t>(hitObject.auxiliary, kMaximumAuxiliaryValue));
        }), 0, kMaximumAuxiliaryValue, 1, QString(), apply(HitObjectProperty::Encoding));
}

void PropertiesPanel::showEvents(const QVector<int>& bookmarkIndexes) {
    QVector<int> times;
    QVector<QString> types;
    const auto apply = [this](const EventProperty property) {
        return [this, property](const auto value) { applyEventProperty(property, QVariant(value)); };
    };
    const auto collectTimes = [&](const auto& events, const QString& type) {
        if (!events.isEmpty()) {
            times += propertyValues(events, [](const auto& event) { return displayedTime(event.timeMilliseconds); });
            types.append(type);
        }
    };

    collectTimes(m_timingPoints, QStringLiteral("Timing point"));
    collectTimes(m_laneEvents, QStringLiteral("Lane event"));
    collectTimes(m_speedEvents, QStringLiteral("SV event"));
    collectTimes(m_bookmarks, QStringLiteral("Bookmark"));
    addReadOnlyRow(QStringLiteral("Type"), types.size() == 1 ? types.front() : QStringLiteral("Mixed"));
    auto* currentTimeButton = new QPushButton(QStringLiteral("Set current time"), this);
    connect(currentTimeButton, &QPushButton::clicked, this, &PropertiesPanel::eventOffsetCurrentTimeRequested);
    addNumberField<QSpinBox>(m_layout, QStringLiteral("Offset"), times,
        0, kMaximumOffsetMilliseconds, 1, QStringLiteral(" ms"), apply(EventProperty::Offset), currentTimeButton);
    if (!m_timingPoints.isEmpty()) {
        addNumberField<QDoubleSpinBox>(m_layout, QStringLiteral("BPM"), propertyValues(m_timingPoints,
            [](const TimingPoint& point) { return point.beatsPerMinute; }),
            kMinimumBpm, kMaximumBpm, kBpmStep, QString(), apply(EventProperty::Bpm));
        addNumberField<QSpinBox>(m_layout, QStringLiteral("Numerator"), propertyValues(m_timingPoints,
            [](const TimingPoint& point) { return point.timeSignatureNumerator; }),
            kMinimumSignatureNumerator, kMaximumSignatureNumerator, 1, QString(), apply(EventProperty::Numerator));
        const QVector<QPair<QString, int>> denominators{{QStringLiteral("1"), 1}, {QStringLiteral("2"), 2},
            {QStringLiteral("4"), 4}, {QStringLiteral("8"), 8}, {QStringLiteral("16"), 16},
            {QStringLiteral("32"), 32}, {QStringLiteral("64"), 64}};
        addChoiceField(m_layout, QStringLiteral("Denominator"), propertyValues(m_timingPoints,
            [](const TimingPoint& point) { return point.timeSignatureDenominator; }),
            denominators, apply(EventProperty::Denominator));
    }
    if (!m_laneEvents.isEmpty()) {
        QVector<QPair<QString, int>> lanes;
        for (int lane = 0; lane <= kLastFloorLane; ++lane) {
            lanes.append({QString::number(lane), lane});
        }
        addChoiceField(m_layout, QStringLiteral("Lane"), propertyValues(m_laneEvents,
            [](const LaneEvent& event) { return event.lane; }),
            lanes, apply(EventProperty::Lane));
        const QVector<QPair<QString, int>> states{{QStringLiteral("OFF (dim)"), 0}, {QStringLiteral("ON (restore)"), 1}};
        addChoiceField(m_layout, QStringLiteral("State"), propertyValues(m_laneEvents,
            [](const LaneEvent& event) { return event.enabled ? 1 : 0; }), states, apply(EventProperty::Enabled));
    }
    if (!m_speedEvents.isEmpty()) {
        addNumberField<QDoubleSpinBox>(m_layout, QStringLiteral("Speed"), propertyValues(m_speedEvents,
            [](const SpeedEvent& event) { return event.speed; }),
            kMinimumSpeed, kMaximumSpeed, kSpeedStep, QStringLiteral("x"), apply(EventProperty::Speed));
    }
    if (!m_bookmarks.isEmpty()) {
        const QString label = QStringLiteral("Label");
        const auto values = propertyValues(m_bookmarks, [](const BookmarkEvent& bookmark) { return bookmark.label; });
        auto* editor = new QLineEdit(this);
        const bool mixed = hasMixedValues(values) || (values.front().isEmpty() && values.size() > 1);

        editor->setObjectName(label);
        if (mixed) {
            editor->setPlaceholderText(QStringLiteral("Mixed"));
        } else if (values.front().isEmpty()) {
            editor->setPlaceholderText(m_bookmarks.front().displayLabel(bookmarkIndexes.front()));
        } else {
            editor->setText(values.front());
        }
        setMixedStyle(editor, mixed);
        m_layout->addRow(label, editor);
        connect(editor, &QLineEdit::editingFinished, this, [this, editor] {
            if (editor->isModified()) {
                editor->setModified(false);
                applyEventProperty(EventProperty::Label, editor->text());
            }
        });
    }
}

void PropertiesPanel::applyHitObjectProperty(const HitObjectProperty property, const QVariant& value) {
    if (m_populating) {
        return;
    }
    for (ChartNote& hitObject : m_hitObjects) {
        const bool sky = hitObject.side == FloorSide::Sky;
        switch (property) {
        case HitObjectProperty::GroupId:
            if (hitObject.kind == NoteKind::Sky) { hitObject.groupId = value.toULongLong(); }
            break;
        case HitObjectProperty::Offset: hitObject.startMilliseconds = value.toInt(); break;
        case HitObjectProperty::End: hitObject.endMilliseconds = value.toInt(); break;
        case HitObjectProperty::Encoding: hitObject.auxiliary = value.toUInt(); break;
        case HitObjectProperty::FirstLane:
            if (!sky) { setFloorSpan(hitObject, value.toInt(), lastFloorLane(hitObject)); }
            break;
        case HitObjectProperty::LastLane:
            if (!sky) { setFloorSpan(hitObject, floorLane(hitObject.side, hitObject.startX), value.toInt()); }
            break;
        case HitObjectProperty::StartPosition:
            if (sky) { hitObject.startX = value.toDouble(); }
            break;
        case HitObjectProperty::StartWidth:
            if (sky) { hitObject.startWidth = value.toDouble(); }
            break;
        case HitObjectProperty::EndPosition:
            if (sky) { hitObject.endX = value.toDouble(); }
            break;
        case HitObjectProperty::EndWidth:
            if (sky) { hitObject.endWidth = value.toDouble(); }
            break;
        }
    }
    emit hitObjectsEditRequested(m_hitObjectIndexes, m_hitObjects);
}

void PropertiesPanel::applyEventProperty(const EventProperty property, const QVariant& value) {
    if (m_populating) {
        return;
    }
    for (TimingPoint& point : m_timingPoints) {
        switch (property) {
        case EventProperty::Offset: point.timeMilliseconds = value.toInt(); break;
        case EventProperty::Bpm: point.beatsPerMinute = value.toDouble(); break;
        case EventProperty::Numerator: point.timeSignatureNumerator = value.toInt(); break;
        case EventProperty::Denominator: point.timeSignatureDenominator = value.toInt(); break;
        default: break;
        }
    }
    for (LaneEvent& event : m_laneEvents) {
        switch (property) {
        case EventProperty::Offset: event.timeMilliseconds = value.toInt(); break;
        case EventProperty::Lane: event.lane = value.toInt(); break;
        case EventProperty::Enabled: event.enabled = value.toBool(); break;
        default: break;
        }
    }
    for (SpeedEvent& event : m_speedEvents) {
        switch (property) {
        case EventProperty::Offset: event.timeMilliseconds = value.toInt(); break;
        case EventProperty::Speed: event.speed = value.toDouble(); break;
        default: break;
        }
    }
    for (BookmarkEvent& bookmark : m_bookmarks) {
        switch (property) {
        case EventProperty::Offset: bookmark.timeMilliseconds = value.toInt(); break;
        case EventProperty::Label: bookmark.label = value.toString(); break;
        default: break;
        }
    }
    emit eventsEditRequested(m_timingPoints, m_laneEvents, m_speedEvents, m_bookmarks);
}

} // namespace infalsus::gui
