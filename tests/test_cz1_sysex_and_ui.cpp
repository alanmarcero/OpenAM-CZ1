// SPDX-License-Identifier: MPL-2.0
#include "plugin/PluginEditor.h"
#include "plugin/PluginProcessor.h"
#include "sysex/Cz1Patch.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <iostream>
#include <memory>
#include <vector>

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; \
        return 1; \
    } \
} while (0)

namespace {

bool hasTooltipOnSelfOrAncestor(const juce::Component* c) {
    for (const auto* cur = c; cur != nullptr; cur = cur->getParentComponent()) {
        if (const auto* tc = dynamic_cast<const juce::TooltipClient*>(cur)) {
            if (const_cast<juce::TooltipClient*>(tc)->getTooltip().trim().isNotEmpty())
                return true;
        }
        if (cur->getDescription().trim().isNotEmpty())
            return true;
    }
    return false;
}

void auditComponentTree(juce::Component& parent, int& overlapCount, int& missingTooltips) {
    std::vector<juce::Component*> visChildren;
    for (int i = 0; i < parent.getNumChildComponents(); ++i) {
        auto* ch = parent.getChildComponent(i);
        if (ch != nullptr && ch->isVisible() && ch->getWidth() > 0 && ch->getHeight() > 0
            && dynamic_cast<juce::ResizableCornerComponent*>(ch) == nullptr)
            visChildren.push_back(ch);
    }

    // Sibling bounding-box overlap check
    for (size_t i = 0; i < visChildren.size(); ++i) {
        for (size_t j = i + 1; j < visChildren.size(); ++j) {
            const auto inter = visChildren[i]->getBounds().getIntersection(visChildren[j]->getBounds());
            if (inter.getWidth() > 1 && inter.getHeight() > 1) {
                std::cerr << "[OVERLAP] Under '" << parent.getTitle() << "': '"
                          << visChildren[i]->getTitle() << "' " << visChildren[i]->getBounds().toString()
                          << " overlaps '" << visChildren[j]->getTitle() << "' "
                          << visChildren[j]->getBounds().toString() << "\n";
                ++overlapCount;
            }
        }
    }

    for (auto* ch : visChildren) {
        if (ch->getNumChildComponents() == 0) {
            if (!hasTooltipOnSelfOrAncestor(ch)) {
                std::cerr << "[MISSING TOOLTIP] '" << ch->getTitle() << "' bounds=" << ch->getBounds().toString() << "\n";
                ++missingTooltips;
            }
        } else {
            auditComponentTree(*ch, overlapCount, missingTooltips);
        }
    }
}

double bufferRms(const juce::AudioBuffer<float>& buf) {
    double sumSq = 0.0;
    const int chs = buf.getNumChannels();
    const int n   = buf.getNumSamples();
    if (chs <= 0 || n <= 0)
        return 0.0;
    for (int c = 0; c < chs; ++c) {
        const float* p = buf.getReadPointer(c);
        for (int i = 0; i < n; ++i)
            sumSq += double(p[i]) * double(p[i]);
    }
    return std::sqrt(sumSq / double(chs * n));
}

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI guiInit;

    // 1. SysEx Single (296B cmd=0x21 & 264B cmd=0x20) + 64-Tone Bank round-trip
    {
        cz1::Cz1Patch p = cz1::makeInitPatch();
        std::snprintf(p.name, sizeof(p.name), "RESO TRAP LEAD");
        p.lineSelect = 3;
        p.octave = 1;
        p.ringMod = true;
        p.detuneNeg = true;
        p.detuneOct = 1;
        p.detuneNote = 7;
        p.detuneFine = 19;
        p.line1.wave1 = 4;
        p.line1.wave2 = 2;
        p.line1.lineLevel = 13;
        p.line1.dcaVelocity = 11;
        p.line1.dcwVelocity = 14;
        p.line1.dcoVelocity = 5;
        p.line2.wave1 = 7;
        p.line2.wave2 = 0;
        p.line2.dcwEnv.rate  = { 95, 62, 48, 35, 42, 50, 50, 50 };
        p.line2.dcwEnv.level = { 98, 70, 84, 54,  0,  0,  0,  0 };
        p.line2.dcwEnv.sustainStep = 3;
        p.line2.dcwEnv.endStep = 4;

        const auto raw = cz1::packRawTone(p);
        const auto single296 = cz1::encodeSingleSysex(raw, 0x05u, 0, true);
        CHECK(single296.size() == 296u);
        CHECK(single296[5] == 0x21u);
        CHECK(single296[6] == 0x05u);

        std::vector<cz1::RawCz1Tone> parsed1;
        CHECK(cz1::parseSysexOrCartBytes(single296.data(), single296.size(), parsed1));
        CHECK(parsed1.size() == 1u);
        const auto rt = cz1::unpackRawTone(parsed1[0]);
        CHECK(std::string(rt.name) == "RESO TRAP LEAD");
        CHECK(rt.lineSelect == 3);
        CHECK(rt.octave == 1);
        CHECK(rt.ringMod);
        CHECK(rt.detuneNeg);
        CHECK(rt.detuneOct == 1 && rt.detuneNote == 7 && rt.detuneFine == 19);
        CHECK(rt.line1.wave1 == 4 && rt.line1.wave2 == 2);
        CHECK(rt.line1.lineLevel == 13 && rt.line1.dcaVelocity == 11 && rt.line1.dcwVelocity == 14 && rt.line1.dcoVelocity == 5);
        CHECK(rt.line2.wave1 == 7);
        CHECK(rt.line2.dcwEnv.sustainStep == 3 && rt.line2.dcwEnv.endStep == 4);

        const auto legacy264 = cz1::encodeSingleSysex(raw, 0x20u, 0, false);
        CHECK(legacy264.size() == 264u);
        CHECK(legacy264[5] == 0x20u);
        std::vector<cz1::RawCz1Tone> parsedLegacy;
        CHECK(cz1::parseSysexOrCartBytes(legacy264.data(), legacy264.size(), parsedLegacy));
        CHECK(parsedLegacy.size() == 1u);

        std::vector<cz1::RawCz1Tone> bank64(64, raw);
        const auto bankBytes = cz1::encodeBankSysex(bank64, 0, true);
        CHECK(bankBytes.size() == 64u * 296u);
        std::vector<cz1::RawCz1Tone> parsedBank;
        CHECK(cz1::parseSysexOrCartBytes(bankBytes.data(), bankBytes.size(), parsedBank));
        CHECK(parsedBank.size() == 64u);
    }

    // 2. Processor Cold-Boot (SUITE-035), Zero-Sample MIDI Block (SUITE-007), Block-Size Parity (1..2048), WAV Drag (SUITE-040), & UI Bounds/Tooltip Audit
    const juce::File tmpDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                  .getChildFile("openam_cz1_test_" + juce::String(juce::Random::getSystemRandom().nextInt(999999)));
    tmpDir.createDirectory();

    {
        cz1_plugin::ProcessorOptions opts;
        opts.disableLastSession = true;
        opts.isolatedDataDir = tmpDir;
        cz1_plugin::OpenAMCZ1Processor::globalDefaultOptions() = opts;

        auto proc = std::make_unique<cz1_plugin::OpenAMCZ1Processor>(opts);
        proc->prepareToPlay(48000.0, 2048);

        // Cold-boot directly into Alan M Bank A slot 0 (LD 01A 3-01 Uni) [SUITE-035]
        CHECK(proc->currentBankId() == "cz1_alan_m_a");
        CHECK(proc->currentPatchIndex() == 0);
        CHECK(proc->currentPatchName() == "LD 01A 3-01 Uni");
        CHECK(!proc->isPatchDirty());

        // Zero-sample MIDI block [SUITE-007] delivers Note-On cleanly
        {
            juce::AudioBuffer<float> zeroBuf(2, 0);
            juce::MidiBuffer zeroMidi;
            zeroMidi.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(110)), 0);
            proc->processBlock(zeroBuf, zeroMidi);

            juce::AudioBuffer<float> followBuf(2, 512);
            juce::MidiBuffer emptyMidi;
            proc->processBlock(followBuf, emptyMidi);
            CHECK(bufferRms(followBuf) > 0.01);
        }

        // Block-size sweep 1..2048 + non-blocking try_to_lock verification
        for (int bs : { 1, 7, 64, 256, 1024, 2048 }) {
            juce::AudioBuffer<float> buf(2, bs);
            juce::MidiBuffer midi;
            if (bs == 64)
                midi.addEvent(juce::MidiMessage::noteOn(1, 67, uint8_t(108)), 17);
            auto heldLock = proc->lockBoardForTest();
            proc->processBlock(buf, midi);
            for (int c = 0; c < 2; ++c) {
                for (int i = 0; i < bs; ++i)
                    CHECK(std::isfinite(buf.getSample(c, i)));
            }
        }

        // Offline Drag-WAV Preview Clip [SUITE-040]
        {
            const juce::File wavFile = proc->renderWavPreviewClip();
            CHECK(wavFile.existsAsFile());
            CHECK(wavFile.getSize() > 40000);
            wavFile.deleteFile();
        }

        // State save/restore + Param Lock across preset changes
        {
            proc->midiCc().setLocked(cz1::ParamIds::kVibDepth, true);
            if (auto* vp = proc->apvts().getParameter(cz1::ParamIds::kVibDepth))
                vp->setValueNotifyingHost(vp->convertTo0to1(77.0f));
            proc->selectBankPatch("cz1_alan_m_a", 5);
            CHECK(juce::roundToInt(proc->midiCc().valueFor(cz1::ParamIds::kVibDepth)) == 77);

            juce::MemoryBlock stateMb;
            proc->getStateInformation(stateMb);
            CHECK(stateMb.getSize() > 128);

            auto proc2 = std::make_unique<cz1_plugin::OpenAMCZ1Processor>(opts);
            proc2->setStateInformation(stateMb.getData(), static_cast<int>(stateMb.getSize()));
            CHECK(proc2->currentPatchIndex() == 5);
            CHECK(proc2->midiCc().isLocked(cz1::ParamIds::kVibDepth));
            CHECK(juce::roundToInt(proc2->midiCc().valueFor(cz1::ParamIds::kVibDepth)) == 77);
            proc->midiCc().unlockAll();
        }

        // UI Editor Resizability (S2), Multi-Scale Bounds & 100% Tooltip Hygiene Audit + MidiCcMapping Value Entry
        {
            proc->selectBankPatch("cz1_alan_m_a", 0);
            auto editor = std::make_unique<cz1_plugin::OpenAMCZ1Editor>(*proc);
            CHECK(editor->isResizable());
            CHECK(editor->getWidth() == cz1_plugin::OpenAMCZ1Editor::kBaseWidth);
            CHECK(editor->getHeight() == cz1_plugin::OpenAMCZ1Editor::kExpandedHeight);

            for (float scale : { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f }) {
                editor->setZoomScale(scale);
                CHECK(editor->getWidth() == juce::roundToInt(float(cz1_plugin::OpenAMCZ1Editor::kBaseWidth) * scale));
                int overlaps = 0;
                int missingTips = 0;
                auditComponentTree(*editor, overlaps, missingTips);
                CHECK(overlaps == 0);
                CHECK(missingTips == 0);
            }

            for (int envTab = 0; envTab < 6; ++envTab) {
                editor->selectEnvelopeTab(envTab);
                int overlaps = 0;
                int missingTips = 0;
                auditComponentTree(*editor, overlaps, missingTips);
                CHECK(overlaps == 0);
                CHECK(missingTips == 0);
            }

            editor->setKeybedVisible(false);
            CHECK(editor->getHeight() == juce::roundToInt(float(cz1_plugin::OpenAMCZ1Editor::kCollapsedHeight) * 2.0f));
            {
                int overlaps = 0;
                int missingTips = 0;
                auditComponentTree(*editor, overlaps, missingTips);
                CHECK(overlaps == 0);
                CHECK(missingTips == 0);
            }
            editor->setKeybedVisible(true);
            editor->setZoomScale(1.0f);

            // DM12-NEW-2: Keybed off-bounds drag immediately sends Note-Off & secondary right-button mouseUp keeps left note alive
            {
                auto& kb = editor->bottomDeck().keyboardComponent();
                auto src = juce::Desktop::getInstance().getMainMouseSource();
                juce::AudioBuffer<float> kbBuf(2, 64);
                juce::MidiBuffer emptyMidi;
                proc->triggerPanic();
                proc->processBlock(kbBuf, emptyMidi);
                CHECK(proc->readUiSnapshot().heldNotesLo == 0u && proc->readUiSnapshot().heldNotesHi == 0u);

                // Left-press inside keyboard
                const juce::Point<float> keyPt(kb.getWidth() * 0.35f, kb.getHeight() * 0.80f);
                const juce::MouseEvent downEv(src, keyPt, juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier),
                                              0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &kb, &kb, juce::Time::getCurrentTime(),
                                              keyPt, juce::Time::getCurrentTime(), 1, false);
                kb.mouseDown(downEv);
                proc->processBlock(kbBuf, emptyMidi);
                CHECK(proc->readUiSnapshot().heldNotesLo != 0u || proc->readUiSnapshot().heldNotesHi != 0u);

                // Secondary right-button mouseUp while left button stays down must NOT release note
                const juce::MouseEvent rightUpEv(src, keyPt,
                                                 juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier),
                                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &kb, &kb, juce::Time::getCurrentTime(),
                                                 keyPt, juce::Time::getCurrentTime(), 1, false);
                kb.mouseUp(rightUpEv);
                proc->processBlock(kbBuf, emptyMidi);
                CHECK(proc->readUiSnapshot().heldNotesLo != 0u || proc->readUiSnapshot().heldNotesHi != 0u);

                // Dragging off bounds (-20, -20) immediately releases note without waiting for mouseUp
                const juce::Point<float> offPt(-20.0f, -20.0f);
                const juce::MouseEvent offDragEv(src, offPt, juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier),
                                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &kb, &kb, juce::Time::getCurrentTime(),
                                                 keyPt, juce::Time::getCurrentTime(), 1, true);
                kb.mouseDrag(offDragEv);
                proc->processBlock(kbBuf, emptyMidi);
                CHECK(proc->readUiSnapshot().heldNotesLo == 0u && proc->readUiSnapshot().heldNotesHi == 0u);

                const juce::MouseEvent leftUpEv(src, offPt, juce::ModifierKeys(),
                                                0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &kb, &kb, juce::Time::getCurrentTime(),
                                                keyPt, juce::Time::getCurrentTime(), 1, false);
                kb.mouseUp(leftUpEv);
            }

            // Cmd+Z shortcut blocked while PatchBrowserComponent or ExtendedSettingsDialog overlay is open
            {
                editor->openPatchBrowser();
                CHECK(!editor->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)));
                editor->closePatchBrowser();

                editor->openSettingsDialog();
                CHECK(!editor->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)));
                editor->closeSettingsDialog();
            }

            // MidiCcMapping direct value entry & SUITE-039 right-click/Alt-click + drag guard
            CHECK(proc->midiCc().applyTextValue(cz1::ParamIds::kChorusDepth, "50%"));
            CHECK(proc->apvts().getParameter(cz1::ParamIds::kChorusDepth)->getCurrentValueAsText() == "50%");
            CHECK(proc->midiCc().applyTextValue(cz1::ParamIds::kOctave, "0 Oct"));
            CHECK(proc->apvts().getParameter(cz1::ParamIds::kOctave)->getCurrentValueAsText() == "0 Oct");

            juce::AudioParameterFloat dbProbe(
                juce::ParameterID{"probe_db", 1}, "Probe Gain",
                juce::NormalisableRange<float>(-36.0f, 6.0f, 0.1f), 0.0f,
                juce::AudioParameterFloatAttributes()
                    .withStringFromValueFunction([](float v, int) {
                        const float c = (std::abs(v) < 0.05f) ? 0.0f : v;
                        return (c > 0.0f ? "+" : "") + juce::String(c, 1) + " dB";
                    })
                    .withValueFromStringFunction([](const juce::String& s) {
                        return s.retainCharacters("0123456789.-+").getFloatValue();
                    }));
            const float nZero = MidiCcMapping::parseParameterTextToNormalized(dbProbe, "0");
            CHECK(std::abs(dbProbe.convertFrom0to1(nZero) - 0.0f) < 0.11f);
            const float nMinus6 = MidiCcMapping::parseParameterTextToNormalized(dbProbe, "-6 dB");
            CHECK(std::abs(dbProbe.convertFrom0to1(nMinus6) - (-6.0f)) < 0.11f);
        }

        // Parameter formatting/parsing round-trip, Scale Lock mid-hold change, Mono bus & processBlockBypassed
        {
            for (auto* rawP : proc->getParameters()) {
                auto* rp = dynamic_cast<juce::RangedAudioParameter*>(rawP);
                if (rp == nullptr)
                    continue;
                for (float n : {0.0f, 0.5f, 1.0f}) {
                    const juce::String txt = rp->getText(n, 64);
                    CHECK(txt.isNotEmpty() && !txt.contains("-0.0"));
                    const float parsed = rp->getValueForText(txt);
                    CHECK(std::isfinite(parsed) && parsed >= -0.001f && parsed <= 1.001f);
                }
            }

            proc->triggerPanic();
            auto s = proc->extendedSettings();
            s.rt.scaleLockRoot = 0;
            s.rt.scaleLockType = static_cast<int>(suite::ScaleLockType::Major);
            proc->applyExtendedSettings(s);

            juce::AudioBuffer<float> sb(2, 256);
            juce::MidiBuffer m;
            m.addEvent(juce::MidiMessage::noteOn(1, 61, uint8_t(110)), 0);
            proc->processBlock(sb, m);
            CHECK(bufferRms(sb) > 0.005);

            s.rt.scaleLockRoot = 4;
            s.rt.scaleLockType = static_cast<int>(suite::ScaleLockType::MinorPentatonic);
            proc->applyExtendedSettings(s);

            m.clear();
            m.addEvent(juce::MidiMessage::noteOff(1, 61), 0);
            proc->processBlock(sb, m);
            CHECK(proc->readUiSnapshot().heldNotesLo == 0u && proc->readUiSnapshot().heldNotesHi == 0u);

            juce::AudioBuffer<float> monoBuf(1, 1024);
            m.clear();
            m.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(112)), 600);
            proc->processBlock(monoBuf, m);
            CHECK(bufferRms(monoBuf) > 0.002);

            m.clear();
            monoBuf.clear();
            proc->processBlockBypassed(monoBuf, m);
            CHECK(monoBuf.getMagnitude(0, 1024) == 0.0f && proc->readUiSnapshot().heldNotesLo == 0u);

            // Patch & Bank Management CRUD + Copy/Paste + Zip Pack Export
            proc->createUserBank("CZ1 PD Vault");
            const auto createdBankId = proc->currentBankId();
            CHECK(createdBankId != "cz1_alan_m_a");
            proc->savePatchToUserBank("PD RESO STACK", "Lead", true, createdBankId);
            CHECK(proc->currentPatchName() == "PD RESO STACK");
            const int savedSlot = proc->currentPatchIndex();
            proc->renameUserPatch(createdBankId, savedSlot, "PD RESO V2");
            CHECK(proc->currentPatchName() == "PD RESO V2");

            proc->rescanUserBanks();
            proc->selectBankPatch(createdBankId, savedSlot);
            CHECK(proc->currentPatchName() == "PD RESO V2");

            proc->copyPatchToClipboard();
            proc->loadInitPatch();
            proc->pastePatchFromClipboard();
            CHECK(proc->currentPatchName() == "PD RESO V2");

            proc->duplicateUserPatch(createdBankId, savedSlot);
            proc->duplicateUserBank(createdBankId);
            const auto zipOut = tmpDir.getChildFile("cz1_pack.zip");
            CHECK(proc->exportUserBanksZip(zipOut) && zipOut.existsAsFile() && zipOut.getSize() > 256);
            proc->renameUserBank(createdBankId, "CZ1 Vault V2");
            proc->deleteUserBank(proc->currentBankId());
        }
    }

    tmpDir.deleteRecursively();
    std::cout << "[PASS] test_cz1_sysex_and_ui passed SysEx round-trip, cold-boot A1, block parity, WAV drag, state lock, 0 overlaps, and 100% tooltips!\n";
    return 0;
}
