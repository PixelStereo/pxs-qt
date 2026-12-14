#include "TimelineTree.h"
#include "Interactions.h"

#include <pxs/core/tree/parameter.h>
#include <pxs/core/device/device.h>
#include <QJsonDocument>
#include <cmath>
#include <limits>
#include <map>

namespace pxs::timeline {
using namespace pxs::interaction;
namespace {
using core::Value;
using core::tree::Parameter;

using Read = std::function<const pxs::core::animation::Track *()>;
using Write = std::function<void(pxs::core::animation::Track)>;

void declareFields(core::tree::Tree &tree, const std::string &path, const pxs::core::animation::Track &layout,
                   const Read &read, const Write &write)
{
    const auto parameter = [&](const std::string &relative, const char *label, Parameter::Type type,
                               std::function<Value(const pxs::core::animation::Track &)> get,
                               std::function<void(pxs::core::animation::Track &, const Value &)> set = {},
                               std::function<void(Parameter &)> configure = {}) {
        auto field = std::make_unique<Parameter>(relative.substr(relative.rfind('/') + 1), label, type);
        if (!set) field->readOnly();
        if (type == Parameter::Type::Float) {
            const double limit = std::numeric_limits<double>::max();
            field->range(-1e6, 1e6).limits(-limit, limit);
            if (set) field->byDefault(get(layout));
        }
        if (relative.rfind("target/", 0) == 0 || relative == "curve/keys" || relative == "filters/definition")
            field->presetValue(false);
        if (configure) configure(*field);
        field->bind([read, get] {
            const auto *track = read();
            return track ? get(*track) : Value();
        }, [read, write, set](const Value &value) {
            const auto *track = read();
            if (!track || !set) return;
            auto edited = *track;
            set(edited, value);
            write(std::move(edited));
        });
        tree.add(path + "/" + relative, std::move(field));
    };
    const auto numeric = [&](const std::string &relative, const char *name, double pxs::core::timeline::Oscillator::*member,
                             std::function<void(Parameter &)> configure = {}) {
        parameter(relative, name, Parameter::Type::Float, [member](const pxs::core::animation::Track &track) { return Value(track.oscillator.*member); },
                         [member](pxs::core::animation::Track &track, const Value &value) { track.oscillator.*member = value.number().value_or(track.oscillator.*member); }, configure);
    };
    parameter("enabled", "Enabled", Parameter::Type::Bool, [](const auto &t) { return Value(t.enabled); },
              [](auto &t, const Value &v) { t.enabled = v.truthy(); });
    parameter("target/address", "Target address", Parameter::Type::Text, [](const auto &t) { return Value(t.path); },
              [](auto &t, const Value &v) { t.path = v.text(); });
    parameter("target/device-id", "Target device ID", Parameter::Type::Text,
              [](const auto &t) { return Value(std::to_string(t.holder)); },
              [](auto &t, const Value &v) {
                  bool ok = false;
                  const auto id = QString::fromStdString(v.text()).toULongLong(&ok);
                  if (ok) t.holder = id;
              });
    // Between the keys: "interpolate" (the curve), "steps" (the last key reached) or "events" (each key applied once)
    static const char *const kModes[] = {"interpolate", "steps", "events"};
    parameter("curve/mode", "Between the keys", Parameter::Type::Text, [](const auto &t) { return Value(std::string(kModes[int(t.mode)])); },
              [](auto &t, const Value &v) {
                  for (int m = 0; m < 3; ++m)
                      if (v.text() == kModes[m]) t.mode = pxs::core::animation::Mode(m);
              });
    parameter("curve/unit-scale", "0–1 curve scale", Parameter::Type::Bool, [](const auto &t) { return Value(t.unitCurve); },
              [](auto &t, const Value &v) { t.unitCurve = v.truthy(); });
    parameter("curve/keys", "Curve keys (JSON)", Parameter::Type::Text, [](const auto &t) {
        const QJsonObject data = trackToJson(t);
        return Value(QJsonDocument(data.value("keys").toArray()).toJson(QJsonDocument::Compact).toStdString());
    }, [](auto &t, const Value &v) {
        const auto keys = QJsonDocument::fromJson(QByteArray::fromStdString(v.text()));
        if (!keys.isArray()) return;
        QJsonObject data = trackToJson(t);
        data["keys"] = keys.array();
        const auto axes = t.axes;
        if (const auto parsed = trackFromJson(data, 36000)) t = *parsed;
        if (t.isPoint()) t.axes = axes;
    });
    std::set<std::string> points;
    for (size_t index = 0; index < layout.keys.size(); ++index) {
        const auto stem = "curve/points/" + claimSegment("point", points);
        const auto keyField = [&](const std::string &name, const char *label, Parameter::Type type,
                                  std::function<Value(const pxs::core::timeline::Key &)> get,
                                  std::function<void(pxs::core::timeline::Key &, const Value &)> set,
                                  std::function<void(Parameter &)> configure = {}) {
            parameter(stem + "/" + name, label, type, [index, get](const auto &t) {
                return index < t.keys.size() ? get(t.keys[index]) : Value();
            }, [index, set](auto &t, const Value &v) {
                if (index < t.keys.size()) set(t.keys[index], v);
            }, configure);
        };
        const auto keyNumber = [&](const std::string &name, const char *label, double pxs::core::timeline::Key::*member,
                                   std::function<void(Parameter &)> configure = {}) {
            keyField(name, label, Parameter::Type::Float, [member](const pxs::core::timeline::Key &key) { return Value(key.*member); },
                     [member](pxs::core::timeline::Key &key, const Value &v) { key.*member = v.number().value_or(key.*member); }, configure);
        };
        keyNumber("time", "Time", &pxs::core::timeline::Key::t, [](Parameter &p) { p.range(0, 36000).unit("time.second"); });
        if (layout.color) {
            const std::array<std::string, 3> channels{"red", "green", "blue"};
            for (size_t c = 0; c < channels.size(); ++c)
                keyField(channels[c], channels[c].c_str(), Parameter::Type::Float,
                         [c](const pxs::core::timeline::Key &key) { return Value(key.rgb[c]); },
                         [c](pxs::core::timeline::Key &key, const Value &v) { key.rgb[c] = v.number().value_or(key.rgb[c]); },
                         [](Parameter &p) { p.range(0, 1); });
        } else {
            keyNumber("value", "Value", &pxs::core::timeline::Key::v);
        }
        if (layout.mode != pxs::core::animation::Mode::Interpolated) continue;
        const std::map<std::string, int> modes{
            {"linear", 0}, {"ease-in", 1}, {"ease-out", 2}, {"ease-in-out", 3},
            {"cubic-in", 4}, {"cubic-out", 5}, {"bezier", pxs::core::timeline::kBezier}, {"hold", pxs::core::timeline::kHold}};
        keyField("easing", "Easing", Parameter::Type::Choice, [modes](const pxs::core::timeline::Key &key) {
            for (const auto &[name, value] : modes) if (value == key.curve) return Value(name);
            return Value("linear");
        }, [modes](pxs::core::timeline::Key &key, const Value &v) {
            if (const auto it = modes.find(v.text()); it != modes.end()) key.curve = it->second;
        }, [modes, color = layout.color](Parameter &p) {
            std::vector<std::string> choices;
            for (const auto &[name, value] : modes) if (!color || value != pxs::core::timeline::kBezier) choices.push_back(name);
            p.choices(std::move(choices));
        });
        if (index == 0)
            keyField("current", "Use current value", Parameter::Type::Bool,
                     [](const pxs::core::timeline::Key &key) { return Value(key.isCurrentValue); },
                     [](pxs::core::timeline::Key &key, const Value &v) { key.isCurrentValue = v.truthy(); });
        if (!layout.color) {
            keyNumber("bezier/in-time", "In time", &pxs::core::timeline::Key::inDt);
            keyNumber("bezier/in-value", "In value", &pxs::core::timeline::Key::inDv);
            keyNumber("bezier/out-time", "Out time", &pxs::core::timeline::Key::outDt);
            keyNumber("bezier/out-value", "Out value", &pxs::core::timeline::Key::outDv);
        }
    }
    parameter("oscillator/enabled", "Oscillator", Parameter::Type::Bool, [](const auto &t) { return Value(t.oscillating); },
              [](auto &t, const Value &v) { t.oscillating = v.truthy(); });
    const auto waves = waveKeys();
    parameter("oscillator/wave", "Wave", Parameter::Type::Text, [waves](const auto &t) {
        return Value(waves.value(int(t.oscillator.wave)).toStdString());
    }, [waves](auto &t, const Value &v) {
        const auto index = waves.indexOf(QString::fromStdString(v.text()));
        if (index >= 0) t.oscillator.wave = pxs::core::timeline::Wave(index);
    });
    numeric("oscillator/period", "Period", &pxs::core::timeline::Oscillator::period, [](Parameter &p) { p.range(0.01, 36000).unit("time.second"); });
    numeric("oscillator/phase", "Phase", &pxs::core::timeline::Oscillator::phase, [](Parameter &p) { p.range(0, 1); });
    numeric("oscillator/center", "Center", &pxs::core::timeline::Oscillator::center);
    numeric("oscillator/amplitude", "Amplitude", &pxs::core::timeline::Oscillator::amplitude);
    parameter("oscillator/seed", "Random seed", Parameter::Type::Text, [](const auto &t) { return Value(std::to_string(t.oscillator.seed)); },
              [](auto &t, const Value &v) {
                  bool ok = false;
                  const auto seed = QString::fromStdString(v.text()).toUInt(&ok);
                  if (ok) t.oscillator.seed = seed;
              });

    parameter("filters/definition", "Filter chain (JSON)", Parameter::Type::Text, [](const auto &t) {
        return Value(QJsonDocument(interactionFiltersToJson(t.filters)).toJson(QJsonDocument::Compact).toStdString());
    }, [](auto &t, const Value &v) {
        const auto filters = QJsonDocument::fromJson(QByteArray::fromStdString(v.text()));
        if (filters.isArray()) t.filters = interactionFiltersFromJson({{"filters", filters.array()}});
    });
    std::set<std::string> filters{"definition"};
    for (size_t i = 0; i < layout.filters.size(); ++i) {
        const auto &configured = layout.filters[i];
        const auto stem = "filters/" + claimSegment(interactionStageName(configured).toStdString(), filters);
        tree.add(path + "/" + stem).label = interactionStageName(configured).toStdString();
        const auto filter = [i](const pxs::core::animation::Track &t) { return i < t.filters.size() ? t.filters[i] : pxs::core::interaction::Stage{}; };
        const auto change = [i](pxs::core::animation::Track &t, const auto &edit) {
            if (i < t.filters.size()) edit(t.filters[i]);
        };
        parameter(stem + "/type", "Filter type", Parameter::Type::Text,
                  [filter](const auto &t) { return Value(interactionFilterKey(filter(t).kind).toStdString()); });
        parameter(stem + "/enabled", "Enabled", Parameter::Type::Bool,
                  [filter](const auto &t) { return Value(filter(t).enabled); },
                  [change](auto &t, const auto &v) { change(t, [&v](auto &f) { f.enabled = v.truthy(); }); });
        if (configured.kind == InteractionFilter::Math) {
            parameter(stem + "/operator", "Operator", Parameter::Type::Choice,
                      [filter](const auto &t) { return Value(pxs::core::filter::key(filter(t).op)); },
                      [change](auto &t, const auto &v) {
                          change(t, [&v](auto &f) { f.op = pxs::core::filter::mathOpFromKey(v.text()).value_or(f.op); });
                      }, [](Parameter &p) {
                          std::vector<std::string> choices;
                          for (int op = 0; op < kMathOpCount; ++op) choices.emplace_back(pxs::core::filter::key(MathOp(op)));
                          p.choices(std::move(choices));
                      });
        }
        for (int field = 0; field < kFilterSettingCount; ++field) {
            const auto setting = interactionFilterSetting(configured.kind, field);
            if (setting.name.isEmpty()) continue;
            const auto name = setting.name.toStdString();
            parameter(stem + "/" + core::device::namespaceSegment(name), name.c_str(), Parameter::Type::Float,
                      [filter, field](const auto &t) { return Value(filter(t).value(field)); },
                      [change, field](auto &t, const auto &v) {
                          change(t, [field, &v](auto &f) { f.value(field) = v.number().value_or(f.value(field)); });
                      });
        }
    }
    for (size_t axis = 0; axis < layout.axes.size(); ++axis) {
        declareFields(tree, path + (axis == 0 ? "/x" : "/y"), layout.axes[axis],
            [read, axis]() -> const pxs::core::animation::Track * {
                const auto *track = read();
                return track && axis < track->axes.size() ? &track->axes[axis] : nullptr;
            }, [read, write, axis](pxs::core::animation::Track edited) {
                const auto *track = read();
                if (!track || axis >= track->axes.size()) return;
                auto parent = *track;
                parent.axes[axis] = std::move(edited);
                write(std::move(parent));
            });
    }
}

bool sameFields(const pxs::core::animation::Track &a, const pxs::core::animation::Track &b)
{
    if (a.slug != b.slug || a.name != b.name || a.holder != b.holder || a.path != b.path || a.axes.size() != b.axes.size() ||
        a.keys.size() != b.keys.size() || a.color != b.color || a.mode != b.mode || a.filters.size() != b.filters.size())
        return false;
    for (size_t i = 0; i < a.filters.size(); ++i)
        if (a.filters[i].kind != b.filters[i].kind || interactionStageName(a.filters[i]) != interactionStageName(b.filters[i])) return false;
    for (size_t i = 0; i < a.axes.size(); ++i)
        if (!sameFields(a.axes[i], b.axes[i])) return false;
    return true;
}
}

std::string claimSegment(std::string_view label, std::set<std::string> &used)
{
    const auto base = core::device::namespaceSegment(label);
    std::string segment = base;
    std::string suffix = "a";
    while (!used.insert(segment).second) {
        segment = base + "-" + suffix;
        auto pos = suffix.find_last_not_of('z');
        if (pos == std::string::npos) suffix.assign(suffix.size() + 1, 'a');
        else { ++suffix[pos]; suffix.replace(pos + 1, std::string::npos, suffix.size() - pos - 1, 'a'); }
    }
    return segment;
}

void nameTracks(pxs::core::animation::Animation &animation, const std::set<std::string> &reserved)
{
    std::set<std::string> addresses;
    std::set<std::string> names;
    for (auto &track : animation.tracks) {
        if (!track.slug.empty() && (core::device::namespaceSegment(track.slug) != track.slug || !addresses.insert(track.slug).second))
            track.slug.clear();
        auto name = QString::fromStdString(track.name).simplified();
        if (name.isEmpty()) {
            name = QString::fromStdString(track.path).section(QLatin1Char('/'), -1).trimmed();
            name.replace(QLatin1Char('-'), QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' '));
            if (!name.isEmpty()) name[0] = name[0].toUpper();
        }
        if (name.isEmpty()) name = QStringLiteral("Track");
        name = name.left(32).trimmed();
        const auto base = core::device::namespaceSegment(name.toStdString());
        const auto unique = claimSegment(base, names);
        if (unique != base) name += QStringLiteral(" ") + QString::fromStdString(unique.substr(base.size() + 1)).toUpper();
        track.name = name.toStdString();
    }
    addresses.insert(reserved.begin(), reserved.end());
    for (auto &track : animation.tracks)
        if (track.slug.empty()) track.slug = claimSegment(track.name, addresses);
}

std::vector<std::string> declareTrackTree(core::tree::Tree &tree, const std::string &path,
    const pxs::core::animation::Animation &layout, const std::function<const pxs::core::animation::Animation *()> &read,
    const std::function<void(size_t, pxs::core::animation::Track)> &write,
    const std::function<double(size_t)> &output)
{
    tree.add(path).label = "Tracks";
    std::vector<std::string> paths;
    for (size_t i = 0; i < layout.tracks.size(); ++i) {
        auto trackPath = path + "/" + layout.tracks[i].slug;
        tree.add(trackPath).label = layout.tracks[i].name;
        declareFields(tree, trackPath, layout.tracks[i], [read, i]() -> const pxs::core::animation::Track * {
            const auto *animation = read();
            return animation && i < animation->tracks.size() ? &animation->tracks[i] : nullptr;
        }, [write, i](pxs::core::animation::Track track) { write(i, std::move(track)); });
        auto meter = std::make_unique<Parameter>("output", "Output after filters", Parameter::Type::Float);
        meter->readOnly().range(-1e6, 1e6).transient().bind([output, i] {
            const double value = output(i);
            return std::isfinite(value) ? Value(value) : Value();
        }, {});
        paths.push_back(trackPath + "/output");
        tree.add(paths.back(), std::move(meter));
    }
    return paths;
}

bool sameTrackTree(const pxs::core::animation::Animation &left, const pxs::core::animation::Animation &right)
{
    if (left.tracks.size() != right.tracks.size()) return false;
    for (size_t i = 0; i < left.tracks.size(); ++i)
        if (!sameFields(left.tracks[i], right.tracks[i])) return false;
    return true;
}
}
