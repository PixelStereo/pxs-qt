#pragma once
// The editor of an animation (Anim.h), shared by the timelines of the show (TimelineEditor, in the Timelines window)
// and by the animations of a layer's numbers (ParamAnimEditor, in the Anim tab of the inspector and in their own
// floating window): the transport, the duration, the speed and the loop; a ruler and the time zoom; and one row per
// track — its settings (keys or a wave) and its lane, where the curve is drawn and edited.
//
// AnimEditor holds what is common. A subclass says where the animation lives (fetch, store, control) and what a
// track's settings show besides the common ones (makeRow: a TrackRow subclass).

#include <Anim.h>
#include <pxs/core/animation/host.h>
#include <pxs/Parameter.h>
#include <pxs/CurveLane.h>
#include <pxs/FilterEditor.h>
#include <Interactions.h>

#include <QComboBox>
#include <QString>
#include <QWidget>
#include <array>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <vector>

class QComboBox;
class QGridLayout;
class QHBoxLayout;
namespace pxs { class FlowLayout; }
class QLabel;
class QPushButton;
class QScrollBar;
class QSlider;
class QUndoStack;
class QVBoxLayout;

class QMenu;
class QCheckBox;
class QSlider;
class QTimer;

namespace pxs { class NumberBox; class IntBox; }

namespace pxs::timeline {

// Where a timeline is, for the editor (what it shows while it plays; its tracks and keys are the editor's own copy)
struct AnimationPlayback {
    quint64 id = 0;
    QString name;
    pxs::core::timeline::State state = pxs::core::timeline::State::Stopped;
    pxs::core::timeline::Loop loop = pxs::core::timeline::Loop::Once;
    double position = 0, duration = 0, clock = 0, played = 0, speed = 1, length = 0;
    bool backwards = false;
    int tracks = 0, pass = 1;
    std::vector<double> captured;
    std::vector<std::array<double, 3>> capturedRgb;
    std::vector<std::array<double, 2>> capturedXy;
};

} // namespace pxs::timeline

namespace pxs::timelineview {

class AnimEditor;
class TrackSignalMeter;

// A sampled projection of both axis curves over the current pass. Seeking here
// uses the same transport as the time ruler; it never changes the keys.
class XyPathPreview : public QWidget
{
    Q_OBJECT
public:
    explicit XyPathPreview(QWidget *parent = nullptr);
    void setTrack(const pxs::core::animation::Track &track, double duration,
                  const std::array<std::pair<double, double>, 2> &ranges);
    void setPlayhead(double position, double played, bool backwards, bool running);
    void setLive(const std::array<double, 2> &captured, const std::array<double, 2> &live);
    std::array<double, 2> valueAt(double position) const;
signals:
    void seekRequested(double position);
protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
private:
    void updateCaptures();
    void samplePath();
    void seekAt(QPointF position);
    QRectF plotRect() const;
    QPointF mapPoint(const std::array<double, 2> &value) const;
    pxs::core::animation::Track m_track;
    double m_duration = 4, m_position = 0, m_origin = 0;
    bool m_backwards = false, m_running = false, m_dirty = true, m_dragging = false;
    std::array<double, 2> m_live{0, 0}, m_captured{NAN, NAN};
    std::array<std::pair<double, double>, 2> m_ranges{{{0, 1}, {0, 1}}}, m_bounds = m_ranges;
    std::vector<std::array<double, 2>> m_samples;
};

// A lane of keys told apart by their time alone: what the colour and the event lanes share. A click where there is none adds one, a key is
// dragged in time between its neighbours, Delete removes the one selected, the wheel zooms and scrolls the time
class KeyLane : public QWidget
{
    Q_OBJECT
public:
    void setView(double t0, double t1);
    void setPlayhead(double position, bool shown);
signals:
    void edited(const pxs::core::animation::Track &track, int gesture);
    void zoomTime(double factor, double anchor);
    void panTime(double seconds);
protected:
    explicit KeyLane(QWidget *parent);
    virtual void add(double time) = 0;     // a click where there is no key
    virtual void activate(int key) = 0;    // a double-click on one
    virtual void fillMenu(QMenu *menu, int key, double time) = 0; // key -1: on none

    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void wheelEvent(QWheelEvent *) override;

    double xOf(double time) const;
    double tOf(double x) const;
    int keyAt(QPointF pos) const;
    bool hasKey(int key) const { return key >= 0 && key < int(m_track.keys.size()); }
    int insertKey(const pxs::core::timeline::Key &key); // where it is, and selected
    void removeKey(int key);
    void changed(); // by the user, at once
    void addTimeAction(QMenu *menu, int key, const QString &title);
    void drawScale(QPainter &p) const;
    void drawPlayhead(QPainter &p) const;
    void drawReadout(QPainter &p, const QString &text) const;

    pxs::core::animation::Track m_track;
    double m_duration = 4;
    int m_selected = -1;

private:
    double before(int key) const; // the times a key stays between
    double after(int key) const;
    double m_t0 = 0, m_t1 = 4, m_playhead = 0, m_pressTime = 0;
    bool m_shown = false, m_panning = false, m_add = false;
    int m_drag = -1, m_gesture = 0;
    QPointF m_press;

protected:
    void took(); // another track: what was selected or dragged may be gone
};

// One RGB track: the strip uses exactly the same interpolation as playback.
class ColorLane : public KeyLane
{
    Q_OBJECT
public:
    explicit ColorLane(QWidget *parent = nullptr);
    void setTrack(const pxs::core::animation::Track &track, double duration);
    void setLive(const std::array<double, 3> &rgb);
    void setCurrentColor(std::function<std::array<double, 3>()> f) { m_current = std::move(f); }
protected:
    void paintEvent(QPaintEvent *) override;
    void add(double time) override { editColor(-1, time); }
    void activate(int key) override { editColor(key); }
    void fillMenu(QMenu *menu, int key, double time) override;
private:
    pxs::core::animation::Track shown() const;
    void editColor(int key, double time = 0);
    std::array<double, 3> m_live = pxs::core::animation::Track().capturedRgb;
    std::function<std::array<double, 3>()> m_current;
};

// A track of flags: one at each key's time, where it is sent. A click adds a flag, a flag is dragged in time;
// double-click or Delete removes it, right-click: its time, delete.
// The target of a lane that fires an action: no value of its own
inline ParamInfo triggerTarget()
{
    ParamInfo info;
    info.type = ParamInfo::Type::Trigger;
    return info;
}

class EventLane : public KeyLane
{
    Q_OBJECT
public:
    explicit EventLane(QWidget *parent = nullptr);
    // `target`: what its flags drive — an action (fired), or a switch, a choice, a number (each flag sets its value)
    void setTrack(const pxs::core::animation::Track &track, double duration, const ParamInfo &target = triggerTarget());
    QString valueText(int key) const; // what a flag sets ("On", "add", "12.5"); empty: an action
protected:
    void paintEvent(QPaintEvent *) override;
    void add(double time) override;
    void activate(int key) override { removeKey(key); }
    void fillMenu(QMenu *menu, int key, double time) override;
private:
    void setKeyValue(int key, double v);
    void editArguments(int key); // the typed arguments a flag sends (a dialog)
    bool valued() const { return m_target.type != ParamInfo::Type::Trigger; }
    ParamInfo m_target = triggerTarget();
};

// The name of a wave, of a key's curve
QString animWaveName(pxs::core::timeline::Wave w);
using pxs::curveview::animCurveName;
// Numbers by category in a menu: "Spatial › Rotation" is "Rotation" in the sub-menu "Spatial". `item` adds the entry of
// each number (into: its menu; text: its name there).
void addParamMenu(QMenu *menu, const std::vector<ParamInfo> &params,
                  const std::function<void(QMenu *into, const ParamInfo &p, const QString &text)> &item,
                  bool nested = false);
// Keep a whole color beside its component entries in the same Source / Color / FX category.
std::vector<ParamInfo> animationMenuParams(const pxs::core::animation::Host *host, quint64 layer);

// The curve of a track (click, drag, draw, bend) is pxs's
using pxs::curveview::CurveLane;

// The seconds over the lanes; a click or a drag seeks (the values follow at once)
class TimeRuler : public QWidget
{
    Q_OBJECT
public:
    explicit TimeRuler(QWidget *parent = nullptr);
    void setDuration(double d);
    void setView(double t0, double t1);
    void setPlayhead(double position, bool shown);
    QSize sizeHint() const override { return QSize(500, 22); }

signals:
    void seekRequested(double t);
    void zoomTime(double factor, double anchor);
    void panTime(double seconds);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    double tOf(double x) const;
    double m_duration = 4, m_t0 = 0, m_t1 = 4, m_playhead = 0;
    bool m_shown = false;
};

// A track: its settings (keys or a wave, and the wave's period, phase, center, amplitude) and its lane. A subclass
// adds its own settings above them (buildHeader) and fills them (fill).
class TrackRow : public QWidget
{
public:
    TrackRow(AnimEditor *editor, int index);
    void build(); // the widgets: called once, right after construction (buildHeader is virtual)
    void setPlayhead(double pos, double played, bool backwards, bool shown);
    virtual void setLive(double captured, const std::array<double, 3> &capturedRgb, const std::array<double, 2> &capturedXy, bool running);
    void applyView();                            // the editor's zoom
    std::pair<double, double> fullRange() const;
    virtual void fill(); // the widgets from the track

protected:
    virtual void buildHeader(QGridLayout *) {} // above the common settings
    pxs::core::animation::Track &track();
    const pxs::core::animation::Track &track() const;
    pxs::core::animation::Track &editedTrack();
    const pxs::core::animation::Track &editedTrack() const;
    void updateLane();
    void changed(bool lane = true, const QString &mergeKey = {}); // the track edited: to the engine
    std::pair<double, double> range() const;
    double currentValue() const;
    friend class AnimEditor;
    AnimEditor *m_ed;
    pxs::core::animation::Host *m_host;
    int m_i;
    bool m_filling = false;
    // The track's own line, above what a subclass adds: on (drives its lane), its name, delete
    class QCheckBox *m_on = nullptr;
    class QLineEdit *m_trackName = nullptr;

private:
    QComboBox *m_kind = nullptr, *m_wave = nullptr;
    QComboBox *m_axis = nullptr;
    class QCheckBox *m_axisOn = nullptr;
    int m_axisIndex = 0;
    QWidget *m_osc = nullptr;
    NumberBox *m_period = nullptr, *m_center = nullptr, *m_amp = nullptr, *m_phase = nullptr;
    QPushButton *m_reseed = nullptr;
    QPushButton *m_startCurrent = nullptr;
    QPushButton *m_showPath = nullptr;
    XyPathPreview *m_pointPreview = nullptr;
    void updateStartMode();
    std::vector<pxs::core::interaction::Stage> &editedFilters(); // the track's filters (a point: the axis edited)
    void rebuildFilters();
    void showSignals();
    QWidget *m_filters = nullptr;
    TrackSignalMeter *m_rawMeter = nullptr;
    pxs::filterview::FilterEditor *m_filterEditor = nullptr; // the track's chain (the shared editor)
    QVBoxLayout *m_outer = nullptr;
    QVBoxLayout *m_curveColumn = nullptr; // the lane, its meter and, when the filters are in the rows, the track's filters
    pxs::curveview::CurveLane *m_lane = nullptr;
    ColorLane *m_colorLane = nullptr;
    EventLane *m_eventLane = nullptr;
    QCheckBox *m_interpolate = nullptr, *m_hold = nullptr;
};

class AnimEditor : public QWidget
{
    Q_OBJECT
public:
    // The overlay box and its track menu, at the end of the transport: a subclass calls it after its own buttons (e.g. + Track)
    void addOverlayControls();
    // Side: a track's settings left of its lane (a wide window); Stacked: above it (the narrow inspector)
    enum class Layout { Side, Stacked };
    AnimEditor(pxs::core::animation::Host *host, QUndoStack *undo, Layout layout, bool scrollTracks, QWidget *parent = nullptr);
    ~AnimEditor() override;
    // The inspector's panel: a track picker, then the selected track's shared filters and targets. The track is chosen in the
    // picker, or by a click on its row.
    QWidget *filterPanel() const { return m_filterPanel; }
    // Each track shows its own filters under its lane, and the panel above is not used: for a window wide enough to hold them all
    // (the default is the panel, for a narrow inspector)
    void setFiltersInRows(bool inRows);
    bool filtersInRows() const { return m_filtersInRows; }
    int selectedTrack() const { return m_selectedTrack; }
    void selectTrack(int index);
    // m_edit from the engine (unless it is the same), the rows rebuilt. Call it once the subclass is built.
    void reload();
    void deleteTrack(int index); // one undoable step: the track leaves the timeline, the selection stays on a track that exists
    void poll(); // where it is: the playhead, the time, the buttons
    bool isCommitting() const { return m_committing; } // its own edit is going to the engine
    pxs::core::animation::Host *host() const { return m_host; }
    Layout layout() const { return m_layout; }
    int headerWidth() const { return m_layout == Layout::Side ? kHeader : 0; }
    // The numbers a track can drive on its layer, and the range of its number
    const std::vector<ParamInfo> &paramsOf(quint64 layer);
    std::pair<double, double> rangeOf(const pxs::core::animation::Track &t);
    double valueDuration() const { return m_edit.duration; }

signals:
    void edited(); // changed: the project is modified

protected:
    friend class TrackRow;
    bool eventFilter(QObject *watched, QEvent *event) override; // a click on a track's row selects it
    static constexpr int kHeader = 300; // width of a track's settings, left of its lane (Side)
    // Where the animation lives
    virtual bool fetchPlayback(timeline::AnimationPlayback *a) const = 0;
    virtual bool fetch(pxs::core::animation::Animation *a) const = 0; // as the engine has it now (false: none)
    // m_edit replacing `before`, as an undo step. Edits with the same non-empty key that follow one another (a drag,
    // the arrows of a number) form one step.
    virtual void store(const pxs::core::animation::Animation &before, const pxs::core::animation::Animation &after, const QString &text, const QString &mergeKey) = 0;
    virtual void control(pxs::core::timeline::Action action, double time = 0) = 0;
    virtual QString trackLabel(const pxs::core::animation::Track &track) const { return QString::fromStdString(track.path); }
    virtual TrackRow *makeRow(int index) { return new TrackRow(this, index); }
    virtual void bindDriverWidget(QWidget *, int, const QString &) {}
    virtual void syncDrivenValues() {}
    virtual void loaded() {} // after a reload (the subclass's own widgets)
    void commit(const QString &text, const QString &mergeKey = {});
    void rebuildRows();
    void updateOverlay();
    void forgetView(); // another animation: shown whole on the next reload
    void forgetParams() { m_params.clear(); } // the layers changed: their numbers are read again
    void setEditorEnabled(bool on);
    QVBoxLayout *mainLayout() const { return m_main; }
    QVBoxLayout *timelineControlsLayout() const { return m_controls; }
    pxs::FlowLayout *timelineTransportLayout() const { return m_transport; }
    struct LaneView {
        int axis = 0;
        bool xyPreview = false;
        double zoom = 1;                                          // values: the whole range / zoom
        double center = std::numeric_limits<double>::quiet_NaN(); // nan: the middle of the range
        void wholeRange() { zoom = 1, center = std::numeric_limits<double>::quiet_NaN(); } // the axis and the path shown stay
    };
    LaneView &laneView(int track);
    void viewOfLane(int track, double lo, double hi, double *vlo, double *vhi);
    void applyView(); // the time window and the lanes' value windows to the ruler, the scroll bar, the lanes
    void zoomTime(double factor, double anchor);
    void panTime(double seconds);
    void setTimeZoom(double factor); // around the middle of what is shown
    void fitView();   // the time from the first key to the last, each lane from its lowest value to its highest
    void resetView();

    pxs::core::animation::Host *m_host;
    QUndoStack *m_undo;
    Layout m_layout;
    pxs::core::animation::Animation m_edit;
    bool m_has = false; // there is an animation to edit
    bool m_filling = false, m_committing = false;
    double m_t0 = 0, m_t1 = 4; // seconds shown
    std::vector<LaneView> m_laneViews;
    std::vector<TrackRow *> m_rows;
    bool m_filtersInRows = false;
    QWidget *m_filterPanel = nullptr;
    QComboBox *m_trackPick = nullptr;
    QVBoxLayout *m_filterHost = nullptr; // the selected track's filter editor goes here
    int m_selectedTrack = 0;
    QPushButton *m_play, *m_pause, *m_stop, *m_rewind, *m_fit, *m_all;
    QSlider *m_position, *m_zoomX = nullptr, *m_zoomY = nullptr;
    QScrollBar *m_scrollX;
    QLabel *m_time, *m_totalTime, *m_playbackState;
    NumberBox *m_duration, *m_speed;
    QComboBox *m_loop;
    IntBox *m_repeat;
    TimeRuler *m_ruler;
    QWidget *m_body;          // all but what a subclass adds around it
    QVBoxLayout *m_tracks;    // the rows (then a stretch when they scroll)
    bool m_scrollTracks;

private:
    QVBoxLayout *m_main;
    QVBoxLayout *m_controls;
    pxs::FlowLayout *m_transport;
    std::map<quint64, std::vector<ParamInfo>> m_params; // by layer, until the next reload
    bool m_freshView = true;
    QCheckBox *m_overlay = nullptr, *m_pickCurve = nullptr;
    bool m_overlayAdded = false; // addOverlayControls put them in the transport
    QComboBox *m_editTrack = nullptr;
    std::optional<std::pair<double, double>> m_overlayRange;
    int m_overlayIndex = -1;
};

// Is `a` the same animation as `b`, as edited (its transport where it is left out)?
bool sameAnimation(const pxs::core::animation::Animation &a, const pxs::core::animation::Animation &b);

} // namespace pxs::timelineview
