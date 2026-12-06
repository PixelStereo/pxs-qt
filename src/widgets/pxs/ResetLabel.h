#pragma once

#include <QLabel>
#include <functional>

namespace pxs
{
// The name of a parameter: a click brings the parameter back to its default (the name is underlined, in the link colour, under the
// pointer). Without a reset it is a plain label. The way every parameter of the toolkit's views is named.
class ResetLabel : public QLabel
{
public:
    explicit ResetLabel(const QString& text, std::function<void()> reset = {}, QWidget* parent = nullptr);
    void setReset(std::function<void()> reset);

protected:
    void mousePressEvent(QMouseEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    void underline(bool on);
    std::function<void()> m_reset;
};
}
