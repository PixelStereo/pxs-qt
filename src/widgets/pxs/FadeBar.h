#pragma once

#include <QProgressBar>

namespace pxs {

// All times in seconds. The initial delay is part of the total travel.
class FadeBar final : public QProgressBar {
public:
    explicit FadeBar(QWidget *parent = nullptr);
    void setProgress(double elapsed, double delay, double duration);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    double m_elapsed = 0, m_delay = 0, m_duration = 0;
};

} // namespace pxs
