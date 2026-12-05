#include <pxs/EffectsView.h>
#include <pxs/Theme.h>
#include <SliderField.h>

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace pxs
{
namespace
{
class ResponseView final : public QWidget
{
public:
    ResponseView(EffectEditor editor, std::function<void(ResponseView&, int, double)> edit, QWidget* parent)
        : QWidget(parent), m_editor(std::move(editor)), m_edit(std::move(edit))
    {
        setMinimumHeight(155);
        setAccessibleName(tr("Frequency response"));
        m_timer.setSingleShot(true);
        m_timer.setInterval(30);
        connect(&m_timer, &QTimer::timeout, this, [this] {
            m_curve = m_editor.response();
            update();
        });
        m_curve = m_editor.response();
    }

    void setField(int index, double value)
    {
        m_editor.fields[size_t(index)].value = value;
        if(!m_timer.isActive())
            m_timer.start();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto palette = current();
        const auto area = plot();
        p.fillRect(rect(), palette.dark);
        p.setFont(QFont(font().family(), 8));
        for(auto frequency : {20, 100, 1000, 10000})
        {
            if(frequency > m_editor.maximumHz)
                continue;
            const auto x = xAt(frequency);
            p.setPen(palette.light);
            p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
            p.setPen(palette.muted);
            const auto label = frequency >= 1000 ? QStringLiteral("%1k").arg(frequency / 1000) : QString::number(frequency);
            p.drawText(QRectF(x - 15, area.bottom() + 2, 30, 13), Qt::AlignCenter, label);
        }
        for(const int gain : {-36, -24, -12, 0, 12, 24})
        {
            const auto y = yAt(gain);
            p.setPen(gain == 0 ? palette.muted : palette.light);
            p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            p.setPen(palette.muted);
            p.drawText(QRectF(0, y - 7, area.left() - 3, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(gain));
        }
        p.save();
        p.setClipRect(area);
        QPainterPath curve;
        for(size_t i = 0; i < m_curve.size(); ++i)
        {
            const QPointF point(area.left() + area.width() * i / std::max<size_t>(1, m_curve.size() - 1), yAt(m_curve[i]));
            if(i == 0) curve.moveTo(point);
            else curve.lineTo(point);
        }
        p.setPen(QPen(palette.link, 1.8));
        p.drawPath(curve);
        p.restore();
        for(size_t i = 0; i < m_editor.handles.size(); ++i)
        {
            p.setPen(QPen(palette.dark, 1.2));
            p.setBrush(int(i) == m_drag ? palette.fill : palette.link);
            p.drawEllipse(pointFor(m_editor.handles[i]), 4.5, 4.5);
        }
    }

    void mousePressEvent(QMouseEvent* e) override
    {
        if(e->button() != Qt::LeftButton || !plot().contains(e->position()))
            return;
        double nearest = m_editor.handles.size() == 1 ? width() : 18.;
        for(size_t i = 0; i < m_editor.handles.size(); ++i)
        {
            const double distance = QLineF(e->position(), pointFor(m_editor.handles[i])).length();
            if(distance < nearest)
            {
                nearest = distance;
                m_drag = int(i);
            }
        }
        if(m_drag >= 0)
            moveHandle(e->position());
    }

    void mouseMoveEvent(QMouseEvent* e) override
    {
        if(m_drag >= 0 && e->buttons().testFlag(Qt::LeftButton))
            moveHandle(e->position());
    }

    void mouseReleaseEvent(QMouseEvent*) override
    {
        m_drag = -1;
        update();
    }

private:
    QRectF plot() const { return QRectF(rect()).adjusted(29, 10, -12, -18); }
    double xAt(double hz) const
    {
        return plot().left() + plot().width() * std::clamp(std::log(hz / 20.) / std::log(m_editor.maximumHz / 20.), 0., 1.);
    }
    double yAt(double db) const { return plot().bottom() - plot().height() * (db + 36.) / 60.; }
    QPointF pointFor(const ResponseHandle& handle) const
    {
        const double frequency = handle.frequencyField < 0 ? handle.frequency : m_editor.fields[size_t(handle.frequencyField)].value;
        const double value = m_editor.fields[size_t(handle.gainField)].value;
        const double db = handle.logarithmicGain ? 20. * std::log10(value) : value;
        return QPointF(xAt(frequency), yAt(std::clamp(db, -36., 24.)));
    }
    void moveHandle(QPointF point)
    {
        const auto& handle = m_editor.handles[size_t(m_drag)];
        const auto area = plot();
        if(handle.frequencyField >= 0)
        {
            const double x = std::clamp((point.x() - area.left()) / area.width(), 0., 1.);
            m_edit(*this, handle.frequencyField, 20. * std::pow(m_editor.maximumHz / 20., x));
        }
        const double db = 60. * std::clamp((area.bottom() - point.y()) / area.height(), 0., 1.) - 36.;
        m_edit(*this, handle.gainField, handle.logarithmicGain ? std::pow(10., db / 20.) : db);
    }

    EffectEditor m_editor;
    std::function<void(ResponseView&, int, double)> m_edit;
    QTimer m_timer;
    std::vector<double> m_curve;
    int m_drag{-1};
};
}

EffectsView::EffectsView(EffectsHost& host, QWidget* parent) : QWidget(parent), m_host(host)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    m_enabled = new QCheckBox(tr("Enable effects"));
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool on) { m_host.setEffectsEnabled(on); });
    layout->addWidget(m_enabled);

    m_list = new QListWidget;
    m_list->setMaximumHeight(110);
    connect(m_list, &QListWidget::currentRowChanged, this, [this] { showEditor(); });
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        const int row = m_list->row(item);
        if(row >= 0 && row < m_host.effectCount())
            m_host.setEffectEnabled(row, item->checkState() == Qt::Checked);
    });
    layout->addWidget(m_list);

    auto* actions = new QHBoxLayout;
    auto* add = new QPushButton(tr("Add effect…"));
    auto* menu = new QMenu(add);
    for(const auto& item : m_host.effectCatalog())
        menu->addAction(item.second, this, [this, key = item.first] {
            if(m_host.addEffect(key))
                refresh(m_host.effectCount() - 1);
        });
    add->setMenu(menu);
    m_remove = new QPushButton(tr("Remove"));
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const int row = m_list->currentRow();
        if(row >= 0)
        {
            m_host.removeEffect(row);
            refresh(std::min(row, m_host.effectCount() - 1));
        }
    });
    m_up = new QPushButton(QStringLiteral("↑"));
    m_up->setAccessibleName(tr("Move effect up"));
    m_down = new QPushButton(QStringLiteral("↓"));
    m_down->setAccessibleName(tr("Move effect down"));
    connect(m_up, &QPushButton::clicked, this, [this] { move(-1); });
    connect(m_down, &QPushButton::clicked, this, [this] { move(1); });
    actions->addWidget(add, 1);
    actions->addWidget(m_remove);
    actions->addWidget(m_up);
    actions->addWidget(m_down);
    layout->addLayout(actions);
    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    layout->addWidget(m_scroll, 1);
    refresh();
}

void EffectsView::move(int delta)
{
    const int row = m_list->currentRow();
    const int target = row + delta;
    if(row >= 0 && target >= 0 && target < m_host.effectCount())
    {
        m_host.moveEffect(row, target);
        refresh(target);
    }
}

void EffectsView::refresh(int selected)
{
    const QSignalBlocker listBlock(m_list), enabledBlock(m_enabled);
    if(selected < 0)
        selected = std::clamp(m_list->currentRow(), 0, std::max(0, m_host.effectCount() - 1));
    m_enabled->setChecked(m_host.effectsEnabled());
    m_list->clear();
    for(int row = 0; row < m_host.effectCount(); ++row)
    {
        const auto editor = m_host.effect(row);
        auto* item = new QListWidgetItem(editor.name, m_list);
        item->setCheckState(editor.enabled ? Qt::Checked : Qt::Unchecked);
    }
    m_list->setCurrentRow(selected);
    showEditor();
}

void EffectsView::showEditor()
{
    const int row = m_list->currentRow();
    const bool selected = row >= 0 && row < m_host.effectCount();
    m_remove->setEnabled(selected);
    m_up->setEnabled(selected && row > 0);
    m_down->setEnabled(selected && row + 1 < m_host.effectCount());
    auto* panel = new QWidget;
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(4, 4, 4, 4);
    if(selected)
    {
        const auto editor = m_host.effect(row);
        std::vector<SliderField*> fields;
        fields.reserve(editor.fields.size());
        for(const auto& control : editor.fields)
        {
            auto* field = new SliderField;
            field->setMutedFill(true);
            field->setAccessibleName(control.name);
            field->setRange(control.minimum, control.maximum);
            field->setSuffix(control.suffix);
            const auto step = control.step > 0. ? control.step : .01;
            field->setDecimals(std::clamp(int(std::ceil(-std::log10(step) - 1e-5)), 0, 5));
            field->setSingleStep(step);
            field->setValue(control.value);
            fields.push_back(field);
        }
        ResponseView* response = nullptr;
        if(editor.response)
        {
            response = new ResponseView(editor, [this, fields, row](ResponseView& view, int field, double value) {
                auto* widget = fields[size_t(field)];
                value = std::clamp(value, widget->minimum(), widget->maximum());
                m_host.setEffectValue(row, field, value);
                widget->setValue(value);
                view.setField(field, value);
            }, panel);
            layout->addWidget(response);
        }
        for(size_t i = 0; i < editor.fields.size(); ++i)
        {
            auto* caption = new QLabel(editor.fields[i].name);
            caption->setObjectName("caption");
            layout->addWidget(caption);
            layout->addWidget(fields[i]);
            connect(fields[i], &SliderField::valueEdited, panel, [this, response, row, i](double value) {
                m_host.setEffectValue(row, int(i), value);
                if(response)
                    response->setField(int(i), value);
            });
        }
    }
    layout->addStretch();
    m_scroll->setWidget(panel);
}
}
