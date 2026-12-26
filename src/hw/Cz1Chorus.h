// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstdint>

namespace cz1 {

// Authentic 1986 3-Phase Dual-Rate Stereo BBD Chorus Circuit:
// - Dual Three-Phase Triangle LFOs (0.54 Hz slow + 6.1 Hz fast mixed 10:1 via 18k/180k resistors, 120-deg phases)
// - Three VCO-clocked BBD delay lines (33.3 kHz .. 55.6 kHz clock -> ~4.6 ms .. 7.7 ms delay)
// - BBD1 -> Left, BBD2 -> Center (L+R via 39k), BBD3 -> Right + 14 kHz BBD reconstruction LPF.
class Cz1Chorus {
public:
    static constexpr int kBufSize = 4096; // covers > 20 ms up to 192 kHz

    Cz1Chorus();

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    // Process one stereo frame in-place or from center + hard-panned stereo buses.
    // `centerIn` is routed through the 3-phase BBD chorus when `chorusEnabled` is true (depth 0..1).
    void processSample(float centerIn, float directL, float directR,
                       bool chorusEnabled, float depth01,
                       float& outL, float& outR) noexcept;

private:
    static float triangle120(double phase01) noexcept;
    float readDelayCubic(float delaySamples) const noexcept;

    double sampleRate_ = 48000.0;
    double slowInc_ = 0.54 / 48000.0;
    double fastInc_ = 6.10 / 48000.0;
    double slowPhase_ = 0.0;
    double fastPhase_ = 0.0;

    std::array<float, kBufSize> buf_{};
    int writePos_ = 0;

    float preLp_ = 0.0f;
    float postLp_[3]{0.0f, 0.0f, 0.0f};
    float lpCoeff_ = 0.5f;
};

} // namespace cz1
