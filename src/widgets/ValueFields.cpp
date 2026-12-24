#include "pxs/ValueFields.h"

#include <pxs/Speed.h>

#include <QCheckBox>
#include <QDateTimeEdit>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTextCursor>
#include <algorithm>
#include <cmath>

namespace pxs::widgets {

XYPad::XYPad(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(80, 80);
    setCursor(Qt::CrossCursor);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("XY position"));
}

void XYPad::keyPressEvent(QKeyEvent *event)
{
    const double step = 0.01 * pxs::speed(event->modifiers());
    double x = m_x, y = m_y;
    switch (event->key()) {
    case Qt::Key_Left: x -= step; break;
    case Qt::Key_Right: x += step; break;
    case Qt::Key_Up: y += step; break;
    case Qt::Key_Down: y -= step; break;
    default: QWidget::keyPressEvent(event); return;
    }
    setPosition(x, y);
    emit moved(m_x, m_y);
}

void XYPad::setPosition(double x, double y)
{
    m_x = std::clamp(x, 0.0, 1.0);
    m_y = std::clamp(y, 0.0, 1.0);
    update();
}

QRectF XYPad::area() const { return QRectF(rect()).adjusted(7, 7, -7, -7); }

void XYPad::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(hasFocus() ? QPen(palette().color(QPalette::Text), 2) : QPen(palette().color(QPalette::Mid), 1));
    p.setBrush(palette().color(QPalette::Base));
    p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 6, 6);
    const QRectF in = area();
    const QPointF at(in.left() + m_x * in.width(), in.bottom() - m_y * in.height());
    p.drawLine(QPointF(at.x(), in.top()), QPointF(at.x(), in.bottom()));
    p.drawLine(QPointF(in.left(), at.y()), QPointF(in.right(), at.y()));
    p.setPen(Qt::NoPen);
    p.setBrush(palette().color(isEnabled() ? QPalette::Highlight : QPalette::Mid));
    p.drawEllipse(at, 6, 6);
}

void XYPad::drag(const QPointF &at)
{
    const QRectF in = area();
    setPosition((at.x() - in.left()) / in.width(), (in.bottom() - at.y()) / in.height());
    emit moved(m_x, m_y);
}

void XYPad::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) return;
    m_drag = true;
    drag(event->position());
}

void XYPad::mouseMoveEvent(QMouseEvent *event)
{
    if (m_drag) drag(event->position());
}

TextField::TextField(int maxLength, QWidget *parent) : QPlainTextEdit(parent), m_maxLength(maxLength)
{
    setTabChangesFocus(true);
    setPlaceholderText(maxLength == 1 ? tr("a character, Enter") : tr("text, Enter (Shift+Enter: new line)"));
    const int lines = maxLength == 1 ? 1 : 3;
    setFixedHeight(fontMetrics().lineSpacing() * lines + 2 * (frameWidth() + int(document()->documentMargin())) + 4);
    if (maxLength == 1) setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (maxLength > 0)
        connect(this, &QPlainTextEdit::textChanged, this, [this] {
            if (toPlainText().size() <= m_maxLength) return;
            const QSignalBlocker block(this);
            setPlainText(toPlainText().right(m_maxLength)); // what was just typed replaces what was there
            moveCursor(QTextCursor::End);
            document()->setModified(true);
        });
}

void TextField::setValue(const QString &text)
{
    if ((hasFocus() && document()->isModified()) || text == toPlainText()) return;
    const QSignalBlocker block(this);
    setPlainText(text);
    document()->setModified(false);
}

void TextField::keyPressEvent(QKeyEvent *event)
{
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && !(event->modifiers() & Qt::ShiftModifier)) {
        document()->setModified(false);
        emit committed(toPlainText());
        return;
    }
    if (m_maxLength == 1 && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) return;
    QPlainTextEdit::keyPressEvent(event);
}

MidiMessageField::MidiMessageField(QWidget *parent) : QWidget(parent)
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    const QString names[4] = {tr("port "), tr("status "), tr("data 1 "), tr("data 2 ")};
    for (int k = 0; k < 4; ++k) {
        auto *box = m_bytes[size_t(k)] = new QSpinBox;
        box->setRange(0, 255);
        box->setPrefix(names[k]);
        box->setKeyboardTracking(false);
        h->addWidget(box);
        connect(box, &QSpinBox::valueChanged, this, [this] { emit edited(value()); });
    }
}

void MidiMessageField::setValue(quint32 message)
{
    for (int k = 0; k < 4; ++k) {
        QSpinBox *box = m_bytes[size_t(k)];
        if (box->hasFocus()) continue;
        const QSignalBlocker block(box);
        box->setValue(int((message >> (24 - 8 * k)) & 255));
    }
}

quint32 MidiMessageField::value() const
{
    quint32 out = 0;
    for (const QSpinBox *box : m_bytes) out = (out << 8) | quint32(box->value());
    return out;
}

namespace {
constexpr qint64 kNtpToUnix = 2208988800LL; // seconds from 1900 to 1970
}

TimeTagField::TimeTagField(QWidget *parent) : QWidget(parent)
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    m_now = new QCheckBox(tr("Immediately"));
    m_when = new QDateTimeEdit(QDateTime::currentDateTime());
    m_when->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    m_when->setKeyboardTracking(false);
    h->addWidget(m_when, 1);
    h->addWidget(m_now);
    connect(m_now, &QCheckBox::toggled, this, [this](bool on) {
        m_when->setEnabled(!on);
        emit edited(value());
    });
    connect(m_when, &QDateTimeEdit::dateTimeChanged, this, [this] { emit edited(value()); });
}

void TimeTagField::setValue(qint64 tag)
{
    if (m_when->hasFocus()) return;
    const QSignalBlocker blockNow(m_now), blockWhen(m_when);
    const bool now = tag == kImmediately;
    m_now->setChecked(now);
    m_when->setEnabled(!now);
    if (now) return;
    const quint64 bits = quint64(tag);
    const qint64 ms = (qint64(bits >> 32) - kNtpToUnix) * 1000 + qint64(std::llround(double(bits & 0xffffffffULL) / 4294967296.0 * 1000.0));
    m_when->setDateTime(QDateTime::fromMSecsSinceEpoch(ms));
}

qint64 TimeTagField::value() const
{
    if (m_now->isChecked()) return kImmediately;
    const qint64 ms = m_when->dateTime().toMSecsSinceEpoch();
    const qint64 seconds = ms >= 0 ? ms / 1000 : (ms - 999) / 1000;
    const quint64 fraction = quint64(double(ms - seconds * 1000) / 1000.0 * 4294967296.0);
    return qint64((quint64(seconds + kNtpToUnix) << 32) | fraction);
}

BlobField::BlobField(QWidget *parent) : QWidget(parent)
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    m_hex = new QLineEdit;
    m_hex->setPlaceholderText(tr("bytes in hexadecimal (0a ff 12), Enter"));
    h->addWidget(m_hex);
    connect(m_hex, &QLineEdit::returnPressed, this, [this] {
        static const QRegularExpression bytes(QStringLiteral("^\\s*([0-9a-fA-F]{2}\\s*)*$"));
        if (!bytes.match(m_hex->text()).hasMatch()) return m_hex->selectAll();
        m_hex->setModified(false);
        emit edited(value());
    });
}

void BlobField::setValue(const QByteArray &bytes)
{
    if (m_hex->hasFocus() && m_hex->isModified()) return;
    m_hex->setText(QString::fromLatin1(bytes.toHex(' ')));
}

QByteArray BlobField::value() const { return QByteArray::fromHex(m_hex->text().toLatin1()); }

} // namespace pxs::widgets
