#pragma once
// How fast a control answers the hand: Shift is ten times faster, with Alt ten times slower. pxs-core's rule (pxs::ui::Modifiers), the
// same for every control that is not one of its own.
#include <Qt>

namespace pxs {

inline double speed(Qt::KeyboardModifiers keys)
{
    return !keys.testFlag(Qt::ShiftModifier) ? 1. : keys.testFlag(Qt::AltModifier) ? .1 : 10.;
}

} // namespace pxs
