#pragma once
// The fields of the values that are not one number: a text, a MIDI message, a time tag, binary data. With SliderField,
// NumberBox and ColorPicker they cover every OSC type tag. Setting one never signals, and what is being dragged or typed is not overwritten.
#include <QByteArray>
#include <QPlainTextEdit>
#include <QWidget>
#include <array>

class QCheckBox;
class QDateTimeEdit;
class QLineEdit;
class QSpinBox;

namespace pxs::widgets {

// A string, on as many lines as it has: Enter sends it, Shift+Enter makes a new line. `maxLength` 1: a character, on one line
class TextField : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit TextField(int maxLength = 0, QWidget *parent = nullptr); // 0: any length
    void setValue(const QString &text);
    QString value() const { return toPlainText(); }

signals:
    void committed(const QString &text);

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    int m_maxLength;
};

// The four bytes of an OSC MIDI message: port, status, data 1, data 2, from the highest to the lowest
class MidiMessageField : public QWidget
{
    Q_OBJECT
public:
    explicit MidiMessageField(QWidget *parent = nullptr);
    void setValue(quint32 message);
    quint32 value() const;

signals:
    void edited(quint32 message);

private:
    std::array<QSpinBox *, 4> m_bytes{};
};

// An OSC time tag (NTP: seconds since 1900 in the high 32 bits, their fraction in the low ones; 1: immediately), as a date and a time.
// The 64 bits are carried in a signed integer, as OSC does
class TimeTagField : public QWidget
{
    Q_OBJECT
public:
    static constexpr qint64 kImmediately = 1;
    explicit TimeTagField(QWidget *parent = nullptr);
    void setValue(qint64 tag);
    qint64 value() const;

signals:
    void edited(qint64 tag);

private:
    QCheckBox *m_now;
    QDateTimeEdit *m_when;
};

// Binary data, written and read in hexadecimal: Enter sends what is a whole number of bytes
class BlobField : public QWidget
{
    Q_OBJECT
public:
    explicit BlobField(QWidget *parent = nullptr);
    void setValue(const QByteArray &data);
    QByteArray value() const;

signals:
    void edited(const QByteArray &data);

private:
    QLineEdit *m_hex;
};

} // namespace pxs::widgets
