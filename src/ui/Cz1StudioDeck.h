// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "plugin/Cz1Params.h"
#include "plugin/PluginProcessor.h"
#include "ui/Cz1EnvelopeEditor.h"
#include "ui/Cz1PdScope.h"
#include "ui/Cz1Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include <vector>

namespace cz1_ui {

class Cz1StudioDeck final : public juce::Component {
public:
    struct Callbacks {
        HoverCallback onHover;
        std::function<void()> onHoverExit;
        ContextMenuCallback onContextMenu;
        std::function<void(const std::vector<juce::String>& paramIds, juce::Component& anchor)> onGroupContextMenu;
        UndoCallback onUndo;
    };

    Cz1StudioDeck(cz1_plugin::OpenAMCZ1Processor& proc, Callbacks cb);

    void syncFromProcessor(const cz1_plugin::UiSnapshot& snap);
    void setScrollWheelEnabled(bool en);
    void selectEnvelopeTab(int envIdx) { envEditor_.selectEnvelopeTab(envIdx); }

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    cz1_plugin::OpenAMCZ1Processor& proc_;
    Callbacks cb_;

    // Line 1 & Line 2 wave pickers
    std::unique_ptr<Cz1ParamChoice> l1Wave1_, l1Wave2_;
    std::unique_ptr<Cz1ParamChoice> l2Wave1_, l2Wave2_;

    // Line 1 (6) + Line 2 (6) + Global (9) = 21 precision knobs
    std::vector<std::unique_ptr<Cz1RotaryKnob>> l1Knobs_;
    std::vector<std::unique_ptr<Cz1RotaryKnob>> l2Knobs_;
    std::vector<std::unique_ptr<Cz1RotaryKnob>> globalKnobs_;

    // Global architecture selectors & switches
    std::unique_ptr<Cz1ParamChoice> lineSelect_, octave_, detSign_, vibWave_;
    std::unique_ptr<Cz1ParamToggle> ringToggle_, noiseToggle_, soloToggle_, chorusToggle_;

    // Right column analyzers & 8-stage envelope studio
    Cz1PdScope pdScope_;
    Cz1EnvelopeEditor envEditor_;
};

} // namespace cz1_ui
