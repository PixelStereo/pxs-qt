#include "TimelineInternal.h"

namespace pxs::timelineview {

QString animWaveName(pxs::core::timeline::Wave w)
{
    switch (w) {
    case pxs::core::timeline::Wave::Sine: return QStringLiteral("Sine");
    case pxs::core::timeline::Wave::Triangle: return QStringLiteral("Triangle");
    case pxs::core::timeline::Wave::Saw: return QStringLiteral("Saw");
    case pxs::core::timeline::Wave::Square: return QStringLiteral("Step (square)");
    case pxs::core::timeline::Wave::Random: return QStringLiteral("Random");
    case pxs::core::timeline::Wave::SmoothRandom: return QStringLiteral("Smooth random");
    }
    return {};
}

std::vector<ParamInfo> animationMenuParams(const pxs::core::animation::Host *host, quint64 layer)
{
    const auto colors = host->animatableColors(layer);
    const auto points = host->animatablePoints(layer);
    std::vector<ParamInfo> out;
    for (const auto &p : host->animatableParams(layer)) {
        for (const auto &color : colors)
            if (p.path == color.path + "/r") out.push_back(color);
        for (const auto &point : points)
            if (p.path == point.path + "/x") out.push_back(point);
        out.push_back(p);
    }
    return out;
}

void addParamMenu(QMenu *menu, const std::vector<ParamInfo> &params,
                  const std::function<void(QMenu *, const ParamInfo &, const QString &)> &item,
                  bool nested)
{
    const QString separator = QStringLiteral(" › ");
    QHash<QMenu *, QHash<QString, QMenu *>> submenus;
    for (const auto &p : params) {
        QMenu *into = menu;
        const QString label = pxs::convert::fromUtf8(p.label);
        const auto cut = label.lastIndexOf(separator);
        if (cut >= 0) {
            const QString category = label.left(cut);
            const auto parts = nested ? category.split(separator) : QStringList{category};
            for (const auto &part : parts) {
                auto &submenu = submenus[into][part];
                if (!submenu) submenu = into->addMenu(part);
                into = submenu;
            }
        }
        item(into, p, label.mid(cut < 0 ? 0 : cut + separator.size()));
    }
}

} // namespace pxs::timelineview
