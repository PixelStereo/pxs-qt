#include <pxs/ResetLabel.h>

#include <QMouseEvent>
#include <QPalette>

namespace pxs
{
ResetLabel::ResetLabel(const QString& text, std::function<void()> reset, QWidget* parent) : QLabel(text, parent)
{
    setReset(std::move(reset));
}

void ResetLabel::setReset(std::function<void()> reset)
{
    m_reset = std::move(reset);
    setCursor(m_reset ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(m_reset ? tr("Click to reset \"%1\" to its default value").arg(text()) : QString());
    setProperty("resetLabel", bool(m_reset));
}

void ResetLabel::mousePressEvent(QMouseEvent* event)
{
    if(event->button() == Qt::LeftButton && isEnabled() && m_reset)
    {
        m_reset();
        event->accept();
        return;
    }
    QLabel::mousePressEvent(event);
}

void ResetLabel::underline(bool on)
{
    auto f = font();
    f.setUnderline(on);
    setFont(f);
    setForegroundRole(on ? QPalette::Link : QPalette::WindowText);
}

void ResetLabel::enterEvent(QEnterEvent* event)
{
    if(isEnabled() && m_reset)
        underline(true);
    QLabel::enterEvent(event);
}

void ResetLabel::leaveEvent(QEvent* event)
{
    if(m_reset)
        underline(false);
    QLabel::leaveEvent(event);
}
}
