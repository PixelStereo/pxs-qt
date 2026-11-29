#include <pxs/Status.h>

#include <pxs/Theme.h>

#include <QPainter>
#include <QStyle>

#include <algorithm>

namespace pxs {

namespace {
// The colour a state takes, from the palette last applied (the shared tokens)
QColor stateColor(const QString &state)
{
    const Palette p = current();
    if (state == QLatin1String("in")) return p.in;
    if (state == QLatin1String("out")) return p.out;
    if (state == QLatin1String("ok")) return p.ok;
    if (state == QLatin1String("warn")) return p.warn;
    if (state == QLatin1String("bad")) return p.bad;
    return p.muted;
}

void repolish(QWidget *widget)
{
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}
} // namespace

void setRole(QWidget *widget, const QString &role, const QString &state)
{
    widget->setProperty("role", role);
    widget->setProperty("state", state);
    repolish(widget);
}

QLabel *pill(const QString &text, const QString &state, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    setRole(label, QStringLiteral("pill"), state);
    return label;
}

void setPillState(QLabel *label, const QString &state)
{
    label->setProperty("state", state);
    repolish(label);
}

QLabel *chip(const QString &name, const QString &value, QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setTextFormat(Qt::RichText);
    label->setText(QStringLiteral("%1 <b>%2</b>").arg(name.toHtmlEscaped(), value.toHtmlEscaped()));
    setRole(label, QStringLiteral("chip"));
    return label;
}

UniverseMap::UniverseMap(QWidget *parent) : QWidget(parent)
{
    m_owners.assign(512, -1);
    m_clashes.assign(512, false);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

void UniverseMap::setChannels(const std::vector<int> &owners, const std::vector<bool> &clashes)
{
    m_owners = owners;
    m_clashes = clashes;
    m_owners.resize(512, -1);
    m_clashes.resize(512, false);
    update();
}

void UniverseMap::setHighlight(int owner)
{
    m_highlight = owner;
    update();
}

namespace {
constexpr int kColumns = 32, kRows = 16, kGap = 2;
}

int UniverseMap::heightForWidth(int width) const
{
    const double cell = (width - kGap * (kColumns - 1)) / double(kColumns);
    return int(cell * kRows + kGap * (kRows - 1));
}

QSize UniverseMap::sizeHint() const { return {kColumns * 14 + kGap * (kColumns - 1), heightForWidth(kColumns * 14 + kGap * (kColumns - 1))}; }

void UniverseMap::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const Palette p = current();
    const double cw = (width() - kGap * (kColumns - 1)) / double(kColumns);
    const double ch = std::min(cw, (height() - kGap * (kRows - 1)) / double(kRows));
    const double top = (height() - (ch * kRows + kGap * (kRows - 1))) / 2;
    for (int c = 0; c < 512; ++c) {
        const int column = c % kColumns, row = c / kColumns;
        const QRectF cell(column * (cw + kGap), top + row * (ch + kGap), cw, ch);
        QColor color = palette().color(QPalette::Light);
        if (m_clashes[std::size_t(c)]) color = p.bad;
        else if (m_owners[std::size_t(c)] >= 0) color = QColor::fromHsv((m_owners[std::size_t(c)] * 67) % 360, 160, 230);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(cell, 2, 2);
        if (m_highlight >= 0 && m_owners[std::size_t(c)] == m_highlight) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(p.text, 1));
            painter.drawRoundedRect(cell.adjusted(0.5, 0.5, -0.5, -0.5), 2, 2);
        }
    }
}

} // namespace pxs
