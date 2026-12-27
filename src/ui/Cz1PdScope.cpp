// SPDX-License-Identifier: MPL-2.0
#include "ui/Cz1PdScope.h"

#include <cmath>

namespace cz1_ui {

namespace {

constexpr uint8_t kUserToHwWave[8] = { 0, 1, 2, 4, 5, 6, 6, 6 };
constexpr uint8_t kUserToHwWin[8]  = { 0, 0, 0, 0, 0, 1, 2, 3 };

float evalPdCosineSample(uint8_t userWave, uint8_t winWave, uint16_t pos11, uint16_t dcw10) noexcept {
    const uint8_t hwW   = kUserToHwWave[userWave & 7u];
    const uint8_t hwWin = kUserToHwWin[winWave & 7u];
    const uint16_t ph   = cz1::Upd933::distortPhase(hwW, pos11, dcw10);
    const uint16_t win  = cz1::Upd933::computeWindow(hwWin, pos11);

    // Hardware cosine table: 0.5 * (1 - cos(2*pi * ph / 2047)) in [0..1]
    const float cos01 = 0.5f * (1.0f - std::cos(6.2831853f * static_cast<float>(ph) / 2047.0f));
    const float winGain = (win == 0u) ? 1.0f : (static_cast<float>(0x800u - win) / 2048.0f);
    return (cos01 * winGain) * 2.0f - 1.0f;
}

} // namespace

Cz1PdScope::Cz1PdScope() {
    setTitle("Phase Distortion Transfer & Waveform Scope");
    setDescription("Real-time Phase Distortion d(phi) phase-warp transfer curve, dual-half-cycle waveform, and 24-voice meter");
    setTooltip("Phase Distortion Analyzer: Left shows live d(phi) phase-angle distortion & Resonance window; Right shows synthesized dual-cycle PD wave, live stereo audio, and 24-voice activity");
    setWantsKeyboardFocus(false);
}

void Cz1PdScope::updateFromSnapshot(const cz1_plugin::UiSnapshot& snap) {
    patch_        = snap.patch;
    dcw1_         = std::clamp(snap.liveDcwNorm1, 0.0f, 1.0f);
    dcw2_         = std::clamp(snap.liveDcwNorm2, 0.0f, 1.0f);
    activeVoices_ = snap.activeVoices;
    voiceLevels_  = snap.voiceLevels;
    scopeL_       = snap.scopeL;
    scopeR_       = snap.scopeR;
    repaint();
}

void Cz1PdScope::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();
    juce::ColourGradient cardBg(Palette::kCardTop, b.getX(), b.getY(),
                                Palette::kCardBot, b.getX(), b.getBottom(), false);
    g.setGradientFill(cardBg);
    g.fillRoundedRectangle(b, 4.0f);
    g.setColour(Palette::kCardBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 4.0f, 1.0f);

    // Sub-panes: Left = Phase Transfer d(phi), Middle = Dual-Cycle PD Wave + Live Scope, Right = 24-Voice Meter
    auto inner = b.reduced(8.0f, 6.0f);
    const auto voicePane = inner.removeFromRight(84.0f);
    inner.removeFromRight(6.0f);
    const auto xferPane  = inner.removeFromLeft(182.0f);
    inner.removeFromLeft(8.0f);
    const auto wavePane  = inner;

    const uint8_t ls = static_cast<uint8_t>(patch_.lineSelect & 3u);
    const bool showL1 = (ls != 1u);
    const bool showL2 = (ls == 1u || ls == 3u);
    const uint16_t dcw10_1 = static_cast<uint16_t>(std::clamp<int>(int(std::lround(dcw1_ * 980.0f)), 0, 1000));
    const uint16_t dcw10_2 = static_cast<uint16_t>(std::clamp<int>(int(std::lround(dcw2_ * 980.0f)), 0, 1000));

    // --- 1. Left Pane: Phase-Warp Transfer Curve d(phi) ---
    {
        g.setColour(Palette::kInkLabel);
        g.setFont(Cz1Fonts::instance().condensedBold(9.5f));
        g.drawText("PHASE TRANSFER  d(phi)", xferPane.withHeight(12.0f), juce::Justification::centredLeft, false);

        const auto plot = xferPane.withTrimmedTop(14.0f);
        g.setColour(juce::Colour(0xff0b0f0c));
        g.fillRoundedRectangle(plot, 3.0f);
        g.setColour(juce::Colour(0xff233123));
        g.drawRoundedRectangle(plot, 3.0f, 0.9f);

        const auto p = plot.reduced(5.0f);
        // Grid + linear 1:1 diagonal reference
        g.setColour(juce::Colour(0x1e8de85a));
        g.drawLine(p.getX(), p.getCentreY(), p.getRight(), p.getCentreY(), 0.7f);
        g.drawLine(p.getCentreX(), p.getY(), p.getCentreX(), p.getBottom(), 0.7f);
        const float dash[2] = { 3.0f, 3.0f };
        g.drawDashedLine(juce::Line<float>(p.getX(), p.getBottom(), p.getRight(), p.getY()), dash, 2, 0.8f);

        auto strokeTransfer = [&](const cz1::Cz1Line& ln, uint16_t dcw10, juce::Colour col) {
            const uint8_t hwW = kUserToHwWave[ln.wave1 & 7u];
            juce::Path curve;
            constexpr int kPts = 512;
            uint16_t prevDph = 0u;
            float prevX = p.getX();
            for (int i = 0; i <= kPts; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(kPts);
                const uint16_t pos11 = static_cast<uint16_t>(std::min<int>(2047, int(u * 2047.0f)));
                const uint16_t dph   = cz1::Upd933::distortPhase(hwW, pos11, dcw10);
                const float x = p.getX() + u * p.getWidth();
                const float y = p.getBottom() - (static_cast<float>(dph) / 2047.0f) * p.getHeight();
                if (i == 0) {
                    curve.startNewSubPath(x, y);
                } else if (static_cast<int>(dph) + 384 < static_cast<int>(prevDph)) {
                    // Cleanly terminate 2047 -> 0 phase wrap without drawing vertical flyback spikes!
                    const float remTop = static_cast<float>(2047 - prevDph);
                    const float stepSpan = std::max(1.0f, remTop + static_cast<float>(dph));
                    const float xWrap = prevX + (remTop / stepSpan) * (x - prevX);
                    curve.lineTo(xWrap, p.getY());
                    curve.startNewSubPath(xWrap, p.getBottom());
                    curve.lineTo(x, y);
                } else {
                    curve.lineTo(x, y);
                }
                prevDph = dph;
                prevX = x;
            }
            g.setColour(col.withAlpha(0.24f));
            g.strokePath(curve, juce::PathStrokeType(3.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(col);
            g.strokePath(curve, juce::PathStrokeType(1.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Resonance window overlay when wave1 or wave2 uses Resonance I/II/III
            const uint8_t winSrc = (ln.wave1 >= 5) ? ln.wave1
                                 : ((ln.wave2 >= 6 && ln.wave2 <= 8) ? static_cast<uint8_t>(ln.wave2 - 1) : 0);
            if (winSrc >= 5) {
                juce::Path winPath;
                for (int i = 0; i <= 256; ++i) {
                    const float u = static_cast<float>(i) / 256.0f;
                    const uint16_t pos11 = static_cast<uint16_t>(u * 2047.0f);
                    const uint16_t wVal  = cz1::Upd933::computeWindow(kUserToHwWin[winSrc & 7u], pos11);
                    const float gain = static_cast<float>(0x800u - wVal) / 2048.0f;
                    const float x = p.getX() + u * p.getWidth();
                    const float y = p.getBottom() - gain * p.getHeight();
                    if (i == 0) winPath.startNewSubPath(x, y); else winPath.lineTo(x, y);
                }
                g.setColour(Palette::kResoAmber.withAlpha(0.86f));
                g.strokePath(winPath, juce::PathStrokeType(1.25f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        };

        if (showL2)
            strokeTransfer(patch_.line2, dcw10_2, Palette::kLine2Cyan);
        if (showL1)
            strokeTransfer(patch_.line1, dcw10_1, Palette::kLine1Lime);
    }

    // --- 2. Center Pane: Dual-Half-Cycle PD Output Wave & Live Audio Scope ---
    {
        g.setColour(Palette::kInkLabel);
        g.setFont(Cz1Fonts::instance().condensedBold(9.5f));
        g.drawText("DUAL-CYCLE PHASE DISTORTION WAVEFORM & LIVE OUTPUT",
                   wavePane.withHeight(12.0f), juce::Justification::centredLeft, false);

        g.setColour(Palette::kLine1Lime);
        g.drawText("DCW1:" + juce::String(juce::roundToInt(dcw1_ * 99.0f)),
                   wavePane.withHeight(12.0f).withTrimmedRight(58.0f), juce::Justification::centredRight, false);
        g.setColour(Palette::kLine2Cyan);
        g.drawText("DCW2:" + juce::String(juce::roundToInt(dcw2_ * 99.0f)),
                   wavePane.withHeight(12.0f), juce::Justification::centredRight, false);

        const auto plot = wavePane.withTrimmedTop(14.0f);
        g.setColour(juce::Colour(0xff0b0f0c));
        g.fillRoundedRectangle(plot, 3.0f);
        g.setColour(juce::Colour(0xff233123));
        g.drawRoundedRectangle(plot, 3.0f, 0.9f);

        const auto p = plot.reduced(6.0f, 7.0f);
        g.setColour(juce::Colour(0x1e8de85a));
        g.drawLine(p.getX(), p.getCentreY(), p.getRight(), p.getCentreY(), 0.7f);
        g.drawLine(p.getCentreX(), p.getY(), p.getCentreX(), p.getBottom(), 0.7f);

        // Synthesized 2-cycle (Wave 1 | Wave 2) analytical PD waveform preview
        auto drawAnalyticalLine = [&](const cz1::Cz1Line& ln, uint16_t dcw10, juce::Colour col, float alphaScale) {
            const uint8_t wA = ln.wave1 & 7u;
            const uint8_t wB = (ln.wave2 >= 1 && ln.wave2 <= 8) ? static_cast<uint8_t>(ln.wave2 - 1) : wA;
            const uint8_t winWave = (wA >= 5) ? wA : ((wB >= 5) ? wB : 0u);

            juce::Path wf;
            constexpr int kPts = 512;
            for (int i = 0; i <= kPts; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(kPts);
                const bool secondCycle = (u >= 0.5f);
                const float localU = secondCycle ? ((u - 0.5f) * 2.0f) : (u * 2.0f);
                const uint16_t pos11 = static_cast<uint16_t>(std::min<int>(2047, int(localU * 2047.0f)));
                const float s = evalPdCosineSample(secondCycle ? wB : wA, winWave, pos11, dcw10);
                const float x = p.getX() + u * p.getWidth();
                const float y = p.getCentreY() - s * (p.getHeight() * 0.43f);
                if (i == 0) wf.startNewSubPath(x, y); else wf.lineTo(x, y);
            }
            g.setColour(col.withAlpha(0.22f * alphaScale));
            g.strokePath(wf, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(col.withAlpha(0.94f * alphaScale));
            g.strokePath(wf, juce::PathStrokeType(1.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        };

        if (showL2)
            drawAnalyticalLine(patch_.line2, dcw10_2, Palette::kLine2Cyan, showL1 ? 0.80f : 1.0f);
        if (showL1)
            drawAnalyticalLine(patch_.line1, dcw10_1, Palette::kLine1Lime, 1.0f);

        // Overlay live stereo audio trace if audio has energy
        float peakAudio = 0.0f;
        for (size_t i = 0; i < 256; ++i)
            peakAudio = std::max(peakAudio, std::abs(scopeL_[i]) + std::abs(scopeR_[i]));

        if (peakAudio > 0.015f) {
            juce::Path livePath;
            const float gain = std::clamp(0.85f / std::max(0.25f, peakAudio * 0.5f), 0.5f, 2.2f);
            for (size_t i = 0; i < 256; ++i) {
                const float u = static_cast<float>(i) / 255.0f;
                const float mono = std::clamp(0.5f * (scopeL_[i] + scopeR_[i]) * gain, -1.0f, 1.0f);
                const float x = p.getX() + u * p.getWidth();
                const float y = p.getCentreY() - mono * (p.getHeight() * 0.42f);
                if (i == 0) livePath.startNewSubPath(x, y); else livePath.lineTo(x, y);
            }
            g.setColour(Palette::kInkBright.withAlpha(0.45f));
            g.strokePath(livePath, juce::PathStrokeType(1.1f));
        }

        // Half-cycle labels
        g.setColour(Palette::kInkMuted.withAlpha(0.75f));
        g.setFont(Cz1Fonts::instance().mono(8.2f));
        g.drawText("WAVE 1", juce::Rectangle<float>(p.getX() + 2.0f, p.getBottom() - 10.0f, 52.0f, 10.0f),
                   juce::Justification::centredLeft, false);
        g.drawText("WAVE 2", juce::Rectangle<float>(p.getCentreX() + 4.0f, p.getBottom() - 10.0f, 52.0f, 10.0f),
                   juce::Justification::centredLeft, false);
    }

    // --- 3. Right Sub-Pane: 24-Voice Polyphonic Activity Bars (48 Oscillators, 3x8 bank grid) ---
    {
        g.setColour(Palette::kInkLabel);
        g.setFont(Cz1Fonts::instance().condensedBold(9.5f));
        g.drawText("24 VOX", voicePane.withHeight(12.0f), juce::Justification::centred, false);

        const auto meterBox = voicePane.withTrimmedTop(14.0f);
        g.setColour(juce::Colour(0xff0b0f0c));
        g.fillRoundedRectangle(meterBox, 3.0f);
        g.setColour(juce::Colour(0xff233123));
        g.drawRoundedRectangle(meterBox, 3.0f, 0.9f);

        const auto innerM = meterBox.reduced(4.0f, 5.0f);
        constexpr int kRows = 3;
        constexpr int kCols = 8;
        constexpr float kFooterH = 12.0f;
        constexpr float kRowGap = 4.0f;
        const float gridH = innerM.getHeight() - kFooterH - 2.0f;
        const float rowH = std::max(8.0f, (gridH - kRowGap * static_cast<float>(kRows - 1)) / static_cast<float>(kRows));
        const float colW = innerM.getWidth() / static_cast<float>(kCols);

        for (int row = 0; row < kRows; ++row) {
            const float ry = innerM.getY() + static_cast<float>(row) * (rowH + kRowGap);
            for (int col = 0; col < kCols; ++col) {
                const int v = row * kCols + col;
                const float x = innerM.getX() + static_cast<float>(col) * colW + 1.0f;
                const float w = std::max(3.0f, colW - 2.0f);
                const float lv = std::clamp(voiceLevels_[static_cast<size_t>(v)], 0.0f, 1.0f);

                g.setColour(juce::Colour(0xff161e16));
                g.fillRect(x, ry, w, rowH);

                if (lv > 0.01f) {
                    const float fh = rowH * lv;
                    g.setColour(col < 4 ? Palette::kLine1Lime : Palette::kLine2Cyan);
                    g.fillRect(x, ry + rowH - fh, w, fh);
                }
            }
        }

        g.setColour(Palette::kInkMuted);
        g.setFont(Cz1Fonts::instance().mono(8.0f));
        g.drawText(juce::String(activeVoices_) + "/24",
                   juce::Rectangle<float>(innerM.getX(), innerM.getBottom() - kFooterH, innerM.getWidth(), kFooterH),
                   juce::Justification::centred, false);
    }
}

} // namespace cz1_ui
