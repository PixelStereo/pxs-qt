#include <pxs/StepClipboard.h>

#include <QApplication>
#include <QClipboard>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>

namespace pxs::sequenceview {
namespace {
constexpr auto mimeType = "application/x-pxs-sequence-steps";
constexpr qsizetype maxBytes = 4 * 1024 * 1024;
constexpr std::size_t maxSteps = 1024;
}

bool copySteps(std::span<const core::sequence::Step> steps)
{
    if (steps.empty() || steps.size() > maxSteps) return false;
    QJsonArray rows;
    for (const auto &step : steps)
        rows.append(QJsonDocument::fromJson(QByteArray::fromStdString(core::sequence::toJson(step))).object());
    const auto bytes = QJsonDocument(QJsonObject{{"steps", rows}}).toJson(QJsonDocument::Compact);
    if (bytes.size() > maxBytes) return false;
    auto *mime = new QMimeData;
    mime->setData(mimeType, bytes);
    mime->setText(QString::fromUtf8(bytes));
    QApplication::clipboard()->setMimeData(mime);
    return true;
}

std::vector<core::sequence::Step> readSteps()
{
    const auto *mime = QApplication::clipboard()->mimeData();
    if (!mime) return {};
    const auto bytes = mime->data(mimeType);
    if (bytes.isEmpty() || bytes.size() > maxBytes) return {};
    const auto document = QJsonDocument::fromJson(bytes).object();
    const auto rows = document["steps"].toArray();
    if (std::size_t(rows.size()) > maxSteps) return {};
    std::vector<core::sequence::Step> result;
    for (const auto &row : rows) {
        if (!row.isObject()) return {};
        auto step = core::sequence::stepFromJson(QJsonDocument(row.toObject()).toJson(QJsonDocument::Compact).toStdString());
        if (!step) return {};
        result.push_back(std::move(*step));
    }
    return result;
}

} // namespace pxs::sequenceview
