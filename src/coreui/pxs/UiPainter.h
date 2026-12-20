#pragma once
// pxs-core::ui with Qt's painter: a widget describes itself as a DrawList, this replays it.
#include <pxs/ui/draw.h>

#include <QColor>

class QPainter;

namespace pxs {
struct Palette;
namespace coreui {

QColor toQColor(ui::Color c);
// The shared widgets' tokens from the application's palette
ui::Theme themeFrom(const Palette &palette);
// Every command, in order, with the painter's font family. The painter is left as it was found.
void paint(QPainter &painter, const ui::DrawList &list);

} // namespace coreui
} // namespace pxs
