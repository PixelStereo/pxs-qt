#pragma once
// Hit detection (onsets): the start of a sound event, a kick or a snare, as a clean trigger with a velocity.
//
// Two halves, so that each interaction can listen to its own frequency region without the audio thread knowing it:
//  * OnsetAnalysis, in the audio thread: a short spectrum (1024 samples, a hop of 256: 5 ms) of the sound, its power in 24
//    logarithmic bands, compressed to dB-like units; per band the *flux* of each hop, the rise since the one before
//    (half-wave rectified: a fall is not an attack). It publishes the flux of the last hops, no more.
//  * pxs-core's onset detector, in the interaction: sums the flux of the bands of its region, learns its own
//    mean and spread over about a second and a half, and picks the peaks that stand out (an adaptive threshold set by its
//    sensitivity), no closer than a minimum gap, with a velocity relative to the hardest hits it has heard.
// The result is a pulse of a few milliseconds' hold at the hit's velocity, 0 otherwise: the trigger that an Envelope filter
// (Interactions.h) turns into a flash, a pulse, an impact.
//
// Spectral flux is the classical onset function (Masri 1996, Dixon 2006, Bello et al. 2005). This is a small
// implementation of it, not a binding: no dependency.

#include "Published.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>

namespace pxs {

namespace onset {
inline constexpr int kWindow = 1024, kHop = 256, kBins = kWindow / 2 + 1, kBands = 24, kHistory = 32;
inline constexpr float kLowHz = 30, kHighHz = 18000;
// The edges of band b (0..kBands), logarithmic
inline float bandEdge(int b) { return kLowHz * std::pow(kHighHz / kLowHz, float(b) / kBands); }
// The overlap of [lo, hi] Hz with each band, 0..1 (the part of the band the region covers, on the log scale)
inline std::array<float, kBands> selection(float lo, float hi)
{
    std::array<float, kBands> w{};
    if (!std::isfinite(lo) || !std::isfinite(hi) || hi <= lo) return w;
    for (int b = 0; b < kBands; ++b) {
        const float a = bandEdge(b), z = bandEdge(b + 1);
        const float overlap = std::min(hi, z) - std::max(lo, a);
        if (overlap <= 0) continue;
        // On the log scale: the share of the band's width
        w[size_t(b)] = std::clamp(std::log(std::min(hi, z) / std::max(lo, a)) / std::log(z / a), 0.f, 1.f);
    }
    return w;
}
} // namespace onset

// The flux of the last hops, per band. flux[seq % kHistory] is hop `seq`; `newest` is the last one made (0: none)
struct OnsetFlux {
    uint64_t newest = 0;
    int rate = 48000;
    std::array<std::array<float, onset::kBands>, onset::kHistory> flux{};
    double hopSeconds() const { return rate > 0 ? double(onset::kHop) / rate : 0.0; }
};

class OnsetAnalysis
{
public:
    OnsetAnalysis()
    {
        constexpr double pi = 3.14159265358979323846;
        for (int n = 0; n < onset::kWindow; ++n) m_window[size_t(n)] = float(.5 - .5 * std::cos(2 * pi * n / onset::kWindow));
        for (int n = 0; n < onset::kWindow / 2; ++n) m_twiddle[size_t(n)] = std::polar(1.f, float(-2 * pi * n / onset::kWindow));
    }
    OnsetFlux read() const { return m_published.read(); }
    void reset()
    {
        for (auto &c : m_ring) c.fill(0);
        m_write = m_filled = m_hop = 0;
        m_previous.fill(0);
        m_havePrevious = false;
        m_seq = 0;
        m_history = OnsetFlux{};
        m_history.rate = m_rate;
        m_published.publish(m_history);
    }
    // Audio thread: no allocation, no lock
    void process(const float *stereo, int frames, int rate)
    {
        if (!stereo || frames <= 0 || rate <= 0) return;
        if (m_rate != rate) {
            m_rate = rate;
            reset();
        }
        for (int i = 0; i < frames; ++i) {
            for (int c = 0; c < 2; ++c) {
                const float x = stereo[2 * i + c];
                m_ring[size_t(c)][size_t(m_write)] = std::isfinite(x) ? x : 0.f;
            }
            m_write = (m_write + 1) % onset::kWindow;
            m_filled = std::min(m_filled + 1, onset::kWindow);
            if (++m_hop >= onset::kHop && m_filled == onset::kWindow) {
                m_hop = 0;
                hop();
            }
        }
    }

private:
    void fft(std::array<std::complex<float>, onset::kWindow> &x) const
    {
        constexpr int n = onset::kWindow;
        for (int i = 1, j = 0; i < n; ++i) {
            int bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap(x[size_t(i)], x[size_t(j)]);
        }
        for (int length = 2; length <= n; length <<= 1)
            for (int base = 0; base < n; base += length)
                for (int j = 0; j < length / 2; ++j) {
                    const auto a = x[size_t(base + j)], b = x[size_t(base + j + length / 2)] * m_twiddle[size_t(j * n / length)];
                    x[size_t(base + j)] = a + b;
                    x[size_t(base + j + length / 2)] = a - b;
                }
    }
    void hop()
    {
        std::array<float, onset::kBins> power{};
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < onset::kWindow; ++i)
                m_fft[size_t(i)] = {m_ring[size_t(c)][size_t((m_write + i) % onset::kWindow)] * m_window[size_t(i)], 0.f};
            fft(m_fft);
            for (int k = 1; k < onset::kBins; ++k) power[size_t(k)] += std::norm(m_fft[size_t(k)]) / (onset::kWindow * onset::kWindow * .375f);
        }
        // The band's amplitude (RMS of the two channels), the bins weighted by their share of the band (a narrow low band
        // gets the fractional share of a bin: no jump as the sound moves between two)
        const float step = float(m_rate) / onset::kWindow;
        std::array<float, onset::kBands> level{}, flux{};
        for (int b = 0; b < onset::kBands; ++b) {
            const float lo = onset::bandEdge(b), hi = onset::bandEdge(b + 1);
            const int first = std::clamp(int(std::floor(lo / step)) - 1, 1, onset::kBins - 1);
            const int last = std::clamp(int(std::ceil(hi / step)) + 1, 1, onset::kBins - 1);
            double sum = 0, weights = 0;
            for (int k = first; k <= last; ++k) {
                const float left = (float(k) - .5f) * step, right = (float(k) + .5f) * step;
                const float w = std::clamp((std::min(hi, right) - std::max(lo, left)) / step, 0.f, 1.f);
                sum += power[size_t(k)] * w;
                weights += w;
            }
            // Mean power of what the band covers, as an amplitude, in a log scale that turns -60 dBFS into ~0.7 and
            // full scale into ~6.9: a hit is a few units, the noise of a quiet room a tenth
            const float amplitude = std::sqrt(float(weights > 0 ? sum / weights : 0.0) / 2.f);
            level[size_t(b)] = std::log1p(1000.f * amplitude);
        }
        for (int b = 0; b < onset::kBands; ++b) flux[size_t(b)] = m_havePrevious ? std::max(0.f, level[size_t(b)] - m_previous[size_t(b)]) : 0.f;
        m_previous = level;
        m_havePrevious = true;
        ++m_seq;
        m_history.newest = m_seq;
        m_history.rate = m_rate;
        m_history.flux[size_t(m_seq % onset::kHistory)] = flux;
        m_published.publish(m_history);
    }
    std::array<float, onset::kWindow> m_window{};
    std::array<std::array<float, onset::kWindow>, 2> m_ring{};
    std::array<std::complex<float>, onset::kWindow> m_fft{};
    std::array<std::complex<float>, onset::kWindow / 2> m_twiddle{};
    std::array<float, onset::kBands> m_previous{};
    bool m_havePrevious = false;
    int m_rate = 48000, m_write = 0, m_filled = 0, m_hop = 0;
    uint64_t m_seq = 0;
    OnsetFlux m_history;
    Published<OnsetFlux> m_published;
};

} // namespace pxs
