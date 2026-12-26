// SPDX-License-Identifier: MPL-2.0
#include "plugin/PluginEditor.h"
#include "plugin/PluginProcessor.h"
#include "sysex/Cz1Patch.h"

#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <iostream>
#include <memory>

namespace {

bool savePng(const juce::Image& img, const juce::File& file) {
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream os(file);
    if (!os.openedOk())
        return false;
    juce::PNGImageFormat png;
    return png.writeImageToStream(img, os);
}

juce::Image renderComponent(juce::Component& comp, float scale) {
    const int pw = std::max(1, static_cast<int>(std::lround(static_cast<float>(comp.getWidth()) * scale)));
    const int ph = std::max(1, static_cast<int>(std::lround(static_cast<float>(comp.getHeight()) * scale)));
    juce::Image img(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
    {
        juce::Graphics g(img);
        g.addTransform(juce::AffineTransform::scale(scale));
        comp.paintEntireComponent(g, false);
    }
    return img;
}

} // namespace

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI guiInit;

    juce::String outArg = "docs/screenshots";
    juce::String bashArg;
    for (int i = 1; i < argc; ++i) {
        const juce::String a(argv[i]);
        if (a == "--out" && i + 1 < argc)
            outArg = argv[++i];
        else if (a == "--bash-dir" && i + 1 < argc)
            bashArg = argv[++i];
    }

    const juce::File tmpDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                  .getChildFile("openam_cz1_shot_" + juce::String(juce::Random::getSystemRandom().nextInt(999999)));
    tmpDir.createDirectory();

    {
        cz1_plugin::ProcessorOptions opts;
        opts.disableLastSession = true;
        opts.isolatedDataDir = tmpDir;
        cz1_plugin::OpenAMCZ1Processor::globalDefaultOptions() = opts;

        auto proc = std::make_unique<cz1_plugin::OpenAMCZ1Processor>(opts);
        proc->prepareToPlay(48000.0, 256);

        auto editor = std::make_unique<cz1_plugin::OpenAMCZ1Editor>(*proc);
        const juce::File outDir(outArg);
        outDir.createDirectory();

        // 1. preview.png: Cold-boot Alan M Bank A slot A1 (LD 01A 3-01 Uni) with live Cmaj9 chord showcase on DCW 1
        {
            proc->selectBankPatch("cz1_alan_m_a", 0);
            const auto patchA1 = proc->readCurrentPatchFromApvts();
            const uint64_t heldLo = (1ULL << 48) | (1ULL << 52) | (1ULL << 55) | (1ULL << 59) | (1ULL << 62);
            proc->setShowcaseState(patchA1, heldLo, 0ULL, 8192, 34, 24);
            editor->selectEnvelopeTab(1); // DCW 1
            editor->syncUiNow();

            const auto img = renderComponent(*editor, 2.0f);
            if (!savePng(img, outDir.getChildFile("preview.png"))) {
                std::cerr << "[FAIL] Could not write preview.png\n";
                tmpDir.deleteRecursively();
                return 1;
            }
        }

        // 2. envelopes_pd.png: Multi-stage Resonant Trapezoid / Double-Sine patch showcasing 8-stage envelope & resonance window
        {
            proc->selectBankPatch("cz1_alan_m_a", 1); // A2: LD Adjutant (Double Sine + Saw / Reso III Trapezoid!)
            auto resoPatch = proc->readCurrentPatchFromApvts();
            // Showcase a rich 6-stage rhythmic/evolving DCW 2 contour so all multi-stage badges & slopes shine
            resoPatch.line2.dcwEnv.rate  = { 92, 54, 42, 48, 36, 40, 50, 50 };
            resoPatch.line2.dcwEnv.level = { 96, 52, 86, 64, 78,  0,  0,  0 };
            resoPatch.line2.dcwEnv.sustainStep = 3;
            resoPatch.line2.dcwEnv.endStep = 5;
            const uint64_t heldLo = (1ULL << 50) | (1ULL << 57) | (1ULL << 62);
            const uint64_t heldHi = (1ULL << (65 - 64)) | (1ULL << (69 - 64));
            proc->setShowcaseState(resoPatch, heldLo, heldHi, 9600, 62, 48);
            editor->selectEnvelopeTab(4); // DCW 2 (Resonance III Trapezoid 6-stage contour)
            editor->syncUiNow();

            const auto img = renderComponent(*editor, 2.0f);
            if (!savePng(img, outDir.getChildFile("envelopes_pd.png"))) {
                std::cerr << "[FAIL] Could not write envelopes_pd.png\n";
                tmpDir.deleteRecursively();
                return 1;
            }
        }

        if (bashArg.isNotEmpty()) {
            const juce::File bashDir(bashArg);
            bashDir.createDirectory();

            proc->selectBankPatch("cz1_alan_m_a", 0);
            const auto patchA1 = proc->readCurrentPatchFromApvts();
            const uint64_t heldLo = (1ULL << 48) | (1ULL << 52) | (1ULL << 55) | (1ULL << 59) | (1ULL << 62);
            proc->setShowcaseState(patchA1, heldLo, 0ULL, 8192, 34, 24);

            static constexpr const char* kEnvNames[6] = {
                "cz1_env_dco1_100.png", "cz1_env_dcw1_100.png", "cz1_env_dca1_100.png",
                "cz1_env_dco2_100.png", "cz1_env_dcw2_100.png", "cz1_env_dca2_100.png"
            };
            for (int eIdx = 0; eIdx < 6; ++eIdx) {
                editor->selectEnvelopeTab(eIdx);
                editor->syncUiNow();
                savePng(renderComponent(*editor, 1.5f), bashDir.getChildFile(kEnvNames[eIdx]));
            }

            // Collapsed keyboard
            editor->selectEnvelopeTab(1);
            editor->setKeybedVisible(false);
            editor->syncUiNow();
            savePng(renderComponent(*editor, 1.5f), bashDir.getChildFile("cz1_nokeys_100.png"));
            editor->setKeybedVisible(true);

            // Patch Browser overlay
            editor->openPatchBrowser();
            editor->syncUiNow();
            savePng(renderComponent(*editor, 1.5f), bashDir.getChildFile("cz1_patch_browser_100.png"));
            editor->closePatchBrowser();

            // Extended Settings across tabs
            static constexpr const char* kSetNames[6] = {
                "cz1_settings_audio_100.png", "cz1_settings_midi_100.png",
                "cz1_settings_tuning_100.png", "cz1_settings_interface_100.png",
                "cz1_settings_postfx_100.png", "cz1_settings_guide_100.png"
            };
            editor->openSettingsDialog();
            for (int t = 0; t < 6; ++t) {
                editor->setSettingsTabIndex(t);
                editor->syncUiNow();
                savePng(renderComponent(*editor, 1.5f), bashDir.getChildFile(kSetNames[t]));
            }
            editor->closeSettingsDialog();

            // 0.75x window scale
            editor->setZoomScale(0.75f);
            editor->syncUiNow();
            savePng(renderComponent(*editor, 1.0f), bashDir.getChildFile("cz1_scaled_075.png"));
            editor->setZoomScale(1.0f);
            std::cout << "[OK] Rendered bash views to " << bashDir.getFullPathName() << "\n";
        }

        std::cout << "[OK] Rendered preview.png and envelopes_pd.png to " << outDir.getFullPathName() << "\n";
    }

    tmpDir.deleteRecursively();
    return 0;
}
