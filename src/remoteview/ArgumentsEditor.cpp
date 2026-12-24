#include "pxs/ArgumentsEditor.h"

#include <ColorPicker.h>
#include <Fields.h>
#include <pxs/Convert.h>
#include <pxs/SurfaceWidget.h>
#include <pxs/ValueFields.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>

namespace pxs::remoteview {

namespace {
bool number(QChar tag) { return QStringLiteral("ifhd").contains(tag); }
bool whole(QChar tag) { return tag == QLatin1Char('i') || tag == QLatin1Char('h'); }
bool text(QChar tag) { return tag == QLatin1Char('s') || tag == QLatin1Char('S'); }
QString tagsOf(QString type) { return type.remove(QLatin1Char('[')).remove(QLatin1Char(']')); }

// A device's range of one argument as the editor reads it: {"MIN", "MAX"} or {"VALS"} (the editor's fields are written on that)
QJsonObject rangeObject(const core::tree::ArgRange &r)
{
    QJsonObject o;
    if (r.min) o.insert("MIN", r.min->number().value_or(0.0));
    if (r.max) o.insert("MAX", r.max->number().value_or(0.0));
    if (!r.vals.empty()) {
        QJsonArray vals;
        for (const core::Value &v : r.vals) vals.append(convert::fromUtf8(v.text()));
        o.insert("VALS", vals);
    }
    return o;
}
const core::tree::ArgRange kNoRange;
const core::tree::ArgRange &rangeAt(const std::vector<core::tree::ArgRange> &ranges, int index)
{
    return index >= 0 && size_t(index) < ranges.size() ? ranges[size_t(index)] : kNoRange;
}
QString stringAt(const std::vector<std::string> &list, int index)
{
    return index >= 0 && size_t(index) < list.size() ? convert::fromUtf8(list[size_t(index)]) : QString();
}

// "#RRGGBBAA" as a server writes it, or the 32 bits as they travel
quint32 rgba(const QJsonValue &v)
{
    if (!v.isString()) return quint32(qint64(v.toDouble()));
    QString hex = v.toString().remove(QLatin1Char('#'));
    if (hex.size() == 6) hex += QStringLiteral("FF");
    return hex.toUInt(nullptr, 16);
}

constexpr int kCompactNumber = 90; // by the name of its row, not across the column

bool held(const QWidget *w) { return w->underMouse() && QApplication::mouseButtons() != Qt::NoButton; }
} // namespace

bool ArgumentsEditor::wanted(const core::oscquery::RemoteNode &node)
{
    const QString type = convert::fromUtf8(node.type);
    const QString tags = tagsOf(type);
    if (tags.isEmpty()) return false;
    if (tags.size() > 1 || tags.size() != type.size()) return true;
    if (QStringLiteral("rmcbt").contains(tags[0])) return true;
    return number(tags[0]) && !rangeAt(node.range, 0).vals.empty();
}

ArgumentsEditor::ArgumentsEditor(const core::oscquery::RemoteNode &node, std::function<QJsonArray()> read,
                                 std::function<void(const QJsonArray &)> write, QWidget *parent, bool compact)
    : QWidget(parent),
      m_tags(tagsOf(convert::fromUtf8(node.type))),
      m_node(node),
      m_read(std::move(read)),
      m_write(std::move(write)),
      m_compact(compact)
{
    m_node.children.clear();
    const int count = int(m_tags.size());
    int argument = 0;
    std::vector<std::pair<const std::vector<core::tree::ArgRange> *, int>>
        arrays; // the ranges of the items of each open array, and the next one
    for (const QChar tag : convert::fromUtf8(node.type)) {
        if (tag == QLatin1Char(']')) {
            if (!arrays.empty()) arrays.pop_back();
            continue;
        }
        const bool inside = !arrays.empty();
        const core::tree::ArgRange &range = inside ? rangeAt(*arrays.back().first, arrays.back().second++) : rangeAt(node.range, argument);
        if (tag == QLatin1Char('[')) {
            arrays.emplace_back(&range.items, 0);
        } else {
            m_ranges.push_back(rangeObject(range));
            m_units << (inside ? QString() : stringAt(node.unit, argument));
            m_kinds << (inside ? QString() : stringAt(node.extendedType, argument));
        }
        if (!inside) ++argument;
    }
    // What is not known yet (a node only written) starts at its default, else at the bottom of its range
    for (int k = 0; k < count; ++k) {
        QJsonValue v =
            size_t(k) < node.defaultValue.size() ? convert::toJson(node.defaultValue[size_t(k)]) : m_ranges[size_t(k)].value("MIN");
        if (v.isUndefined() || v.isNull())
            v = number(m_tags[k]) ? QJsonValue(0) : m_tags[k] == QLatin1Char('t') ? QJsonValue(pxs::widgets::TimeTagField::kImmediately) : QJsonValue(QString());
        m_held.append(v);
    }

    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    const QString name0 = convert::fromUtf8(node.name);
    m_name = new QLabel(name0.left(1).toUpper() + name0.mid(1)); // as a plain parameter's is
    v->addWidget(m_name);

    if (count == 0) return; // "[]", as a device may announce: nothing to show

    bool numbers = true;
    for (const QChar tag : m_tags) numbers = numbers && number(tag);
    const bool color = numbers && (count == 3 || count == 4) && !m_kinds.filter(QStringLiteral("color.rgb")).isEmpty();
    if (color) {
        const double max = m_ranges.front().value("MAX").toDouble(1);
        v->addWidget(colorEditor(count, max > 1 ? max : 1));
    } else {
        // Two bounded numbers are also a point
        const QJsonObject rx = m_ranges.front(), ry = count > 1 ? m_ranges[1] : QJsonObject();
        const auto bounded = [](const QJsonObject &r) {
            return r.contains("MIN") && r.contains("MAX") && r.value("MAX").toDouble() > r.value("MIN").toDouble() && r.value("VALS").toArray().isEmpty();
        };
        const bool point = !m_compact && numbers && count == 2 && bounded(rx) && bounded(ry);
        if (point) {
            auto *pad = new coreui::ControlWidget<ui::XYPad>;
            ui::XYPad &xy = pad->control();
            pad->setFixedSize(160, 160);
            pad->setAccessibleName(tr("XY position"));
            pad->setEnabled(bool(m_write));
            v->addWidget(pad);
            xy.x.setRange(rx.value("MIN").toDouble(), rx.value("MAX").toDouble());
            xy.y.setRange(ry.value("MIN").toDouble(), ry.value("MAX").toDouble());
            const auto start = [&node](ui::Number &n, std::size_t k) { // where a double-click takes it back
                const QJsonValue at = k < node.defaultValue.size() ? convert::toJson(node.defaultValue[k]) : QJsonValue();
                n.defaultValue = at.isDouble() ? at.toDouble() : (n.range.min + n.range.max) / 2;
            };
            start(xy.x, 0);
            start(xy.y, 1);
            const auto writes = [](ui::Number &n, QChar tag) {
                n.whole = whole(tag);
                n.rounded = false; // sent as it is, shown with three decimals
                n.decimals = n.whole ? 0 : 3;
            };
            writes(xy.x, m_tags[0]);
            writes(xy.y, m_tags[1]);
            xy.onEdit = [this, &xy](ui::Edit) {
                const double x = xy.x.value(), y = xy.y.value();
                if (x == m_held.at(0).toDouble() && y == m_held.at(1).toDouble()) return; // a gesture that begins or ends
                m_held[0] = x;
                m_held[1] = y;
                send();
                showAll();
            };
            m_show.push_back([this, pad, &xy] {
                if (xy.isEditing()) return;
                xy.x.setValue(m_held.at(0).toDouble());
                xy.y.setValue(m_held.at(1).toDouble());
                pad->update();
            });
        }
        QFormLayout *form = nullptr;
        QHBoxLayout *line = nullptr;
        if (m_compact) v->addLayout(line = new QHBoxLayout);
        else v->addLayout(form = new QFormLayout);
        for (int k = 0; k < count; ++k) {
            QString name = m_kinds.value(k).section(QLatin1Char('.'), -1);
            if (name.isEmpty()) name = point ? (k == 0 ? QStringLiteral("x") : QStringLiteral("y")) : QString::number(k + 1);
            if (line) {
                auto *one = editor(k);
                if (count > 1) one->setToolTip(name);
                line->addWidget(one, 1);
            } else if (count == 1) form->addRow(editor(k));
            else form->addRow(name, editor(k));
        }
        if (line) line->addStretch(0); // what a field does not take stays after it, not around it
    }

    if (!m_compact && m_write && node.defaultValue.size() >= size_t(count)) {
        auto *reset = new QPushButton(tr("Reset"));
        v->addWidget(reset, 0, Qt::AlignLeft);
        connect(reset, &QPushButton::clicked, this, [this] {
            for (int k = 0; k < m_held.size(); ++k) m_held[k] = convert::toJson(m_node.defaultValue[size_t(k)]);
            send();
            showAll();
        });
    }
    refresh();
}

void ArgumentsEditor::setNameVisible(bool visible) { m_name->setVisible(visible); }

void ArgumentsEditor::showAll()
{
    for (const auto &show : m_show) show();
}

void ArgumentsEditor::refresh()
{
    const QJsonArray now = m_read ? m_read() : QJsonArray();
    for (int k = 0; k < now.size() && k < m_held.size(); ++k)
        if (!now.at(k).isNull()) m_held[k] = now.at(k);
    showAll();
}

void ArgumentsEditor::send()
{
    if (m_write) m_write(m_held);
}

QWidget *ArgumentsEditor::colorEditor(int count, double full)
{
    const auto write = [this, count, full](const QColor &c) {
        const std::array<double, 4> channels{c.redF(), c.greenF(), c.blueF(), c.alphaF()};
        for (int k = 0; k < count; ++k) m_held[k] = whole(m_tags[k]) ? std::round(channels[size_t(k)] * full) : channels[size_t(k)] * full;
        send();
    };
    const auto read = [this, count, full] {
        const auto at = [&](int k) { return float(std::clamp(m_held.at(k).toDouble() / full, 0.0, 1.0)); };
        return QColor::fromRgbF(at(0), at(1), at(2), count == 4 ? at(3) : 1.f);
    };
    return colorWidget(count == 4, write, read);
}

QWidget *ArgumentsEditor::colorWidget(bool alpha, std::function<void(const QColor &)> write, std::function<QColor()> read)
{
    if (m_compact) {
        auto *chip = new ColorChip(alpha);
        chip->setObjectName(QStringLiteral("color"));
        chip->setReadOnly(!m_write);
        connect(chip, &ColorChip::colorEdited, this, write);
        m_show.push_back([chip, read] { chip->setColor(read()); });
        return chip;
    }
    auto *picker = new ColorPicker(alpha);
    picker->setCompact(true);
    picker->setObjectName(QStringLiteral("color"));
    picker->setEnabled(bool(m_write));
    connect(picker, &ColorPicker::colorEdited, this, write);
    m_show.push_back([picker, read] {
        if (!held(picker)) picker->setColor(read());
    });
    return picker;
}

QWidget *ArgumentsEditor::editor(int index)
{
    const QChar tag = m_tags[index];
    const QJsonObject range = m_ranges[size_t(index)];
    const QJsonArray values = range.value("VALS").toArray();
    const QString unit = m_units.value(index).isEmpty() ? QString() : QLatin1Char(' ') + m_units.value(index).section(QLatin1Char('.'), -1);
    const bool writable = bool(m_write);
    const auto set = [this, index](const QJsonValue &v) {
        m_held[index] = v;
        send();
    };

    if (tag == QLatin1Char('r')) {
        return colorWidget(true, [set](const QColor &c) {
            set(double((quint32(c.red()) << 24) | (quint32(c.green()) << 16) | (quint32(c.blue()) << 8) | quint32(c.alpha())));
        }, [this, index] {
            const quint32 v = rgba(m_held.at(index));
            return QColor(int(v >> 24), int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255));
        });
    }
    if (!values.isEmpty() && (number(tag) || text(tag))) {
        auto *combo = new QComboBox;
        if (m_compact) { // the item alone, a click on it opens the menu (the theme draws no box)
            combo->setFrame(false);
            combo->setProperty("compact", true);
            combo->setMaximumWidth(140);
        }
        combo->setEnabled(writable);
        for (const QJsonValue &v : values) combo->addItem(v.toString() + unit, v.toString());
        connect(combo, &QComboBox::activated, this, [combo, tag, set](int i) {
            const QString chosen = combo->itemData(i).toString();
            set(number(tag) ? QJsonValue(chosen.toDouble()) : QJsonValue(chosen));
        });
        m_show.push_back([this, combo, index, tag] {
            int at = -1;
            const QJsonValue held = m_held.at(index);
            const auto shown = [&](const QString &item) {
                if (!number(tag)) return item == held.toString();
                // An 'f' comes back in single precision: 0.7 is then 0.699999988
                return tag == QLatin1Char('f') ? float(item.toDouble()) == float(held.toDouble()) : item.toDouble() == held.toDouble();
            };
            for (int i = 0; i < combo->count(); ++i)
                if (shown(combo->itemData(i).toString())) at = i;
            combo->setCurrentIndex(at);
        });
        return combo;
    }
    if (number(tag) && range.contains("MIN") && range.contains("MAX") && range.value("MAX").toDouble() > range.value("MIN").toDouble()) {
        auto *slider = new SliderField;
        slider->setEnabled(writable);
        slider->setRange(range.value("MIN").toDouble(), range.value("MAX").toDouble());
        slider->setDecimals(whole(tag) ? 0 : 3);
        slider->setSuffix(unit);
        if (m_compact) {
            slider->setCompact(true);
            slider->setNumberOnly(true);
            slider->setMaximumWidth(kCompactNumber);
        }
        connect(slider, &SliderField::valueEdited, this, [this, set](double v) {
            set(v);
            showAll(); // a pad follows its sliders
        });
        m_show.push_back([this, slider, index] {
            if (!slider->isEditing()) slider->setValue(m_held.at(index).toDouble());
        });
        return slider;
    }
    if (number(tag)) {
        auto *box = new NumberBox;
        box->setEnabled(writable);
        box->setDecimals(whole(tag) ? 0 : 4);
        const double most = tag == QLatin1Char('i') ? 2147483647.0 : 1e15;
        box->setRange(range.value("MIN").toDouble(tag == QLatin1Char('i') ? -2147483648.0 : -most), range.value("MAX").toDouble(most));
        box->setSuffix(unit);
        box->setKeyboardTracking(false);
        connect(box, &QDoubleSpinBox::valueChanged, this, [set](double v) { set(v); });
        m_show.push_back([this, box, index] { box->showValue(m_held.at(index).toDouble()); });
        return box;
    }
    if (text(tag) || tag == QLatin1Char('c')) {
        auto *field = new pxs::widgets::TextField(tag == QLatin1Char('c') ? 1 : 0);
        field->setReadOnly(!writable);
        if (m_compact) { // one line in its row; Shift+Enter still makes more
            field->setFixedHeight(field->fontMetrics().lineSpacing() + 12);
            field->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        }
        connect(field, &pxs::widgets::TextField::committed, this, [set](const QString &s) { set(s); });
        m_show.push_back([this, field, index] { field->setValue(m_held.at(index).toString()); });
        return field;
    }
    if (tag == QLatin1Char('T') || tag == QLatin1Char('F')) {
        auto *check = new QCheckBox;
        check->setEnabled(writable);
        connect(check, &QCheckBox::toggled, this, [set](bool on) { set(on); });
        m_show.push_back([this, check, index] {
            const QSignalBlocker block(check);
            const QJsonValue v = m_held.at(index);
            check->setChecked(v.isBool() ? v.toBool() : v.toDouble() != 0);
        });
        return check;
    }
    if (tag == QLatin1Char('m')) {
        auto *field = new pxs::widgets::MidiMessageField;
        field->setEnabled(writable);
        connect(field, &pxs::widgets::MidiMessageField::edited, this, [set](quint32 v) { set(double(v)); });
        m_show.push_back([this, field, index] { field->setValue(quint32(qint64(m_held.at(index).toDouble()))); });
        return field;
    }
    if (tag == QLatin1Char('t')) {
        auto *field = new pxs::widgets::TimeTagField;
        field->setEnabled(writable);
        connect(field, &pxs::widgets::TimeTagField::edited, this, [set](qint64 v) { set(v); });
        m_show.push_back([this, field, index] { field->setValue(m_held.at(index).toInteger(qint64(m_held.at(index).toDouble()))); });
        return field;
    }
    if (tag == QLatin1Char('b')) {
        auto *field = new pxs::widgets::BlobField;
        field->setEnabled(writable);
        connect(field, &pxs::widgets::BlobField::edited, this, [set](const QByteArray &d) { set(QString::fromLatin1(d.toHex())); });
        m_show.push_back([this, field, index] { field->setValue(QByteArray::fromHex(m_held.at(index).toString().toLatin1())); });
        return field;
    }
    // An impulse ("N", "I"): the message is the value
    auto *button = new QPushButton(tr("Send"));
    button->setEnabled(writable);
    connect(button, &QPushButton::clicked, this, [this] { send(); });
    return button;
}

} // namespace pxs::remoteview
