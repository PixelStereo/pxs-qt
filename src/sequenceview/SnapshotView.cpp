#include <pxs/SnapshotView.h>
#include <pxs/Theme.h>

#include <QDialog>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace pxs::sequenceview {

QTableWidget *differenceTable(const QString &first, const QString &second,
                              const std::vector<ValueDifference> &rows, QWidget *parent)
{
    auto *table = new QTableWidget(int(rows.size()), 3, parent);
    table->setObjectName(QStringLiteral("comparisonTable"));
    table->setHorizontalHeaderLabels({QObject::tr("Value"), first, second});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    table->setColumnWidth(0, 260);
    int index = 0;
    for (const auto &row : rows) {
        table->setItem(index, 0, new QTableWidgetItem(row.label));
        table->setItem(index, 1, new QTableWidgetItem(row.first.value_or(QStringLiteral("—"))));
        table->setItem(index, 2, new QTableWidgetItem(row.second.value_or(QStringLiteral("—"))));
        ++index;
    }
    return table;
}

QDialog *showDifference(const QString &first, const QString &second,
                        const std::vector<ValueDifference> &rows, QWidget *parent)
{
    auto *dialog = new QDialog(parent);
    dialog->setObjectName(QStringLiteral("comparisonDialog"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("%1  ↔  %2").arg(first, second));
    auto *layout = new QVBoxLayout(dialog);
    auto *summary = new QLabel(rows.empty() ? QObject::tr("No difference in the values.")
        : QObject::tr("%1 value(s) differ. A dash: the value is not in it.").arg(rows.size()));
    summary->setObjectName(QStringLiteral("comparisonSummary"));
    layout->addWidget(summary);
    layout->addWidget(differenceTable(first, second, rows, dialog), 1);
    dialog->resize(640, 420);
    dialog->show();
    return dialog;
}

RecallProgressBar::RecallProgressBar(Read read, QWidget *parent) : QWidget(parent), m_read(std::move(read))
{
    setFixedHeight(5);
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &RecallProgressBar::poll);
    timer->start(33);
}

void RecallProgressBar::poll()
{
    if (!isVisible()) return;
    const auto status = m_read();
    const double total = std::max(0.0, status.total);
    const double elapsed = std::clamp(status.elapsed, 0.0, total);
    const double fraction = status.name.isEmpty() ? 0 : total > 0 ? elapsed / total : 1;
    const auto label = status.name.isEmpty() ? QString() : tr("%1 — %2 / %3 s")
        .arg(status.name).arg(elapsed, 0, 'f', 1).arg(total, 0, 'f', 1);
    if (label != toolTip()) setToolTip(label);
    if (std::abs(fraction - m_fraction) < 1e-4 && status.running == m_running) return;
    m_fraction = fraction;
    m_running = status.running;
    update();
}

void RecallProgressBar::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto palette = current();
    painter.fillRect(rect(), palette.alternate);
    if (m_fraction > 0)
        painter.fillRect(QRectF(0, 0, width() * m_fraction, height()), m_running ? palette.live : alpha(palette.live, 90));
}

} // namespace pxs::sequenceview
