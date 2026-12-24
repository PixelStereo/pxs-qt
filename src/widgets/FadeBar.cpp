#include <pxs/FadeBar.h>

#include <pxs/Theme.h>
#include <pxs/UiPainter.h>
#include <pxs/ui/values.h>

#include <QPainter>

#include <algorithm>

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

void FadeBar::paintEvent(QPaintEvent *)
{
    ui::FadeProgress state;
    state.delay = m_delay;
    state.duration = m_duration;
    state.elapsed = m_elapsed;
    state.setBounds({6, height() / 2. - 4, width() - 12., 8});
    ui::DrawList commands;
    state.paint(coreui::themeFrom(pxs::current()), commands);
    QPainter painter(this);
    coreui::paint(painter, commands);
}

} // namespace pxs
