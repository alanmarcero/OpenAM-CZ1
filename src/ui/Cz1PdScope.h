// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "hw/Upd933.h"
#include "plugin/PluginProcessor.h"
#include "ui/Cz1Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

namespace cz1_ui {

class Cz1PdScope final : public juce::Component,
                         public juce::SettableTooltipClient {
public:
    Cz1PdScope();

    void updateFromSnapshot(const cz1_plugin::UiSnapshot& snap);
    void paint(juce::Graphics& g) override;

private:
    cz1::Cz1Patch patch_ = cz1::makeInitPatch();
    float dcw1_ = 0.75f;
    float dcw2_ = 0.70f;
    int activeVoices_ = 0;
    std::array<float, cz1::Cz1StandaloneEngine::kMaxVoices> voiceLevels_{};
    std::array<float, 256> scopeL_{};
    std::array<float, 256> scopeR_{};
};

} // namespace cz1_ui
