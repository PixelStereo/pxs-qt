#pragma once
// What the parameters of an application are is pxs-core's (pxs::core::tree::Parameter, one implementation for every application):
// there is no Qt face of it. The declaration copied out of a holder is core's ParamInfo, with UTF-8 text; convert to QString
// (pxs::convert) where it is shown, and the other way where the user types it.

#include <pxs/Convert.h>
#include <pxs/core/tree/parameter.h>

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <functional>

namespace pxs {

// What a parameter is, copied out of its holder (the interface works on these: a layer's parameters may be made again
// when its source or its effects change): pxs-core's, with UTF-8 text; convert to QString where it is shown
using ParamInfo = pxs::core::tree::ParamInfo;

} // namespace pxs
