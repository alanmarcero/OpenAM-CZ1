// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "plugin/Cz1Params.h"
#include "plugin/PluginProcessor.h"
#include "ui/Cz1Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace cz1_ui {

// Precision compact 0..99 stage drag/readout cell for R1..R8 and L1..L8.
class Cz1StageCell final : public juce::Component,
                           public juce::SettableTooltipClient {
public:
    Cz1StageCell(juce::AudioProcessorValueTreeState& apvts, bool isRate, int stageIdx);
    ~Cz1StageCell() override { endGesture(); }

    HoverCallback onHover;
    std::function<void()> onHoverExit;
    ContextMenuCallback onContextMenu;
    UndoCallback onUndo;

    void setEnvelopeIndex(int envIdx);
    void setScrollWheelEnabled(bool en) noexcept { scrollEnabled_ = en; }
    void syncFromApvts(const MidiCcMapping& cc, int susStage, int endStage, juce::Colour accent);

    void paint(juce::Graphics& g) override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;

private:
    void endGesture();
    void rebuildMeta();

    juce::AudioProcessorValueTreeState& apvts_;
    bool isRate_ = true;
    int stageIdx_ = 0;
    int envIdx_ = 1;
    juce::String paramId_;
    juce::String shortLabel_;
    juce::String desc_;

    int value_ = 50;
    bool isSus_ = false;
    bool isEnd_ = false;
    bool isPastEnd_ = false;
    bool locked_ = false;
    bool hovered_ = false;
    bool dragging_ = false;
    bool scrollEnabled_ = true;
    float accumNorm_ = 0.5f;
    float lastY_ = 0.0f;
    juce::Colour accent_{Palette::kLine1Lime};
};

// Interactive multi-node 8-stage graphical envelope canvas with draggable (Rate, Level) nodes & SUS/END badges.
class Cz1EnvelopeCanvas final : public juce::Component, public juce::TooltipClient {
public:
    explicit Cz1EnvelopeCanvas(juce::AudioProcessorValueTreeState& apvts);
    ~Cz1EnvelopeCanvas() override { endNodeGesture(); }

    HoverCallback onHover;
    std::function<void()> onHoverExit;
    std::function<void(const std::vector<juce::String>& paramIds, juce::Component& anchor)> onGroupContextMenu;
    UndoCallback onUndo;

    void setEnvelopeIndex(int envIdx);
    void updateFromSnapshot(const cz1_plugin::UiSnapshot& snap);

    juce::String getTooltip() override;
    void paint(juce::Graphics& g) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;

private:
    struct NodeGeom {
        juce::Point<float> pt{};
        float prevX = 0.0f;
        float spanW = 24.0f;
        juce::Rectangle<float> susBadge{};
        juce::Rectangle<float> endBadge{};
    };

    const cz1::Cz1Env8& envForIndex(int idx) const noexcept;
    juce::Rectangle<float> plotBounds() const noexcept;
    std::array<NodeGeom, 8> computeNodes(juce::Rectangle<float> plot, const cz1::Cz1Env8& env) const noexcept;
    int hitTestNode(juce::Point<float> pos, const std::array<NodeGeom, 8>& nodes) const noexcept;
    void toggleSustainOnStage(int stage);
    void setEndOnStage(int stage);
    void endNodeGesture();

    juce::AudioProcessorValueTreeState& apvts_;
    int envIdx_ = 1; // Default: DCW 1
    cz1::Cz1Patch patch_ = cz1::makeInitPatch();
    int8_t livePlayStage_ = -1;

    int hoveredNode_ = -1;
    int draggingNode_ = -1;
    bool gestureOpen_ = false;
    juce::Point<float> dragStartPos_{};
    int dragStartRate_ = 50;
    int dragStartLevel_ = 50;
};

class Cz1EnvelopeEditor final : public juce::Component {
public:
    struct Callbacks {
        HoverCallback onHover;
        std::function<void()> onHoverExit;
        ContextMenuCallback onContextMenu;
        std::function<void(const std::vector<juce::String>& paramIds, juce::Component& anchor)> onGroupContextMenu;
        UndoCallback onUndo;
    };

    Cz1EnvelopeEditor(cz1_plugin::OpenAMCZ1Processor& proc, Callbacks cb);

    void selectEnvelopeTab(int envIdx);
    int selectedEnvelopeTab() const noexcept { return selectedEnv_; }
    void setScrollWheelEnabled(bool en);
    void syncFromProcessor(const cz1_plugin::UiSnapshot& snap);

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    cz1_plugin::OpenAMCZ1Processor& proc_;
    Callbacks cb_;
    int selectedEnv_ = 1; // Default cold-open tab: DCW 1

    std::array<std::unique_ptr<Cz1ChicletButton>, 6> tabBtns_;
    Cz1ParamChoice susChoice_;
    Cz1ParamChoice endChoice_;
    Cz1ChicletButton copyBtn_{"COPY L1>L2", Cz1ChicletButton::Style::Ochre,
                              "Copy Line 1 envelopes & waves into Line 2"};
    Cz1ChicletButton resetBtn_{"INIT ENV", Cz1ChicletButton::Style::Coral,
                               "Reset active 8-stage envelope to default contour"};

    Cz1EnvelopeCanvas canvas_;
    std::array<std::unique_ptr<Cz1StageCell>, 8> rateCells_;
    std::array<std::unique_ptr<Cz1StageCell>, 8> levelCells_;
};

} // namespace cz1_ui
