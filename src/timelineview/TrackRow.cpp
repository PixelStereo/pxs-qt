#include <QCoreApplication>
#include <pxs/Theme.h>
#include "TimelineInternal.h"

namespace pxs::timelineview {

// ---------------------------------------------------------------------------
// TrackRow

TrackRow::TrackRow(AnimEditor *editor, int index) : m_ed(editor), m_host(editor->host()), m_i(index) {}

pxs::core::animation::Track &TrackRow::track() { return m_ed->m_edit.tracks[size_t(m_i)]; }
const pxs::core::animation::Track &TrackRow::track() const { return m_ed->m_edit.tracks[size_t(m_i)]; }
pxs::core::animation::Track &TrackRow::editedTrack() { return track().isPoint() ? track().axes[size_t(m_axisIndex)] : track(); }
const pxs::core::animation::Track &TrackRow::editedTrack() const { return track().isPoint() ? track().axes[size_t(m_axisIndex)] : track(); }

class TrackSignalMeter : public QWidget
{
public:
    TrackSignalMeter(const QString &label, const QString &objectName)
    {
        // Its name, its limits and its value on one line; the bar under them takes the whole width
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(pxs::tokens::kSpaceXs, 0, pxs::tokens::kSpaceXs, 0);
        column->setSpacing(0);
        auto *texts = new QHBoxLayout;
        texts->addWidget(new QLabel(label));
        m_low = new QLabel;
        m_high = new QLabel;
        texts->addWidget(m_low);
        texts->addStretch(1);
        texts->addWidget(m_high);
        m_value = new QLabel(QStringLiteral("—"));
        m_value->setMinimumWidth(54);
        m_value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        texts->addWidget(m_value);
        column->addLayout(texts);
        m_bar = new QSlider(Qt::Horizontal);
        m_bar->setObjectName(objectName);
        m_bar->setRange(0, 1000);
        m_bar->setFocusPolicy(Qt::NoFocus);
        m_bar->setAttribute(Qt::WA_TransparentForMouseEvents);
        column->addWidget(m_bar);
    }

    void showValue(double value, std::pair<double, double> span)
    {
        const bool known = std::isfinite(value);
        const auto [lo, hi] = span;
        const double fraction = hi > lo ? std::clamp((value - lo) / (hi - lo), 0.0, 1.0) : 0.5;
        m_bar->setValue(known ? int(std::lround(1000 * fraction)) : 0);
        m_value->setText(known ? QString::number(value, 'g', 5) : QStringLiteral("—"));
        const QString low = QString::number(lo, 'g', 5), high = QString::number(hi, 'g', 5);
        if (m_low->text() != low) m_low->setText(low);
        if (m_high->text() != high) m_high->setText(high);
        const QString limits = QStringLiteral("Range: %1 to %2").arg(low, high);
        if (toolTip() != limits) {
            setToolTip(limits);
            m_bar->setAccessibleDescription(limits);
        }
    }

private:
    QSlider *m_bar;
    QLabel *m_low, *m_high, *m_value;
};

void TrackRow::build()
{
    const bool side = m_ed->layout() == AnimEditor::Layout::Side;
    // Its height is what its lanes and settings need: the spare height of the list never grows it
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    m_outer = new QVBoxLayout(this);
    m_outer->setContentsMargins(0, 0, 0, 0);
    QBoxLayout *box = side ? static_cast<QBoxLayout *>(new QHBoxLayout) : new QVBoxLayout;
    m_outer->addLayout(box);
    box->setContentsMargins(0, pxs::tokens::kSpaceXs, 0, pxs::tokens::kSpaceXs);
    box->setSpacing(side ? 0 : 3);
    auto *head = new QWidget;
    if (side) {
        head->setFixedWidth(m_ed->headerWidth());
        head->setObjectName("trackHead");
        head->setStyleSheet(pxs::resolve(QStringLiteral("#trackHead { background:@alternate; border-right:1px solid @border; }"), pxs::current()));
        head->setAttribute(Qt::WA_StyledBackground);
    }
    auto *g = new QGridLayout(head);
    g->setContentsMargins(side ? pxs::tokens::kSpaceS : 0, side ? pxs::tokens::kSpaceXs : 0, side ? pxs::tokens::kSpaceS : 0, side ? pxs::tokens::kSpaceXs : 0);
    g->setHorizontalSpacing(pxs::tokens::kSpaceXs);
    g->setVerticalSpacing(pxs::tokens::kSpaceXs);
    // The track's own line: on, its name, delete. A subclass adds its own rows under it (buildHeader)
    m_on = new QCheckBox;
    m_on->setToolTip(QCoreApplication::translate("pxs", "On: the track drives its lane while the timeline plays"));
    m_trackName = new QLineEdit;
    m_trackName->setMaxLength(32);
    m_trackName->setPlaceholderText(QCoreApplication::translate("pxs", "Track name"));
    m_trackName->setAccessibleName(QCoreApplication::translate("pxs", "Track name"));
    auto *del = new QPushButton(QStringLiteral("×"));
    del->setFixedWidth(26);
    del->setToolTip(QCoreApplication::translate("pxs", "Delete the track"));
    del->setAccessibleName(QCoreApplication::translate("pxs", "Delete the track"));
    g->addWidget(m_on, 0, 0);
    g->addWidget(m_trackName, 0, 1, 1, 2);
    g->addWidget(del, 0, 3);
    connect(m_on, &QCheckBox::toggled, this, [this](bool on) {
        if (m_filling) return;
        track().enabled = on;
        changed();
    });
    connect(m_trackName, &QLineEdit::editingFinished, this, [this] {
        if (m_filling) return;
        const auto name = m_trackName->text().simplified().toStdString();
        if (!name.empty() && track().name != name) {
            track().name = name;
            changed(false);
        }
        m_trackName->setText(QString::fromStdString(track().name));
    });
    connect(del, &QPushButton::clicked, this, [this] {
        QTimer::singleShot(0, m_ed, [ed = m_ed, i = m_i] { ed->deleteTrack(i); }); // not from inside this row
    });
    buildHeader(g);
    int r = g->count() ? g->rowCount() : 0;
    m_axisIndex = m_ed->laneView(m_i).axis;
    m_axis = new QComboBox;
    m_axis->setObjectName(QStringLiteral("xyAnimationAxis"));
    m_axis->addItems({QStringLiteral("X"), QStringLiteral("Y")});
    m_axis->setToolTip(QCoreApplication::translate("pxs", "One XY track, two independent curves or waves sharing the same transport"));
    m_axisOn = new QCheckBox(QCoreApplication::translate("pxs", "Drive axis"));
    m_axisOn->setObjectName(QStringLiteral("xyAnimationAxisEnabled"));
    g->addWidget(m_axis, r, 0, 1, 2);
    g->addWidget(m_axisOn, r, 2, 1, 2);
    ++r;
    connect(m_axis, qOverload<int>(&QComboBox::activated), this, [this](int axis) {
        m_axisIndex = axis;
        const bool preview = m_ed->laneView(m_i).xyPreview;
        m_ed->laneView(m_i) = {};
        m_ed->laneView(m_i).axis = axis;
        m_ed->laneView(m_i).xyPreview = preview;
        fill();
        m_ed->poll();
    });
    connect(m_axisOn, &QCheckBox::toggled, this, [this](bool on) {
        if (m_filling || !track().isPoint()) return;
        editedTrack().enabled = on;
        changed();
    });

    m_kind = new QComboBox;
    m_kind->addItem(QStringLiteral("Keys"));
    m_kind->addItem(QStringLiteral("Wave"));
    m_kind->setToolTip(QCoreApplication::translate("pxs", "Keys: drawn over the duration (the pattern repeats when it loops; Bézier, easings, holds)\n"
                                      "Wave: a waveform of its own period, going on without a jump across the loops"));
    m_interpolate = new QCheckBox(QCoreApplication::translate("pxs", "Interpolate"));
    m_interpolate->setObjectName(QStringLiteral("trackInterpolate"));
    m_interpolate->setToolTip(QCoreApplication::translate("pxs", "From key to key, by each key's curve"));
    m_hold = new QCheckBox(QCoreApplication::translate("pxs", "Hold"));
    m_hold->setObjectName(QStringLiteral("trackHold"));
    m_hold->setToolTip(QCoreApplication::translate("pxs", "Without interpolation. Checked: steps, the value stays until the next key.\n"
                                      "Unchecked: flags, each key is sent once (or fires its action) as the playhead reaches it"));
    m_wave = new QComboBox;
    for (int w = 0; w < pxs::core::timeline::kWaveCount; ++w) m_wave->addItem(animWaveName(pxs::core::timeline::Wave(w)));
    m_wave->setToolTip(QCoreApplication::translate("pxs", "Saw from -amplitude to +amplitude: on a rotation of 180°, the layer turns round and round.\n"
                                      "Random: a new value each period, held; Smooth random: gliding from one to the next"));
    m_reseed = new QPushButton(QStringLiteral("⟳"));
    m_reseed->setFixedWidth(28);
    m_reseed->setToolTip(QCoreApplication::translate("pxs", "Other random values"));
    m_osc = new QWidget;
    auto *og = new QGridLayout(m_osc);
    og->setContentsMargins(0, 0, 0, 0);
    og->setHorizontalSpacing(pxs::tokens::kSpaceXs);
    og->setVerticalSpacing(pxs::tokens::kSpaceXs);
    m_period = numberBox(0.01, 36000, 2, 0.1, QStringLiteral(" s"));
    m_period->setToolTip(QCoreApplication::translate("pxs", "Seconds for one wave"));
    m_phase = numberBox(0, 1, 2, 0.05);
    m_phase->setObjectName(QStringLiteral("animationPhase"));
    m_phase->setToolTip(QCoreApplication::translate("pxs", "Phase in cycles (0..1). For XY: Y phase 0.25 relative to X 0 creates a quarter-cycle offset."));
    m_center = numberBox(-1e6, 1e6, 3, 0.01);
    m_center->setToolTip(QCoreApplication::translate("pxs", "The value the wave goes around"));
    m_amp = numberBox(-1e6, 1e6, 3, 0.01);
    m_amp->setToolTip(QCoreApplication::translate("pxs", "How far it goes each way"));
    auto small = [](const QString &t, std::function<void()> reset) {
        auto *l = new ResetLabel(t, std::move(reset));
        l->setStyleSheet(pxs::resolve(QStringLiteral("color:@muted;"), pxs::current()));
        return l;
    };
    // Their resets: a period of a second, no phase, the way a wave goes around this number (Engine::waveAround)
    auto around = [this](bool center) {
        double c = 0, a = 0;
        m_host->waveAround(editedTrack().holder, editedTrack().path, &c, &a);
        (center ? m_center : m_amp)->setValue(center ? c : a);
    };
    og->addWidget(small(QStringLiteral("Period"), [this] { m_period->setValue(pxs::core::timeline::Oscillator().period); }), 0, 0);
    og->addWidget(m_period, 0, 1);
    og->addWidget(small(QStringLiteral("Phase"), [this] { m_phase->setValue(pxs::core::timeline::Oscillator().phase); }), 0, 2);
    og->addWidget(m_phase, 0, 3);
    og->addWidget(small(QStringLiteral("Center"), [around] { around(true); }), 1, 0);
    og->addWidget(m_center, 1, 1);
    og->addWidget(small(QStringLiteral("Amplitude"), [around] { around(false); }), 1, 2);
    og->addWidget(m_amp, 1, 3);
    og->setColumnStretch(1, 1);
    og->setColumnStretch(3, 1);
    auto *kindRow = new QHBoxLayout;
    kindRow->setSpacing(pxs::tokens::kSpaceXs);
    kindRow->addWidget(m_kind, 1);
    kindRow->addWidget(m_wave, 2);
    kindRow->addWidget(m_reseed);
    g->addLayout(kindRow, r, 0, 1, 4);
    auto *modeRow = new QHBoxLayout;
    modeRow->addWidget(m_interpolate);
    modeRow->addWidget(m_hold);
    modeRow->addStretch(1);
    g->addLayout(modeRow, r + 1, 0, 1, 4);
    g->addWidget(m_osc, r + 2, 0, 1, 4);
    m_startCurrent = new QPushButton;
    m_startCurrent->setProperty("tone", "warn");
    m_startCurrent->setObjectName(QStringLiteral("startFromCurrent"));
    m_startCurrent->setCheckable(true);
    m_startCurrent->setToolTip(QCoreApplication::translate("pxs", "Start from the current value: capture the parameter when playback starts, instead of using a fixed first key"));
    g->addWidget(m_startCurrent, r + 3, 0, 1, 4);
    connect(m_startCurrent, &QPushButton::clicked, this, [this](bool on) {
        if (editedTrack().oscillating || editedTrack().keys.empty()) return;
        auto &key = editedTrack().keys.front();
        key.isCurrentValue = on;
        if (on) {
            if (editedTrack().color) m_host->animColorValue(editedTrack().holder, editedTrack().path, &key.rgb);
            else key.v = currentValue();
        }
        updateStartMode();
        changed();
    });
    m_showPath = new QPushButton(QCoreApplication::translate("pxs", "XY path"));
    m_showPath->setObjectName(QStringLiteral("showXyPath"));
    m_showPath->setCheckable(true);
    m_showPath->setToolTip(QCoreApplication::translate("pxs", "Show the XY trajectory and seek both axes along it"));
    m_pointPreview = new XyPathPreview;
    g->addWidget(m_showPath, r + 4, 0, 1, 4);
    g->addWidget(m_pointPreview, r + 5, 0, 1, 4);
    connect(m_showPath, &QPushButton::toggled, this, [this](bool on) {
        m_ed->laneView(m_i).xyPreview = on;
        m_pointPreview->setVisible(on && track().isPoint());
        if (on) m_ed->poll();
    });
    connect(m_pointPreview, &XyPathPreview::seekRequested, this, [this](double position) {
        pxs::core::animation::Animation current;
        if (!m_ed->fetch(&current)) return;
        m_ed->control(pxs::core::timeline::Action::Seek, playbackClockAt(current, position));
        m_ed->poll();
    });
    if (side) g->setRowStretch(r + 6, 1);
    g->setColumnStretch(1, 1);
    m_lane = new CurveLane;
    m_lane->setFixedHeight(kLaneHeight - kMeterHeight); // with the meter under it, every lane is kLaneHeight, however many tracks there are
    m_lane->setCurrentValue([this] { return currentValue(); });
    box->addWidget(head);
    auto *curveColumn = new QVBoxLayout;
    m_curveColumn = curveColumn;
    curveColumn->setContentsMargins(0, 0, 0, 0);
    curveColumn->setSpacing(pxs::tokens::kSpaceXs);
    box->addLayout(curveColumn, 1);
    curveColumn->addWidget(m_lane);
    m_rawMeter = new TrackSignalMeter(QStringLiteral("Timeline out"), QStringLiteral("animationTimelineSignal"));
    m_rawMeter->setFixedHeight(kMeterHeight);
    curveColumn->addWidget(m_rawMeter);
    m_colorLane = new ColorLane;
    m_colorLane->setCurrentColor([this] {
        std::array<double, 3> rgb{1, 1, 1};
        m_host->animColorValue(editedTrack().holder, editedTrack().path, &rgb);
        return rgb;
    });
    m_colorLane->setFixedHeight(kLaneHeight);
    curveColumn->addWidget(m_colorLane);
    connect(m_colorLane, &ColorLane::edited, this, [this](const pxs::core::animation::Track &t, int gesture) {
        editedTrack().keys = t.keys;
        updateStartMode();
        changed(false, gesture ? QStringLiteral("track%1/curve%2/axis%3").arg(m_i).arg(gesture).arg(m_axisIndex) : QString());
    });
    connect(m_colorLane, &ColorLane::zoomTime, m_ed, &AnimEditor::zoomTime);
    connect(m_colorLane, &ColorLane::panTime, m_ed, &AnimEditor::panTime);
    m_eventLane = new EventLane;
    m_eventLane->setFixedHeight(kLaneHeight);
    curveColumn->addWidget(m_eventLane);
    curveColumn->addStretch(1); // the spare height of the row goes under the lanes, not between them
    connect(m_eventLane, &EventLane::edited, this, [this](const pxs::core::animation::Track &t, int gesture) {
        editedTrack().keys = t.keys;
        changed(false, gesture ? QStringLiteral("track%1/lane%2/flags%3").arg(m_i).arg(gesture).arg(m_axisIndex) : QString());
    });
    connect(m_eventLane, &EventLane::zoomTime, m_ed, &AnimEditor::zoomTime);
    connect(m_eventLane, &EventLane::panTime, m_ed, &AnimEditor::panTime);

    connect(m_kind, qOverload<int>(&QComboBox::activated), this, [this](int k) {
        const bool osc = k == 1;
        if (osc == editedTrack().oscillating) return;
        editedTrack().oscillating = osc;
        fill();
        changed();
    });
    // The two keep the target and the keys: only how they play changes
    connect(m_interpolate, &QCheckBox::toggled, this, [this](bool on) {
        if (m_filling) return;
        pxs::core::animation::Track &t = editedTrack();
        t.mode = on                                          ? pxs::core::animation::Mode::Interpolated
                 : m_host->trackModes(t.holder, t.path).hold ? pxs::core::animation::Mode::Steps
                                                             : pxs::core::animation::Mode::Events;
        fill();
        changed();
    });
    connect(m_hold, &QCheckBox::toggled, this, [this](bool on) {
        if (m_filling) return;
        editedTrack().mode = on ? pxs::core::animation::Mode::Steps : pxs::core::animation::Mode::Events;
        fill();
        changed();
    });
    connect(m_wave, qOverload<int>(&QComboBox::activated), this, [this](int k) {
        editedTrack().oscillator.wave = pxs::core::timeline::Wave(k);
        fill();
        changed();
    });
    connect(m_reseed, &QPushButton::clicked, this, [this] {
        editedTrack().oscillator.seed = QRandomGenerator::global()->generate() | 1u;
        changed();
    });
    auto value = [this](NumberBox *b, double pxs::core::timeline::Oscillator::*field, const char *name) {
        connect(b, &QDoubleSpinBox::valueChanged, this, [this, field, name](double v) {
            if (m_filling) return;
            editedTrack().oscillator.*field = v;
            changed(true, QStringLiteral("osc%1/%2/axis%3").arg(m_i).arg(QLatin1String(name)).arg(m_axisIndex)); // the arrows: one step
        });
    };
    value(m_period, &pxs::core::timeline::Oscillator::period, "period");
    value(m_phase, &pxs::core::timeline::Oscillator::phase, "phase");
    value(m_center, &pxs::core::timeline::Oscillator::center, "center");
    value(m_amp, &pxs::core::timeline::Oscillator::amplitude, "amplitude");
    connect(m_lane, &CurveLane::edited, this, [this](const pxs::core::animation::Track &t, int gesture) {
        editedTrack().keys = t.keys;
        updateStartMode();
        changed(false, gesture ? QStringLiteral("track%1/lane%2/axis%3").arg(m_i).arg(gesture).arg(m_axisIndex) : QString());
    });
    connect(m_lane, &CurveLane::zoomTime, m_ed, &AnimEditor::zoomTime);
    connect(m_lane, &CurveLane::panTime, m_ed, &AnimEditor::panTime);
    connect(m_lane, &CurveLane::zoomValue, this, [this](double factor, double anchor) {
        AnimEditor::LaneView &lv = m_ed->laneView(m_i);
        double vlo = 0, vhi = 1;
        const auto [lo, hi] = m_ed->m_overlayIndex == m_i && m_ed->m_overlayRange
        ? *m_ed->m_overlayRange : fullRange();
    m_ed->viewOfLane(m_i, lo, hi, &vlo, &vhi);
        const double nlo = anchor - (anchor - vlo) / factor, nhi = anchor + (vhi - anchor) / factor;
        lv.zoom = std::clamp(lv.zoom * factor, 1.0, 1e6);
        lv.center = (nlo + nhi) / 2;
        applyView();
    });
    connect(m_lane, &CurveLane::panValue, this, [this](double dv) {
        AnimEditor::LaneView &lv = m_ed->laneView(m_i);
        double vlo = 0, vhi = 1;
        const auto [lo, hi] = m_ed->m_overlayIndex == m_i && m_ed->m_overlayRange
        ? *m_ed->m_overlayRange : fullRange();
    m_ed->viewOfLane(m_i, lo, hi, &vlo, &vhi);
        lv.center = (vlo + vhi) / 2 + dv;
        applyView();
    });
    fill();
}

std::vector<pxs::core::interaction::Stage> &TrackRow::editedFilters() { return editedTrack().filters; }

void TrackRow::rebuildFilters()
{
    if (m_filters) {
        m_filters->hide();
        m_filters->deleteLater();
        m_filters = nullptr;
    }
    m_filterEditor = nullptr;
    // In the panel only the selected track's filters exist; in the rows each track has its own, under its lane
    const bool inRow = m_ed->filtersInRows();
    if (!inRow && m_ed->selectedTrack() != m_i) return;
    m_filters = new QWidget;
    m_filters->setObjectName("animationDataFilters");
    if (inRow) m_curveColumn->addWidget(m_filters);
    else m_ed->m_filterHost->addWidget(m_filters);
    auto *layout = new QVBoxLayout(m_filters);
    layout->setContentsMargins(pxs::tokens::kSpaceXs, pxs::tokens::kSpaceXs, pxs::tokens::kSpaceXs, pxs::tokens::kSpaceXs);
    const int axis = track().isPoint() ? m_axisIndex : -1;
    if (editedTrack().isEvents()) {
        m_filters->hide();
        m_filterEditor = nullptr;
        return;
    }
    // The chain: the shared editor (cards, folds, the bars in and out, the add), with the track's driver bindings
    auto *editor = new pxs::filterview::FilterEditor;
    editor->setObjectName(QStringLiteral("animationFilters"));
    editor->setFitContent(true);
    const auto [lo, hi] = m_lane->signalSpan(range());
    pxs::filterview::Signal signal;
    signal.title = QStringLiteral("Filters");
    signal.tooltip = QStringLiteral("Applied one after the other, from the top, to the track's value: what its destination and its own address get");
    signal.unfolded = true;
    signal.lo = lo;
    signal.hi = hi;
    signal.text = [](double v) { return QString::number(v, 'g', 5); };
    signal.decorate = [this, axis](int index, const QString &key, QWidget *, QWidget *field) {
        if (!field) return;
        const QString base = QStringLiteral("filters/%1/").arg(index + 1);
        if (key == QLatin1String("enable")) m_ed->bindDriverWidget(field, axis, base + QStringLiteral("enable"));
        else if (key == QLatin1String("op")) m_ed->bindDriverWidget(field, axis, base + QStringLiteral("operation"));
        else m_ed->bindDriverWidget(field, axis, base + key);
    };
    editor->setSignal(signal, editedFilters());
    connect(editor, &pxs::filterview::FilterEditor::chainEdited, this,
            [this](const pxs::filterview::FilterChain &chain, const QString &, const QString &merge) {
                editedFilters() = chain;
                changed(false, merge);
            });
    layout->addWidget(editor, 1);
    m_filterEditor = editor;
}

void TrackRow::showSignals()
{
    if (!isVisible() || track().color || editedTrack().isEvents()) return;
    double input = m_lane->sampleAtPlayhead();
    // The key the player keeps this track's filters under (a point's axis: its own)
    const auto part = !track().isPoint() ? pxs::core::animation::Player::Key::Part::Value
                      : m_axisIndex ? pxs::core::animation::Player::Key::Part::Y : pxs::core::animation::Player::Key::Part::X;
    std::vector<double> stages;
    if (m_filterEditor) {
        double filteredInput = 0;
        // A timeline uses its own id. Layer animations use id 0.
        using Player = pxs::core::animation::Player;
        if (m_host->animationFilterSignal(Player::filterKey(track().holder, m_ed->m_edit.id, size_t(m_i), part), &filteredInput, &stages) ||
            m_host->animationFilterSignal(Player::filterKey(track().holder, 0, size_t(m_i), part), &filteredInput, &stages))
            input = filteredInput;
    }
    const auto span = m_lane->signalSpan(range());
    m_rawMeter->showValue(input, span);
    if (m_filterEditor) m_filterEditor->setTrace(true, input, stages);
}

void TrackRow::fill()
{
    m_filling = true;
    m_on->setChecked(track().enabled);
    m_trackName->setText(QString::fromStdString(track().name));
    const pxs::core::animation::Track &t = editedTrack();
    m_axis->setVisible(track().isPoint());
    m_axisOn->setVisible(track().isPoint());
    m_axis->setCurrentIndex(m_axisIndex);
    m_axisOn->setChecked(t.enabled);
    m_showPath->setVisible(track().isPoint());
    m_showPath->setChecked(m_ed->laneView(m_i).xyPreview);
    m_pointPreview->setVisible(track().isPoint() && m_showPath->isChecked());
    const bool number = !t.color && !t.isEvents();
    m_kind->setVisible(!t.color);
    m_lane->setVisible(number);
    m_rawMeter->setVisible(number);
    m_colorLane->setVisible(t.color);
    m_eventLane->setVisible(!t.color && t.isEvents());
    m_kind->setCurrentIndex(t.oscillating ? 1 : 0);
    // What its target allows; a track that does not comply can still be brought to what it does
    const pxs::core::animation::TrackModes modes = m_host->trackModes(t.holder, t.path);
    m_interpolate->setVisible(!t.oscillating);
    m_interpolate->setChecked(t.mode == pxs::core::animation::Mode::Interpolated);
    m_interpolate->setEnabled(modes.interpolate || t.mode == pxs::core::animation::Mode::Interpolated);
    m_hold->setVisible(!t.oscillating);
    m_hold->setChecked(t.mode == pxs::core::animation::Mode::Steps);
    m_hold->setEnabled(t.mode != pxs::core::animation::Mode::Interpolated && (modes.hold || t.mode == pxs::core::animation::Mode::Steps));
    m_wave->setCurrentIndex(int(t.oscillator.wave));
    m_wave->setVisible(number && t.oscillating);
    m_reseed->setVisible(number && t.oscillating && (t.oscillator.wave == pxs::core::timeline::Wave::Random || t.oscillator.wave == pxs::core::timeline::Wave::SmoothRandom));
    m_osc->setVisible(number && t.oscillating);
    m_period->setValue(t.oscillator.period);
    m_phase->setValue(t.oscillator.phase);
    m_center->setValue(t.oscillator.center);
    m_amp->setValue(t.oscillator.amplitude);
    const int driverAxis = track().isPoint() ? m_axisIndex : -1;
    m_ed->bindDriverWidget(m_period, driverAxis, "wave/period");
    m_ed->bindDriverWidget(m_center, driverAxis, "wave/center");
    m_ed->bindDriverWidget(m_amp, driverAxis, "wave/amplitude");
    m_ed->bindDriverWidget(m_phase, driverAxis, "wave/phase");
    rebuildFilters();
    m_filling = false;
    updateStartMode();
    updateLane();
}

void TrackRow::updateStartMode()
{
    const bool current = startsFromCurrent(editedTrack());
    m_startCurrent->setVisible(!editedTrack().oscillating && !editedTrack().isEvents() && !editedTrack().keys.empty());
    m_startCurrent->setChecked(current);
    m_startCurrent->setText(current ? QStringLiteral("↗ CURRENT VALUE") : QStringLiteral("Start: first key"));
    m_startCurrent->setAccessibleName(current ? QStringLiteral("Start from current value enabled") : QStringLiteral("Start from current value disabled"));
}

void TrackRow::setPlayhead(double pos, double played, bool backwards, bool shown)
{
    m_lane->setPlayhead(pos, shown, played, backwards);
    m_colorLane->setPlayhead(pos, shown);
    m_eventLane->setPlayhead(pos, shown);
    m_pointPreview->setPlayhead(pos, played, backwards, shown);
}

void TrackRow::setLive(double captured, const std::array<double, 3> &capturedRgb, const std::array<double, 2> &capturedXy, bool running)
{
    if (track().isPoint() && m_pointPreview->isVisible()) {
        std::array<double, 2> live{};
        for (size_t c = 0; c < 2; ++c) m_host->animParamValue(track().holder, track().axes[c].path, &live[c]);
        m_pointPreview->setLive(capturedXy, live);
    }
    if (track().isPoint()) captured = capturedXy[size_t(m_axisIndex)];
    if (editedTrack().color) {
        auto rgb = capturedRgb;
        if (!running) m_host->animColorValue(editedTrack().holder, editedTrack().path, &rgb);
        else if (!std::all_of(rgb.begin(), rgb.end(), [](double v) { return std::isfinite(v); }) && !editedTrack().keys.empty())
            rgb = editedTrack().keys.front().rgb; // enabled mid-play: the engine uses this placeholder until the next start
        m_colorLane->setLive(rgb);
    } else if (!m_lane->track().keys.empty() && m_lane->track().keys.front().isCurrentValue)
        m_lane->setLive(running ? (std::isfinite(captured) ? captured : editedTrack().keys.front().v) : currentValue());
    showSignals();
}

std::pair<double, double> TrackRow::fullRange() const
{
    if (editedTrack().unitCurve && !editedTrack().oscillating) return {0.0, 1.0};
    return {m_lane->fullLo(), m_lane->fullHi()};
}

std::pair<double, double> TrackRow::range() const { return m_ed->rangeOf(editedTrack()); }

double TrackRow::currentValue() const
{
    const pxs::core::animation::Track &t = editedTrack();
    double v = 0;
    if (!m_host->animParamValue(t.holder, t.path, &v)) return range().first;
    return v;
}

void TrackRow::updateLane()
{
    const auto [lo, hi] = range();
    m_lane->setTrack(editedTrack(), m_ed->m_edit.duration, lo, hi);
    m_colorLane->setTrack(editedTrack(), m_ed->m_edit.duration);
    ParamInfo target = triggerTarget();
    const pxs::core::animation::Track &flagged = editedTrack();
    if (flagged.isEvents() && !m_host->parameterInfo(flagged.holder, flagged.path, &target) && !flagged.path.empty())
        target.type = ParamInfo::Type::Float; // not declared (a point's axis, a port of the application): its flags set numbers
    m_eventLane->setTrack(flagged, m_ed->m_edit.duration, target);
    if (track().isPoint())
        m_pointPreview->setTrack(track(), m_ed->m_edit.duration, {m_ed->rangeOf(track().axes[0]), m_ed->rangeOf(track().axes[1])});
    applyView();
}

void TrackRow::applyView()
{
    double vlo = 0, vhi = 1;
    const auto [lo, hi] = m_ed->m_overlayIndex == m_i && m_ed->m_overlayRange
        ? *m_ed->m_overlayRange : fullRange();
    m_ed->viewOfLane(m_i, lo, hi, &vlo, &vhi);
    m_lane->setView(m_ed->m_t0, m_ed->m_t1, vlo, vhi);
    m_colorLane->setView(m_ed->m_t0, m_ed->m_t1);
    m_eventLane->setView(m_ed->m_t0, m_ed->m_t1);
}

void TrackRow::changed(bool lane, const QString &mergeKey)
{
    if (lane) updateLane();
    else if (track().isPoint())
        m_pointPreview->setTrack(track(), m_ed->m_edit.duration, {m_ed->rangeOf(track().axes[0]), m_ed->rangeOf(track().axes[1])});
    m_ed->commit(QStringLiteral("Edit Animation"), mergeKey);
}

} // namespace pxs::timelineview
