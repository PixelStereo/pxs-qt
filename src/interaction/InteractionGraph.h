#pragma once
#include "Interactions.h"
#include <QJsonArray>
#include <vector>

namespace pxs::interaction {

// Edited off the render path. Stable node IDs identify state independently of
// layout and fan-out. Only explicit combiners may have more than one input.
struct InteractionGraph {
    enum class Kind { Source, Filter, Destination, Add, Maximum, Multiply, Minimum, Mix, Select };
    struct Node {
        quint64 id = 0;
        Kind kind = Kind::Source;
        Interaction settings;
        double mix = 0.5;
        int selectedInput = 0;
        double x = 0, y = 0;
        bool positioned = false;
        quint64 mapping = 0; // reuse the already computed scalar mapping output
    };
    struct Edge { quint64 from = 0, to = 0; int port = 0; };
    std::vector<Node> nodes;
    std::vector<Edge> edges;

    bool compile(std::vector<size_t> *order, QString *error = nullptr) const;
    QJsonObject toJson() const
    {
        QJsonArray ns, es;
        for (const auto &node : nodes)
            ns.append(QJsonObject{{"id", QString::number(node.id)}, {"kind", int(node.kind)},
                                  {"settings", node.settings.toJson()}, {"mix", node.mix}, {"selected_input", node.selectedInput}, {"x", node.x}, {"y", node.y}, {"positioned", node.positioned}, {"mapping", QString::number(node.mapping)}});
        for (const auto &edge : edges)
            es.append(QJsonObject{{"from", QString::number(edge.from)}, {"to", QString::number(edge.to)}, {"port", edge.port}});
        return {{"version", 1}, {"nodes", ns}, {"edges", es}};
    }
    static bool fromJson(const QJsonObject &json, InteractionGraph *result, QString *error = nullptr)
    {
        if (!result || json.value("version").toInt(-1) != 1 ||
            !json.value("nodes").isArray() || !json.value("edges").isArray()) {
            if (error) *error = QStringLiteral("Invalid graph document");
            return false;
        }
        InteractionGraph candidate;
        for (const auto &value : json.value("nodes").toArray()) {
            const auto object = value.toObject();
            candidate.nodes.push_back({object.value("id").toString().toULongLong(),
                Kind(object.value("kind").toInt(-1)), Interaction::fromJson(object.value("settings").toObject()),
                object.value("mix").toDouble(.5), object.value("selected_input").toInt(), object.value("x").toDouble(), object.value("y").toDouble(), object.value("positioned").toBool(), object.value("mapping").toString().toULongLong()});
        }
        for (const auto &value : json.value("edges").toArray()) {
            const auto object = value.toObject();
            candidate.edges.push_back({object.value("from").toString().toULongLong(),
                                       object.value("to").toString().toULongLong(), object.value("port").toInt()});
        }
        if (!candidate.compile(nullptr, error)) return false;
        *result = std::move(candidate);
        return true;
    }
    bool connect(quint64 from, quint64 to, QString *error = nullptr, int port = -1)
    {
        if (port < 0) {
            port = 0;
            while (std::any_of(edges.begin(), edges.end(), [&](const auto &e) { return e.to == to && e.port == port; })) ++port;
        }
        edges.push_back({from, to, port});
        if (compile(nullptr, error)) return true;
        edges.pop_back();
        return false;
    }
};

} // namespace pxs::interaction
