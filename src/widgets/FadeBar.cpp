#include <pxs/FadeBar.h>

#include <algorithm>
#ifdef PXS_WIDGETS_CORE_UI
#include <pxs/ui/values.h>
#include <QPainter>
#endif

namespace pxs {

FadeBar::FadeBar(QWidget *parent) : QProgressBar(parent)
{
    setTextVisible(false);
    setRange(0, 1000);
}

void FadeBar::setProgress(double elapsed, double delay, double duration)
{
    m_elapsed = elapsed;
    m_delay = delay;
    m_duration = duration;
    const double total = delay + duration;
    setValue(total > 0 ? qRound(1000 * std::clamp(elapsed / total, 0., 1.)) : maximum());
    update();
}

void FadeBar::paintEvent(QPaintEvent *event)
{
#ifdef PXS_WIDGETS_CORE_UI
    Q_UNUSED(event)
    ui::FadeProgress state;
    state.delay = m_delay;
    state.duration = m_duration;
    state.elapsed = m_elapsed;
    state.setBounds({6, height() / 2. - 4, width() - 12., 8});
    ui::DrawList commands;
    state.paint(ui::graphite(), commands);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    for (const auto &cmd : commands.commands()) {
        if (cmd.kind != ui::Command::Kind::FillRect) continue;
        const auto color = cmd.paint.from;
        painter.setBrush(QColor(color.r, color.g, color.b, color.a));
        painter.drawRoundedRect(QRectF(cmd.rect.x, cmd.rect.y, cmd.rect.w, cmd.rect.h), cmd.radius, cmd.radius);
    }
#else
    QProgressBar::paintEvent(event);
#endif
}

} // namespace pxs
