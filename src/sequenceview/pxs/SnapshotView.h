#pragma once

#include <QWidget>
#include <functional>
#include <optional>
#include <vector>

class QDialog;
class QTableWidget;

namespace pxs::sequenceview {

struct ValueDifference {
    QString label;
    std::optional<QString> first, second;
};

QTableWidget *differenceTable(const QString &first, const QString &second,
                              const std::vector<ValueDifference> &rows, QWidget *parent = nullptr);
QDialog *showDifference(const QString &first, const QString &second,
                        const std::vector<ValueDifference> &rows, QWidget *parent = nullptr);

struct RecallStatus {
    QString name;
    double elapsed = 0, total = 0;
    bool running = false;
};

class RecallProgressBar : public QWidget {
public:
    using Read = std::function<RecallStatus()>;
    explicit RecallProgressBar(Read read, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {100, 5}; }
    QSize minimumSizeHint() const override { return {10, 5}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    void poll();
    Read m_read;
    double m_fraction = 0;
    bool m_running = false;
};

} // namespace pxs::sequenceview
