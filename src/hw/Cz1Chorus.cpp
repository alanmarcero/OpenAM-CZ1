// SPDX-License-Identifier: MPL-2.0
#include "hw/Cz1Chorus.h"

#include <algorithm>
#include <cmath>

namespace cz1 {

Cz1Chorus::Cz1Chorus() {
    prepare(48000.0);
}

void Cz1Chorus::prepare(double sampleRate) noexcept {
    sampleRate_ = std::max(8000.0, sampleRate);
    slowInc_ = 0.54 / sampleRate_;
    fastInc_ = 6.10 / sampleRate_;
    // 13.5 kHz 1-pole BBD anti-aliasing / clock-filter LPF
    const double cutoff = std::min(13500.0, sampleRate_ * 0.42);
    lpCoeff_ = static_cast<float>(1.0 - std::exp(-6.283185307179586 * cutoff / sampleRate_));
    reset();
}

void Cz1Chorus::reset() noexcept {
    buf_.fill(0.0f);
    writePos_ = 0;
    slowPhase_ = 0.0;
    fastPhase_ = 0.0;
    preLp_ = 0.0f;
    postLp_[0] = postLp_[1] = postLp_[2] = 0.0f;
}

float Cz1Chorus::triangle120(double phase01) noexcept {
    double p = phase01 - std::floor(phase01);
    return static_cast<float>(p < 0.5 ? (p * 4.0 - 1.0) : (3.0 - p * 4.0));
}

float Cz1Chorus::readDelayCubic(float delaySamples) const noexcept {
    const float maxDel = static_cast<float>(kBufSize - 4);
    const float d = std::clamp(delaySamples, 1.0f, maxDel);
    float rPos = static_cast<float>(writePos_) - d;
    while (rPos < 0.0f)
        rPos += static_cast<float>(kBufSize);

    const int i1 = static_cast<int>(rPos) & (kBufSize - 1);
    const float frac = rPos - std::floor(rPos);
    const int i0 = (i1 - 1) & (kBufSize - 1);
    const int i2 = (i1 + 1) & (kBufSize - 1);
    const int i3 = (i1 + 2) & (kBufSize - 1);

    const float y0 = buf_[static_cast<size_t>(i0)];
    const float y1 = buf_[static_cast<size_t>(i1)];
    const float y2 = buf_[static_cast<size_t>(i2)];
    const float y3 = buf_[static_cast<size_t>(i3)];

    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * frac + c2) * frac + c1) * frac + c0;
}

void Cz1Chorus::processSample(float centerIn, float directL, float directR,
                              bool chorusEnabled, float depth01,
                              float& outL, float& outR) noexcept {
    preLp_ += lpCoeff_ * (centerIn - preLp_);
    buf_[static_cast<size_t>(writePos_)] = preLp_;

    slowPhase_ += slowInc_;
    if (slowPhase_ >= 1.0) slowPhase_ -= 1.0;
    fastPhase_ += fastInc_;
    if (fastPhase_ >= 1.0) fastPhase_ -= 1.0;

    if (!chorusEnabled || depth01 <= 0.001f) {
        writePos_ = (writePos_ + 1) & (kBufSize - 1);
        outL = directL + centerIn;
        outR = directR + centerIn;
        return;
    }

    // 512-stage BBD clocked 33.3 kHz .. 55.6 kHz -> center delay 6.15 ms, +/- 1.55 ms sweep
    const float baseMs = 6.15f;
    const float modMs  = 1.55f * std::clamp(depth01, 0.0f, 1.5f);
    const float srMs   = static_cast<float>(sampleRate_ * 0.001);

    float taps[3]{};
    for (int i = 0; i < 3; ++i) {
        const double offset = static_cast<double>(i) * (1.0 / 3.0);
        // Service manual p.45: 0.54 Hz (18k) and 6.1 Hz (180k) mixed in 10:1 ratio
        const float lfo = (10.0f / 11.0f) * triangle120(slowPhase_ + offset)
                        + (1.0f  / 11.0f) * triangle120(fastPhase_ + offset);
        const float delaySamp = (baseMs + modMs * lfo) * srMs;
        const float raw = readDelayCubic(delaySamp);
        postLp_[i] += lpCoeff_ * (raw - postLp_[i]);
        taps[i] = postLp_[i];
    }

    writePos_ = (writePos_ + 1) & (kBufSize - 1);

    // Service manual p.44 resistor summing matrix: 18k outer (BBD1 -> L, BBD3 -> R) + 39k center (BBD2 -> L & R)
    constexpr float kOuterGain  = 0.685f;
    constexpr float kCenterGain = 0.315f;
    const float wetL = kOuterGain * taps[0] + kCenterGain * taps[1];
    const float wetR = kOuterGain * taps[2] + kCenterGain * taps[1];

    const float mix = std::clamp(depth01, 0.0f, 1.0f);
    const float cL = centerIn * (1.0f - 0.45f * mix) + wetL * (0.85f * mix);
    const float cR = centerIn * (1.0f - 0.45f * mix) + wetR * (0.85f * mix);
    outL = directL + cL;
    outR = directR + cR;
}

} // namespace cz1
