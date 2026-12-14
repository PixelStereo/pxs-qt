// The interactions of this layer and pxs-core's, field by field (pxs/InteractionCore.h)
#include <pxs/InteractionCore.h>

#include <pxs/Convert.h>

#include <QJsonDocument>

namespace pxs::interaction {

using pxs::convert::fromUtf8;
using pxs::convert::toUtf8;

// The same numbers on both sides: a change on one side breaks the build here, never a file
static_assert(int(ParamInfo::Type::Float) == int(core::Info::Type::Float) && int(ParamInfo::Type::Int) == int(core::Info::Type::Int) &&
              int(ParamInfo::Type::Bool) == int(core::Info::Type::Bool) && int(ParamInfo::Type::Choice) == int(core::Info::Type::Choice) &&
              int(ParamInfo::Type::Text) == int(core::Info::Type::Text) && int(ParamInfo::Type::Trigger) == int(core::Info::Type::Trigger));
static_assert(int(ParamInfo::Read) == int(core::Info::Read) && int(ParamInfo::Write) == int(core::Info::Write));
static_assert(onset::kBands == core::onset::kBands && onset::kHistory == core::onset::kHistory && onset::kHop == core::onset::kHop);

// ---- the levels, the flux, a declaration

core::OnsetFlux toCore(const OnsetFlux &f)
{
    core::OnsetFlux c;
    c.newest = f.newest;
    c.rate = f.rate;
    c.flux = f.flux;
    return c;
}

core::Info toCore(const ParamInfo &info)
{
    core::Info c;
    c.type = core::Info::Type(int(info.type));
    c.access = info.access;
    c.min = info.min;
    c.max = info.max;
    c.step = info.step;
    for (const QString &k : info.choices) c.choices.push_back(toUtf8(k));
    c.colorComponent = info.colorComponent;
    c.pointComponent = info.pointComponent;
    return c;
}

QVariant toVariant(const pxs::core::Value &v)
{
    if (v.isNil()) return {};
    if (const bool *b = v.get<bool>()) return *b;
    if (const std::string *s = v.get<std::string>()) return fromUtf8(*s);
    return v.number().value_or(0);
}

} // namespace pxs::interaction
