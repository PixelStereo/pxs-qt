#include <QCoreApplication>
#include <pxs/Theme.h>
#include <pxs/Convert.h>
#include <pxs/Popup.h>
#include "TimelineInternal.h"

#include <optional>

namespace pxs::timelineview {

// ---------------------------------------------------------------------------
// EventLane


EventLane::EventLane(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("eventLane"));
    setMinimumHeight(56);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus);
    setToolTip(QCoreApplication::translate("pxs", "Click an empty space: add an event · drag a flag: move in time · double-click: delete\n"
                              "Right-click: time, value, delete · Delete: remove selected flag · Ctrl/⌘+wheel: zoom time"));
}

void EventLane::setTrack(const pxs::core::animation::Track &track, double duration, const ParamInfo &target)
{
    m_track = track;
    m_target = target;
    m_duration = std::max(.05, duration);
    if (m_selected >= int(track.keys.size())) m_selected = -1;
    update();
}

// What one typed argument reads as on a flag

QString EventLane::valueText(int key) const
{
    if (key >= 0 && key < int(m_track.keys.size()) && !m_track.keys[size_t(key)].args.empty()) {
        QStringList parts;
        for (const pxs::core::Value &a : m_track.keys[size_t(key)].args) parts << argumentText(a);
        return parts.join(QStringLiteral(", "));
    }
    if (!valued() || key < 0 || key >= int(m_track.keys.size())) return {};
    const double v = m_track.keys[size_t(key)].v;
    switch (m_target.type) {
    case ParamInfo::Type::Bool: return v >= .5 ? QStringLiteral("On") : QStringLiteral("Off");
    case ParamInfo::Type::Choice:
        return m_target.choices.empty()
                   ? QString()
                   : QString::fromStdString(m_target.choices[size_t(std::clamp(int(std::lround(v)), 0, int(m_target.choices.size()) - 1))]);
    default: return QString::number(v, 'g', 5);
    }
}

void EventLane::setKeyValue(int key, double v)
{
    if (key < 0 || key >= int(m_track.keys.size())) return;
    m_track.keys[size_t(key)].v = v;
    update();
    emit edited(m_track, 0);
}

void EventLane::setView(double t0, double t1) { m_t0 = t0; m_t1 = std::max(t0 + 1e-6, t1); update(); }
void EventLane::setPlayhead(double position, bool shown)
{
    if (position == m_playhead && shown == m_shown) return;
    m_playhead = position; m_shown = shown; update();
}
double EventLane::xOf(double t) const { return CurveLane::kMargin + (t - m_t0) / (m_t1 - m_t0) * (width() - 2 * CurveLane::kMargin); }
double EventLane::tOf(double x) const
{
    return std::clamp(m_t0 + (x - CurveLane::kMargin) / std::max(1, width() - 2 * CurveLane::kMargin) * (m_t1 - m_t0), 0.0, m_duration);
}
int EventLane::keyAt(QPointF pos) const
{
    int best = -1;
    double distance = 9;
    for (size_t i = 0; i < m_track.keys.size(); ++i) {
        const double d = std::abs(xOf(m_track.keys[i].t) - pos.x());
        if (d <= distance) best = int(i), distance = d;
    }
    return best;
}

void EventLane::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), pxs::current().canvas);
    const double step = tickStep(m_t1 - m_t0, width() - 2 * CurveLane::kMargin, 70);
    for (double t = std::ceil(m_t0 / step) * step; t <= m_t1 + 1e-9; t += step) {
        p.setPen(pxs::current().gridMajor);
        p.drawLine(QPointF(xOf(t), height() - 18), QPointF(xOf(t), height()));
    }
    p.setPen(pxs::current().gridMajor);
    p.drawLine(QPointF(CurveLane::kMargin, height() - 18), QPointF(width() - CurveLane::kMargin, height() - 18));
    if (m_track.keys.empty()) {
        p.setPen(pxs::current().muted);
        p.drawText(rect().adjusted(0, 0, 0, -18), Qt::AlignCenter, QStringLiteral("Click to add an event"));
    }
    p.setRenderHint(QPainter::Antialiasing);
    for (size_t i = 0; i < m_track.keys.size(); ++i) {
        const double x = xOf(m_track.keys[i].t);
        if (x < -20 || x > width() + 20) continue;
        const bool selected = int(i) == m_selected;
        // A flag: its pole down to the time line, its pennant at the top
        p.setPen(QPen(selected ? pxs::current().text : kEventFlag(), selected ? 2 : 1.5));
        p.drawLine(QPointF(x, 6), QPointF(x, height() - 18));
        p.setBrush(selected ? pxs::current().text : kEventFlag());
        p.drawPolygon(QPolygonF({QPointF(x, 6), QPointF(x + 14, 12), QPointF(x, 18)}));
        if (valued()) { // what it sets, beside its pennant
            p.setPen(pxs::current().text);
            p.drawText(QPointF(x + 17, 16), valueText(int(i)));
        }
        if (selected) {
            p.setPen(pxs::current().text);
            p.drawText(QRectF(12, height() - 18, width() - 24, 16), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("%1 s").arg(m_track.keys[i].t, 0, 'f', 2));
        }
    }
    if (m_shown) {
        p.setPen(QPen(kPlayhead(), 1.5));
        p.drawLine(QPointF(xOf(m_playhead), 0), QPointF(xOf(m_playhead), height()));
    }
}

void EventLane::addKey(double time)
{
    auto it = std::lower_bound(m_track.keys.begin(), m_track.keys.end(), time, [](const pxs::core::timeline::Key &k, double t) { return k.t < t; });
    m_selected = int(it - m_track.keys.begin());
    double v = 0; // a switch: the other state than the flag before it (on, off, on…); else as the flag before it
    if (valued() && it != m_track.keys.begin()) v = m_target.type == ParamInfo::Type::Bool ? ((it - 1)->v >= .5 ? 0 : 1) : (it - 1)->v;
    else if (m_target.type == ParamInfo::Type::Bool) v = 1;
    else if (valued() && m_target.isNumber()) v = std::clamp(0.0, m_target.lo, m_target.hi);
    m_track.keys.insert(it, pxs::core::timeline::Key{time, v, 0});
    update();
    emit edited(m_track, 0);
}

void EventLane::removeKey(int key)
{
    if (key < 0 || key >= int(m_track.keys.size())) return;
    m_track.keys.erase(m_track.keys.begin() + key);
    m_selected = m_drag = -1;
    update();
    emit edited(m_track, 0);
}

void EventLane::mousePressEvent(QMouseEvent *e)
{
    m_press = e->position();
    m_panning = e->button() == Qt::MiddleButton;
    if (e->button() != Qt::LeftButton) return;
    setFocus();
    m_selected = m_drag = keyAt(e->position());
    m_add = m_drag < 0;
    if (m_drag >= 0) {
        m_pressTime = m_track.keys[size_t(m_drag)].t;
        m_gesture = ++s_gestures;
    }
    update();
}

void EventLane::mouseMoveEvent(QMouseEvent *e)
{
    if (m_panning) {
        emit panTime(-(e->position().x() - m_press.x()) / std::max(1, width() - 2 * CurveLane::kMargin) * (m_t1 - m_t0));
        m_press = e->position();
    } else if (m_drag >= 0 && m_drag < int(m_track.keys.size())) {
        const double lo = m_drag > 0 ? m_track.keys[size_t(m_drag - 1)].t + 1e-6 : 0;
        const double hi = m_drag + 1 < int(m_track.keys.size()) ? m_track.keys[size_t(m_drag + 1)].t - 1e-6 : m_duration;
        if (lo > hi) return;
        m_track.keys[size_t(m_drag)].t = std::clamp(tOf(xOf(m_pressTime) + e->position().x() - m_press.x()), lo, hi);
        update();
        emit edited(m_track, m_gesture);
    }
}

void EventLane::mouseReleaseEvent(QMouseEvent *e)
{
    const bool add = m_add && e->button() == Qt::LeftButton && (e->position() - m_press).manhattanLength() < QApplication::startDragDistance();
    m_add = m_panning = false;
    m_drag = -1;
    if (add) addKey(tOf(e->position().x()));
}
void EventLane::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return;
    m_add = false; m_drag = -1;
    removeKey(keyAt(e->position()));
}
void EventLane::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) { removeKey(m_selected); e->accept(); }
    else QWidget::keyPressEvent(e);
}
void EventLane::wheelEvent(QWheelEvent *e)
{
    const QPoint a = e->angleDelta();
    const double steps = (a.y() ? a.y() : a.x()) / 120.0;
    if (e->modifiers() & Qt::ControlModifier) emit zoomTime(std::pow(1.2, steps), tOf(e->position().x()));
    else if ((e->modifiers() & Qt::ShiftModifier) || std::abs(a.x()) > std::abs(a.y())) emit panTime(-steps * .1 * (m_t1 - m_t0));
    else { e->ignore(); return; }
    e->accept();
}
namespace {
// A row of the dialog as the argument it is; nothing when its number does not read as one. Left empty, a number is 0
std::optional<pxs::core::Value> argumentTyped(int type, const QString &text)
{
    using pxs::core::Value;
    const QString word = text.trimmed();
    const auto real = [&] { return word.isEmpty() ? std::optional(0.0) : pxs::convert::numberTyped(word); };
    bool ok = true;
    switch (type) {
    case 0: {
        const auto v = real();
        return v ? std::optional(Value(float(*v))) : std::nullopt;
    }
    case 1: {
        const auto v = real();
        return v ? std::optional(Value(*v)) : std::nullopt;
    }
    case 2: {
        const int v = word.isEmpty() ? 0 : word.toInt(&ok);
        return ok ? std::optional(Value(v)) : std::nullopt;
    }
    case 3: {
        const auto v = word.isEmpty() ? 0 : word.toLongLong(&ok);
        return ok ? std::optional(Value(std::int64_t(v))) : std::nullopt;
    }
    case 4: return Value(text.toStdString());
    case 5: {
        const QByteArray bytes = QByteArray::fromBase64(text.toLatin1());
        return Value(pxs::core::Blob(bytes.cbegin(), bytes.cend()));
    }
    default: {
        const QString on = word.toLower();
        return Value(on == QLatin1String("1") || on == QLatin1String("true") || on == QLatin1String("on"));
    }
    }
}
} // namespace

// The typed arguments a flag sends, one row each: a type, its text. With none, the flag sends its number
void EventLane::editArguments(int key)
{
    if (key < 0 || key >= int(m_track.keys.size())) return;
    static const QStringList kTypes{QStringLiteral("Float"), QStringLiteral("Double"), QStringLiteral("Integer"),
                                    QStringLiteral("Integer 64"), QStringLiteral("Text"), QStringLiteral("Blob (base64)"),
                                    QStringLiteral("Bool")};
    const Popup<QDialog> popup(window());
    QDialog &dialog = *popup;
    dialog.setWindowTitle(QCoreApplication::translate("pxs", "Event arguments"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QCoreApplication::translate("pxs", "Sent once, each time the flag fires. With no argument, the flag sends its number."));
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *rows = new QVBoxLayout;
    layout->addLayout(rows);
    struct Row { QWidget *box; QComboBox *type; QLineEdit *text; bool removed; };
    auto fields = std::make_shared<std::vector<Row>>();
    const auto addRow = [rows, fields, &dialog](int type, const QString &text) {
        auto *box = new QWidget;
        auto *line = new QHBoxLayout(box);
        line->setContentsMargins(0, 0, 0, 0);
        auto *combo = new QComboBox;
        combo->addItems(kTypes);
        combo->setCurrentIndex(type);
        auto *edit = new QLineEdit(text);
        auto *remove = new QPushButton(QStringLiteral("×"));
        remove->setToolTip(QCoreApplication::translate("pxs", "Remove this argument"));
        remove->setAccessibleName(QCoreApplication::translate("pxs", "Remove this argument"));
        line->addWidget(combo);
        line->addWidget(edit, 1);
        line->addWidget(remove);
        rows->addWidget(box);
        fields->push_back({box, combo, edit, false});
        const size_t at = fields->size() - 1;
        QObject::connect(remove, &QPushButton::clicked, &dialog, [fields, at] {
            (*fields)[at].removed = true;
            (*fields)[at].box->hide();
        });
    };
    // What the key sends now, as rows
    for (const pxs::core::Value &a : m_track.keys[size_t(key)].args) {
        if (a.isNil()) continue;
        if (const auto *b = a.get<bool>()) addRow(6, *b ? QStringLiteral("true") : QStringLiteral("false"));
        else if (const auto *i = a.get<std::int32_t>()) addRow(2, QString::number(*i));
        else if (const auto *h = a.get<std::int64_t>()) addRow(3, QString::number(*h));
        else if (const auto *f = a.get<float>()) addRow(0, QString::number(*f, 'g', 9));
        else if (const auto *d = a.get<double>()) addRow(1, QString::number(*d, 'g', 17));
        else if (const auto *s = a.get<std::string>()) addRow(4, QString::fromStdString(*s));
        else if (const auto *blob = a.get<pxs::core::Blob>())
            addRow(5, QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(blob->data()), qsizetype(blob->size())).toBase64()));
        else if (const auto *v3 = a.get<pxs::core::Vec3>())
            for (const float component : *v3) addRow(0, QString::number(component, 'g', 9));
        else if (const auto *v2 = a.get<pxs::core::Vec2>())
            for (const float component : *v2) addRow(0, QString::number(component, 'g', 9));
        else if (const auto *v4 = a.get<pxs::core::Vec4>())
            for (const float component : *v4) addRow(0, QString::number(component, 'g', 9));
    }
    auto *add = new QPushButton(QCoreApplication::translate("pxs", "Add argument"));
    QObject::connect(add, &QPushButton::clicked, &dialog, [addRow] { addRow(0, {}); });
    layout->addWidget(add);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    std::vector<pxs::core::Value> args;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&dialog, &args, fields] {
        args.clear();
        for (const Row &r : *fields) {
            if (r.removed) continue;
            auto value = argumentTyped(r.type->currentIndex(), r.text->text());
            if (!value) { // no such number: back to it, rather than sending 0 in its place
                r.text->setFocus();
                r.text->selectAll();
                return;
            }
            args.push_back(std::move(*value));
        }
        dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    const QPointer<EventLane> guard(this);
    if (dialog.exec() != QDialog::Accepted || !guard || key >= int(m_track.keys.size())) return;
    m_track.keys[size_t(key)].args = std::move(args);
    update();
    emit edited(m_track, 0);
}

void EventLane::contextMenuEvent(QContextMenuEvent *e)
{
    const int key = keyAt(e->pos());
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (key < 0) menu->addAction(QCoreApplication::translate("pxs", "Add Event"), this, [this, t = tOf(e->pos().x())] { addKey(t); });
    else {
        m_selected = key; update();
        menu->addAction(QCoreApplication::translate("pxs", "Time…"), this, [this, key] {
            if (key < 0 || key >= int(m_track.keys.size())) return; // reloaded meanwhile
            const double lo = key > 0 ? m_track.keys[size_t(key - 1)].t + 1e-6 : 0;
            const double hi = key + 1 < int(m_track.keys.size()) ? m_track.keys[size_t(key + 1)].t - 1e-6 : m_duration;
            if (lo > hi) return;
            bool ok = false;
            const QPointer<EventLane> guard(this);
            const double t = QInputDialog::getDouble(window(), QStringLiteral("Event"), QStringLiteral("Time (s)"),
                                                     m_track.keys[size_t(key)].t, lo, hi, 3, &ok);
            if (!guard || !ok || key >= int(m_track.keys.size())) return;
            m_track.keys[size_t(key)].t = t;
            update(); emit edited(m_track, 0);
        });
        if (valued()) { // what it sets
            const double v = m_track.keys[size_t(key)].v;
            if (m_target.type == ParamInfo::Type::Bool) {
                for (int on = 1; on >= 0; --on) {
                    auto *a = menu->addAction(on ? QStringLiteral("Sets On") : QStringLiteral("Sets Off"), this,
                                              [this, key, on] { setKeyValue(key, on); });
                    a->setCheckable(true);
                    a->setChecked((v >= .5) == bool(on));
                }
            } else if (m_target.type == ParamInfo::Type::Choice) {
                auto *sets = menu->addMenu(QCoreApplication::translate("pxs", "Sets"));
                for (int c = 0; c < int(m_target.choices.size()); ++c) {
                    auto *a =
                        sets->addAction(QString::fromStdString(m_target.choices[size_t(c)]), this, [this, key, c] { setKeyValue(key, c); });
                    a->setCheckable(true);
                    a->setChecked(int(std::lround(v)) == c);
                }
            } else {
                menu->addAction(QCoreApplication::translate("pxs", "Value…"), this, [this, key] {
                    if (key < 0 || key >= int(m_track.keys.size())) return;
                    bool ok = false;
                    const QPointer<EventLane> guard(this);
                    const double x = QInputDialog::getDouble(window(), QStringLiteral("Event"), QString::fromStdString(m_target.name()),
                                                             m_track.keys[size_t(key)].v, m_target.lo, m_target.hi, 3, &ok);
                    if (guard && ok) setKeyValue(key, x);
                });
            }
        }
        menu->addAction(QCoreApplication::translate("pxs", "Arguments…"), this, [this, key] { editArguments(key); });
        menu->addSeparator();
        menu->addAction(QCoreApplication::translate("pxs", "Delete Event"), this, [this, key] { removeKey(key); });
    }
    menu->popup(e->globalPos());
}

} // namespace pxs::timelineview
