// SPDX-License-Identifier: MPL-2.0
#include "ui/Cz1EnvelopeEditor.h"

#include <cmath>

namespace cz1_ui {

// ============================================================================
// Cz1StageCell
// ============================================================================
Cz1StageCell::Cz1StageCell(juce::AudioProcessorValueTreeState& apvts, bool isRate, int stageIdx)
    : apvts_(apvts), isRate_(isRate), stageIdx_(stageIdx) {
    setWantsKeyboardFocus(false);
    rebuildMeta();
}

void Cz1StageCell::rebuildMeta() {
    paramId_ = isRate_ ? cz1::ParamIds::envRateId(envIdx_, stageIdx_)
                       : cz1::ParamIds::envLevelId(envIdx_, stageIdx_);
    shortLabel_ = (isRate_ ? "R" : "L") + juce::String(stageIdx_ + 1);
    const juce::String envName = cz1::ParamIds::envDisplayName(envIdx_);
    desc_ = envName + (isRate_ ? " Stage " : " Stage ") + juce::String(stageIdx_ + 1)
          + (isRate_ ? " Rate (0=slowest .. 99=instant)" : " Level (0..99)");
    setTitle(envName + " " + shortLabel_);
    setDescription(desc_);
    setTooltip(envName + " " + shortLabel_ + ": " + desc_ + " (Drag/Scroll; Double-click reset; Right/Alt-click Lock/CC/Value)");
}

void Cz1StageCell::setEnvelopeIndex(int envIdx) {
    const int clamped = std::clamp(envIdx, 0, 5);
    if (clamped == envIdx_)
        return;
    endGesture();
    envIdx_ = clamped;
    rebuildMeta();
    repaint();
}

void Cz1StageCell::syncFromApvts(const MidiCcMapping& cc, int susStage, int endStage, juce::Colour accent) {
    const int nextVal = std::clamp(static_cast<int>(std::lround(cc.valueFor(paramId_))), 0, 99);
    const bool nextSus = (stageIdx_ == susStage && stageIdx_ < endStage);
    const bool nextEnd = (stageIdx_ == endStage);
    const bool nextPast = (stageIdx_ > endStage);
    const bool nextLock = cc.isLocked(paramId_);

    if (nextVal != value_ || nextSus != isSus_ || nextEnd != isEnd_
        || nextPast != isPastEnd_ || nextLock != locked_ || accent != accent_) {
        value_ = nextVal;
        isSus_ = nextSus;
        isEnd_ = nextEnd;
        isPastEnd_ = nextPast;
        locked_ = nextLock;
        accent_ = accent;
        repaint();
    }
}

void Cz1StageCell::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat().reduced(0.8f);
    g.setColour(Palette::kWellBg);
    g.fillRoundedRectangle(b, 2.5f);

    const float norm = static_cast<float>(value_) / 99.0f;
    const auto barArea = b.reduced(2.0f, 13.0f);
    if (norm > 0.005f) {
        const float fh = barArea.getHeight() * norm;
        const juce::Colour fillCol = isPastEnd_ ? Palette::kInkMuted.withAlpha(0.22f)
                                                : accent_.withAlpha(0.28f);
        g.setColour(fillCol);
        g.fillRect(barArea.getX(), barArea.getBottom() - fh, barArea.getWidth(), fh);
    }

    juce::Colour border = Palette::kCardBorder;
    if (locked_)       border = Palette::kResoAmber;
    else if (isEnd_)   border = Palette::kCoral;
    else if (isSus_)   border = Palette::kOchre;
    else if (hovered_) border = accent_;
    g.setColour(border);
    g.drawRoundedRectangle(b, 2.5f, (isSus_ || isEnd_ || hovered_) ? 1.2f : 0.8f);

    // Top stage header (e.g. R1 / L1 + SUS/END micro tag)
    g.setColour(isPastEnd_ ? Palette::kInkMuted : Palette::kInkLabel);
    g.setFont(Cz1Fonts::instance().condensedBold(8.8f));
    juce::String hdr = shortLabel_;
    if (!isRate_ && isSus_) hdr << " S";
    else if (!isRate_ && isEnd_) hdr << " E";
    g.drawText(hdr, juce::Rectangle<float>(b.getX() + 2.0f, b.getY() + 1.0f, b.getWidth() - 4.0f, 10.5f),
               juce::Justification::centred, false);

    // Bottom numeric value 0..99
    g.setColour(isPastEnd_ ? Palette::kInkMuted : (hovered_ ? accent_ : Palette::kInkBright));
    g.setFont(Cz1Fonts::instance().mono(10.0f));
    g.drawText(juce::String(value_),
               juce::Rectangle<float>(b.getX(), b.getBottom() - 13.0f, b.getWidth(), 12.0f),
               juce::Justification::centred, false);
}

void Cz1StageCell::mouseEnter(const juce::MouseEvent&) {
    hovered_ = true;
    if (onHover) onHover(paramId_, desc_);
    repaint();
}
void Cz1StageCell::mouseExit(const juce::MouseEvent&) {
    hovered_ = false;
    if (onHoverExit) onHoverExit();
    repaint();
}
void Cz1StageCell::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
        if (onContextMenu)
            onContextMenu(paramId_, *this);
        return;
    }
    if (!e.mods.isLeftButtonDown() || locked_)
        return;
    if (auto* p = apvts_.getParameter(paramId_)) {
        if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getDefaultValue());
            p->endChangeGesture();
            if (onUndo) onUndo(paramId_);
            return;
        }
        dragging_ = true;
        lastY_ = e.position.y;
        accumNorm_ = p->getValue();
        p->beginChangeGesture();
    }
}
void Cz1StageCell::mouseDrag(const juce::MouseEvent& e) {
    if (!dragging_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
        return;
    auto* p = apvts_.getParameter(paramId_);
    if (p == nullptr)
        return;
    const float fine = e.mods.isShiftDown() ? 0.22f : 1.0f;
    const float dy = lastY_ - e.position.y;
    lastY_ = e.position.y;
    accumNorm_ = std::clamp(accumNorm_ + (dy / 95.0f) * fine, 0.0f, 1.0f);
    p->setValueNotifyingHost(accumNorm_);
    if (onHover) onHover(paramId_, desc_);
}
void Cz1StageCell::mouseUp(const juce::MouseEvent& e) {
    if (!dragging_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
        return;
    const bool was = dragging_;
    endGesture();
    if (was && onUndo)
        onUndo(paramId_);
}
void Cz1StageCell::mouseDoubleClick(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || locked_)
        return;
    if (auto* p = apvts_.getParameter(paramId_)) {
        p->beginChangeGesture();
        p->setValueNotifyingHost(p->getDefaultValue());
        p->endChangeGesture();
        if (onUndo) onUndo(paramId_);
    }
}
void Cz1StageCell::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) {
    if (!scrollEnabled_ || locked_ || w.deltaY == 0.0f)
        return;
    if (auto* p = apvts_.getParameter(paramId_)) {
        const int delta = (w.deltaY > 0.0f) ? (e.mods.isShiftDown() ? 1 : 3) : (e.mods.isShiftDown() ? -1 : -3);
        const int next = std::clamp(value_ + delta, 0, 99);
        p->beginChangeGesture();
        p->setValueNotifyingHost(std::clamp(p->convertTo0to1(static_cast<float>(next)), 0.0f, 1.0f));
        p->endChangeGesture();
        if (onUndo) onUndo(paramId_);
    }
}
void Cz1StageCell::endGesture() {
    if (!dragging_)
        return;
    dragging_ = false;
    if (auto* p = apvts_.getParameter(paramId_))
        p->endChangeGesture();
}

// ============================================================================
// Cz1EnvelopeCanvas
// ============================================================================
Cz1EnvelopeCanvas::Cz1EnvelopeCanvas(juce::AudioProcessorValueTreeState& apvts)
    : apvts_(apvts) {
    setTitle("Interactive 8-Stage Envelope Graph");
    setDescription("Drag any of the 8 stage nodes horizontally for Rate and vertically for Level; click SUS or END badges");
    setWantsKeyboardFocus(false);
}

void Cz1EnvelopeCanvas::setEnvelopeIndex(int envIdx) {
    endNodeGesture();
    envIdx_ = std::clamp(envIdx, 0, 5);
    repaint();
}

void Cz1EnvelopeCanvas::updateFromSnapshot(const cz1_plugin::UiSnapshot& snap) {
    patch_ = snap.patch;
    livePlayStage_ = snap.activeEnvStage[static_cast<size_t>(std::clamp(envIdx_, 0, 5))];
    repaint();
}

const cz1::Cz1Env8& Cz1EnvelopeCanvas::envForIndex(int idx) const noexcept {
    switch (std::clamp(idx, 0, 5)) {
        case 0: return patch_.line1.dcoEnv;
        case 1: return patch_.line1.dcwEnv;
        case 2: return patch_.line1.dcaEnv;
        case 3: return patch_.line2.dcoEnv;
        case 4: return patch_.line2.dcwEnv;
        default: return patch_.line2.dcaEnv;
    }
}

juce::Rectangle<float> Cz1EnvelopeCanvas::plotBounds() const noexcept {
    return getLocalBounds().toFloat().reduced(18.0f, 18.0f).withTrimmedTop(6.0f);
}

std::array<Cz1EnvelopeCanvas::NodeGeom, 8> Cz1EnvelopeCanvas::computeNodes(
    juce::Rectangle<float> plot, const cz1::Cz1Env8& env) const noexcept {
    std::array<NodeGeom, 8> out{};
    // Monotonic visual stage widths derived from (99 - rate): fast rates = tight attack, slow rates = wide slope
    std::array<float, 8> weights{};
    float sumW = 0.0f;
    for (int s = 0; s < 8; ++s) {
        const float slow = 1.0f - (static_cast<float>(std::min<uint8_t>(env.rate[static_cast<size_t>(s)], 99u)) / 99.0f);
        weights[static_cast<size_t>(s)] = 0.24f + slow * 0.96f;
        sumW += weights[static_cast<size_t>(s)];
    }

    float curX = plot.getX();
    for (int s = 0; s < 8; ++s) {
        const float span = (weights[static_cast<size_t>(s)] / std::max(0.1f, sumW)) * plot.getWidth();
        const float nx = curX + span;
        const float lvNorm = static_cast<float>(std::min<uint8_t>(env.level[static_cast<size_t>(s)], 99u)) / 99.0f;
        const float ny = plot.getBottom() - lvNorm * plot.getHeight();

        auto& ng = out[static_cast<size_t>(s)];
        ng.prevX = curX;
        ng.spanW = span;
        ng.pt    = { nx, ny };
        ng.susBadge = { nx - 14.0f, plot.getY() - 17.5f, 13.0f, 11.5f };
        ng.endBadge = { (s < 7 ? nx + 1.0f : nx - 2.5f), plot.getY() - 17.5f, 13.0f, 11.5f };
        curX = nx;
    }
    return out;
}

int Cz1EnvelopeCanvas::hitTestNode(juce::Point<float> pos, const std::array<NodeGeom, 8>& nodes) const noexcept {
    int best = -1;
    float bestDist = 13.5f;
    for (int s = 0; s < 8; ++s) {
        const float d = pos.getDistanceFrom(nodes[static_cast<size_t>(s)].pt);
        if (d <= bestDist) {
            bestDist = d;
            best = s;
        }
    }
    return best;
}

juce::String Cz1EnvelopeCanvas::getTooltip() {
    const auto& env = envForIndex(envIdx_);
    const juce::String name = cz1::ParamIds::envDisplayName(envIdx_);
    if (hoveredNode_ >= 0 && hoveredNode_ < 8) {
        juce::String tag;
        if (hoveredNode_ == env.sustainStep && hoveredNode_ < env.endStep) tag << " [SUS]";
        if (hoveredNode_ == env.endStep) tag << " [END]";
        return name + " Stage " + juce::String(hoveredNode_ + 1) + tag
             + ": Rate=" + juce::String(env.rate[static_cast<size_t>(hoveredNode_)])
             + ", Level=" + juce::String(env.level[static_cast<size_t>(hoveredNode_)])
             + " (Drag X=Rate, Y=Level; Shift-click=SUS; Cmd/Ctrl-click=END; Right/Alt-click=Lock/CC)";
    }
    return name + " 8-Stage Envelope Graph: Drag nodes 1-8 to sculpt Rate & Level, or click S/E badges above any stage";
}

void Cz1EnvelopeCanvas::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff0b0f0c));
    g.fillRoundedRectangle(b, 3.5f);
    g.setColour(juce::Colour(0xff233123));
    g.drawRoundedRectangle(b.reduced(0.5f), 3.5f, 1.0f);

    const auto plot = plotBounds();

    // Precision horizontal & vertical phosphor grid lines
    g.setColour(juce::Colour(0x188de85a));
    for (int i = 0; i <= 4; ++i) {
        const float y = plot.getY() + (static_cast<float>(i) / 4.0f) * plot.getHeight();
        g.drawHorizontalLine(static_cast<int>(std::lround(y)), plot.getX(), plot.getRight());
    }
    for (int i = 0; i <= 8; ++i) {
        const float x = plot.getX() + (static_cast<float>(i) / 8.0f) * plot.getWidth();
        g.drawVerticalLine(static_cast<int>(std::lround(x)), plot.getY(), plot.getBottom());
    }

    // Ghost background curves for the other two envelopes on the active Line
    const int baseLineEnv = (envIdx_ < 3) ? 0 : 3;
    for (int sib = baseLineEnv; sib < baseLineEnv + 3; ++sib) {
        if (sib == envIdx_)
            continue;
        const auto& sEnv = envForIndex(sib);
        const auto sNodes = computeNodes(plot, sEnv);
        const int sEnd = std::clamp<int>(sEnv.endStep, 0, 7);
        juce::Path gp;
        gp.startNewSubPath(plot.getX(), plot.getBottom());
        for (int s = 0; s <= sEnd; ++s)
            gp.lineTo(sNodes[static_cast<size_t>(s)].pt);
        const juce::Colour ghostCol = (sib % 3 == 2) ? Palette::kInkBright.withAlpha(0.16f)
                                                     : Palette::kResoAmber.withAlpha(0.18f);
        g.setColour(ghostCol);
        g.strokePath(gp, juce::PathStrokeType(1.1f));
    }

    // Active envelope curve & draggable nodes
    const auto& env = envForIndex(envIdx_);
    const auto nodes = computeNodes(plot, env);
    const int endStep = std::clamp<int>(env.endStep, 0, 7);
    const int susStep = (env.sustainStep >= 0 && env.sustainStep < endStep) ? int(env.sustainStep) : -1;
    const juce::Colour mainCol = (envIdx_ < 3) ? Palette::kLine1Lime : Palette::kLine2Cyan;

    // Active contour fill & stroke (0..endStep)
    {
        juce::Path fillPath, linePath;
        fillPath.startNewSubPath(plot.getX(), plot.getBottom());
        linePath.startNewSubPath(plot.getX(), plot.getBottom());
        for (int s = 0; s <= endStep; ++s) {
            fillPath.lineTo(nodes[static_cast<size_t>(s)].pt);
            linePath.lineTo(nodes[static_cast<size_t>(s)].pt);
        }
        fillPath.lineTo(nodes[static_cast<size_t>(endStep)].pt.x, plot.getBottom());
        fillPath.closeSubPath();

        juce::ColourGradient fg(mainCol.withAlpha(0.24f), plot.getX(), plot.getY(),
                                mainCol.withAlpha(0.03f), plot.getX(), plot.getBottom(), false);
        g.setGradientFill(fg);
        g.fillPath(fillPath);

        g.setColour(mainCol.withAlpha(0.25f));
        g.strokePath(linePath, juce::PathStrokeType(3.8f));
        g.setColour(mainCol);
        g.strokePath(linePath, juce::PathStrokeType(1.8f));
    }

    // Inactive tail contour (endStep+1..7)
    if (endStep < 7) {
        juce::Path tail;
        tail.startNewSubPath(nodes[static_cast<size_t>(endStep)].pt);
        for (int s = endStep + 1; s < 8; ++s)
            tail.lineTo(nodes[static_cast<size_t>(s)].pt);
        g.setColour(Palette::kInkMuted.withAlpha(0.32f));
        g.strokePath(tail, juce::PathStrokeType(1.1f));
    }

    // Sustain & End vertical guide lines
    if (susStep >= 0) {
        const float sx = nodes[static_cast<size_t>(susStep)].pt.x;
        const float dash[2] = { 3.0f, 3.0f };
        g.setColour(Palette::kOchre.withAlpha(0.85f));
        g.drawDashedLine(juce::Line<float>(sx, plot.getY(), sx, plot.getBottom()), dash, 2, 1.2f);
    }
    {
        const float ex = nodes[static_cast<size_t>(endStep)].pt.x;
        g.setColour(Palette::kCoral.withAlpha(0.75f));
        g.drawLine(ex, plot.getY(), ex, plot.getBottom(), 1.1f);
    }

    // Clickable S (Sustain) / E (End) micro-badges along top rail + 8 glowing stage nodes
    g.setFont(Cz1Fonts::instance().condensedBold(8.2f));
    for (int s = 0; s < 8; ++s) {
        const auto& ng = nodes[static_cast<size_t>(s)];
        const bool isSus = (s == susStep);
        const bool isEnd = (s == endStep);
        const bool active = (s <= endStep);
        const bool hot = (s == hoveredNode_ || s == draggingNode_);
        const bool playing = (s == livePlayStage_);

        // Top clickable S / E badges
        if (s < 7) {
            g.setColour(isSus ? Palette::kOchre : juce::Colour(0xff1b221b));
            g.fillRoundedRectangle(ng.susBadge, 2.0f);
            g.setColour(isSus ? juce::Colour(0xff12100a) : Palette::kInkMuted);
            g.drawText("S", ng.susBadge, juce::Justification::centred, false);
        }
        g.setColour(isEnd ? Palette::kCoral : juce::Colour(0xff1b221b));
        g.fillRoundedRectangle(ng.endBadge, 2.0f);
        g.setColour(isEnd ? Palette::kInkBright : Palette::kInkMuted);
        g.drawText("E", ng.endBadge, juce::Justification::centred, false);

        // Node circle
        const float r = hot ? 6.2f : (playing ? 6.0f : (active ? 5.0f : 3.8f));
        const juce::Rectangle<float> nr(ng.pt.x - r, ng.pt.y - r, r * 2.0f, r * 2.0f);
        juce::Colour nodeCol = active ? mainCol : Palette::kInkMuted.withAlpha(0.55f);
        if (isEnd) nodeCol = Palette::kCoral;
        else if (isSus) nodeCol = Palette::kOchre;

        if (hot || playing) {
            g.setColour(nodeCol.withAlpha(0.35f));
            g.fillEllipse(nr.expanded(3.2f));
        }
        g.setColour(juce::Colour(0xff0b0f0c));
        g.fillEllipse(nr.expanded(1.0f));
        g.setColour(nodeCol);
        g.fillEllipse(nr);

        // Stage number label
        g.setColour(active ? Palette::kInkBright.withAlpha(0.85f) : Palette::kInkMuted.withAlpha(0.5f));
        g.setFont(Cz1Fonts::instance().mono(8.0f));
        const float lblY = (ng.pt.y > plot.getY() + 14.0f) ? (ng.pt.y - 14.0f) : (ng.pt.y + 6.0f);
        g.drawText(juce::String(s + 1), juce::Rectangle<float>(ng.pt.x - 8.0f, lblY, 16.0f, 10.0f),
                   juce::Justification::centred, false);
    }
}

void Cz1EnvelopeCanvas::toggleSustainOnStage(int stage) {
    const auto& env = envForIndex(envIdx_);
    if (stage < 0 || stage >= 7)
        return;
    // Ensure END is at least stage + 1 so sustain stage is valid
    if (stage >= int(env.endStep))
        setEndOnStage(std::min(7, stage + 1));

    const int nextChoiceIdx = (env.sustainStep == stage) ? 0 : (stage + 1); // 0=Off, 1..8=Stage 1..8
    const juce::String susId = cz1::ParamIds::envSusId(envIdx_);
    if (auto* p = apvts_.getParameter(susId)) {
        p->beginChangeGesture();
        p->setValueNotifyingHost(std::clamp(p->convertTo0to1(static_cast<float>(nextChoiceIdx)), 0.0f, 1.0f));
        p->endChangeGesture();
        if (onUndo) onUndo(susId);
    }
}

void Cz1EnvelopeCanvas::setEndOnStage(int stage) {
    const int clamped = std::clamp(stage, 0, 7);
    const juce::String endId = cz1::ParamIds::envEndId(envIdx_);
    if (auto* p = apvts_.getParameter(endId)) {
        p->beginChangeGesture();
        p->setValueNotifyingHost(std::clamp(p->convertTo0to1(static_cast<float>(clamped)), 0.0f, 1.0f));
        p->endChangeGesture();
    }
    // If sustain was >= new endStep, move or clear sustain cleanly
    const auto& env = envForIndex(envIdx_);
    if (env.sustainStep >= clamped) {
        const juce::String susId = cz1::ParamIds::envSusId(envIdx_);
        if (auto* sp = apvts_.getParameter(susId)) {
            const int fallback = (clamped > 0) ? clamped : 0; // clamped corresponds to Stage (clamped) = index clamped-1
            sp->beginChangeGesture();
            sp->setValueNotifyingHost(std::clamp(sp->convertTo0to1(static_cast<float>(fallback)), 0.0f, 1.0f));
            sp->endChangeGesture();
        }
    }
    if (onUndo) onUndo(endId);
}

void Cz1EnvelopeCanvas::mouseMove(const juce::MouseEvent& e) {
    const auto plot = plotBounds();
    const auto nodes = computeNodes(plot, envForIndex(envIdx_));
    const int hit = hitTestNode(e.position, nodes);
    if (hit != hoveredNode_) {
        hoveredNode_ = hit;
        if (hit >= 0 && onHover)
            onHover(cz1::ParamIds::envLevelId(envIdx_, hit), getTooltip());
        repaint();
    }
}

void Cz1EnvelopeCanvas::mouseExit(const juce::MouseEvent&) {
    if (hoveredNode_ != -1) {
        hoveredNode_ = -1;
        if (onHoverExit) onHoverExit();
        repaint();
    }
}

void Cz1EnvelopeCanvas::mouseDown(const juce::MouseEvent& e) {
    const auto plot = plotBounds();
    const auto& env = envForIndex(envIdx_);
    const auto nodes = computeNodes(plot, env);

    // Check clickable S / E badges along top rail first (left-click only)
    if (!e.mods.isPopupMenu() && !e.mods.isAltDown() && e.mods.isLeftButtonDown()) {
        for (int s = 0; s < 8; ++s) {
            if (s < 7 && nodes[static_cast<size_t>(s)].susBadge.expanded(1.5f).contains(e.position)) {
                toggleSustainOnStage(s);
                return;
            }
            if (nodes[static_cast<size_t>(s)].endBadge.expanded(1.5f).contains(e.position)) {
                setEndOnStage(s);
                return;
            }
        }
    }

    const int hit = hitTestNode(e.position, nodes);
    if (hit < 0)
        return;

    if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
        if (onGroupContextMenu) {
            onGroupContextMenu({
                cz1::ParamIds::envRateId(envIdx_, hit),
                cz1::ParamIds::envLevelId(envIdx_, hit)
            }, *this);
        }
        return;
    }

    if (!e.mods.isLeftButtonDown())
        return;

    if (e.mods.isShiftDown()) {
        toggleSustainOnStage(hit);
        return;
    }
    if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
        setEndOnStage(hit);
        return;
    }

    // Automatically extend END if user grabs an inactive tail node
    if (hit > int(env.endStep))
        setEndOnStage(hit);

    draggingNode_   = hit;
    dragStartPos_   = e.position;
    dragStartRate_  = env.rate[static_cast<size_t>(hit)];
    dragStartLevel_ = env.level[static_cast<size_t>(hit)];

    auto* rp = apvts_.getParameter(cz1::ParamIds::envRateId(envIdx_, hit));
    auto* lp = apvts_.getParameter(cz1::ParamIds::envLevelId(envIdx_, hit));
    if (rp && lp) {
        gestureOpen_ = true;
        rp->beginChangeGesture();
        lp->beginChangeGesture();
    }
}

void Cz1EnvelopeCanvas::mouseDrag(const juce::MouseEvent& e) {
    if (draggingNode_ < 0 || !gestureOpen_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
        return;
    const auto plot = plotBounds();

    // Y -> Level directly mapped to plot vertical bounds
    const float yNorm = std::clamp((plot.getBottom() - e.position.y) / std::max(20.0f, plot.getHeight()), 0.0f, 1.0f);
    const int newLevel = std::clamp(static_cast<int>(std::lround(yNorm * 99.0f)), 0, 99);

    // X delta -> Rate (dragging left increases speed/Rate; dragging right widens duration / lowers Rate)
    const float dx = e.position.x - dragStartPos_.x;
    const int newRate = std::clamp(dragStartRate_ - static_cast<int>(std::lround(dx * 0.85f)), 0, 99);

    const juce::String rId = cz1::ParamIds::envRateId(envIdx_, draggingNode_);
    const juce::String lId = cz1::ParamIds::envLevelId(envIdx_, draggingNode_);
    if (auto* rp = apvts_.getParameter(rId))
        rp->setValueNotifyingHost(std::clamp(rp->convertTo0to1(static_cast<float>(newRate)), 0.0f, 1.0f));
    if (auto* lp = apvts_.getParameter(lId))
        lp->setValueNotifyingHost(std::clamp(lp->convertTo0to1(static_cast<float>(newLevel)), 0.0f, 1.0f));

    if (onHover)
        onHover(lId, getTooltip());
}

void Cz1EnvelopeCanvas::mouseUp(const juce::MouseEvent& e) {
    if (!gestureOpen_ || (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()))
        return;
    const int node = draggingNode_;
    const bool was = gestureOpen_;
    endNodeGesture();
    if (was && node >= 0 && onUndo)
        onUndo("env_node_" + juce::String(envIdx_) + "_" + juce::String(node));
}

void Cz1EnvelopeCanvas::mouseDoubleClick(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown())
        return;
    const auto plot = plotBounds();
    const int hit = hitTestNode(e.position, computeNodes(plot, envForIndex(envIdx_)));
    if (hit < 0)
        return;
    for (const auto& pid : { cz1::ParamIds::envRateId(envIdx_, hit), cz1::ParamIds::envLevelId(envIdx_, hit) }) {
        if (auto* p = apvts_.getParameter(pid)) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getDefaultValue());
            p->endChangeGesture();
        }
    }
    if (onUndo) onUndo("env_node_reset");
}

void Cz1EnvelopeCanvas::endNodeGesture() {
    if (gestureOpen_ && draggingNode_ >= 0) {
        if (auto* rp = apvts_.getParameter(cz1::ParamIds::envRateId(envIdx_, draggingNode_)))
            rp->endChangeGesture();
        if (auto* lp = apvts_.getParameter(cz1::ParamIds::envLevelId(envIdx_, draggingNode_)))
            lp->endChangeGesture();
    }
    gestureOpen_ = false;
    draggingNode_ = -1;
}

// ============================================================================
// Cz1EnvelopeEditor
// ============================================================================
Cz1EnvelopeEditor::Cz1EnvelopeEditor(cz1_plugin::OpenAMCZ1Processor& proc, Callbacks cb)
    : proc_(proc),
      cb_(std::move(cb)),
      susChoice_(proc.apvts(), cz1::ParamIds::envSusId(1), "", "Active 8-Stage Envelope Sustain Point (Off or Stage 1-8)", false, false, Palette::kOchre),
      endChoice_(proc.apvts(), cz1::ParamIds::envEndId(1), "", "Active 8-Stage Envelope End Step (Stage 1-8)", false, false, Palette::kCoral),
      canvas_(proc.apvts()) {
    for (int i = 0; i < 6; ++i) {
        const juce::String title = cz1::ParamIds::envDisplayName(i);
        tabBtns_[static_cast<size_t>(i)] = std::make_unique<Cz1ChicletButton>(
            title, Cz1ChicletButton::Style::DarkPill,
            "Edit " + title + " 8-Stage Rate/Level Envelope");
        tabBtns_[static_cast<size_t>(i)]->onClick = [this, i]() { selectEnvelopeTab(i); };
        addAndMakeVisible(*tabBtns_[static_cast<size_t>(i)]);
    }

    for (auto* c : { &susChoice_, &endChoice_ }) {
        c->onHover = cb_.onHover;
        c->onHoverExit = cb_.onHoverExit;
        c->onContextMenu = cb_.onContextMenu;
        c->onUndo = cb_.onUndo;
        addAndMakeVisible(*c);
    }

    copyBtn_.onClick  = [this]() { proc_.copyLine1EnvelopesToLine2(); };
    resetBtn_.onClick = [this]() { proc_.resetEnvelope(selectedEnv_); };
    addAndMakeVisible(copyBtn_);
    addAndMakeVisible(resetBtn_);

    canvas_.onHover = cb_.onHover;
    canvas_.onHoverExit = cb_.onHoverExit;
    canvas_.onGroupContextMenu = cb_.onGroupContextMenu;
    canvas_.onUndo = cb_.onUndo;
    addAndMakeVisible(canvas_);

    for (int s = 0; s < 8; ++s) {
        rateCells_[static_cast<size_t>(s)]  = std::make_unique<Cz1StageCell>(proc_.apvts(), true, s);
        levelCells_[static_cast<size_t>(s)] = std::make_unique<Cz1StageCell>(proc_.apvts(), false, s);
        for (auto* cell : { rateCells_[static_cast<size_t>(s)].get(), levelCells_[static_cast<size_t>(s)].get() }) {
            cell->onHover = cb_.onHover;
            cell->onHoverExit = cb_.onHoverExit;
            cell->onContextMenu = cb_.onContextMenu;
            cell->onUndo = cb_.onUndo;
            addAndMakeVisible(*cell);
        }
    }

    selectEnvelopeTab(1); // Cold-open on DCW 1
}

void Cz1EnvelopeEditor::selectEnvelopeTab(int envIdx) {
    selectedEnv_ = std::clamp(envIdx, 0, 5);
    for (int i = 0; i < 6; ++i)
        tabBtns_[static_cast<size_t>(i)]->setLedActive(i == selectedEnv_, false);

    susChoice_.setParamId(cz1::ParamIds::envSusId(selectedEnv_));
    endChoice_.setParamId(cz1::ParamIds::envEndId(selectedEnv_));
    canvas_.setEnvelopeIndex(selectedEnv_);
    for (int s = 0; s < 8; ++s) {
        rateCells_[static_cast<size_t>(s)]->setEnvelopeIndex(selectedEnv_);
        levelCells_[static_cast<size_t>(s)]->setEnvelopeIndex(selectedEnv_);
    }
    repaint();
}

void Cz1EnvelopeEditor::setScrollWheelEnabled(bool en) {
    susChoice_.setScrollWheelEnabled(en);
    endChoice_.setScrollWheelEnabled(en);
    for (int s = 0; s < 8; ++s) {
        rateCells_[static_cast<size_t>(s)]->setScrollWheelEnabled(en);
        levelCells_[static_cast<size_t>(s)]->setScrollWheelEnabled(en);
    }
}

void Cz1EnvelopeEditor::syncFromProcessor(const cz1_plugin::UiSnapshot& snap) {
    canvas_.updateFromSnapshot(snap);
    susChoice_.syncFromApvts(proc_.midiCc());
    endChoice_.syncFromApvts(proc_.midiCc());

    const cz1::Cz1Env8* envs[6] = {
        &snap.patch.line1.dcoEnv, &snap.patch.line1.dcwEnv, &snap.patch.line1.dcaEnv,
        &snap.patch.line2.dcoEnv, &snap.patch.line2.dcwEnv, &snap.patch.line2.dcaEnv
    };
    const auto& cur = *envs[selectedEnv_];
    const juce::Colour accent = (selectedEnv_ < 3) ? Palette::kLine1Lime : Palette::kLine2Cyan;
    for (int s = 0; s < 8; ++s) {
        rateCells_[static_cast<size_t>(s)]->syncFromApvts(proc_.midiCc(), cur.sustainStep, cur.endStep, accent);
        levelCells_[static_cast<size_t>(s)]->syncFromApvts(proc_.midiCc(), cur.sustainStep, cur.endStep, accent);
    }
}

void Cz1EnvelopeEditor::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();
    juce::ColourGradient cardBg(Palette::kCardTop, b.getX(), b.getY(),
                                Palette::kCardBot, b.getX(), b.getBottom(), false);
    g.setGradientFill(cardBg);
    g.fillRoundedRectangle(b, 4.0f);
    g.setColour(Palette::kCardBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 4.0f, 1.0f);

    g.setColour(Palette::kInkMuted);
    g.setFont(Cz1Fonts::instance().condensedBold(8.8f));
    g.drawText("SUS:", 332, 8, 26, 20, juce::Justification::centredRight);
    g.drawText("END:", 428, 8, 26, 20, juce::Justification::centredRight);
}

void Cz1EnvelopeEditor::resized() {
    // Header row (y = 7..28)
    int x = 8;
    for (int i = 0; i < 6; ++i) {
        tabBtns_[static_cast<size_t>(i)]->setBounds(x, 7, 50, 21);
        x += 53;
    }

    susChoice_.setBounds(360, 7, 64, 21);
    endChoice_.setBounds(456, 7, 64, 21);
    copyBtn_.setBounds  (526, 7, 68, 21);
    resetBtn_.setBounds (598, 7, 62, 21);

    // Interactive 8-Stage Multi-Node Graph
    canvas_.setBounds(8, 33, getWidth() - 16, 180);

    // Bottom 16 Precision Readout Cells (R1..R8 & L1..L8)
    const int gridX = 8;
    const int gridW = getWidth() - 16;
    const int gap = 4;
    const int cellW = (gridW - gap * 7) / 8;
    for (int s = 0; s < 8; ++s) {
        const int cx = gridX + s * (cellW + gap);
        rateCells_[static_cast<size_t>(s)]->setBounds(cx,  218, cellW, 47);
        levelCells_[static_cast<size_t>(s)]->setBounds(cx, 269, cellW, 47);
    }
}

} // namespace cz1_ui
