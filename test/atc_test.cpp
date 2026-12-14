// The ATC outputs without their libraries: the two of them are offered, and say why they send nothing.
#include <pxs/devicemanager/AtcOutputs.h>

#include <QGuiApplication>
#include <cstdio>

static int failures = 0;
#define CHECK(cond)                                                                                      \
    do {                                                                                                 \
        if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++failures; } \
    } while (0)

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    pxs::av::LoadOptions nowhere;
    nowhere.searchSystem = false;
    const auto outputs = pxs::devicemanager::atcOutputs(nowhere);
    CHECK(outputs.size() == 2);
    CHECK(outputs.at(0).label == QStringLiteral("ATC · NDI") && outputs.at(1).label == QStringLiteral("ATC · OMT"));
    for (const auto &extra : outputs) {
        const auto output = extra.make(QStringLiteral("Test"), [] { return pxs::core::timecode::TcReading{}; });
        CHECK(output && !output->status().isEmpty() && !output->status().contains(QStringLiteral("source")));
    }
    return failures ? 1 : 0;
}
