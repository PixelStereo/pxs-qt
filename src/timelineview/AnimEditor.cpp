#include <QCoreApplication>
#include <pxs/Theme.h>
#include "TimelineInternal.h"

namespace pxs::timelineview {

// ---------------------------------------------------------------------------
// AnimEditor

AnimEditor::AnimEditor(pxs::core::animation::Host *host, QUndoStack *undo, Layout layout, bool scrollTracks, QWidget *parent)
    : QWidget(parent), m_host(host), m_undo(undo), m_layout(layout), m_scrollTracks(scrollTracks)
{
    const bool side = layout == Layout::Side;
    // The inspector's panel: a track picker, then the selected track's filters (its editor is put here by its row)
    m_filterPanel = new QWidget(this);
    m_filterPanel->hide();
    auto *panel = new QVBoxLayout(m_filterPanel);
    panel->setContentsMargins(pxs::tokens::kSpaceXs, pxs::tokens::kSpaceXs, pxs::tokens::kSpaceXs, pxs::tokens::kSpaceXs);
    m_trackPick = new QComboBox;
    m_trackPick->setObjectName(QStringLiteral("inspectorTrack"));
    m_trackPick->setAccessibleName(QCoreApplication::translate("pxs", "Track"));
    m_trackPick->setToolTip(QCoreApplication::translate("pxs", "The track whose filters are shown"));
    connect(m_trackPick, qOverload<int>(&QComboBox::activated), this, [this](int at) { selectTrack(m_trackPick->itemData(at).toInt()); });
    panel->addWidget(m_trackPick);
    m_filterHost = new QVBoxLayout;
    panel->addLayout(m_filterHost);
    panel->addStretch(1);
    qApp->installEventFilter(this);
    m_main = new QVBoxLayout(this);
    m_main->setContentsMargins(0, 0, 0, 0);
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(side ? 6 : 4);
    m_main->addWidget(m_body, 1);

    auto *controls = new QWidget(m_body);
    auto *controlsLayout = new QVBoxLayout(controls);
    controlsLayout->setContentsMargins(0, 0, 0, 0);
    controlsLayout->setSpacing(v->spacing());
    m_controls = controlsLayout;
    v->addWidget(controls);

    // Transport, duration, speed, loop
    m_play = new QPushButton(QCoreApplication::translate("pxs", "▶ PLAY"));
    m_pause = new QPushButton(side ? QStringLiteral("❚❚ Pause") : QStringLiteral("❚❚"));
    m_stop = new QPushButton(side ? QStringLiteral("■ Stop") : QStringLiteral("■"));
    m_rewind = new QPushButton(QStringLiteral("⏮"));
    m_play->setToolTip(QCoreApplication::translate("pxs", "Play (from where it is; from the start once stopped)"));
    m_pause->setToolTip(QCoreApplication::translate("pxs", "Pause"));
    m_rewind->setToolTip(QCoreApplication::translate("pxs", "Rewind: back to the start (its values at once)"));
    m_rewind->setAccessibleName(QCoreApplication::translate("pxs", "Rewind"));
    m_stop->setToolTip(QCoreApplication::translate("pxs", "Stop: back to the start, the values stay where they are"));
    m_play->setProperty("tone", "ok");
    if (!side)
        for (QPushButton *b : {m_pause, m_stop, m_rewind}) b->setFixedWidth(34);
    m_duration = numberBox(0.05, 36000, 2, 0.1, QStringLiteral(" s"));
    m_duration->setToolTip(QCoreApplication::translate("pxs", "Duration of one pass (the time of the keys; a wave has its own period)"));
    m_loop = new QComboBox;
    m_loop->addItem(QStringLiteral("Once"));
    m_loop->addItem(QStringLiteral("Loop"));
    m_loop->addItem(QStringLiteral("Ping-pong"));
    m_loop->setToolTip(QCoreApplication::translate("pxs", "Once: one pass, then it stops · Loop: again from the start · Ping-pong: back and forth"));
    m_repeat = new IntBox;
    m_repeat->setKeyboardTracking(false); // 12 typed is not 1 pass on the way there, which would end what plays
    m_repeat->setRange(0, 100000);
    m_repeat->setSpecialValueText(QStringLiteral("∞"));
    m_repeat->setPrefix(QStringLiteral("× "));
    m_repeat->setToolTip(QCoreApplication::translate("pxs", "Passes (∞: until it is stopped)"));
    m_speed = numberBox(0, 10, 2, 0.1);
    m_speed->setToolTip(QCoreApplication::translate("pxs", "Playback speed (1 = normal, 0 = frozen where it is)"));
    m_fit = new QPushButton(QCoreApplication::translate("pxs", "Fit"));
    m_fit->setToolTip(QCoreApplication::translate("pxs", "Zoom on the keys: time from the first to the last, each lane from its lowest value to its highest"));
    m_all = new QPushButton(QCoreApplication::translate("pxs", "All"));
    m_all->setToolTip(QCoreApplication::translate("pxs", "The whole duration, the whole range of each number"));
    auto gray = [](const QString &t) {
        auto *l = new QLabel(t);
        l->setStyleSheet(pxs::resolve(QStringLiteral("color:@muted;"), pxs::current()));
        return l;
    };
    // The names of the duration and the speed: a click puts them back (4 s, 1×)
    auto durationLabel = [this](bool dim) {
        auto *l = new ResetLabel(QStringLiteral("Duration"), [this] { m_duration->setValue(pxs::core::animation::Animation().duration); });
        if (dim) l->setStyleSheet(pxs::resolve(QStringLiteral("color:@muted;"), pxs::current()));
        return l;
    };
    auto speedLabel = [this](bool dim) {
        auto *l = new ResetLabel(QStringLiteral("Speed"), [this] { m_speed->setValue(pxs::core::animation::Animation().speed); });
        if (dim) l->setStyleSheet(pxs::resolve(QStringLiteral("color:@muted;"), pxs::current()));
        return l;
    };
    m_transport = new pxs::FlowLayout(nullptr, 6); // wraps in a narrow pane: its width is the widest item, not the sum
    for (QWidget *w : std::initializer_list<QWidget *>{m_play, m_pause, m_stop, m_rewind}) m_transport->addWidget(w);
    controlsLayout->addLayout(m_transport);
    if (side) {
        // The zoom: time (all the lanes) and values (each lane its own; the slider sets them all)
        m_zoomX = new QSlider(Qt::Horizontal);
        m_zoomY = new QSlider(Qt::Horizontal);
        for (QSlider *z : {m_zoomX, m_zoomY}) {
            z->setRange(0, 100);
            z->setMaximumWidth(110);
        }
        m_zoomX->setToolTip(QCoreApplication::translate("pxs", "Horizontal zoom: the time shown (⌘/Ctrl+wheel over a lane or the ruler)"));
        m_zoomY->setToolTip(QCoreApplication::translate("pxs", "Vertical zoom: the values shown in every lane (Alt+wheel over a lane: that lane only)"));
        // One line with the transport: the timing, the loop, the zoom (time, values), fit and all
        m_transport->addWidget(durationLabel(false));
        m_transport->addWidget(m_duration);
        m_transport->addWidget(speedLabel(false));
        m_transport->addWidget(m_speed);
        m_transport->addWidget(m_loop);
        m_transport->addWidget(m_repeat);
        m_transport->addWidget(gray(QStringLiteral("Time")));
        m_transport->addWidget(m_zoomX);
        m_transport->addWidget(gray(QStringLiteral("Values")));
        m_transport->addWidget(m_zoomY);
        m_transport->addWidget(m_fit);
        m_transport->addWidget(m_all);
    } else { // narrow: three short rows
        m_transport->setSpacing(pxs::tokens::kSpaceXs);
        auto *r2 = new QHBoxLayout;
        r2->addWidget(durationLabel(true));
        r2->addWidget(m_duration, 1);
        r2->addWidget(speedLabel(true));
        r2->addWidget(m_speed, 1);
        controlsLayout->addLayout(r2);
        auto *r3 = new QHBoxLayout;
        r3->addWidget(m_loop, 1);
        r3->addWidget(m_repeat);
        r3->addSpacing(pxs::tokens::kSpaceS);
        for (QPushButton *b : {m_fit, m_all}) {
            b->setFixedWidth(40);
            r3->addWidget(b);
        }
        controlsLayout->addLayout(r3);
    }

    if (side) {
        m_overlay = new QCheckBox(QCoreApplication::translate("pxs", "Overlay tracks"));
        m_overlay->setObjectName(QStringLiteral("overlayTracks"));
        m_editTrack = new QComboBox;
        m_editTrack->setObjectName(QStringLiteral("overlayEditTrack"));
        m_editTrack->setAccessibleName(QCoreApplication::translate("pxs", "Track to edit"));
        m_pickCurve = new QCheckBox(QCoreApplication::translate("pxs", "Click curve to select"));
        m_pickCurve->setObjectName(QStringLiteral("overlayClickSelect"));
        m_pickCurve->setChecked(true);
        m_editTrack->hide();
        m_pickCurve->hide();
        auto *pick = new QHBoxLayout;
        pick->addWidget(m_pickCurve);
        pick->addStretch(1);
        controlsLayout->addLayout(pick);
        connect(m_overlay, &QCheckBox::toggled, this, &AnimEditor::updateOverlay);
        connect(m_pickCurve, &QCheckBox::toggled, this, &AnimEditor::updateOverlay);
        connect(m_editTrack, &QComboBox::currentIndexChanged, this, &AnimEditor::updateOverlay);
    }

    // Playback is separate from view scrolling. Text never contributes a changing
    // width to the layout, even when minutes or loop counts gain more digits.
    auto *playback = new QWidget;
    playback->setObjectName(QStringLiteral("animationPlayback"));
    auto *playbackLayout = new QVBoxLayout(playback);
    playbackLayout->setContentsMargins(pxs::tokens::kSpaceS, pxs::tokens::kSpaceXs, pxs::tokens::kSpaceS, pxs::tokens::kSpaceXs);
    playbackLayout->setSpacing(1);
    m_position = new QSlider(Qt::Horizontal);
    m_position->setObjectName(QStringLiteral("animationPosition"));
    m_position->setAccessibleName(QCoreApplication::translate("pxs", "Playback position"));
    m_position->setToolTip(QCoreApplication::translate("pxs", "Playback position — drag to seek within the current pass"));
    m_position->setRange(0, kPlaybackSteps);
    m_position->setStyleSheet(pxs::resolve(QStringLiteral(
        "QSlider::groove:horizontal { height:6px; border:1px solid @border; border-radius:@radius-s; background:@canvas; }"
        "QSlider::sub-page:horizontal { background:@live; border-radius:@radius-s; }"
        "QSlider::handle:horizontal { width:12px; margin:-5px 0; background:@text; border:1px solid @border; border-radius:@radius-s; }"), pxs::current()));
    auto *scrub = new QHBoxLayout;
    scrub->setSpacing(pxs::tokens::kSpaceXs);
    auto *previousKey = new QPushButton(QStringLiteral("‹"));
    auto *nextKey = new QPushButton(QStringLiteral("›"));
    auto *goToTime = new QPushButton(QCoreApplication::translate("pxs", "Go to…"));
    previousKey->setAccessibleName(QCoreApplication::translate("pxs", "Previous keyframe"));
    nextKey->setAccessibleName(QCoreApplication::translate("pxs", "Next keyframe"));
    for (auto *button : {previousKey, nextKey}) {
        button->setToolTip(button->accessibleName());
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    }
    goToTime->setToolTip(QCoreApplication::translate("pxs", "Seek to a precise time within this pass"));
    scrub->addWidget(previousKey);
    scrub->addWidget(m_position, 1);
    scrub->addWidget(nextKey);
    scrub->addWidget(goToTime);
    playbackLayout->addLayout(scrub);
    auto *readouts = new QHBoxLayout;
    readouts->setSpacing(pxs::tokens::kSpaceS);
    m_time = new QLabel(QStringLiteral("00:00.00"));
    m_totalTime = new QLabel(QStringLiteral("00:04.00"));
    m_playbackState = new QLabel(QCoreApplication::translate("pxs", "Stopped"));
    m_time->setObjectName(QStringLiteral("animationElapsed"));
    m_totalTime->setObjectName(QStringLiteral("animationDuration"));
    m_playbackState->setObjectName(QStringLiteral("animationPlaybackState"));
    m_time->setAccessibleName(QCoreApplication::translate("pxs", "Elapsed time"));
    m_totalTime->setAccessibleName(QCoreApplication::translate("pxs", "Total duration"));
    m_playbackState->setAccessibleName(QCoreApplication::translate("pxs", "Playback state and pass"));
    const QFont counterFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (auto *label : {m_time, m_playbackState, m_totalTime}) {
        label->setFont(counterFont);
        label->setTextFormat(Qt::PlainText);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        label->setFixedHeight(label->fontMetrics().height() + 4);
        readouts->addWidget(label, label == m_playbackState ? 4 : 3);
    }
    m_time->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_playbackState->setAlignment(Qt::AlignCenter);
    m_totalTime->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_totalTime->setStyleSheet(pxs::resolve(QStringLiteral("color:@muted;"), pxs::current()));
    playbackLayout->addLayout(readouts);
    controlsLayout->addWidget(playback);

    const int bar = scrollTracks ? style()->pixelMetric(QStyle::PM_ScrollBarExtent) : 0; // the lanes' scroll bar
    auto *rulerRow = new QHBoxLayout;
    rulerRow->setSpacing(0);
    rulerRow->addSpacing(headerWidth());
    m_ruler = new TimeRuler;
    rulerRow->addWidget(m_ruler, 1);
    rulerRow->addSpacing(bar);
    v->addLayout(rulerRow);
    auto *scrollRow = new QHBoxLayout;
    scrollRow->setSpacing(0);
    scrollRow->addSpacing(headerWidth());
    m_scrollX = new QScrollBar(Qt::Horizontal);
    m_scrollX->setToolTip(QCoreApplication::translate("pxs", "The time shown (Shift+wheel over a lane, or a middle drag)"));
    scrollRow->addWidget(m_scrollX, 1);
    scrollRow->addSpacing(bar);
    v->addLayout(scrollRow);
    if (scrollTracks) {
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *content = new QWidget;
        m_tracks = new QVBoxLayout(content);
        m_tracks->setContentsMargins(0, 0, 0, 0);
        m_tracks->setSpacing(1);
        m_tracks->addStretch();
        scroll->setWidget(content);
        v->addWidget(scroll, 1);
    } else {
        m_tracks = new QVBoxLayout;
        m_tracks->setContentsMargins(0, 0, 0, 0);
        m_tracks->setSpacing(1);
        m_tracks->addStretch(); // the spare height goes here, never to the rows
        v->addLayout(m_tracks, 1);
    }

    // Transport
    connect(m_play, &QPushButton::clicked, this, [this] { control(pxs::core::timeline::Action::Play); });
    connect(m_pause, &QPushButton::clicked, this, [this] { control(pxs::core::timeline::Action::Pause); });
    connect(m_stop, &QPushButton::clicked, this, [this] { control(pxs::core::timeline::Action::Stop); });
    connect(m_rewind, &QPushButton::clicked, this, [this] { control(pxs::core::timeline::Action::Rewind); });
    const auto seek = [this](const pxs::core::animation::Animation &a, double position) {
        control(pxs::core::timeline::Action::Seek, playbackClockAt(a, std::clamp(position, 0.0, a.duration)));
        poll();
    };
    connect(m_position, &QSlider::valueChanged, this, [this, seek](int value) {
        pxs::core::animation::Animation a;
        if (fetch(&a)) seek(a, a.duration * value / kPlaybackSteps);
    });
    connect(m_ruler, &TimeRuler::seekRequested, this, [this, seek](double position) {
        pxs::core::animation::Animation a;
        if (fetch(&a)) seek(a, position);
    });
    const auto adjacentKey = [this, seek](bool forward) {
        pxs::core::animation::Animation a;
        if (!fetch(&a)) return;
        const double position = a.position();
        double best = std::numeric_limits<double>::infinity();
        double target = position;
        const auto consider = [&](const auto &keys) {
            for (const auto &key : keys) {
                const double distance = forward ? key.t - position : position - key.t;
                if (distance > 1e-6 && distance < best) {
                    best = distance;
                    target = key.t;
                }
            }
        };
        for (const auto &track : a.tracks) {
            if (!track.enabled || track.oscillating) continue;
            if (track.isPoint()) {
                for (const auto &axis : track.axes)
                    if (axis.enabled) consider(axis.keys);
            } else {
                consider(track.keys);
            }
        }
        if (std::isfinite(best)) seek(a, target);
    };
    connect(previousKey, &QPushButton::clicked, this, [adjacentKey] { adjacentKey(false); });
    connect(nextKey, &QPushButton::clicked, this, [adjacentKey] { adjacentKey(true); });
    connect(goToTime, &QPushButton::clicked, this, [this, seek] {
        pxs::core::animation::Animation a;
        if (!fetch(&a)) return;
        bool accepted = false;
        const double position = QInputDialog::getDouble(this, QStringLiteral("Go to Time"), QStringLiteral("Time (s)"),
                                                         a.position(), 0, a.duration, 3, &accepted);
        const auto id = a.id;
        if (accepted && fetch(&a) && a.id == id) seek(a, position);
    });
    connect(m_duration, &QDoubleSpinBox::valueChanged, this, [this](double d) {
        if (m_filling) return;
        const bool whole = m_t0 <= 1e-9 && m_t1 >= m_edit.duration - 1e-9; // the whole stays shown
        m_edit.duration = d;
        for (pxs::core::animation::Track &t : m_edit.tracks) {
            for (auto &axis : t.axes) for (auto &key : axis.keys) key.t = std::min(key.t, d);
            for (pxs::core::timeline::Key &k : t.keys) k.t = std::min(k.t, d); // nothing beyond the end
        }
        if (whole) m_t0 = 0, m_t1 = d;
        commit(QStringLiteral("Animation Duration"), QStringLiteral("duration"));
        m_ruler->setDuration(d);
        rebuildRows();
        applyView();
    });
    connect(m_speed, &QDoubleSpinBox::valueChanged, this, [this](double s) {
        if (m_filling) return;
        m_edit.speed = s;
        commit(QStringLiteral("Animation Speed"), QStringLiteral("speed"));
    });
    connect(m_fit, &QPushButton::clicked, this, &AnimEditor::fitView);
    connect(m_all, &QPushButton::clicked, this, &AnimEditor::resetView);
    if (m_zoomX) {
        connect(m_zoomX, &QSlider::valueChanged, this, [this](int z) { setTimeZoom(std::pow(200.0, z / 100.0)); });
        connect(m_zoomY, &QSlider::valueChanged, this, [this](int z) {
            for (size_t k = 0; k < m_edit.tracks.size(); ++k) laneView(int(k)).zoom = std::pow(200.0, z / 100.0);
            applyView();
        });
    }
    connect(m_scrollX, &QScrollBar::valueChanged, this, [this](int x) {
        if (m_filling) return;
        const double span = m_t1 - m_t0;
        m_t0 = x / 1000.0;
        m_t1 = m_t0 + span;
        applyView();
    });
    connect(m_ruler, &TimeRuler::zoomTime, this, &AnimEditor::zoomTime);
    connect(m_ruler, &TimeRuler::panTime, this, &AnimEditor::panTime);
    connect(m_loop, qOverload<int>(&QComboBox::activated), this, [this](int k) {
        m_edit.loop = pxs::core::timeline::Loop(k);
        m_repeat->setEnabled(k != 0);
        commit(QStringLiteral("Animation Loop"));
    });
    connect(m_repeat, &QSpinBox::valueChanged, this, [this](int n) {
        if (m_filling) return;
        m_edit.repeat = n;
        commit(QStringLiteral("Animation Repeat"), QStringLiteral("repeat"));
    });
    auto *timer = new QTimer(this);
    timer->setInterval(33);
    connect(timer, &QTimer::timeout, this, &AnimEditor::poll);
    timer->start();
}

const std::vector<ParamInfo> &AnimEditor::paramsOf(quint64 layer)
{
    auto it = m_params.find(layer);
    if (it == m_params.end()) it = m_params.emplace(layer, m_host->animatableParams(layer)).first;
    return it->second;
}

std::pair<double, double> AnimEditor::rangeOf(const pxs::core::animation::Track &t)
{
    if (t.oscillating) {
        const auto amplitude = std::max(std::abs(t.oscillator.amplitude), 1e-6);
        return {t.oscillator.center - amplitude, t.oscillator.center + amplitude};
    }
    if (t.unitCurve) return {0.0, 1.0};
    for (const ParamInfo &p : paramsOf(t.holder))
        if (p.path == pxs::convert::toUtf8(qpath(t))) return {p.min, p.max};
    if (const auto range = m_host->externalAnimationRange(t.holder, t.path)) return *range;
    return {0.0, 1.0};
}

void AnimEditor::setEditorEnabled(bool on) { m_body->setEnabled(on); }

void AnimEditor::forgetView() { m_freshView = true; }

void AnimEditor::deleteTrack(int index)
{
    if (index < 0 || index >= int(m_edit.tracks.size())) return;
    // What is being typed in a row is taken now, while the rows and the tracks still go together
    if (QWidget *typing = QApplication::focusWidget(); typing && isAncestorOf(typing)) typing->clearFocus();
    if (index >= int(m_edit.tracks.size())) return;
    m_edit.tracks.erase(m_edit.tracks.begin() + index);
    if (index < int(m_laneViews.size())) m_laneViews.erase(m_laneViews.begin() + index);
    m_selectedTrack = std::clamp(m_selectedTrack, 0, std::max(0, int(m_edit.tracks.size()) - 1));
    commit(QStringLiteral("Delete Track"));
    rebuildRows();
    applyView();
}

void AnimEditor::reload()
{
    pxs::core::animation::Animation a;
    const bool has = fetch(&a);
    m_params.clear();
    // The same as edited (an edit made here, come back, or another number of the same layer): nothing to rebuild
    if (has && m_has && !m_freshView && sameAnimation(a, m_edit) && m_rows.size() == a.tracks.size()) {
        m_edit = a;
        loaded();
        poll();
        return;
    }
    // Other tracks: what is being typed in the rows was for those of before, it is left (hidden, a field gives what it holds)
    for (TrackRow *r : m_rows) r->m_filling = true;
    m_has = has;
    m_edit = has ? a : pxs::core::animation::Animation();
    setEditorEnabled(has);
    m_filling = true;
    m_duration->setValue(m_edit.duration);
    m_speed->setValue(m_edit.speed);
    m_loop->setCurrentIndex(int(m_edit.loop));
    m_repeat->setValue(m_edit.repeat);
    m_repeat->setEnabled(m_edit.loop != pxs::core::timeline::Loop::Once);
    m_filling = false;
    m_ruler->setDuration(m_edit.duration);
    if (m_freshView) { // another animation: seen whole
        m_freshView = false;
        m_t0 = 0;
        m_t1 = std::max(0.05, m_edit.duration);
        m_laneViews.clear();
        if (m_zoomX) {
            const QSignalBlocker bx(m_zoomX), by(m_zoomY);
            m_zoomX->setValue(0);
            m_zoomY->setValue(0);
        }
    }
    m_laneViews.resize(m_edit.tracks.size());
    rebuildRows();
    applyView();
    loaded();
    poll();
}


AnimEditor::~AnimEditor()
{
    qApp->removeEventFilter(this);
}

void AnimEditor::setFiltersInRows(bool inRows)
{
    if (inRows == m_filtersInRows) return;
    m_filtersInRows = inRows;
    for (TrackRow *r : m_rows) r->rebuildFilters();
}

// A track is chosen: its filters are shown in the panel, the others' are taken away (in the rows every track keeps its own)
void AnimEditor::selectTrack(int index)
{
    if (index < 0 || index >= int(m_edit.tracks.size()) || index == m_selectedTrack) return;
    m_selectedTrack = index;
    if (m_filtersInRows) return;
    const QSignalBlocker block(m_trackPick);
    const int at = m_trackPick->findData(index);
    if (at >= 0) m_trackPick->setCurrentIndex(at);
    for (TrackRow *r : m_rows) r->rebuildFilters();
}

// A press in a track's row selects that track (after the press is over: the editor of the row is put elsewhere)
bool AnimEditor::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress && watched->isWidgetType()) {
        for (QObject *p = watched; p; p = p->parent()) {
            if (TrackRow *row = dynamic_cast<TrackRow *>(p)) {
                if (row->m_ed == this && row->m_i != m_selectedTrack) {
                    const int index = row->m_i;
                    QTimer::singleShot(0, this, [this, index] { selectTrack(index); });
                }
                break;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void AnimEditor::rebuildRows()
{
    const int previous = m_editTrack && m_editTrack->currentIndex() >= 0 ? m_editTrack->currentData().toInt() : -1;
    for (TrackRow *r : m_rows) {
        r->hide();
        r->deleteLater();
    }
    m_rows.clear();
    while (QLayoutItem *item = m_filterHost->takeAt(0)) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
    if (m_selectedTrack >= int(m_edit.tracks.size())) m_selectedTrack = 0;
    {
        const QSignalBlocker block(m_trackPick);
        m_trackPick->clear();
        for (int k = 0; k < int(m_edit.tracks.size()); ++k) m_trackPick->addItem(trackLabel(m_edit.tracks[size_t(k)]), k);
        const int at = m_trackPick->findData(m_selectedTrack);
        if (at >= 0) m_trackPick->setCurrentIndex(at);
    }
    if (m_editTrack) {
        const QSignalBlocker block(m_editTrack);
        m_editTrack->clear();
        for (int k = 0; k < int(m_edit.tracks.size()); ++k)
            if (canOverlay(m_edit.tracks[size_t(k)])) m_editTrack->addItem(trackLabel(m_edit.tracks[size_t(k)]), k);
        const int selection = m_editTrack->findData(previous);
        if (selection >= 0) m_editTrack->setCurrentIndex(selection);
        m_overlay->setEnabled(m_editTrack->count() > 1); // there is a track to overlay: the box is shown either way
    }
    for (int k = 0; k < int(m_edit.tracks.size()); ++k) {
        TrackRow *r = makeRow(k);
        r->build();
        if (m_editTrack)
            connect(r->m_lane, &CurveLane::overlaySelected, this, [this](int index) {
                const int item = m_editTrack->findData(index);
                if (item >= 0) m_editTrack->setCurrentIndex(item);
            });
        // A row keeps the height its lanes give it: no stretch, so the number of tracks does not resize them
        m_tracks->insertWidget(m_tracks->count() - 1, r, 0); // before the stretch at the end
        m_rows.push_back(r);
    }
    updateOverlay();
}

void AnimEditor::addOverlayControls()
{
    if (!m_overlay || m_overlayAdded) return; // not built (narrow layout), or added already
    m_overlayAdded = true;
    m_transport->addWidget(m_overlay);
    m_transport->addWidget(m_editTrack);
}

void AnimEditor::updateOverlay()
{
    if (!m_editTrack) return;
    const bool active = m_overlay->isChecked() && m_editTrack->count() > 1 && m_editTrack->currentIndex() >= 0;
    m_editTrack->setVisible(active);
    m_pickCurve->setVisible(active);
    m_overlayIndex = active ? m_editTrack->currentData().toInt() : -1;
    m_overlayRange.reset();
    std::vector<CurveLane::Overlay> overlays;
    const auto color = [](int index) { return QColor::fromHsv((335 + index * 79) % 360, 150, 225, 200); };
    const QSignalBlocker block(m_editTrack);
    for (int i = 0; i < m_editTrack->count(); ++i) {
        const int index = m_editTrack->itemData(i).toInt();
        if (index >= int(m_rows.size()) || index >= int(m_edit.tracks.size())) continue;
        const auto &track = m_edit.tracks[size_t(index)];
        m_editTrack->setItemText(i, trackLabel(track));
        m_editTrack->setItemData(i, index == m_overlayIndex ? QVariant{} : QVariant(color(index)), Qt::ForegroundRole);
        if (!active) continue;
        const auto [lo, hi] = m_rows[size_t(index)]->fullRange();
        if (!m_overlayRange) m_overlayRange = std::pair{lo, hi};
        else {
            m_overlayRange->first = std::min(m_overlayRange->first, lo);
            m_overlayRange->second = std::max(m_overlayRange->second, hi);
        }
        if (index == m_overlayIndex) continue;
        auto shown = track;
        if (!shown.keys.empty() && shown.keys.front().isCurrentValue && !std::isfinite(shown.captured))
            shown.captured = m_rows[size_t(index)]->currentValue();
        overlays.push_back({index, std::move(shown), color(index)});
    }
    for (int i = 0; i < int(m_rows.size()); ++i) {
        if (i >= int(m_edit.tracks.size())) break;
        auto *row = m_rows[size_t(i)];
        row->setVisible(!active || i == m_overlayIndex || !canOverlay(m_edit.tracks[size_t(i)]));
        if (i == m_overlayIndex) row->m_lane->setOverlays(std::move(overlays), m_pickCurve->isChecked());
        else row->m_lane->setOverlays({}, false);
        if (row->isVisibleTo(this)) row->applyView();
    }
}

void AnimEditor::commit(const QString &text, const QString &mergeKey)
{
    pxs::core::animation::Animation before;
    if (!fetch(&before)) return;
    // Not reloaded from the engine meanwhile: the rows (and a key being dragged) stay
    m_committing = true;
    store(before, m_edit, text, mergeKey);
    m_committing = false;
    if (m_overlay && m_overlay->isChecked() && m_rows.size() == m_edit.tracks.size()) updateOverlay();
    emit edited();
}

void AnimEditor::poll()
{
    if (!isVisible()) return;
    syncDrivenValues();
    AnimationPlayback a;
    if (!fetchPlayback(&a)) return;
    const bool shown = a.state != pxs::core::timeline::State::Stopped;
    const double pos = a.position;
    m_ruler->setPlayhead(pos, shown);
    for (size_t k = 0; k < m_rows.size(); ++k) {
        m_rows[k]->setPlayhead(pos, a.played, a.backwards, shown);
        m_rows[k]->setLive(k < a.captured.size() ? a.captured[k] : std::numeric_limits<double>::quiet_NaN(),
                          k < a.capturedRgb.size() ? a.capturedRgb[k] : pxs::core::animation::Track().capturedRgb,
                          k < a.capturedXy.size() ? a.capturedXy[k] : std::array<double, 2>{NAN, NAN}, shown);
    }
    const double d = std::max(0.05, a.duration);
    if (!m_position->isSliderDown()) {
        const QSignalBlocker block(m_position);
        m_position->setValue(int(std::lround(std::clamp(pos / d, 0.0, 1.0) * kPlaybackSteps)));
    }
    m_position->setSingleStep(std::max(1, int(std::lround(kPlaybackSteps / (d * 60)))));
    m_position->setPageStep(std::max(m_position->singleStep(), kPlaybackSteps / 100));
    const QString state = a.state == pxs::core::timeline::State::Playing ? QStringLiteral("Playing")
                        : a.state == pxs::core::timeline::State::Paused ? QStringLiteral("Paused") : QStringLiteral("Stopped");
    const QString stateText = state + (shown && a.loop != pxs::core::timeline::Loop::Once ? QStringLiteral(" · Pass %1").arg(a.pass) : QString());
    m_time->setText(playbackTime(pos));
    m_totalTime->setText(playbackTime(d));
    m_playbackState->setText(stateText);
    const QColor stateColor = a.state == pxs::core::timeline::State::Playing ? kPlayhead()
                            : a.state == pxs::core::timeline::State::Paused ? pxs::current().warn : pxs::current().muted;
    const QString stateStyle = QStringLiteral("color:%1;").arg(stateColor.name());
    if (m_playbackState->styleSheet() != stateStyle) m_playbackState->setStyleSheet(stateStyle);
    const QString description = QStringLiteral("%1 / %2 · %3").arg(m_time->text(), m_totalTime->text(), stateText);
    m_position->setAccessibleDescription(description);
    for (auto *label : {m_time, m_totalTime, m_playbackState}) label->setToolTip(description);
    m_play->setEnabled(a.state != pxs::core::timeline::State::Playing);
    m_pause->setEnabled(a.state == pxs::core::timeline::State::Playing);
}

// ---------------------------------------------------------------------------
// Zoom

void AnimEditor::applyView()
{
    const double d = std::max(0.05, m_edit.duration);
    const double span = std::clamp(m_t1 - m_t0, std::min(0.02, d), d);
    m_t0 = std::clamp(m_t0, 0.0, d - span);
    m_t1 = m_t0 + span;
    m_ruler->setView(m_t0, m_t1);
    {
        m_filling = true;
        m_scrollX->setRange(0, int(std::lround((d - span) * 1000)));
        m_scrollX->setPageStep(std::max(1, int(std::lround(span * 1000))));
        m_scrollX->setSingleStep(std::max(1, int(std::lround(span * 100))));
        m_scrollX->setValue(int(std::lround(m_t0 * 1000)));
        m_scrollX->setEnabled(span < d - 1e-9);
        m_scrollX->setVisible(m_layout != Layout::Side && span < d - 1e-9); // the timeline pans with the ruler or lanes
        m_filling = false;
        if (m_zoomX) {
            const QSignalBlocker b(m_zoomX);
            m_zoomX->setValue(int(std::lround(std::log(d / span) / std::log(200.0) * 100)));
        }
    }
    for (TrackRow *r : m_rows) r->applyView();
}

void AnimEditor::zoomTime(double factor, double anchor)
{
    if (factor <= 0) return;
    const double span = (m_t1 - m_t0) / factor;
    m_t0 = anchor - (anchor - m_t0) / factor;
    m_t1 = m_t0 + span;
    applyView();
}

void AnimEditor::panTime(double seconds)
{
    m_t0 += seconds;
    m_t1 += seconds;
    applyView();
}

void AnimEditor::setTimeZoom(double factor)
{
    const double c = (m_t0 + m_t1) / 2, span = std::max(0.05, m_edit.duration) / std::max(1.0, factor);
    m_t0 = c - span / 2;
    m_t1 = c + span / 2;
    applyView();
}

AnimEditor::LaneView &AnimEditor::laneView(int track)
{
    if (track >= int(m_laneViews.size())) m_laneViews.resize(size_t(track) + 1);
    return m_laneViews[size_t(std::max(0, track))];
}

void AnimEditor::viewOfLane(int track, double lo, double hi, double *vlo, double *vhi)
{
    LaneView &lv = laneView(track);
    const double span = (hi - lo) / std::max(1.0, lv.zoom);
    double c = std::isnan(lv.center) ? (lo + hi) / 2 : lv.center;
    c = std::clamp(c, lo + span / 2, hi - span / 2);
    *vlo = c - span / 2;
    *vhi = c + span / 2;
}

void AnimEditor::fitView()
{
    // Time: from the first key to the last (waves: the whole)
    const double d = std::max(0.05, m_edit.duration);
    double a = d, b = 0;
    bool whole = false;
    for (const pxs::core::animation::Track &t : m_edit.tracks) {
        for (const auto &axis : t.axes) {
            if (axis.oscillating) whole = true;
            else if (!axis.keys.empty()) a = std::min(a, axis.keys.front().t), b = std::max(b, axis.keys.back().t);
        }
        if (t.oscillating) whole = true;
        else if (!t.keys.empty()) a = std::min(a, t.keys.front().t), b = std::max(b, t.keys.back().t);
    }
    if (whole || b - a < 1e-6) a = 0, b = d;
    const double pad = std::max(0.02 * d, (b - a) * 0.05);
    m_t0 = a - pad;
    m_t1 = b + pad;
    // Values: each lane from its lowest key to its highest (a wave: its swing)
    for (size_t k = 0; k < m_edit.tracks.size() && k < m_rows.size(); ++k) {
        const pxs::core::animation::Track &t = m_rows[k]->editedTrack(); // of an XY track, the axis shown
        double lo = std::numeric_limits<double>::infinity(), hi = -lo;
        if (t.oscillating) {
            lo = t.oscillator.center - std::abs(t.oscillator.amplitude);
            hi = t.oscillator.center + std::abs(t.oscillator.amplitude);
        } else {
            for (size_t i = 0; i < t.keys.size(); ++i) {
                if (i == 0 && t.keys[0].isCurrentValue) continue;
                lo = std::min(lo, t.keys[i].v);
                hi = std::max(hi, t.keys[i].v);
            }
        }
        LaneView &lv = laneView(int(k));
        const auto [flo, fhi] = m_rows[k]->fullRange();
        if (!std::isfinite(lo) || !std::isfinite(hi)) {
            lv.wholeRange();
            continue;
        }
        double span = (hi - lo) * 1.15;
        if (span < (fhi - flo) * 1e-3) span = (fhi - flo) * 0.1; // one value: around it
        lv.zoom = std::clamp((fhi - flo) / span, 1.0, 1e6);
        lv.center = (lo + hi) / 2;
    }
    if (m_zoomY) {
        const QSignalBlocker zoomBlock(m_zoomY);
        m_zoomY->setValue(0);
    }
    applyView();
}

void AnimEditor::resetView()
{
    m_t0 = 0;
    m_t1 = std::max(0.05, m_edit.duration);
    for (LaneView &lv : m_laneViews) lv.wholeRange();
    if (m_zoomY) {
        const QSignalBlocker b(m_zoomY);
        m_zoomY->setValue(0);
    }
    applyView();
}

} // namespace pxs::timelineview
