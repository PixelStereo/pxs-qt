#include "pxs/TimingHistogram.h"

#include <QJsonDocument>

namespace pxs {

QJsonObject TimingHistogram::json() const
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(core::sequence::TimingHistogram::json())).object();
}

} // namespace pxs
