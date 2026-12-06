#include <pxs/AnimationBinder.h>

#include <QContextMenuEvent>
#include <QLabel>
#include <QMenu>

#include <algorithm>
#include <cmath>

namespace pxs {

namespace anim = core::animation;
namespace timeline = core::timeline;

AnimationBinder::AnimationBinder(anim::Registry &registry, RangeOf rangeOf, QObject *parent)
    : QObject(parent), m_registry(registry), m_rangeOf(std::move(rangeOf))
{
}

AnimationBinder::AnimationBinder(anim::Registry &registry, core::tree::Tree &tree, QObject *parent)
    : AnimationBinder(registry,
                      [&tree](const QString &address) -> std::optional<Range> {
                          const auto *node = tree.find(address.toStdString());
                          const auto *parameter = node ? node->parameter() : nullptr;
                          if (!parameter || !parameter->animatable() || !parameter->isNumber()) return std::nullopt;
                          const auto info = parameter->info();
                          return Range{info.min, info.max, parameter->number()};
                      },
                      parent)
{
}

anim::Animation AnimationBinder::make(const Range &range, int wave)
{
    const double low = std::min(range.minimum, range.maximum), high = std::max(range.minimum, range.maximum);
    const double value = std::clamp(range.value, low, high);
    anim::Animation a;
    a.duration = 4;
    a.loop = timeline::Loop::Loop;
    a.state = timeline::State::Playing;
    anim::Track t;
    if (wave >= 0) {
        // Around its value, as far as its range allows each way; at a bound, the whole range
        double amplitude = std::min(value - low, high - value);
        double center = value;
        if (!(amplitude > 1e-12)) {
            center = (low + high) / 2;
            amplitude = (high - low) / 2;
        }
        t.oscillating = true;
        t.oscillator.wave = timeline::Wave(std::clamp(wave, 0, timeline::kWaveCount - 1));
        t.oscillator.period = 2;
        t.oscillator.center = center;
        t.oscillator.amplitude = amplitude;
    } else {
        timeline::Key start, middle, end;
        start.t = 0;
        start.v = value;
        start.isCurrentValue = true;
        middle.t = a.duration / 2;
        middle.v = high - value >= value - low ? value + (high - value) / 2 : value - (value - low) / 2;
        end.t = a.duration;
        end.v = value;
        t.keys = {start, middle, end};
    }
    a.tracks.push_back(std::move(t));
    return a;
}

void AnimationBinder::commit(const QString &address, const std::optional<anim::Animation> &before,
                             const std::optional<anim::Animation> &after, const QString &text)
{
    if (m_changed) m_changed(address, before, after, text);
    refresh();
}

static std::optional<anim::Animation> current(const anim::Registry &registry, const QString &address)
{
    if (const auto *a = registry.find(address.toStdString())) return *a;
    return std::nullopt;
}

bool AnimationBinder::animate(const QString &address, int wave)
{
    const auto range = m_rangeOf ? m_rangeOf(address) : std::nullopt;
    if (!range) return false;
    const auto before = current(m_registry, address);
    if (!m_registry.set(address.toStdString(), make(*range, wave))) return false;
    commit(address, before, current(m_registry, address), tr("Animate"));
    return true;
}

bool AnimationBinder::setOn(const QString &address, bool on)
{
    auto a = current(m_registry, address);
    if (!a) return false;
    const auto before = a;
    a->state = on ? timeline::State::Playing : timeline::State::Paused;
    if (!m_registry.set(address.toStdString(), *a)) return false;
    commit(address, before, current(m_registry, address), on ? tr("Play animation") : tr("Pause animation"));
    return true;
}

bool AnimationBinder::rewind(const QString &address)
{
    const auto before = current(m_registry, address);
    if (!before) return false;
    m_registry.rewindAnimation(address.toStdString());
    commit(address, before, current(m_registry, address), tr("Rewind animation"));
    return true;
}

bool AnimationBinder::remove(const QString &address)
{
    const auto before = current(m_registry, address);
    if (!before || !m_registry.remove(address.toStdString())) return false;
    commit(address, before, std::nullopt, tr("Remove animation"));
    return true;
}

void AnimationBinder::fillMenu(QMenu *menu, const QString &address)
{
    const auto existing = current(m_registry, address);
    if (!existing) {
        if (!m_rangeOf || !m_rangeOf(address)) return;
        auto *animateMenu = menu->addMenu(tr("Animate"));
        static const char *const names[] = {"Sine", "Triangle", "Saw", "Square", "Random", "Smooth random"};
        for (int wave = 0; wave < timeline::kWaveCount; ++wave)
            animateMenu->addAction(tr(names[wave]), this, [this, address, wave] { animate(address, wave); });
        animateMenu->addSeparator();
        animateMenu->addAction(tr("Keys"), this, [this, address] { animate(address, -1); });
        return;
    }
    const bool playing = existing->state == timeline::State::Playing;
    menu->addAction(playing ? tr("Pause animation") : tr("Play animation"), this, [this, address, playing] { setOn(address, !playing); });
    menu->addAction(tr("Rewind animation"), this, [this, address] { rewind(address); });
    menu->addAction(tr("Remove animation"), this, [this, address] { remove(address); });
}

void AnimationBinder::attach(QWidget *label, QWidget *field, const QString &address)
{
    if (address.isEmpty() || (!label && !field)) return;
    Entry entry;
    entry.label = label;
    entry.field = field;
    entry.address = address;
    if (const auto *text = qobject_cast<QLabel *>(label)) entry.text = text->text();
    for (QWidget *w : {label, field})
        if (w) w->installEventFilter(this);
    m_entries.push_back(std::move(entry));
    refresh();
}

void AnimationBinder::refresh()
{
    m_entries.erase(std::remove_if(m_entries.begin(), m_entries.end(), [](const Entry &e) { return !e.label && !e.field; }), m_entries.end());
    for (const Entry &e : m_entries) {
        auto *label = qobject_cast<QLabel *>(e.label.data());
        if (!label) continue;
        const bool animated = m_registry.find(e.address.toStdString()) != nullptr;
        const QString shown = animated ? QStringLiteral("∿ ") + e.text : e.text;
        if (label->text() != shown) label->setText(shown);
    }
}

bool AnimationBinder::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::ContextMenu) {
        for (const Entry &e : m_entries) {
            if (watched != e.label.data() && watched != e.field.data()) continue;
            auto *menu = new QMenu(qobject_cast<QWidget *>(watched));
            menu->setAttribute(Qt::WA_DeleteOnClose);
            fillMenu(menu, e.address);
            if (menu->isEmpty()) {
                delete menu;
                return false;
            }
            menu->popup(static_cast<QContextMenuEvent *>(event)->globalPos());
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

}
