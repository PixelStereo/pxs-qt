// The Qt face of pxs-core's parameter: what an application with Qt types writes and reads, and the change feed.
#include <pxs/ChangeFeed.h>
#include <pxs/Parameter.h>

#include <QCoreApplication>
#include <QJsonObject>
#include <cstdio>
#include <cstdlib>

using namespace pxs;

namespace {
int failures = 0;
void check(bool ok, const char *what)
{
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL %s\n", what);
    }
}

struct Watcher final : pxs::core::ChangeFeed::Observer {
    std::uint64_t holder = 0;
    std::string path;
    void parameterWritten(std::uint64_t h, std::string_view p) override
    {
        holder = h;
        path = p;
    }
    void layerChanged(std::uint64_t) override {}
    void addressChanged(std::string_view) override {}
};
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    using pxs::core::tree::Parameter;
    double stored = 0.5;
    Parameter p("spatial/rotation", "Spatial › Rotation (°)", Parameter::Type::Float);
    p.feed(&changeFeed());
    p.range(-180, 180).byDefault(0.0).step(1).holder(7).bind([&] { return pxs::core::Value(stored); },
                                                             [&](const pxs::core::Value &v) { stored = v.number().value_or(0.0); });

    const ParamInfo i = p.info();
    check(i.path == "spatial/rotation" && i.name() == "Rotation (°)", "path and own name");
    check(i.min == -180 && i.max == 180 && i.isNumber() && i.defaultValue.number().value_or(9) == 0.0, "range and default");

    Watcher w;
    changeFeed().observe(&w);
    check(p.setValue(pxs::core::Value(90.0)) && stored == 90.0 && p.value().number().value_or(0) == 90.0, "a value is written and read");
    check(w.holder == 7 && w.path == "spatial/rotation", "the change feed tells who wrote what");
    check(p.setValue(pxs::core::Value(500.0)) && stored == 180.0, "a value is kept within its limits");
    check(p.reset() && stored == 0.0, "a reset writes the default");
    changeFeed().ignore(&w);
    check(!changeFeed().listening(), "no observer left");

    Parameter c("blend_mode", "Blend Mode", Parameter::Type::Choice);
    std::string key = "normal";
    c.choices({"normal", "add"})
        .byDefault(pxs::core::Value("normal"))
        .bind([&] { return pxs::core::Value(key); },
              [&](const pxs::core::Value &v) { key = v.get<std::string>() ? *v.get<std::string>() : key; });
    check(c.setValue(pxs::core::Value("add")) && key == "add", "a choice takes one of its keys");
    check(!c.setValue(pxs::core::Value("nope")) && key == "add", "and no other");
    check(c.info().choices == std::vector<std::string>({"normal", "add"}), "its choices");

    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
