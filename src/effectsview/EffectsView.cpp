#include <pxs/EffectsView.h>
#include <pxs/ChainCards.h>
#include <pxs/Theme.h>
#include <SliderField.h>

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QProgressBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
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

    void refresh(const EffectEditor& editor)
    {
        bool changed = editor.maximumHz != m_editor.maximumHz;
        for(size_t i = 0; i < editor.fields.size(); ++i)
            changed |= editor.fields[i].value != m_editor.fields[i].value;
        m_editor = editor;
        if(changed)
        {
            if(!m_timer.isActive())
                m_timer.start();
            update();
        }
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
    core::tree::DisplayRange frequencyAxis() const { return {20., m_editor.maximumHz, core::tree::DisplayScale::Logarithmic}; }
    double xAt(double hz) const
    {
        return plot().left() + plot().width() * frequencyAxis().toFraction(hz);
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
            m_edit(*this, handle.frequencyField, frequencyAxis().fromFraction(x));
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

struct EffectsView::Card : ChainCard
{
    using ChainCard::ChainCard;
    using ChainCard::body;
    using ChainCard::enabled;
    using ChainCard::fold;
    using ChainCard::remove;
    QString id;
    QProgressBar* meter{};
    ResponseView* response{};
    std::vector<SliderField*> fields;
    std::function<float()> takePeak;
    float peak{};
};

namespace
{
// A setting's name: a double click brings the setting back to its default
class ResetCaption : public QLabel
{
public:
    std::function<void()> reset;
    using QLabel::QLabel;

protected:
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if(event->button() == Qt::LeftButton && reset)
            reset();
        else
            QLabel::mouseDoubleClickEvent(event);
    }
};
}

static QString effectId(const EffectEditor& editor, int row)
{
    return editor.id.isEmpty() ? QStringLiteral("%1:%2").arg(row).arg(editor.name) : editor.id;
}

EffectsView::EffectsView(EffectsHost& host, QWidget* parent) : QWidget(parent), m_host(host)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    auto* header = new QHBoxLayout;
    m_enabled = new QCheckBox(tr("Enable effects"));
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool on) { m_host.setEffectsEnabled(on); });
    header->addWidget(m_enabled, 1);

    auto* add = new QPushButton(tr("Add effect…"));
    auto* menu = new QMenu(add);
    for(const auto& item : m_host.effectCatalog())
        menu->addAction(item.second, this, [this, key = item.first] {
            if(m_host.addEffect(key))
                refresh(m_host.effectCount() - 1);
        });
    add->setMenu(menu);
    header->addWidget(add);
    layout->addLayout(header);

    m_list = new ChainCardList;
    layout->addWidget(m_list, 1);
    m_list->moveCard = [this](int from, int to) {
        m_host.moveEffect(from, to);
        refresh();
    };

    auto* meterTimer = new QTimer(this);
    connect(meterTimer, &QTimer::timeout, this, &EffectsView::updateMeters);
    meterTimer->start(33);
    refresh();
}

void EffectsView::setFieldBinder(FieldBinder* binder)
{
    m_binder = binder;
    const auto chain = m_host.effectsEnabledPath();
    if(m_binder && !chain.isEmpty())
        m_binder->attach(m_enabled, m_enabled, chain);
    m_list->clear(); // the cards are made again, so that the fields already there are handed over too
    m_cards.clear();
    refresh();
}

void EffectsView::setChainSwitchVisible(bool visible)
{
    m_enabled->setVisible(visible);
}

void EffectsView::refresh(int selected)
{
    const QSignalBlocker enabledBlock(m_enabled);
    m_enabled->setChecked(m_host.effectsEnabled());
    std::vector<EffectEditor> editors;
    editors.reserve(size_t(m_host.effectCount()));
    for(int row = 0; row < m_host.effectCount(); ++row)
        editors.push_back(m_host.effect(row));
    if(selected >= 0 && selected < int(editors.size()))
        m_openId = effectId(editors[size_t(selected)], selected);

    bool rebuild = editors.size() != m_cards.size();
    for(size_t row = 0; row < editors.size() && !rebuild; ++row)
        rebuild = m_cards[row]->id != effectId(editors[row], int(row))
                  || m_cards[row]->fields.size() != editors[row].fields.size()
                  || bool(m_cards[row]->response) != bool(editors[row].response)
                  || bool(m_cards[row]->meter) != bool(editors[row].takeOutputPeak);
    if(rebuild)
    {
        m_list->clear();
        m_cards.clear();
        for(size_t row = 0; row < editors.size(); ++row)
            addCard(int(row), editors[row]);
    }
    else
    {
        for(size_t row = 0; row < editors.size(); ++row)
        {
            auto* card = m_cards[row];
            const auto& editor = editors[row];
            card->takePeak = editor.takeOutputPeak;
            const QSignalBlocker blocker(card->enabled);
            card->enabled->setChecked(editor.enabled);
            for(size_t field = 0; field < editor.fields.size(); ++field)
            {
                auto* input = card->fields[field];
                if(!input->isDragging() && !input->hasFocus()) // what the hand holds is not taken back
                    input->setValue(editor.fields[field].value);
            }
            if(card->response)
                card->response->refresh(editor);
        }
    }
    showCard(-1);
    if(selected >= 0 && selected < int(m_cards.size()))
    {
        auto* card = m_cards[size_t(selected)];
        QTimer::singleShot(0, card, [this, card] { m_list->revealCard(card); });
    }
}

void EffectsView::addCard(int row, const EffectEditor& editor)
{
    auto* card = new Card(editor.name);
    card->id = effectId(editor, row);
    card->setObjectName("effectCard");
    card->enabled->setChecked(editor.enabled);
    connect(card->fold, &QToolButton::clicked, this, [this, row] { showCard(row); });
    connect(card->enabled, &QCheckBox::toggled, this, [this, row](bool on) { m_host.setEffectEnabled(row, on); });
    connect(card->remove, &QToolButton::clicked, this, [this, card, row] {
        QTimer::singleShot(0, card, [this, row] {
            m_host.removeEffect(row);
            refresh();
        });
    });
    auto* settings = static_cast<QVBoxLayout *>(card->body->layout());
    if(editor.response)
    {
        card->response = new ResponseView(editor, [this, card, row](ResponseView& view, int field, double value) {
            auto* widget = card->fields[size_t(field)];
            value = std::clamp(value, widget->minimum(), widget->maximum());
            m_host.setEffectValue(row, field, value);
            widget->setValue(value);
            view.setField(field, value);
        }, card->body);
        settings->addWidget(card->response);
    }
    std::vector<QLabel*> captions;
    captions.reserve(editor.fields.size());
    int readoutWidth = 0;
    int captionWidth = 0;
    for(size_t i = 0; i < editor.fields.size(); ++i)
    {
        const auto& control = editor.fields[i];
        auto* input = new SliderField;
        input->setMutedFill(true);
        input->setAccessibleName(control.name);
        input->setRange(control.minimum, control.maximum);
        input->setDisplayScale(control.displayScale);
        input->setSuffix(control.suffix);
        const auto step = control.step > 0. ? control.step : .01;
        input->setDecimals(std::clamp(int(std::ceil(-std::log10(step) - 1e-5)), 0, 5));
        input->setSingleStep(step);
        input->setValue(control.value);
        card->fields.push_back(input);
        auto* caption = new ResetCaption(control.name);
        caption->setObjectName("caption");
        if(control.initial)
        {
            caption->setToolTip(tr("Double-click to reset \"%1\" to its default value").arg(control.name));
            caption->reset = [this, card, row, i, input, value = *control.initial] {
                input->setValue(value);
                m_host.setEffectValue(row, int(i), value);
                if(card->response)
                    card->response->setField(int(i), value);
            };
        }
        card->addSettingRow(caption, input);
        if(m_binder && !control.path.isEmpty())
            m_binder->attach(caption, input, control.path);
        captions.push_back(caption);
        captionWidth = std::max({captionWidth, caption->minimumWidth(), caption->sizeHint().width()});
        readoutWidth = std::max(readoutWidth, input->preferredReadoutWidth());
        connect(input, &SliderField::valueEdited, card, [this, card, row, i](double value) {
            m_host.setEffectValue(row, int(i), value);
            if(card->response)
                card->response->setField(int(i), value);
        });
    }

    // Share both columns so the slider tracks start and end at the same positions.
    for(size_t i = 0; i < card->fields.size(); ++i)
    {
        auto* caption = captions[i];
        caption->setFixedWidth(captionWidth);
        card->fields[i]->setReadoutWidth(readoutWidth);
    }

    if(editor.takeOutputPeak)
    {
        card->takePeak = editor.takeOutputPeak;
        card->meter = card->addMeter(QStringLiteral("effectLevel"), tr("Peak level after this effect"));
        card->meter->setAccessibleName(tr("%1 output level").arg(editor.name));
        card->meter->setValue(0);
        card->meter->setFormat(tr("−∞ dBFS"));
    }
    m_list->addCard(card);
    m_cards.push_back(card);
}

void EffectsView::showCard(int row)
{
    if(row >= 0)
    {
        const auto& id = m_cards[size_t(row)]->id;
        m_openId = m_openId == id ? QString{} : id;
    }
    for(auto* card : m_cards)
    {
        const bool open = card->id == m_openId;
        card->setExpanded(open);
        if(open && row >= 0)
            m_list->revealCard(card);
    }
    m_list->fitCards();
}

void EffectsView::updateMeters()
{
    if(!isVisible())
        return;
    for(auto* card : m_cards)
        if(card->meter)
        {
            card->peak = std::max(card->takePeak(), card->peak * 0.90f);
            const double db = 20. * std::log10(std::max(double(card->peak), 0.001));
            card->meter->setValue(int(std::lround(1000 * std::clamp((db + 60.) / 60., 0., 1.))));
            card->meter->setFormat(card->peak <= 0.001f ? tr("−∞ dBFS") : tr("%1 dBFS").arg(db, 0, 'f', 1));
        }
}
}
