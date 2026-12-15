#include <pxs/CurveLane.h>
#include <QApplication>
#include <chrono>
#include <iostream>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    pxs::curveview::CurveLane lane;
    pxs::core::animation::Track track;
    for (int i = 0; i < 500; ++i) track.keys.push_back({i * 0.001, double(i), 0});
    lane.setTrack(track, 1, 0, 500);
    std::cout << "cached,queries,total_us\n";
    for (bool cached : {false, true}) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 10000; ++i) {
            // Alternating the fallback forces recomputation without changing the expected extrema.
            const auto span = lane.signalSpan({0, cached ? 500.0 : 500.0 + i % 2});
            if (span.first != 0 || span.second != 499) return 1;
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        std::cout << cached << ",10000," << std::chrono::duration<double, std::micro>(elapsed).count() << '\n';
    }
}
