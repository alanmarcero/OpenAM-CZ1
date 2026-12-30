// SPDX-License-Identifier: MPL-2.0
#include "plugin/PluginProcessor.h"
#include "plugin/PluginEditor.h"
#include "suite/WavDragButton.h"

#include "BinaryData.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#if defined(_M_X64) || defined(_M_IX86) || defined(__i386__) || defined(__x86_64__)
 #include <immintrin.h>
#endif

namespace cz1_plugin {

namespace {

constexpr const char* kPluginFolderName = "OpenAM-CZ1";
constexpr const char* kBankIdAlanM      = "cz1_alan_m_a";
constexpr const char* kBankIdClassics   = "cz1_studio_classics";
constexpr const char* kBankIdFactoryRom = "cz1_factory_rom";
constexpr const char* kBankIdRc10       = "cz1_cart_rc10";
constexpr const char* kBankIdRc30       = "cz1_cart_rc30";

juce::String extractTrimmedToneName(const cz1::RawCz1Tone& raw) {
    const cz1::Cz1Patch p = cz1::unpackRawTone(raw);
    return juce::String(p.name).trim();
}

} // namespace

ProcessorOptions& OpenAMCZ1Processor::globalDefaultOptions() noexcept {
    static ProcessorOptions opts{};
    return opts;
}

OpenAMCZ1Processor::OpenAMCZ1Processor()
    : OpenAMCZ1Processor(globalDefaultOptions()) {
}

OpenAMCZ1Processor::OpenAMCZ1Processor(const ProcessorOptions& opts)
    : juce::AudioProcessor(BusesProperties()
                               .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      opts_(opts),
      apvts_(*this, nullptr, "OpenAMCZ1Parameters", cz1::createCz1ParameterLayout()),
      midiCc_(apvts_),
      patchManager_(kPluginFolderName),
      board_(std::make_unique<cz1::Cz1BoardRack>()) {
    cz1::MultiBoardPool::instance().acquire();
    bindParamRefs();
    unisonRefs_.bind(apvts_);

    for (auto* param : getParameters()) {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(param))
            apvts_.addParameterListener(ranged->paramID, this);
    }

    const juce::File prefsOverride = (opts_.isolatedDataDir != juce::File())
        ? opts_.isolatedDataDir.getChildFile("extended-preferences.xml")
        : juce::File{};
    settings_.loadDefaults(kPluginFolderName, prefsOverride);
    keybedVisible_.store(settings_.keyboardVisible, std::memory_order_release);

    patchManager_.setDatabaseFile(dataRootDir().getChildFile("patch-db.json"));
    patchManager_.setCartridgeSlots({
        {"rc10", "Cartridge RC-10", {}},
        {"rc30", "Cartridge RC-30", {}}
    });

    clearActiveNoteMapRt();
    rebuildCustomTuningTable();

    initBanksAndColdBoot();
    pushRtSettings();
    updateReportedLatency();

    const auto initBlock = capturePatchBlock();
    undo_.reset(initBlock);
    abSlots_.captureCurrentIntoActive(initBlock);

    if (!opts_.disableLastSession) {
        lastSession_ = std::make_unique<suite::LastSessionState>(*this, kPluginFolderName);
        lastSession_->initialize();
    }
}

OpenAMCZ1Processor::~OpenAMCZ1Processor() {
    if (lastSession_)
        lastSession_->shutdown();
    for (auto* param : getParameters()) {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(param))
            apvts_.removeParameterListener(ranged->paramID, this);
    }
    board_.reset();
    cz1::MultiBoardPool::instance().release();
}

juce::File OpenAMCZ1Processor::dataRootDir() const {
    if (opts_.isolatedDataDir != juce::File())
        return opts_.isolatedDataDir;
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile(kPluginFolderName);
}

juce::File OpenAMCZ1Processor::userBanksDir() const {
    if (settings_.userLibraryDir.isNotEmpty()) {
        const juce::File custom(settings_.userLibraryDir);
        if (custom.isDirectory())
            return custom;
    }
    return dataRootDir().getChildFile("UserBanks");
}

void OpenAMCZ1Processor::bindParamRefs() {
    auto entry = [this](const juce::String& id) -> const MidiCcMapping::Entry* {
        return midiCc_.findEntry(apvts_.getRawParameterValue(id));
    };

    using namespace cz1::ParamIds;
    refs_.lineSelect  = entry(kLineSelect);
    refs_.octave      = entry(kOctave);
    refs_.ringMod     = entry(kRingMod);
    refs_.noiseMod    = entry(kNoiseMod);
    refs_.detuneSign  = entry(kDetuneSign);
    refs_.detuneOct   = entry(kDetuneOct);
    refs_.detuneNote  = entry(kDetuneNote);
    refs_.detuneFine  = entry(kDetuneFine);
    refs_.vibWave     = entry(kVibWave);
    refs_.vibDelay    = entry(kVibDelay);
    refs_.vibRate     = entry(kVibRate);
    refs_.vibDepth    = entry(kVibDepth);
    refs_.bendRange   = entry(kBendRange);
    refs_.glideTime   = entry(kGlideTime);
    refs_.soloMode    = entry(kSoloMode);
    refs_.chorusOn    = entry(kChorusOn);
    refs_.chorusDepth = entry(kChorusDepth);

    for (int ln = 0; ln < 2; ++ln) {
        const int n = ln + 1;
        refs_.line[ln].wave1  = entry(lineParam(n, "wave1"));
        refs_.line[ln].wave2  = entry(lineParam(n, "wave2"));
        refs_.line[ln].level  = entry(lineParam(n, "level"));
        refs_.line[ln].dcwKf  = entry(lineParam(n, "dcw_kf"));
        refs_.line[ln].dcaKf  = entry(lineParam(n, "dca_kf"));
        refs_.line[ln].dcaVel = entry(lineParam(n, "dca_vel"));
        refs_.line[ln].dcwVel = entry(lineParam(n, "dcw_vel"));
        refs_.line[ln].dcoVel = entry(lineParam(n, "dco_vel"));
    }

    for (int e = 0; e < 6; ++e) {
        for (int s = 0; s < 8; ++s) {
            refs_.env[e].rate[static_cast<size_t>(s)]  = entry(envRateId(e, s));
            refs_.env[e].level[static_cast<size_t>(s)] = entry(envLevelId(e, s));
        }
        refs_.env[e].sus = entry(envSusId(e));
        refs_.env[e].end = entry(envEndId(e));
    }
}

void OpenAMCZ1Processor::initBanksAndColdBoot() {
    banks_.clear();

    // Bank 0: Alan M Bank A (64 1-hop Alan M CZ-1 patches embedded in BinaryData)
    {
        StoredBank alanBank;
        alanBank.id = kBankIdAlanM;
        alanBank.name = "Alan M Bank A";
        alanBank.kind = suite::BankKind::Factory;
        alanBank.readOnly = true;

        std::vector<cz1::RawCz1Tone> parsed;
        if (cz1::parseSysexOrCartBytes(
                reinterpret_cast<const uint8_t*>(cz1_assets::Alan_M_CZ1_Bank_A_syx),
                static_cast<size_t>(cz1_assets::Alan_M_CZ1_Bank_A_syxSize),
                parsed) && !parsed.empty()) {
            alanBank.tones = std::move(parsed);
        } else {
            for (const auto& p : cz1::buildCuratedStartupBank())
                alanBank.tones.push_back(cz1::packRawTone(p));
        }
        banks_.push_back(std::move(alanBank));
    }

    // Bank 1: CZ-1 Studio Classics (64 curated multi-stage Phase Distortion patches)
    {
        StoredBank classics;
        classics.id = kBankIdClassics;
        classics.name = "CZ-1 Studio Classics";
        classics.kind = suite::BankKind::Factory;
        classics.readOnly = true;
        for (const auto& p : cz1::buildCuratedStartupBank())
            classics.tones.push_back(cz1::packRawTone(p));
        banks_.push_back(std::move(classics));
    }

    scanUserBanksFromDisk();
    rebuildPatchManager();

    // Auto-discover user CZ-1 system ROMs & RC-10/RC-30 cartridges when present in standard user ROM folders.
    if (opts_.isolatedDataDir == juce::File() && !isSystemRomLoaded()) {
        const juce::File docs = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
        const juce::File romDirs[3] = {
            docs.getChildFile("Alan Marcero").getChildFile(kPluginFolderName).getChildFile("ROMs"),
            docs.getChildFile(kPluginFolderName).getChildFile("ROMs"),
            dataRootDir().getChildFile("ROMs")
        };
        for (const auto& dir : romDirs) {
            if (dir.isDirectory()) {
                juce::String msg;
                if (loadRomOrCartridgeFile(dir, msg) && isSystemRomLoaded())
                    break;
            }
        }
    }

    // Cold-boot directly into default patch (or Alan M Bank A slot 0 = A1) [SUITE-035]
    const juce::String defUri = patchManager_.defaultPatchUri();
    if (defUri.isNotEmpty()) {
        if (const auto* rec = patchManager_.findByUri(defUri)) {
            selectBankPatch(rec->bankId, rec->slotIndex);
            return;
        }
    }
    selectBankPatch(kBankIdAlanM, 0);
}

void OpenAMCZ1Processor::scanUserBanksFromDisk() {
    banks_.erase(std::remove_if(banks_.begin(), banks_.end(),
                                [](const StoredBank& b) { return b.kind == suite::BankKind::User; }),
                 banks_.end());

    const juce::File dir = userBanksDir();
    if (dir.isDirectory()) {
        const auto files = suite::PatchBankManager::collectPatchFiles(
            dir, ".syx;.bin", patchManager_.zipCacheDirectory(), true);
        for (const auto& f : files) {
            juce::MemoryBlock mb;
            if (!f.loadFileAsData(mb) || mb.getSize() == 0)
                continue;
            std::vector<cz1::RawCz1Tone> tones;
            if (!cz1::parseSysexOrCartBytes(static_cast<const uint8_t*>(mb.getData()), mb.getSize(), tones)
                || tones.empty()) {
                continue;
            }
            StoredBank ub;
            ub.id = "user_" + f.getFileNameWithoutExtension().toLowerCase().retainCharacters("abcdefghijklmnopqrstuvwxyz0123456789_-");
            ub.name = f.getFileNameWithoutExtension();
            ub.kind = suite::BankKind::User;
            ub.readOnly = false;
            ub.backingFile = f;
            ub.tones = std::move(tones);
            banks_.push_back(std::move(ub));
        }
    }

    // Connected external sources from PatchBankManager
    for (const auto& ext : patchManager_.externalSources()) {
        if (!ext.enabled)
            continue;
        const juce::File root(ext.path);
        const auto files = suite::PatchBankManager::collectPatchFiles(
            root, ".syx;.bin", patchManager_.zipCacheDirectory(), true);
        for (const auto& f : files) {
            juce::MemoryBlock mb;
            if (!f.loadFileAsData(mb) || mb.getSize() == 0)
                continue;
            std::vector<cz1::RawCz1Tone> tones;
            if (!cz1::parseSysexOrCartBytes(static_cast<const uint8_t*>(mb.getData()), mb.getSize(), tones)
                || tones.empty()) {
                continue;
            }
            StoredBank eb;
            eb.id = ext.id + "_" + juce::String::toHexString(f.getFullPathName().hashCode64());
            eb.name = f.getFileNameWithoutExtension();
            eb.kind = suite::BankKind::User;
            eb.readOnly = true;
            eb.backingFile = f;
            eb.tones = std::move(tones);
            banks_.push_back(std::move(eb));
        }
    }
}

void OpenAMCZ1Processor::rebuildPatchManager() {
    std::vector<suite::BankRecord> records;
    records.reserve(banks_.size());

    for (size_t bi = 0; bi < banks_.size(); ++bi) {
        const auto& sb = banks_[bi];
        suite::BankRecord br;
        br.id = sb.id;
        br.name = sb.name;
        br.kind = sb.kind;
        br.readOnly = sb.readOnly;
        br.originalIndex = static_cast<int>(bi);
        br.folderPath = sb.backingFile;

        br.patches.reserve(sb.tones.size());
        for (size_t pi = 0; pi < sb.tones.size(); ++pi) {
            const auto& raw = sb.tones[pi];
            suite::PatchRecord pr;
            pr.uri = sb.id + "::" + juce::String(static_cast<int>(pi));
            pr.bankId = sb.id;
            pr.bankIndex = static_cast<int>(bi);
            pr.slotIndex = static_cast<int>(pi);
            pr.name = extractTrimmedToneName(raw);
            if (pr.name.isEmpty())
                pr.name = "TONE " + juce::String(static_cast<int>(pi) + 1);
            pr.stdCategory = suite::mapNativeCategoryToStandard({}, pr.name);
            pr.nativeCategory = pr.stdCategory;
            pr.contentHash = suite::fnv1a64(raw.tone.data(), raw.tone.size());
            pr.readOnly = sb.readOnly;
            pr.sourceFile = sb.backingFile;
            br.patches.push_back(std::move(pr));
        }
        records.push_back(std::move(br));
    }

    patchManager_.setBanks(std::move(records));
}

OpenAMCZ1Processor::StoredBank* OpenAMCZ1Processor::findBankMut(const juce::String& id) noexcept {
    for (auto& b : banks_) {
        if (b.id == id)
            return &b;
    }
    return nullptr;
}

const OpenAMCZ1Processor::StoredBank* OpenAMCZ1Processor::findBank(const juce::String& id) const noexcept {
    for (const auto& b : banks_) {
        if (b.id == id)
            return &b;
    }
    return nullptr;
}

cz1::Cz1Patch OpenAMCZ1Processor::readCurrentPatchFromApvts() const noexcept {
    auto val = [](const MidiCcMapping::Entry* e, float fb = 0.0f) noexcept -> float {
        return (e != nullptr) ? e->effectiveValue() : fb;
    };
    auto iv = [&](const MidiCcMapping::Entry* e, int lo, int hi, int fb = 0) noexcept -> int {
        return std::clamp(static_cast<int>(std::lround(val(e, static_cast<float>(fb)))), lo, hi);
    };

    cz1::Cz1Patch p{};
    {
        std::scoped_lock lk(metaMutex_);
        std::snprintf(p.name, sizeof(p.name), "%s", currentPatchName_.toRawUTF8());
    }

    p.lineSelect   = static_cast<uint8_t>(iv(refs_.lineSelect, 0, 3, 2));
    p.octave       = static_cast<int8_t>(iv(refs_.octave, 0, 2, 1) - 1);
    p.ringMod      = val(refs_.ringMod) >= 0.5f;
    p.noiseMod     = val(refs_.noiseMod) >= 0.5f;
    p.detuneNeg    = iv(refs_.detuneSign, 0, 1, 0) != 0;
    p.detuneOct    = static_cast<uint8_t>(iv(refs_.detuneOct, 0, 3, 0));
    p.detuneNote   = static_cast<uint8_t>(iv(refs_.detuneNote, 0, 11, 0));
    p.detuneFine   = static_cast<uint8_t>(iv(refs_.detuneFine, 0, 60, 4));
    p.vibratoWave  = static_cast<uint8_t>(iv(refs_.vibWave, 0, 3, 0));
    p.vibratoDelay = static_cast<uint8_t>(iv(refs_.vibDelay, 0, 99, 0));
    p.vibratoRate  = static_cast<uint8_t>(iv(refs_.vibRate, 0, 99, 50));
    p.vibratoDepth = static_cast<uint8_t>(iv(refs_.vibDepth, 0, 99, 0));
    p.bendRange    = static_cast<uint8_t>(iv(refs_.bendRange, 0, 12, 2));
    p.glideTime    = static_cast<uint8_t>(iv(refs_.glideTime, 0, 99, 0));
    p.soloMode     = val(refs_.soloMode) >= 0.5f;
    p.chorusOn     = val(refs_.chorusOn, 1.0f) >= 0.5f;
    p.chorusDepth  = std::clamp(val(refs_.chorusDepth, 65.0f) * 0.01f, 0.0f, 1.0f);

    auto readLine = [&](int idx, cz1::Cz1Line& dst) {
        const auto& lr = refs_.line[idx];
        dst.wave1        = static_cast<uint8_t>(iv(lr.wave1, 0, 7, 0));
        dst.wave2        = static_cast<uint8_t>(iv(lr.wave2, 0, 8, 0));
        dst.lineLevel    = static_cast<uint8_t>(iv(lr.level, 0, 15, 15));
        dst.dcwKeyFollow = static_cast<uint8_t>(iv(lr.dcwKf, 0, 9, 4));
        dst.dcaKeyFollow = static_cast<uint8_t>(iv(lr.dcaKf, 0, 9, 0));
        dst.dcaVelocity  = static_cast<uint8_t>(iv(lr.dcaVel, 0, 15, 4));
        dst.dcwVelocity  = static_cast<uint8_t>(iv(lr.dcwVel, 0, 15, 6));
        dst.dcoVelocity  = static_cast<uint8_t>(iv(lr.dcoVel, 0, 15, 0));
    };
    readLine(0, p.line1);
    readLine(1, p.line2);

    cz1::Cz1Env8* envs[6] = {
        &p.line1.dcoEnv, &p.line1.dcwEnv, &p.line1.dcaEnv,
        &p.line2.dcoEnv, &p.line2.dcwEnv, &p.line2.dcaEnv
    };
    for (int e = 0; e < 6; ++e) {
        auto& dst = *envs[e];
        const auto& er = refs_.env[e];
        for (int s = 0; s < 8; ++s) {
            dst.rate[static_cast<size_t>(s)]  = static_cast<uint8_t>(iv(er.rate[static_cast<size_t>(s)], 0, 99, 50));
            dst.level[static_cast<size_t>(s)] = static_cast<uint8_t>(iv(er.level[static_cast<size_t>(s)], 0, 99, 0));
        }
        dst.sustainStep = static_cast<int8_t>(iv(er.sus, 0, 8, 0) - 1);
        dst.endStep     = static_cast<uint8_t>(iv(er.end, 0, 7, 1));
    }

    return p;
}

void OpenAMCZ1Processor::applyPatchToApvts(const cz1::Cz1Patch& p, bool respectLocks) {
    suppressParamListener_.store(true, std::memory_order_release);

    auto setPlain = [&](const juce::String& id, float plainVal) {
        if (respectLocks && midiCc_.isLocked(id))
            return;
        if (auto* param = apvts_.getParameter(id)) {
            midiCc_.clearOverride(id);
            const float norm = std::clamp(param->convertTo0to1(plainVal), 0.0f, 1.0f);
            param->setValueNotifyingHost(norm);
        }
    };

    using namespace cz1::ParamIds;
    setPlain(kLineSelect,  static_cast<float>(p.lineSelect & 3u));
    setPlain(kOctave,      static_cast<float>(std::clamp<int>(p.octave, -1, 1) + 1));
    setPlain(kRingMod,     p.ringMod ? 1.0f : 0.0f);
    setPlain(kNoiseMod,    p.noiseMod ? 1.0f : 0.0f);
    setPlain(kDetuneSign,  p.detuneNeg ? 1.0f : 0.0f);
    setPlain(kDetuneOct,   static_cast<float>(p.detuneOct));
    setPlain(kDetuneNote,  static_cast<float>(p.detuneNote));
    setPlain(kDetuneFine,  static_cast<float>(p.detuneFine));
    setPlain(kVibWave,     static_cast<float>(p.vibratoWave & 3u));
    setPlain(kVibDelay,    static_cast<float>(p.vibratoDelay));
    setPlain(kVibRate,     static_cast<float>(p.vibratoRate));
    setPlain(kVibDepth,    static_cast<float>(p.vibratoDepth));
    setPlain(kBendRange,   static_cast<float>(p.bendRange));
    setPlain(kGlideTime,   static_cast<float>(p.glideTime));
    setPlain(kSoloMode,    p.soloMode ? 1.0f : 0.0f);
    setPlain(kChorusOn,    p.chorusOn ? 1.0f : 0.0f);
    setPlain(kChorusDepth, std::clamp(p.chorusDepth * 100.0f, 0.0f, 100.0f));

    auto writeLine = [&](int ln, const cz1::Cz1Line& l) {
        setPlain(lineParam(ln, "wave1"),   static_cast<float>(l.wave1));
        setPlain(lineParam(ln, "wave2"),   static_cast<float>(l.wave2));
        setPlain(lineParam(ln, "level"),   static_cast<float>(l.lineLevel));
        setPlain(lineParam(ln, "dcw_kf"),  static_cast<float>(l.dcwKeyFollow));
        setPlain(lineParam(ln, "dca_kf"),  static_cast<float>(l.dcaKeyFollow));
        setPlain(lineParam(ln, "dca_vel"), static_cast<float>(l.dcaVelocity));
        setPlain(lineParam(ln, "dcw_vel"), static_cast<float>(l.dcwVelocity));
        setPlain(lineParam(ln, "dco_vel"), static_cast<float>(l.dcoVelocity));
    };
    writeLine(1, p.line1);
    writeLine(2, p.line2);

    const cz1::Cz1Env8* envs[6] = {
        &p.line1.dcoEnv, &p.line1.dcwEnv, &p.line1.dcaEnv,
        &p.line2.dcoEnv, &p.line2.dcwEnv, &p.line2.dcaEnv
    };
    for (int e = 0; e < 6; ++e) {
        const auto& src = *envs[e];
        for (int s = 0; s < 8; ++s) {
            setPlain(envRateId(e, s),  static_cast<float>(src.rate[static_cast<size_t>(s)]));
            setPlain(envLevelId(e, s), static_cast<float>(src.level[static_cast<size_t>(s)]));
        }
        setPlain(envSusId(e), static_cast<float>(std::clamp<int>(src.sustainStep + 1, 0, 8)));
        setPlain(envEndId(e), static_cast<float>(std::clamp<int>(src.endStep, 0, 7)));
    }

    {
        std::scoped_lock lk(metaMutex_);
        const juce::String nm = juce::String(p.name).trim();
        if (nm.isNotEmpty())
            currentPatchName_ = nm;
    }

    suppressParamListener_.store(false, std::memory_order_release);
    apvtsDirty_.store(true, std::memory_order_release);

    // Queue tone update for Hardware ROM board if active
    UiCmd cmd{};
    cmd.type = UiCmd::Type::ApplyToneHw;
    cmd.rawTone = cz1::packRawTone(readCurrentPatchFromApvts());
    uiQueue_.push(cmd);

    // Keep immediate UI snapshot warm before first processBlock (for cold-open editor & screenshot tool)
    const cz1::Cz1Patch warm = readCurrentPatchFromApvts();
    standalone_.setPatch(warm);
    publishSnapshotRt(false, warm, 0.0f);
}

void OpenAMCZ1Processor::parameterChanged(const juce::String& paramID, float) {
    if (suppressParamListener_.load(std::memory_order_acquire))
        return;
    if (paramID.startsWith("openam_unison_"))
        return;
    apvtsDirty_.store(true, std::memory_order_release);
    patchDirty_.store(true, std::memory_order_release);
    hwToneSyncPending_.store(true, std::memory_order_release);
    if (lastSession_)
        lastSession_->markDirty();
}

void OpenAMCZ1Processor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    sampleRate_ = (std::isfinite(sampleRate) && sampleRate >= 8000.0) ? sampleRate : 48000.0;
    scratchL_.fill(0.0f);
    scratchR_.fill(0.0f);
    clearActiveNoteMapRt();
    rtHeldLo_ = 0u;
    rtHeldHi_ = 0u;
    deferredMidi_.ensureSize(4096);
    deferredMidi_.clear();
    hwMidiOutScratch_.reserve(1024);

    standalone_.prepare(sampleRate_);
    lastLivePatch_ = readCurrentPatchFromApvts();
    hasLivePatch_ = true;
    apvtsDirty_.store(false, std::memory_order_release);
    standalone_.setPatch(lastLivePatch_);

    {
        std::scoped_lock lk(boardMutex_);
        board_->prepare(sampleRate_);
    }

    analogUnison_.prepare(sampleRate_);
    postFx_.prepare(sampleRate_);
    limiter_.prepare(sampleRate_);
    midiOutFramer_.reset();
    updateReportedLatency();
}

void OpenAMCZ1Processor::releaseResources() {
}

bool OpenAMCZ1Processor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    if (!layouts.getMainInputChannelSet().isDisabled())
        return false;
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void OpenAMCZ1Processor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ignoreUnused(midiMessages);
    UiCmd dropped;
    while (uiQueue_.pop(dropped)) {}
    if (!bypassReleased_) {
        standalone_.allSoundOff();
        analogUnison_.reset();
        postFx_.reset();
        limiter_.reset();
        {
            std::unique_lock<std::mutex> lk(boardMutex_, std::try_to_lock);
            if (lk.owns_lock() && board_->isReady())
                board_->allSoundOff();
        }
        rtHeldLo_ = 0u;
        rtHeldHi_ = 0u;
        clearActiveNoteMapRt();
        publishSnapshotRt(false, readCurrentPatchFromApvts(), 0.0f);
        bypassReleased_ = true;
    }
    buffer.clear();
}

double OpenAMCZ1Processor::computeTunedNoteHzRt(int midiNote, const suite::RtSettings& rtSet) const noexcept {
    if (mtsClient_.hasMaster()) {
        const double h = mtsClient_.noteToHz(midiNote, -1);
        if (h > 1.0 && std::isfinite(h))
            return h;
    }
    if (tuningTable_.isCustomLoaded())
        return tuningTable_.noteToHz(midiNote, nullptr);
    const double refA4 = rtSet.masterTuneA4Hz * std::pow(2.0, rtSet.masterTuneCents / 1200.0);
    return refA4 * std::pow(2.0, (static_cast<double>(midiNote) - 69.0) / 12.0);
}

void OpenAMCZ1Processor::updateHeldMaskRt(int note, bool down) noexcept {
    const int n = std::clamp(note, 0, 127);
    if (n < 64) {
        const uint64_t bit = 1ULL << n;
        if (down) rtHeldLo_ |= bit; else rtHeldLo_ &= ~bit;
    } else {
        const uint64_t bit = 1ULL << (n - 64);
        if (down) rtHeldHi_ |= bit; else rtHeldHi_ &= ~bit;
    }
}

void OpenAMCZ1Processor::drainUiCommandsRt(bool useHwBoard) noexcept {
    UiCmd cmd;
    while (uiQueue_.pop(cmd)) {
        switch (cmd.type) {
            case UiCmd::Type::Button:
                if (useHwBoard)
                    board_->setButton(static_cast<cz1::Cz1Button>(cmd.a), cmd.b != 0);
                break;
            case UiCmd::Type::NoteOn:
                updateHeldMaskRt(cmd.a, cmd.b > 0);
                standalone_.noteOn(cmd.a, cmd.b);
                if (useHwBoard)
                    board_->keyOn(cmd.a, cmd.b);
                break;
            case UiCmd::Type::NoteOff:
                updateHeldMaskRt(cmd.a, false);
                standalone_.noteOff(cmd.a);
                if (useHwBoard)
                    board_->keyOff(cmd.a);
                break;
            case UiCmd::Type::PitchBend:
                rtPitchBend14_ = std::clamp<int>(cmd.v16, 0, 16383);
                standalone_.setPitchBend14(rtPitchBend14_);
                if (useHwBoard)
                    board_->setPitchBend14(rtPitchBend14_);
                break;
            case UiCmd::Type::ModWheel:
                rtModWheel7_ = std::clamp<int>(cmd.a, 0, 127);
                standalone_.setModWheel7(rtModWheel7_);
                if (useHwBoard)
                    board_->setModWheel7(rtModWheel7_);
                break;
            case UiCmd::Type::Aftertouch:
                rtAftertouch7_ = std::clamp<int>(cmd.a, 0, 127);
                standalone_.setAftertouch7(rtAftertouch7_);
                if (useHwBoard)
                    board_->setAftertouch7(rtAftertouch7_);
                break;
            case UiCmd::Type::Sustain:
                standalone_.setSustainPedal(cmd.a != 0);
                if (useHwBoard)
                    board_->setSustainPedal(cmd.a != 0);
                break;
            case UiCmd::Type::Panic:
                rtHeldLo_ = 0u;
                rtHeldHi_ = 0u;
                clearActiveNoteMapRt();
                standalone_.allSoundOff();
                if (useHwBoard)
                    board_->allSoundOff();
                break;
            case UiCmd::Type::ApplyToneHw:
                if (useHwBoard) {
                    board_->writeInternalRamTone(std::clamp(currentPatchIdx_, 0, 63), cmd.rawTone);
                    board_->applyToneViaSysex(cmd.rawTone);
                }
                break;
        }
    }
}

void OpenAMCZ1Processor::processMidiSliceRt(const juce::MidiMessage& msg, bool useHwBoard,
                                            const suite::RtSettings& rtSet) noexcept {
    rtMidiActivityHold_ = 8;

    if (msg.isSysEx()) {
        if (useHwBoard) {
            const uint8_t* raw = msg.getRawData();
            const int len = msg.getRawDataSize();
            board_->pushMidiBytes(raw, static_cast<size_t>(std::max(0, len)));
        }
        return;
    }

    if (rtSet.midiChannelFilter > 0 && msg.getChannel() > 0
        && msg.getChannel() != rtSet.midiChannelFilter) {
        return;
    }

    const int chIdx = std::clamp(msg.getChannel() - 1, 0, 15);
    const auto scaleType = static_cast<suite::ScaleLockType>(std::clamp(rtSet.scaleLockType, 0, 11));

    if (msg.isNoteOn()) {
        const int rawNote = std::clamp(msg.getNoteNumber(), 0, 127);
        const int prevMapped = rtActiveNoteMap_[static_cast<size_t>(chIdx)][static_cast<size_t>(rawNote)];
        if (prevMapped >= 0) {
            updateHeldMaskRt(prevMapped, false);
            standalone_.noteOff(prevMapped);
            if (useHwBoard)
                board_->keyOff(static_cast<uint8_t>(prevMapped));
        }
        const int note = suite::applyScaleLock(rawNote, rtSet.scaleLockRoot, scaleType);
        const int vel  = suite::shapeVelocity127(msg.getVelocity(), rtSet.velocityCurve);
        rtActiveNoteMap_[static_cast<size_t>(chIdx)][static_cast<size_t>(rawNote)] = static_cast<int8_t>(note);
        updateHeldMaskRt(note, true);
        standalone_.noteOn(note, vel);
        if (useHwBoard)
            board_->keyOn(static_cast<uint8_t>(note), static_cast<uint8_t>(vel));
        return;
    }

    if (msg.isNoteOff()) {
        const int rawNote = std::clamp(msg.getNoteNumber(), 0, 127);
        const int stored = rtActiveNoteMap_[static_cast<size_t>(chIdx)][static_cast<size_t>(rawNote)];
        rtActiveNoteMap_[static_cast<size_t>(chIdx)][static_cast<size_t>(rawNote)] = -1;
        const int note = (stored >= 0) ? stored : suite::applyScaleLock(rawNote, rtSet.scaleLockRoot, scaleType);
        updateHeldMaskRt(note, false);
        standalone_.noteOff(note);
        if (useHwBoard)
            board_->keyOff(static_cast<uint8_t>(note));
        return;
    }

    if (msg.isPitchWheel()) {
        rtPitchBend14_ = msg.getPitchWheelValue();
        standalone_.setPitchBend14(rtPitchBend14_);
        if (useHwBoard)
            board_->setPitchBend14(rtPitchBend14_);
        return;
    }

    if (msg.isChannelPressure()) {
        const float shaped01 = suite::shapeCurve01(static_cast<float>(msg.getChannelPressureValue()) / 127.0f,
                                                   rtSet.aftertouchCurve);
        const int shaped = std::clamp(static_cast<int>(std::lround(shaped01 * 127.0f)), 0, 127);
        rtAftertouch7_ = shaped;
        standalone_.setAftertouch7(shaped);
        if (useHwBoard)
            board_->setAftertouch7(shaped);
        return;
    }

    if (msg.isAftertouch()) {
        const float shaped01 = suite::shapeCurve01(static_cast<float>(msg.getAfterTouchValue()) / 127.0f,
                                                   rtSet.aftertouchCurve);
        const int shaped = std::clamp(static_cast<int>(std::lround(shaped01 * 127.0f)), 0, 127);
        rtAftertouch7_ = shaped;
        standalone_.setAftertouch7(shaped);
        if (useHwBoard)
            board_->setAftertouch7(shaped);
        return;
    }

    if (msg.isProgramChange()) {
        if (!rtSet.ignoreProgramChange) {
            const int pc = std::clamp(msg.getProgramChangeNumber(), 0, 127);
            pendingMidiPcSlot_.store(pc, std::memory_order_release);
            if (useHwBoard)
                board_->pushMidiBytes(msg.getRawData(), static_cast<size_t>(msg.getRawDataSize()));
        }
        return;
    }

    if (msg.isController()) {
        const int cc  = msg.getControllerNumber();
        const int val = msg.getControllerValue();
        if (cc == 120) {
            rtHeldLo_ = 0u;
            rtHeldHi_ = 0u;
            clearActiveNoteMapRt();
            standalone_.allSoundOff();
            if (useHwBoard)
                board_->allSoundOff();
            return;
        }
        if (cc == 123) {
            rtHeldLo_ = 0u;
            rtHeldHi_ = 0u;
            clearActiveNoteMapRt();
            standalone_.allNotesOff();
            if (useHwBoard)
                board_->allNotesOff();
            return;
        }

        const bool ccConsumed = (cc < 120) && midiCc_.applyCc(cc, val);
        if (ccConsumed) {
            rtLastCcRev_ = midiCc_.revision();
            lastLivePatch_ = readCurrentPatchFromApvts();
            hasLivePatch_ = true;
            standalone_.setPatch(lastLivePatch_);
            hwToneSyncPending_.store(true, std::memory_order_release);
        }

        if (cc == 0 && !ccConsumed)
            pendingMidiBankMsb_ = val;
        if (cc == 32 && !ccConsumed)
            pendingMidiBankLsb_ = val;
        if (cc == 1) {
            rtModWheel7_ = val;
            standalone_.setModWheel7(val);
            if (useHwBoard)
                board_->setModWheel7(val);
        }
        if (cc == 64 && !ccConsumed) {
            const bool down = rtSet.sustainInverted ? (val < 64) : (val >= 64);
            standalone_.setSustainPedal(down);
            if (useHwBoard)
                board_->setSustainPedal(down);
        }
    }
}

void OpenAMCZ1Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    bypassReleased_ = false;

    const double t0Ms = juce::Time::getMillisecondCounterHiRes();
    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();

    const EngineMode reqMode = engineMode();
    const bool wantHwBoard = (reqMode != EngineMode::StandalonePd);
    std::unique_lock<std::mutex> boardLock(boardMutex_, std::defer_lock);
    if (wantHwBoard) {
        (void)boardLock.try_lock();
        int retry = 0;
        while (!boardLock.owns_lock() && retry < 8) {
            int spin = 0;
            while (spin < 64) {
#if defined(_M_X64) || defined(_M_IX86) || defined(__i386__) || defined(__x86_64__)
                _mm_pause();
#elif defined(__aarch64__)
                __asm__ __volatile__("yield" ::: "memory");
#endif
                ++spin;
            }
            (void)boardLock.try_lock();
            ++retry;
        }
    }

    const bool hwReady = systemRomLoaded_.load(std::memory_order_acquire)
                      || (boardLock.owns_lock() && board_ != nullptr && board_->isReady());
    if (wantHwBoard && hwReady && !boardLock.owns_lock()) {
        deferredMidi_.addEvents(midiMessages, 0, -1, 0);
        midiMessages.clear();
        buffer.clear();
        return;
    }

    const suite::RtSettings rtSet = rtSettingsBuf_.read();
    const auto curCcRev = midiCc_.revision();
    const bool ccChanged = (curCcRev != rtLastCcRev_);
    if (ccChanged) {
        rtLastCcRev_ = curCcRev;
        hwToneSyncPending_.store(true, std::memory_order_release);
    }
    if (apvtsDirty_.exchange(false, std::memory_order_acq_rel) || ccChanged || !hasLivePatch_) {
        lastLivePatch_ = readCurrentPatchFromApvts();
        hasLivePatch_ = true;
        standalone_.setPatch(lastLivePatch_);
    }
    const cz1::Cz1Patch& livePatch = lastLivePatch_;

    if (mtsClient_.hasMaster()) {
        int n = 0;
        while (n < 128) {
            const double h = mtsClient_.noteToHz(n, -1);
            const bool validHz = (h > 1.0 && std::isfinite(h));
            if (validHz)
                rtMtsHz_[static_cast<size_t>(n)] = h;
            if (!validHz)
                rtMtsHz_[static_cast<size_t>(n)] = 440.0 * std::exp2((double(n) - 69.0) / 12.0);
            ++n;
        }
        standalone_.setNoteFrequencyTable(&rtMtsHz_, false);
    }
    if (!mtsClient_.hasMaster() && hasCustomTuning_.load(std::memory_order_acquire))
        standalone_.setNoteFrequencyTable(&rtTuningHzBuf_.read(), true);
    if (!mtsClient_.hasMaster() && !hasCustomTuning_.load(std::memory_order_acquire))
        standalone_.setNoteFrequencyTable(nullptr, true);

    const int clampedLimit = std::clamp(rtSet.polyphonyLimit, 1, cz1::Cz1StandaloneEngine::kMaxVoices);
    const int effectivePoly = (rtSet.polyphonyLimit > 0)
        ? clampedLimit
        : cz1::Cz1StandaloneEngine::kMaxVoices;

    standalone_.setA4Hz(static_cast<float>(rtSet.masterTuneA4Hz));
    standalone_.setMasterTuneCents(static_cast<float>(rtSet.masterTuneCents));
    standalone_.setPolyLimit(effectivePoly);
    standalone_.setVoiceSpread(rtSet.voiceSpread);
    standalone_.setVintageDrift(rtSet.vintageDrift);
    standalone_.setBendRangeOverride(rtSet.pitchBendRangeOverride > 0 ? rtSet.pitchBendRangeOverride : -1);

    const bool useHwBoard = wantHwBoard
                         && boardLock.owns_lock()
                         && board_ != nullptr
                         && board_->isReady();
    if (useHwBoard) {
        board_->setSoloMode(livePatch.soloMode);
        board_->setPolyLimit(effectivePoly);
    }

    if (wantHwBoard && !boardLock.owns_lock())
        deferredMidi_.addEvents(midiMessages, 0, -1, 0);

    drainUiCommandsRt(useHwBoard);

    // Live knob -> Hardware edit-buffer sync (throttled cleanly to ~20 Hz)
    if (useHwBoard && hwToneSyncPending_.load(std::memory_order_acquire)) {
        if (rtHwSyncCooldownBlocks_ <= 0) {
            hwToneSyncPending_.store(false, std::memory_order_release);
            board_->applyToneViaSysex(cz1::packRawTone(livePatch));
            rtHwSyncCooldownBlocks_ = 4;
        } else {
            --rtHwSyncCooldownBlocks_;
        }
    }

    // Handle zero-sample MIDI blocks cleanly [SUITE-007]
    if (numSamples <= 0) {
        if (boardLock.owns_lock() && !deferredMidi_.isEmpty()) {
            for (const auto meta : deferredMidi_)
                processMidiSliceRt(meta.getMessage(), useHwBoard, rtSet);
            deferredMidi_.clear();
        }
        for (const auto meta : midiMessages)
            processMidiSliceRt(meta.getMessage(), useHwBoard, rtSet);
        if (useHwBoard)
            board_->stepNativeSamples(64);
        midiMessages.clear();
        publishSnapshotRt(useHwBoard, livePatch, 0.0f);
        return;
    }

    if (boardLock.owns_lock() && !deferredMidi_.isEmpty()) {
        for (const auto meta : deferredMidi_)
            processMidiSliceRt(meta.getMessage(), useHwBoard, rtSet);
        deferredMidi_.clear();
    }

    double bpm = 120.0;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            if (const auto hostBpm = pos->getBpm())
                bpm = *hostBpm;
        }
    }
    limiter_.setMasterVolumeDb(rtSet.masterVolumeDb);
    limiter_.setCeilingDb(rtSet.limiterCeilingDb);
    limiter_.setMode(suite::SafetyLimiter::effectiveMode(rtSet.limiterMode, rtSet.zeroLatencyMode));

    for (int c = 2; c < numCh; ++c)
        buffer.clear(c, 0, numSamples);

    // Fixed-size stack/member chunked rendering (zero heap allocation regardless of host block size)
    auto midiIt = midiMessages.cbegin();
    const auto midiEnd = midiMessages.cend();

    for (int chunkStart = 0; chunkStart < numSamples; chunkStart += kScratchFrames) {
        const int chunkLen = std::min(kScratchFrames, numSamples - chunkStart);
        const int chunkEnd = chunkStart + chunkLen;
        const bool isLastChunk = (chunkEnd >= numSamples);
        float* outL = scratchL_.data();
        float* outR = scratchR_.data();

        int localCursor = 0;
        while (midiIt != midiEnd) {
            const auto meta = *midiIt;
            const int clampedPos = std::clamp(meta.samplePosition, 0, numSamples);
            if (!isLastChunk && clampedPos >= chunkEnd)
                break;
            const int localPos = std::clamp(clampedPos - chunkStart, localCursor, chunkLen);
            if (localPos > localCursor) {
                const int slice = localPos - localCursor;
                if (useHwBoard)
                    board_->renderFrames(outL + localCursor, outR + localCursor, slice);
                else
                    standalone_.renderFrames(outL + localCursor, outR + localCursor, slice);
                localCursor = localPos;
            }
            processMidiSliceRt(meta.getMessage(), useHwBoard, rtSet);
            ++midiIt;
        }

        if (localCursor < chunkLen) {
            const int slice = chunkLen - localCursor;
            if (useHwBoard)
                board_->renderFrames(outL + localCursor, outR + localCursor, slice);
            else
                standalone_.renderFrames(outL + localCursor, outR + localCursor, slice);
        }

        const auto unisonParams = unisonRefs_.readWithCc(midiCc_);
        analogUnison_.process(outL, outR, chunkLen, unisonParams);
        postFx_.process(outL, outR, chunkLen, rtSet.postFx, bpm);
        limiter_.process(outL, outR, chunkLen);

        {
            auto& bridge = suite::StandaloneAudioBridge::instance();
            bridge.mixMetronomeIfEnabled(outL, outR, chunkLen, sampleRate_);
            const float* recChs[2] = { outL, outR };
            bridge.tapAudioBlock(recChs, 2, chunkLen);
        }

        if (!showcaseFreezeScope_) {
            for (int i = 0; i < chunkLen; i += 2) {
                scopeRingL_[scopeWritePos_] = outL[i];
                scopeRingR_[scopeWritePos_] = outR[i];
                scopeWritePos_ = (scopeWritePos_ + 1u) & 255u;
            }
        }

        if (numCh >= 2) {
            std::memcpy(buffer.getWritePointer(0) + chunkStart, outL, static_cast<size_t>(chunkLen) * sizeof(float));
            std::memcpy(buffer.getWritePointer(1) + chunkStart, outR, static_cast<size_t>(chunkLen) * sizeof(float));
        } else if (numCh == 1) {
            float* mono = buffer.getWritePointer(0) + chunkStart;
            for (int i = 0; i < chunkLen; ++i)
                mono[i] = 0.5f * (outL[i] + outR[i]);
        }
    }

    midiMessages.clear();
    if (useHwBoard && rtSet.midiOutEnabled) {
        board_->popMidiOutBytes(hwMidiOutScratch_);
        if (!hwMidiOutScratch_.empty())
            midiOutFramer_.pushBytesToMidiBuffer(hwMidiOutScratch_.data(), hwMidiOutScratch_.size(), 0, midiMessages);
    }

    if (rtMidiActivityHold_ > 0)
        --rtMidiActivityHold_;

    const double elapsedMs = std::max(0.0, juce::Time::getMillisecondCounterHiRes() - t0Ms);
    const double budgetMs = (static_cast<double>(numSamples) / std::max(8000.0, sampleRate_)) * 1000.0;
    const float cpuPct = (budgetMs > 0.01) ? static_cast<float>(std::clamp((elapsedMs / budgetMs) * 100.0, 0.0, 100.0)) : 0.0f;

    publishSnapshotRt(useHwBoard, livePatch, cpuPct);
}

void OpenAMCZ1Processor::formatStandaloneLcd(const cz1::Cz1Patch& p, std::array<char, 33>& outChars) const noexcept {
    static constexpr const char* kLineNames[4] = { "L:1   ", "L:2   ", "L:1+1'", "L:1+2'" };
    const int slot = std::clamp(currentPatchIdx_, 0, 63);
    const char bankLetter = static_cast<char>('A' + ((slot >> 3) & 7));
    const int toneDigit   = (slot & 7) + 1;

    const char* modeTag = "INT";
    const auto em = engineMode();
    if (em == EngineMode::CartRc10 || currentBankId_ == kBankIdRc10)
        modeTag = "C10";
    else if (em == EngineMode::CartRc30 || currentBankId_ == kBankIdRc30)
        modeTag = "C30";
    else if (currentBankId_ == kBankIdFactoryRom)
        modeTag = "PRE";

    char line0[17]{};
    char line1[17]{};
    std::snprintf(line0, sizeof(line0), "%-3s %c%d %s %c%c",
                  modeTag, bankLetter, toneDigit,
                  kLineNames[p.lineSelect & 3u],
                  (p.ringMod && (p.lineSelect & 3u) == 3u) ? 'R' : (p.noiseMod && (p.lineSelect & 3u) == 3u ? 'N' : ' '),
                  p.chorusOn ? 'C' : ' ');

    const char dirtyMark = patchDirty_.load(std::memory_order_relaxed) ? '*' : ' ';
    std::snprintf(line1, sizeof(line1), "%c%-15.15s", dirtyMark, p.name);

    outChars.fill(' ');
    for (int i = 0; i < 16; ++i) {
        outChars[static_cast<size_t>(i)]      = (line0[i] != '\0') ? line0[i] : ' ';
        outChars[static_cast<size_t>(16 + i)] = (line1[i] != '\0') ? line1[i] : ' ';
    }
    outChars[32] = '\0';
}

void OpenAMCZ1Processor::publishSnapshotRt(bool useHwBoard, const cz1::Cz1Patch& livePatch, float cpuPct) noexcept {
    UiSnapshot& snap = snapshotBuf_.writeSlot();
    snap.engineMode       = engineMode();
    snap.systemRomsLoaded = systemRomLoaded_.load(std::memory_order_relaxed);
    snap.rc10Loaded       = rc10Loaded_.load(std::memory_order_relaxed);
    snap.rc30Loaded       = rc30Loaded_.load(std::memory_order_relaxed);
    snap.midiActivity     = rtMidiActivityHold_ > 0;
    snap.cpuPercent       = cpuPct;
    snap.peakL            = limiter_.peakL();
    snap.peakR            = limiter_.peakR();
    snap.limiterGrDb      = limiter_.gainReductionDb();
    snap.limiterClipped   = limiter_.clipped();
    snap.heldNotesLo      = rtHeldLo_;
    snap.heldNotesHi      = rtHeldHi_;
    snap.pitchBend14      = rtPitchBend14_;
    snap.modWheel7        = rtModWheel7_;
    snap.aftertouch7      = rtAftertouch7_;
    snap.activeBankSlot0to63 = std::clamp(currentPatchIdx_, 0, 63);
    snap.patch            = livePatch;

    if (useHwBoard && board_ != nullptr) {
        std::array<char, 32> lcd32{};
        board_->lcd().render32(lcd32);
        std::memcpy(snap.lcdChars.data(), lcd32.data(), 32);
        snap.lcdChars[32]   = '\0';
        snap.lcdCursorPos   = board_->lcd().cursorVisible() ? board_->lcd().cursorPos32() : -1;
        snap.lcdCursorBlink = board_->lcd().cursorBlink();
        snap.voiceLevels    = board_->voiceLevels();
        int vCount = 0;
        for (float lv : snap.voiceLevels) {
            if (lv > 0.005f)
                ++vCount;
        }
        snap.activeVoices = vCount;
        snap.activeEnvStage.fill(-1);
        snap.liveDcwNorm1 = static_cast<float>(livePatch.line1.dcwEnv.level[0]) / 99.0f;
        snap.liveDcwNorm2 = static_cast<float>(livePatch.line2.dcwEnv.level[0]) / 99.0f;
    } else {
        formatStandaloneLcd(livePatch, snap.lcdChars);
        snap.lcdCursorPos   = -1;
        snap.lcdCursorBlink = false;
        const auto tel      = standalone_.telemetry();
        snap.activeVoices   = tel.activeVoices;
        snap.voiceLevels    = tel.voiceLevels;
        snap.activeEnvStage = tel.activeEnvStage;
        snap.liveDcwNorm1   = (tel.activeVoices > 0) ? tel.latestDcwNorm1
                                                     : static_cast<float>(livePatch.line1.dcwEnv.level[0]) / 99.0f;
        snap.liveDcwNorm2   = (tel.activeVoices > 0) ? tel.latestDcwNorm2
                                                     : static_cast<float>(livePatch.line2.dcwEnv.level[0]) / 99.0f;
    }

    for (size_t i = 0; i < 256; ++i) {
        const size_t idx = (scopeWritePos_ + i) & 255u;
        snap.scopeL[i] = scopeRingL_[idx];
        snap.scopeR[i] = scopeRingR_[idx];
    }

    snapshotBuf_.publish();
}

void OpenAMCZ1Processor::setShowcaseState(const cz1::Cz1Patch& p, uint64_t heldLo, uint64_t heldHi,
                                          int bend14, int mod7, int at7) {
    applyPatchToApvts(p, false);
    patchDirty_.store(false, std::memory_order_release);
    rtHeldLo_ = heldLo;
    rtHeldHi_ = heldHi;
    rtPitchBend14_ = bend14;
    rtModWheel7_ = mod7;
    rtAftertouch7_ = at7;

    // Render a warm multi-voice stereo chord into scopeRing so screenshots show genuine PD waveforms!
    standalone_.prepare(48000.0);
    standalone_.setPatch(p);
    standalone_.setPitchBend14(bend14);
    standalone_.setModWheel7(mod7);
    standalone_.setAftertouch7(at7);
    for (int n = 0; n < 64; ++n) {
        if ((heldLo >> n) & 1ULL)
            standalone_.noteOn(n, 108);
        if ((heldHi >> n) & 1ULL)
            standalone_.noteOn(64 + n, 108);
    }
    std::vector<float> tmpL(2048, 0.0f), tmpR(2048, 0.0f);
    standalone_.renderFrames(tmpL.data(), tmpR.data(), 2048);
    for (size_t i = 0; i < 256; ++i) {
        scopeRingL_[i] = tmpL[1536 + i * 2];
        scopeRingR_[i] = tmpR[1536 + i * 2];
    }
    limiter_.prepare(48000.0);
    limiter_.process(tmpL.data() + 1792, tmpR.data() + 1792, 256);
    scopeWritePos_ = 0;
    showcaseFreezeScope_ = true;
    publishSnapshotRt(false, p, 3.2f);
}

void OpenAMCZ1Processor::setEngineMode(EngineMode mode) {
    engineMode_.store(static_cast<uint8_t>(mode), std::memory_order_release);

    {
        std::scoped_lock lk(boardMutex_);
        if (board_ && board_->isReady()) {
            if (mode == EngineMode::CartRc10 && romSet_.rc10Info.present)
                board_->selectCartridge(cz1::CartridgeSlot::Rc10);
            else if (mode == EngineMode::CartRc30 && romSet_.rc30Info.present)
                board_->selectCartridge(cz1::CartridgeSlot::Rc30);
            else
                board_->selectCartridge(cz1::CartridgeSlot::None);

            board_->applyToneViaSysex(cz1::packRawTone(readCurrentPatchFromApvts()));
        }
    }

    if (mode == EngineMode::CartRc10 && findBank(kBankIdRc10) != nullptr)
        selectBankPatch(kBankIdRc10, std::clamp(currentPatchIdx_, 0, 63));
    else if (mode == EngineMode::CartRc30 && findBank(kBankIdRc30) != nullptr)
        selectBankPatch(kBankIdRc30, std::clamp(currentPatchIdx_, 0, 63));
    else if (mode == EngineMode::HardwareRom && findBank(kBankIdFactoryRom) != nullptr && currentBankId_ != kBankIdAlanM)
        selectBankPatch(kBankIdFactoryRom, std::clamp(currentPatchIdx_, 0, 63));

    if (lastSession_)
        lastSession_->markDirty();
}

bool OpenAMCZ1Processor::loadRomOrCartridgeFile(const juce::File& file, juce::String& outMessage) {
    if (!file.exists()) {
        outMessage = "File or folder not found: " + file.getFullPathName();
        return false;
    }

    cz1::Cz1RomSet candidate = romSet_;
    if (!cz1::ingestRomPath(candidate, file.getFullPathName().toStdString())) {
        outMessage = "No valid CZ-1 MainROM, SubROM, or RC-10/RC-30 cartridge image found in " + file.getFileName();
        return false;
    }

    {
        std::scoped_lock lk(boardMutex_);
        romSet_ = candidate;
        if (romSet_.hasSystemRoms()) {
            board_->prepare(sampleRate_);
            board_->loadRoms(romSet_, true);
            systemRomLoaded_.store(true, std::memory_order_release);
        }
        rc10Loaded_.store(romSet_.rc10Info.present, std::memory_order_release);
        rc30Loaded_.store(romSet_.rc30Info.present, std::memory_order_release);
    }

    {
        std::scoped_lock lk(metaMutex_);
        loadedRomPath_ = file.getFullPathName();
    }

    // Add / refresh dynamic Factory ROM, RC-10, and RC-30 banks in PatchBankManager
    auto upsertHwBank = [this](const char* id, const char* title, suite::BankKind kind,
                               const std::vector<cz1::RawCz1Tone>& tones) {
        if (tones.empty())
            return;
        if (auto* existing = findBankMut(id)) {
            existing->tones = tones;
            return;
        }
        StoredBank b;
        b.id = id;
        b.name = title;
        b.kind = kind;
        b.readOnly = true;
        b.tones = tones;
        banks_.push_back(std::move(b));
    };

    if (candidate.hasSystemRoms()) {
        std::vector<cz1::RawCz1Tone> factoryTones;
        if (cz1::extractFactoryRomTones(candidate.mainRom.data(), candidate.mainRom.size(),
                                        candidate.subRom.data(), candidate.subRom.size(), factoryTones)) {
            upsertHwBank(kBankIdFactoryRom, "CZ-1 Factory ROM", suite::BankKind::HardwareRom, factoryTones);
        }
    }
    if (candidate.rc10Info.present) {
        std::vector<cz1::RawCz1Tone> rc10Tones;
        if (cz1::extractCartridgeTones(candidate.cartRc10.data(), candidate.cartRc10.size(), rc10Tones))
            upsertHwBank(kBankIdRc10, "Cartridge RC-10", suite::BankKind::Cartridge, rc10Tones);
        patchManager_.setCartridgePath("rc10", file.getFullPathName());
    }
    if (candidate.rc30Info.present) {
        std::vector<cz1::RawCz1Tone> rc30Tones;
        if (cz1::extractCartridgeTones(candidate.cartRc30.data(), candidate.cartRc30.size(), rc30Tones))
            upsertHwBank(kBankIdRc30, "Cartridge RC-30", suite::BankKind::Cartridge, rc30Tones);
        patchManager_.setCartridgePath("rc30", file.getFullPathName());
    }

    rebuildPatchManager();

    juce::StringArray loadedParts;
    if (candidate.hasSystemRoms()) loadedParts.add("uPD7810 Main+Sub ROMs");
    if (candidate.rc10Info.present) loadedParts.add("RC-10 (64 tones)");
    if (candidate.rc30Info.present) loadedParts.add("RC-30 (64 tones)");
    if (candidate.customCartInfo.present) loadedParts.add("Custom Cartridge");
    outMessage = "Loaded: " + loadedParts.joinIntoString(", ");

    if (candidate.hasSystemRoms() && engineMode() == EngineMode::StandalonePd)
        setEngineMode(EngineMode::HardwareRom);
    else if (candidate.rc10Info.present && !candidate.hasSystemRoms())
        setEngineMode(EngineMode::CartRc10);

    return true;
}

bool OpenAMCZ1Processor::backupNvram(const juce::File& file) const {
    std::vector<uint8_t> nvram;
    {
        std::scoped_lock lk(boardMutex_);
        if (!board_ || !board_->isReady())
            return false;
        nvram = board_->saveNvram();
    }
    file.getParentDirectory().createDirectory();
    return file.replaceWithData(nvram.data(), nvram.size());
}

bool OpenAMCZ1Processor::restoreNvram(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb))
        return false;
    std::scoped_lock lk(boardMutex_);
    if (!board_ || !board_->isReady())
        return false;
    return board_->loadNvram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
}

bool OpenAMCZ1Processor::importSysexOrCartFile(const juce::File& file, juce::String& outMessage) {
    if (!file.existsAsFile()) {
        outMessage = "File not found: " + file.getFileName();
        return false;
    }

    if (file.hasFileExtension(".zip")) {
        const auto tmp = patchManager_.zipCacheDirectory().getChildFile(
            "imp_" + juce::String::toHexString(static_cast<juce::int64>(file.getFullPathName().hashCode64())));
        std::vector<juce::File> extracted;
        suite::PatchBankManager::extractZipToFolder(file, tmp, extracted, ".syx");
        const juce::File dstDir = userBanksDir();
        dstDir.createDirectory();
        int importedBanks = 0;
        juce::File lastSaved;
        for (const auto& ef : extracted) {
            juce::MemoryBlock em;
            std::vector<cz1::RawCz1Tone> checkTones;
            if (!ef.loadFileAsData(em) || em.getSize() == 0)
                continue;
            if (!cz1::parseSysexOrCartBytes(static_cast<const uint8_t*>(em.getData()), em.getSize(), checkTones)
                || checkTones.empty()) {
                continue;
            }
            const juce::File saved = dstDir.getChildFile(
                suite::WavDragButton::sanitizeExportStem(ef.getFileNameWithoutExtension(), "Imported_Bank") + ".syx");
            const auto bankSyx = cz1::encodeBankSysex(checkTones, 0, true);
            if (saved.replaceWithData(bankSyx.data(), bankSyx.size())) {
                lastSaved = saved;
                ++importedBanks;
            }
        }
        if (importedBanks > 0) {
            scanUserBanksFromDisk();
            rebuildPatchManager();
            const juce::String newId = "user_" + lastSaved.getFileNameWithoutExtension()
                .toLowerCase().retainCharacters("abcdefghijklmnopqrstuvwxyz0123456789_-");
            if (findBank(newId) != nullptr)
                selectBankPatch(newId, 0);
            outMessage = "Imported " + juce::String(importedBanks) + " CZ SysEx bank(s) from " + file.getFileName();
            return true;
        }
        return loadRomOrCartridgeFile(file, outMessage);
    }

    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() == 0) {
        outMessage = "Could not read file: " + file.getFileName();
        return false;
    }

    std::vector<cz1::RawCz1Tone> tones;
    if (!cz1::parseSysexOrCartBytes(static_cast<const uint8_t*>(mb.getData()), mb.getSize(), tones)
        || tones.empty()) {
        // Check if it is a ROM or cartridge image
        return loadRomOrCartridgeFile(file, outMessage);
    }

    if (tones.size() == 1) {
        const cz1::Cz1Patch p = cz1::unpackRawTone(tones[0]);
        currentCleanTone_ = tones[0];
        applyPatchToApvts(p, true);
        patchDirty_.store(false, std::memory_order_release);
        pushUndoSnapshot("import_patch");
        outMessage = "Imported single CZ tone: " + juce::String(p.name).trim();
        return true;
    }

    const juce::String baseName = file.getFileNameWithoutExtension();
    const juce::File dstDir = userBanksDir();
    dstDir.createDirectory();
    const juce::File savedFile = dstDir.getChildFile(suite::WavDragButton::sanitizeExportStem(baseName, "Imported_Bank") + ".syx");
    const auto bankSyx = cz1::encodeBankSysex(tones, 0, true);
    savedFile.replaceWithData(bankSyx.data(), bankSyx.size());

    scanUserBanksFromDisk();
    rebuildPatchManager();

    const juce::String newId = "user_" + savedFile.getFileNameWithoutExtension().toLowerCase().retainCharacters("abcdefghijklmnopqrstuvwxyz0123456789_-");
    if (findBank(newId) != nullptr)
        selectBankPatch(newId, 0);

    outMessage = "Imported " + juce::String(static_cast<int>(tones.size())) + "-tone bank: " + baseName;
    return true;
}

bool OpenAMCZ1Processor::exportCurrentPatchSysex(const juce::File& file, bool cz1Extended) const {
    const auto raw = cz1::packRawTone(readCurrentPatchFromApvts());
    const auto syx = cz1::encodeSingleSysex(raw, static_cast<uint8_t>(currentPatchIdx_ & 0x3F), 0, cz1Extended);
    file.getParentDirectory().createDirectory();
    return file.replaceWithData(syx.data(), syx.size());
}

bool OpenAMCZ1Processor::exportCurrentBankSysex(const juce::File& file, bool cz1Extended) const {
    return exportBankByIdSysex(currentBankId_, file, cz1Extended);
}

bool OpenAMCZ1Processor::exportBankByIdSysex(const juce::String& bankId,
                                             const juce::File& file,
                                             bool cz1Extended) const {
    const auto* bank = findBank(bankId.isEmpty() ? currentBankId_ : bankId);
    if (bank == nullptr || bank->tones.empty())
        return false;
    auto tones = bank->tones;
    if (bank->id == currentBankId_ && currentPatchIdx_ >= 0
        && static_cast<size_t>(currentPatchIdx_) < tones.size()) {
        tones[static_cast<size_t>(currentPatchIdx_)] = cz1::packRawTone(readCurrentPatchFromApvts());
    }
    const auto syx = cz1::encodeBankSysex(tones, 0, cz1Extended);
    file.getParentDirectory().createDirectory();
    return file.replaceWithData(syx.data(), syx.size());
}

bool OpenAMCZ1Processor::exportUserBanksZip(const juce::File& zipFile) const {
    std::vector<std::pair<juce::String, juce::File>> diskFiles;
    std::vector<std::pair<juce::String, juce::MemoryBlock>> memFiles;

    if (patchManager_.databaseFile().existsAsFile())
        diskFiles.emplace_back("patch-db.json", patchManager_.databaseFile());

    for (const auto& b : banks_) {
        if (b.kind != suite::BankKind::User || b.tones.empty())
            continue;
        const auto syx = cz1::encodeBankSysex(b.tones, 0, true);
        memFiles.emplace_back("UserBanks/" + suite::WavDragButton::sanitizeExportStem(b.name, "User_Bank") + ".syx",
                              juce::MemoryBlock(syx.data(), syx.size()));
    }
    if (memFiles.empty()) {
        const auto raw = cz1::packRawTone(readCurrentPatchFromApvts());
        const auto syx = cz1::encodeSingleSysex(raw, static_cast<uint8_t>(currentPatchIdx_ & 0x3F), 0, true);
        memFiles.emplace_back("UserBanks/" + suite::WavDragButton::sanitizeExportStem(currentPatchName(), "CZ1_Tone") + ".syx",
                              juce::MemoryBlock(syx.data(), syx.size()));
    }
    return suite::PatchBankManager::writeZipPack(zipFile, diskFiles, memFiles);
}

void OpenAMCZ1Processor::selectBankPatch(const juce::String& bankId, int slotIdx) {
    const auto* bank = findBank(bankId);
    if (bank == nullptr || bank->tones.empty())
        return;

    const int clamped = std::clamp(slotIdx, 0, static_cast<int>(bank->tones.size()) - 1);
    currentBankId_    = bankId;
    currentPatchIdx_  = clamped;
    currentCleanTone_ = bank->tones[static_cast<size_t>(clamped)];

    const cz1::Cz1Patch p = cz1::unpackRawTone(currentCleanTone_);
    {
        std::scoped_lock lk(metaMutex_);
        currentPatchName_ = juce::String(p.name).trim();
        if (currentPatchName_.isEmpty())
            currentPatchName_ = "TONE " + juce::String(clamped + 1);
    }

    applyPatchToApvts(p, true);
    patchDirty_.store(false, std::memory_order_release);
    patchManager_.recordRecent(bankId + "::" + juce::String(clamped));
    pushUndoSnapshot("load_patch");
    updateHostDisplay(ChangeDetails{}.withProgramChanged(true));
    if (lastSession_)
        lastSession_->markDirty();
}

void OpenAMCZ1Processor::selectCurrentBankSlot(int slot0to63) {
    selectBankPatch(currentBankId_, slot0to63);
}

void OpenAMCZ1Processor::stepPatch(int delta) {
    const auto* bank = findBank(currentBankId_);
    if (bank == nullptr || bank->tones.empty())
        return;
    const int n = static_cast<int>(bank->tones.size());
    const int next = ((currentPatchIdx_ + delta) % n + n) % n;
    selectBankPatch(currentBankId_, next);
}

void OpenAMCZ1Processor::loadInitPatch() {
    const cz1::Cz1Patch init = cz1::makeInitPatch();
    currentCleanTone_ = cz1::packRawTone(init);
    {
        std::scoped_lock lk(metaMutex_);
        currentPatchName_ = "INIT PD TONE";
    }
    applyPatchToApvts(init, true);
    patchDirty_.store(false, std::memory_order_release);
    pushUndoSnapshot("init_patch");
}

void OpenAMCZ1Processor::loadMutatedPatch(float amount01) {
    const float amt = std::clamp(amount01, 0.02f, 1.0f);
    cz1::Cz1Patch p = readCurrentPatchFromApvts();
    std::mt19937 rng(static_cast<uint32_t>(juce::Time::getHighResolutionTicks() & 0xFFFFFFFFu));
    auto jitter = [&](uint8_t cur, int lo, int hi, float span) -> uint8_t {
        std::uniform_real_distribution<float> dist(-span * amt, span * amt);
        return static_cast<uint8_t>(std::clamp<int>(int(cur) + int(std::lround(dist(rng))), lo, hi));
    };

    p.detuneFine   = jitter(p.detuneFine, 0, 40, 14.0f);
    p.vibratoRate  = jitter(p.vibratoRate, 20, 85, 18.0f);
    p.vibratoDepth = jitter(p.vibratoDepth, 0, 35, 12.0f);
    if (amt > 0.35f) {
        std::uniform_int_distribution<int> wDist(0, 7);
        p.line1.wave1 = static_cast<uint8_t>(wDist(rng));
        p.line2.wave1 = static_cast<uint8_t>(wDist(rng));
    }
    for (auto* ln : { &p.line1, &p.line2 }) {
        for (int s = 0; s <= ln->dcwEnv.endStep && s < 8; ++s) {
            ln->dcwEnv.rate[static_cast<size_t>(s)]  = jitter(ln->dcwEnv.rate[static_cast<size_t>(s)], 12, 99, 22.0f);
            if (s < ln->dcwEnv.endStep)
                ln->dcwEnv.level[static_cast<size_t>(s)] = jitter(ln->dcwEnv.level[static_cast<size_t>(s)], 10, 99, 24.0f);
        }
        for (int s = 0; s <= ln->dcaEnv.endStep && s < 8; ++s)
            ln->dcaEnv.rate[static_cast<size_t>(s)] = jitter(ln->dcaEnv.rate[static_cast<size_t>(s)], 14, 99, 20.0f);
    }

    applyPatchToApvts(p, true);
    patchDirty_.store(true, std::memory_order_release);
    pushUndoSnapshot("mutate_patch");
}

void OpenAMCZ1Processor::revertCurrentPatch() {
    const cz1::Cz1Patch p = cz1::unpackRawTone(currentCleanTone_);
    applyPatchToApvts(p, true);
    patchDirty_.store(false, std::memory_order_release);
    pushUndoSnapshot("revert_patch");
}

void OpenAMCZ1Processor::copyLine1EnvelopesToLine2() {
    cz1::Cz1Patch p = readCurrentPatchFromApvts();
    p.line2.dcoEnv = p.line1.dcoEnv;
    p.line2.dcwEnv = p.line1.dcwEnv;
    p.line2.dcaEnv = p.line1.dcaEnv;
    p.line2.wave1  = p.line1.wave1;
    p.line2.wave2  = p.line1.wave2;
    p.line2.dcwKeyFollow = p.line1.dcwKeyFollow;
    p.line2.dcaKeyFollow = p.line1.dcaKeyFollow;
    p.line2.dcaVelocity  = p.line1.dcaVelocity;
    p.line2.dcwVelocity  = p.line1.dcwVelocity;
    p.line2.dcoVelocity  = p.line1.dcoVelocity;
    applyPatchToApvts(p, true);
    patchDirty_.store(true, std::memory_order_release);
    pushUndoSnapshot("copy_l1_to_l2");
}

void OpenAMCZ1Processor::resetEnvelope(int envIdx) {
    const cz1::Cz1Patch init = cz1::makeInitPatch();
    cz1::Cz1Patch cur = readCurrentPatchFromApvts();
    const cz1::Cz1Env8* src[6] = {
        &init.line1.dcoEnv, &init.line1.dcwEnv, &init.line1.dcaEnv,
        &init.line2.dcoEnv, &init.line2.dcwEnv, &init.line2.dcaEnv
    };
    cz1::Cz1Env8* dst[6] = {
        &cur.line1.dcoEnv, &cur.line1.dcwEnv, &cur.line1.dcaEnv,
        &cur.line2.dcoEnv, &cur.line2.dcwEnv, &cur.line2.dcaEnv
    };
    const int idx = std::clamp(envIdx, 0, 5);
    *dst[idx] = *src[idx];
    applyPatchToApvts(cur, true);
    patchDirty_.store(true, std::memory_order_release);
    pushUndoSnapshot("reset_env");
}

void OpenAMCZ1Processor::saveUserBankToDisk(const StoredBank& bank) const {
    if (bank.readOnly || bank.tones.empty())
        return;
    juce::File dst = bank.backingFile;
    if (dst == juce::File())
        dst = userBanksDir().getChildFile(suite::WavDragButton::sanitizeExportStem(bank.name, "User_Bank") + ".syx");
    dst.getParentDirectory().createDirectory();
    const auto syx = cz1::encodeBankSysex(bank.tones, 0, true);
    dst.replaceWithData(syx.data(), syx.size());
}

void OpenAMCZ1Processor::createUserBank(const juce::String& bankName) {
    const juce::String stem = suite::WavDragButton::sanitizeExportStem(bankName, "User Bank");
    const auto root = userBanksDir();
    root.createDirectory();
    juce::File dst = root.getChildFile(stem + ".syx");
    if (dst.existsAsFile())
        dst = root.getNonexistentChildFile(stem, ".syx", true);

    StoredBank b;
    b.id = "user_" + dst.getFileNameWithoutExtension().toLowerCase().retainCharacters("abcdefghijklmnopqrstuvwxyz0123456789_-");
    b.name = dst.getFileNameWithoutExtension();
    b.kind = suite::BankKind::User;
    b.readOnly = false;
    b.backingFile = dst;

    auto starter = cz1::makeInitPatch();
    std::snprintf(starter.name, sizeof(starter.name), "USER PD TONE");
    const auto starterRaw = cz1::packRawTone(starter);
    b.tones.assign(64, starterRaw);

    const auto newId = b.id;
    saveUserBankToDisk(b);
    scanUserBanksFromDisk();
    rebuildPatchManager();
    if (findBank(newId) != nullptr)
        selectBankPatch(newId, 0);
}

void OpenAMCZ1Processor::renameUserBank(const juce::String& bankId, const juce::String& newName) {
    auto* b = findBankMut(bankId);
    if (b == nullptr || b->readOnly || newName.trim().isEmpty())
        return;
    const bool wasCurrent = (currentBankId_ == bankId);
    const juce::File oldFile = b->backingFile;
    b->name = suite::WavDragButton::sanitizeExportStem(newName, "User Bank");
    b->backingFile = userBanksDir().getChildFile(b->name + ".syx");
    const juce::String newId = "user_" + b->backingFile.getFileNameWithoutExtension()
        .toLowerCase().retainCharacters("abcdefghijklmnopqrstuvwxyz0123456789_-");
    saveUserBankToDisk(*b);
    if (oldFile.existsAsFile() && oldFile != b->backingFile)
        oldFile.deleteFile();
    scanUserBanksFromDisk();
    rebuildPatchManager();
    if (wasCurrent && findBank(newId) != nullptr)
        currentBankId_ = newId;
}

void OpenAMCZ1Processor::duplicateUserBank(const juce::String& bankId) {
    const auto* src = findBank(bankId);
    if (src == nullptr)
        return;
    StoredBank dup = *src;
    dup.name = src->name + " Copy";
    dup.kind = suite::BankKind::User;
    dup.readOnly = false;
    const auto root = userBanksDir();
    root.createDirectory();
    const auto stem = suite::WavDragButton::sanitizeExportStem(dup.name, "User Bank Copy");
    dup.backingFile = root.getChildFile(stem + ".syx");
    if (dup.backingFile.existsAsFile())
        dup.backingFile = root.getNonexistentChildFile(stem, ".syx", true);
    saveUserBankToDisk(dup);
    scanUserBanksFromDisk();
    rebuildPatchManager();
}

void OpenAMCZ1Processor::deleteUserBank(const juce::String& bankId) {
    auto* b = findBankMut(bankId);
    if (b == nullptr || b->readOnly)
        return;
    if (b->backingFile.existsAsFile())
        b->backingFile.deleteFile();
    scanUserBanksFromDisk();
    rebuildPatchManager();
    if (findBank(currentBankId_) == nullptr)
        selectBankPatch(kBankIdAlanM, 0);
}

void OpenAMCZ1Processor::savePatchToUserBank(const juce::String& name,
                                             const juce::String& category,
                                             bool saveAsNew,
                                             const juce::String& preferredBankId) {
    cz1::Cz1Patch p = readCurrentPatchFromApvts();
    const juce::String cleanName = (name.trim().isEmpty() ? currentPatchName() : name.trim()).substring(0, 16);
    std::snprintf(p.name, sizeof(p.name), "%s", cleanName.toRawUTF8());
    {
        std::scoped_lock lk(metaMutex_);
        currentPatchName_ = cleanName;
    }
    apvtsDirty_.store(true, std::memory_order_release);

    const cz1::RawCz1Tone packed = cz1::packRawTone(p);
    StoredBank* target = nullptr;
    if (preferredBankId.isNotEmpty()) {
        if (auto* pref = findBankMut(preferredBankId)) {
            if (!pref->readOnly && pref->kind == suite::BankKind::User)
                target = pref;
        }
    }
    if (target == nullptr && !saveAsNew) {
        if (auto* cur = findBankMut(currentBankId_)) {
            if (!cur->readOnly && cur->kind == suite::BankKind::User)
                target = cur;
        }
    }
    if (target == nullptr) {
        for (auto& b : banks_) {
            if (!b.readOnly && b.kind == suite::BankKind::User) {
                target = &b;
                break;
            }
        }
    }
    if (target == nullptr) {
        createUserBank("User Bank");
        target = findBankMut("user_user_bank");
        if (target == nullptr) {
            for (auto& b : banks_) {
                if (!b.readOnly && b.kind == suite::BankKind::User) {
                    target = &b;
                    break;
                }
            }
        }
    }
    if (target == nullptr || target->tones.empty())
        return;

    auto isBlankUserTone = [](const cz1::RawCz1Tone& raw) {
        const auto up = cz1::unpackRawTone(raw);
        const auto nm = juce::String(up.name).trim().toUpperCase();
        return nm.isEmpty() || nm == "USER PD TONE" || nm == "INIT PD TONE" || suite::isInitPatchName(nm);
    };

    const int n = static_cast<int>(target->tones.size());
    int slot = std::clamp(currentPatchIdx_, 0, n - 1);
    if (saveAsNew || target->id != currentBankId_) {
        int chosen = -1;
        const int startIdx = (target->id == currentBankId_) ? ((slot + 1) % n) : 0;
        for (int step = 0; step < n; ++step) {
            const int cand = (startIdx + step) % n;
            if (isBlankUserTone(target->tones[static_cast<size_t>(cand)])) {
                chosen = cand;
                break;
            }
        }
        if (chosen >= 0) {
            slot = chosen;
            target->tones[static_cast<size_t>(slot)] = packed;
        } else if (n < 128) {
            target->tones.push_back(packed);
            slot = static_cast<int>(target->tones.size()) - 1;
        } else {
            slot = startIdx;
            target->tones[static_cast<size_t>(slot)] = packed;
        }
    } else {
        target->tones[static_cast<size_t>(slot)] = packed;
    }

    saveUserBankToDisk(*target);
    currentBankId_ = target->id;
    currentPatchIdx_ = slot;
    currentCleanTone_ = packed;
    patchDirty_.store(false, std::memory_order_release);
    rebuildPatchManager();

    if (category.isNotEmpty() && category != "All") {
        const juce::String uri = currentBankId_ + "::" + juce::String(currentPatchIdx_);
        auto meta = patchManager_.metadataFor(uri);
        meta.customCategory = category;
        patchManager_.setMetadata(uri, meta);
    }
}

void OpenAMCZ1Processor::renameUserPatch(const juce::String& bankId, int slotIndex, const juce::String& newName) {
    const auto clean = newName.trim().substring(0, 16);
    if (clean.isEmpty())
        return;
    auto* b = findBankMut(bankId);
    if (b == nullptr || b->readOnly || slotIndex < 0 || static_cast<size_t>(slotIndex) >= b->tones.size())
        return;
    auto unpacked = cz1::unpackRawTone(b->tones[static_cast<size_t>(slotIndex)]);
    std::snprintf(unpacked.name, sizeof(unpacked.name), "%s", clean.toRawUTF8());
    b->tones[static_cast<size_t>(slotIndex)] = cz1::packRawTone(unpacked);
    if (currentBankId_ == bankId && currentPatchIdx_ == slotIndex) {
        currentCleanTone_ = b->tones[static_cast<size_t>(slotIndex)];
        std::scoped_lock lk(metaMutex_);
        currentPatchName_ = clean;
        apvtsDirty_.store(true, std::memory_order_release);
    }
    saveUserBankToDisk(*b);
    rebuildPatchManager();
}

void OpenAMCZ1Processor::duplicateUserPatch(const juce::String& bankId, int slotIndex) {
    auto* b = findBankMut(bankId);
    if (b == nullptr || b->readOnly || slotIndex < 0 || static_cast<size_t>(slotIndex) >= b->tones.size())
        return;
    auto copyPatch = cz1::unpackRawTone(b->tones[static_cast<size_t>(slotIndex)]);
    const juce::String dupName = (juce::String(copyPatch.name).trim().substring(0, 12) + " CPY").substring(0, 16);
    std::snprintf(copyPatch.name, sizeof(copyPatch.name), "%s", dupName.toRawUTF8());
    const auto packed = cz1::packRawTone(copyPatch);

    const int n = static_cast<int>(b->tones.size());
    int dstSlot = (slotIndex + 1) % n;
    for (int step = 0; step < n; ++step) {
        const int cand = (slotIndex + 1 + step) % n;
        const auto up = cz1::unpackRawTone(b->tones[static_cast<size_t>(cand)]);
        const auto nm = juce::String(up.name).trim().toUpperCase();
        if (nm.isEmpty() || nm == "USER PD TONE" || nm == "INIT PD TONE" || suite::isInitPatchName(nm)) {
            dstSlot = cand;
            break;
        }
    }
    b->tones[static_cast<size_t>(dstSlot)] = packed;
    saveUserBankToDisk(*b);
    rebuildPatchManager();
}

void OpenAMCZ1Processor::deleteUserPatch(const juce::String& bankId, int slotIndex) {
    auto* b = findBankMut(bankId);
    if (b == nullptr || b->readOnly || slotIndex < 0 || static_cast<size_t>(slotIndex) >= b->tones.size())
        return;
    auto blank = cz1::makeInitPatch();
    std::snprintf(blank.name, sizeof(blank.name), "USER PD TONE");
    b->tones[static_cast<size_t>(slotIndex)] = cz1::packRawTone(blank);
    if (currentBankId_ == bankId && currentPatchIdx_ == slotIndex) {
        currentCleanTone_ = b->tones[static_cast<size_t>(slotIndex)];
        std::scoped_lock lk(metaMutex_);
        currentPatchName_ = "USER PD TONE";
        apvtsDirty_.store(true, std::memory_order_release);
    }
    saveUserBankToDisk(*b);
    rebuildPatchManager();
}

void OpenAMCZ1Processor::copyPatchToClipboard() {
    clipboardTone_ = cz1::packRawTone(readCurrentPatchFromApvts());
    hasClipboardTone_ = true;
}

void OpenAMCZ1Processor::pastePatchFromClipboard() {
    if (!hasClipboardTone_)
        return;
    const cz1::Cz1Patch p = cz1::unpackRawTone(clipboardTone_);
    {
        std::scoped_lock lk(metaMutex_);
        const auto nm = juce::String(p.name).trim();
        if (nm.isNotEmpty())
            currentPatchName_ = nm;
    }
    applyPatchToApvts(p, true);
    patchDirty_.store(true, std::memory_order_release);
    pushUndoSnapshot("paste_patch");
}

void OpenAMCZ1Processor::rescanUserBanks() {
    scanUserBanksFromDisk();
    rebuildPatchManager();
}

void OpenAMCZ1Processor::sendUiButton(cz1::Cz1Button btn, bool pressed) noexcept {
    UiCmd cmd{};
    cmd.type = UiCmd::Type::Button;
    cmd.a = static_cast<uint8_t>(btn);
    cmd.b = pressed ? 1u : 0u;
    uiQueue_.push(cmd);
}

void OpenAMCZ1Processor::sendUiNoteOn(int midiNote, int velocity) noexcept {
    UiCmd cmd{};
    cmd.type = UiCmd::Type::NoteOn;
    cmd.a = static_cast<uint8_t>(std::clamp(midiNote, 0, 127));
    cmd.b = static_cast<uint8_t>(std::clamp(velocity, 0, 127));
    uiQueue_.push(cmd);
}

void OpenAMCZ1Processor::sendUiNoteOff(int midiNote) noexcept {
    UiCmd cmd{};
    cmd.type = UiCmd::Type::NoteOff;
    cmd.a = static_cast<uint8_t>(std::clamp(midiNote, 0, 127));
    uiQueue_.push(cmd);
}

void OpenAMCZ1Processor::sendUiPitchBend(int value14) noexcept {
    UiCmd cmd{};
    cmd.type = UiCmd::Type::PitchBend;
    cmd.v16 = static_cast<int16_t>(std::clamp(value14, 0, 16383));
    uiQueue_.push(cmd);
}

void OpenAMCZ1Processor::sendUiModWheel(int value7) noexcept {
    UiCmd cmd{};
    cmd.type = UiCmd::Type::ModWheel;
    cmd.a = static_cast<uint8_t>(std::clamp(value7, 0, 127));
    uiQueue_.push(cmd);
}

void OpenAMCZ1Processor::sendUiAftertouch(int value7) noexcept {
    UiCmd cmd{};
    cmd.type = UiCmd::Type::Aftertouch;
    cmd.a = static_cast<uint8_t>(std::clamp(value7, 0, 127));
    uiQueue_.push(cmd);
}

void OpenAMCZ1Processor::sendUiSustain(bool down) noexcept {
    UiCmd cmd{};
    cmd.type = UiCmd::Type::Sustain;
    cmd.a = down ? 1u : 0u;
    uiQueue_.push(cmd);
}

void OpenAMCZ1Processor::triggerPanic() noexcept {
    limiter_.clearClip();
    UiCmd cmd{};
    cmd.type = UiCmd::Type::Panic;
    uiQueue_.push(cmd);
}

juce::MemoryBlock OpenAMCZ1Processor::capturePatchBlock() const {
    juce::ValueTree state = const_cast<juce::AudioProcessorValueTreeState&>(apvts_).copyState();
    state.setProperty("patchName", currentPatchName(), nullptr);
    state.setProperty("bankId", currentBankId_, nullptr);
    state.setProperty("patchIdx", currentPatchIdx_, nullptr);
    state.setProperty("dirty", patchDirty_.load(std::memory_order_acquire), nullptr);
    juce::MemoryBlock mb;
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, mb);
    return mb;
}

void OpenAMCZ1Processor::applyPatchBlock(const juce::MemoryBlock& mb) {
    if (mb.getSize() == 0)
        return;
    auto xml = getXmlFromBinary(mb.getData(), static_cast<int>(mb.getSize()));
    if (xml == nullptr)
        return;
    const juce::ValueTree tree = juce::ValueTree::fromXml(*xml);
    if (!tree.isValid())
        return;

    suppressParamListener_.store(true, std::memory_order_release);
    for (int i = 0; i < tree.getNumChildren(); ++i) {
        const auto child = tree.getChild(i);
        if (!child.hasType("PARAM"))
            continue;
        const juce::String id = child.getProperty("id").toString();
        if (midiCc_.isLocked(id))
            continue;
        if (auto* p = apvts_.getParameter(id)) {
            const float plain = static_cast<float>(static_cast<double>(child.getProperty("value")));
            p->setValueNotifyingHost(std::clamp(p->convertTo0to1(plain), 0.0f, 1.0f));
        }
    }
    suppressParamListener_.store(false, std::memory_order_release);

    {
        std::scoped_lock lk(metaMutex_);
        currentPatchName_ = tree.getProperty("patchName", currentPatchName_).toString();
    }
    currentBankId_ = tree.getProperty("bankId", currentBankId_).toString();
    currentPatchIdx_ = static_cast<int>(tree.getProperty("patchIdx", currentPatchIdx_));
    patchDirty_.store(static_cast<bool>(tree.getProperty("dirty", false)), std::memory_order_release);
    apvtsDirty_.store(true, std::memory_order_release);
    hwToneSyncPending_.store(true, std::memory_order_release);
}

void OpenAMCZ1Processor::selectAbSlot(int slot) {
    abSlots_.selectSlot(slot,
                        [this]() { return capturePatchBlock(); },
                        [this](const juce::MemoryBlock& s) { applyPatchBlock(s); });
}

void OpenAMCZ1Processor::copyAbSlot() {
    abSlots_.copyActiveToOther([this]() { return capturePatchBlock(); });
}

void OpenAMCZ1Processor::undoEdit() {
    juce::MemoryBlock out;
    if (undo_.undo(out))
        applyPatchBlock(out);
}

void OpenAMCZ1Processor::redoEdit() {
    juce::MemoryBlock out;
    if (undo_.redo(out))
        applyPatchBlock(out);
}

void OpenAMCZ1Processor::pushUndoSnapshot(const juce::String& tag) {
    undo_.pushSnapshot(capturePatchBlock(), tag);
}

void OpenAMCZ1Processor::pushRtSettings() noexcept {
    rtSettingsBuf_.publish(settings_.rt);
}

void OpenAMCZ1Processor::updateReportedLatency() {
    const auto effMode = suite::SafetyLimiter::effectiveMode(settings_.rt.limiterMode, settings_.rt.zeroLatencyMode);
    setLatencySamples(suite::SafetyLimiter::latencyForMode(effMode));
}

void OpenAMCZ1Processor::clearActiveNoteMapRt() noexcept {
    for (auto& chMap : rtActiveNoteMap_)
        chMap.fill(-1);
}

void OpenAMCZ1Processor::rebuildCustomTuningTable() {
    tuningTable_.resetTo12Tet(440.0, 0.0);
    bool loaded = false;
    if (settings_.tunFilePath.isNotEmpty()) {
        const juce::File f(settings_.tunFilePath);
        if (f.existsAsFile())
            loaded = tuningTable_.loadTunText(f.loadFileAsString().toStdString());
    } else if (settings_.sclFilePath.isNotEmpty()) {
        const juce::File sf(settings_.sclFilePath);
        if (sf.existsAsFile()) {
            std::string kbmText;
            if (settings_.kbmFilePath.isNotEmpty()) {
                const juce::File kf(settings_.kbmFilePath);
                if (kf.existsAsFile())
                    kbmText = kf.loadFileAsString().toStdString();
            }
            loaded = tuningTable_.loadSclText(sf.loadFileAsString().toStdString(), kbmText);
        }
    }
    auto& slot = rtTuningHzBuf_.writeSlot();
    for (int n = 0; n < 128; ++n)
        slot[static_cast<size_t>(n)] = tuningTable_.noteToHz(n, nullptr);
    rtTuningHzBuf_.publish();
    hasCustomTuning_.store(loaded && tuningTable_.isCustomLoaded(), std::memory_order_release);
}

void OpenAMCZ1Processor::applyExtendedSettings(const suite::ExtendedSettings& s) {
    settings_ = s;
    keybedVisible_.store(settings_.keyboardVisible, std::memory_order_release);
    rebuildCustomTuningTable();
    pushRtSettings();
    updateReportedLatency();
    if (lastSession_)
        lastSession_->markDirty();
}

void OpenAMCZ1Processor::saveDefaultSettings() {
    const juce::File prefsOverride = (opts_.isolatedDataDir != juce::File())
        ? opts_.isolatedDataDir.getChildFile("extended-preferences.xml")
        : juce::File{};
    settings_.saveDefaults(kPluginFolderName, prefsOverride);
}

void OpenAMCZ1Processor::setKeybedVisible(bool visible) {
    keybedVisible_.store(visible, std::memory_order_release);
    settings_.keyboardVisible = visible;
}

juce::File OpenAMCZ1Processor::renderWavPreviewClip() {
    // Offline 2.4-second stereo preview chord (C3 - G3 - E4 - B4) [SUITE-040]
    constexpr double kSr = 48000.0;
    constexpr int kNoteOnFrames  = 67200; // 1.40 s held
    constexpr int kReleaseFrames = 48000; // 1.00 s release
    constexpr int kTotalFrames   = kNoteOnFrames + kReleaseFrames;

    cz1::Cz1StandaloneEngine offlineEngine;
    offlineEngine.prepare(kSr);
    const cz1::Cz1Patch p = readCurrentPatchFromApvts();
    offlineEngine.setPatch(p);

    static constexpr int kChord[4] = { 48, 55, 64, 71 };
    for (int n : kChord)
        offlineEngine.noteOn(n, 108);

    juce::AudioBuffer<float> buf(2, kTotalFrames);
    buf.clear();
    float* l = buf.getWritePointer(0);
    float* r = buf.getWritePointer(1);

    offlineEngine.renderFrames(l, r, kNoteOnFrames);
    for (int n : kChord)
        offlineEngine.noteOff(n);
    offlineEngine.renderFrames(l + kNoteOnFrames, r + kNoteOnFrames, kReleaseFrames);

    suite::AnalogUnisonEnsemble offlineUnison;
    offlineUnison.prepare(kSr);
    offlineUnison.process(l, r, kTotalFrames, unisonRefs_.readWithCc(midiCc_));

    // Gentle 40 ms tail fade-out for zero-click loop/clip boundary
    constexpr int kFade = 1920;
    for (int i = 0; i < kFade; ++i) {
        const float g = static_cast<float>(kFade - 1 - i) / static_cast<float>(kFade);
        l[kTotalFrames - kFade + i] *= g;
        r[kTotalFrames - kFade + i] *= g;
    }

    const juce::String clipName = "OpenAM-CZ1_" + currentPatchName();
    return suite::WavDragButton::writeTempWav(clipName, buf, kSr);
}

void OpenAMCZ1Processor::syncPendingMidiProgramMessageThread() {
    const int pc = pendingMidiPcSlot_.exchange(-1, std::memory_order_acq_rel);
    if (pc < 0)
        return;

    juce::String targetBank = currentBankId_;
    if (pendingMidiBankMsb_ >= 0 && pendingMidiBankLsb_ >= 0) {
        const auto resolved = patchManager_.resolveMidiBank(pendingMidiBankMsb_, pendingMidiBankLsb_);
        if (resolved.isNotEmpty() && findBank(resolved) != nullptr)
            targetBank = resolved;
    }
    selectBankPatch(targetBank, pc);
}

juce::String OpenAMCZ1Processor::currentPatchName() const {
    std::scoped_lock lk(metaMutex_);
    return currentPatchName_;
}

juce::String OpenAMCZ1Processor::currentBankId() const {
    return currentBankId_;
}

suite::HardwareRomInfo OpenAMCZ1Processor::buildHardwareRomInfo(
    std::function<void()> onBrowse,
    std::function<void()> onBackup,
    std::function<void()> onRestore) const {
    suite::HardwareRomInfo info;
    info.isHardwareEmulator = true;
    info.expectedFiles = "CZ-1_MainROM_A154.bin (32 KB) + CZ-1_SubROM.bin (16 KB) [+ RC-10 / RC-30]";
    {
        std::scoped_lock lk(metaMutex_);
        info.loadedPath = loadedRomPath_;
    }
    {
        std::scoped_lock lk(boardMutex_);
        if (romSet_.hasSystemRoms()) {
            info.firmwareRevision = romSet_.firmwareRevision;
            info.crc32Hex = "Main:" + juce::String(cz1::formatHex32(romSet_.mainInfo.crc32))
                          + " Sub:" + juce::String(cz1::formatHex32(romSet_.subInfo.crc32));
            info.sha256 = juce::String(romSet_.mainInfo.sha256).substring(0, 24) + "...";
            info.dspTelemetry = "3x stacked (2x uPD7810 @ 15 MHz + 2x uPD933 @ 4.48 MHz) — 24-Voice / 48-Osc PD";
        } else {
            info.firmwareRevision = "Zero-ROM Standalone 24-Voice (48-Osc) PD Mode";
            info.crc32Hex = "-";
            info.sha256 = "-";
            info.dspTelemetry = "6x uPD933 ASIC Phase Distortion Core @ 40 kHz (24-Voice / 48-Osc)";
        }
    }
    info.onBrowseRom    = std::move(onBrowse);
    info.onBackupNvram  = std::move(onBackup);
    info.onRestoreNvram = std::move(onRestore);
    return info;
}

bool OpenAMCZ1Processor::loadScalaFile(const juce::File& f) {
    if (!f.existsAsFile())
        return false;
    suite::TuningTable probe;
    std::string kbmText;
    if (settings_.kbmFilePath.isNotEmpty()) {
        const juce::File kf(settings_.kbmFilePath);
        if (kf.existsAsFile())
            kbmText = kf.loadFileAsString().toStdString();
    }
    if (!probe.loadSclText(f.loadFileAsString().toStdString(), kbmText))
        return false;
    settings_.sclFilePath = f.getFullPathName();
    settings_.tunFilePath.clear();
    rebuildCustomTuningTable();
    return true;
}

bool OpenAMCZ1Processor::loadKbmFile(const juce::File& f) {
    if (!f.existsAsFile())
        return false;
    settings_.kbmFilePath = f.getFullPathName();
    if (settings_.sclFilePath.isNotEmpty()) {
        rebuildCustomTuningTable();
        return hasCustomTuning_.load(std::memory_order_acquire);
    }
    return true;
}

bool OpenAMCZ1Processor::loadTunFile(const juce::File& f) {
    if (!f.existsAsFile())
        return false;
    suite::TuningTable probe;
    if (!probe.loadTunText(f.loadFileAsString().toStdString()))
        return false;
    settings_.tunFilePath = f.getFullPathName();
    settings_.sclFilePath.clear();
    settings_.kbmFilePath.clear();
    rebuildCustomTuningTable();
    return true;
}

void OpenAMCZ1Processor::resetMicrotuning() {
    settings_.sclFilePath.clear();
    settings_.kbmFilePath.clear();
    settings_.tunFilePath.clear();
    rebuildCustomTuningTable();
}

int OpenAMCZ1Processor::getNumPrograms() {
    const auto* b = findBank(currentBankId_);
    return (b != nullptr && !b->tones.empty()) ? static_cast<int>(b->tones.size()) : 64;
}

int OpenAMCZ1Processor::getCurrentProgram() {
    return currentPatchIdx_;
}

void OpenAMCZ1Processor::setCurrentProgram(int index) {
    selectBankPatch(currentBankId_, index);
}

const juce::String OpenAMCZ1Processor::getProgramName(int index) {
    const auto* b = findBank(currentBankId_);
    if (b != nullptr && index >= 0 && index < static_cast<int>(b->tones.size()))
        return extractTrimmedToneName(b->tones[static_cast<size_t>(index)]);
    return "Program " + juce::String(index + 1);
}

void OpenAMCZ1Processor::changeProgramName(int index, const juce::String& newName) {
    if (index == currentPatchIdx_) {
        std::scoped_lock lk(metaMutex_);
        currentPatchName_ = newName.trim().substring(0, 16);
        apvtsDirty_.store(true, std::memory_order_release);
    }
}

void OpenAMCZ1Processor::getStateInformation(juce::MemoryBlock& destData) {
    auto root = std::make_unique<juce::XmlElement>("OpenAMCZ1State");
    root->setAttribute("version", 1);
    root->setAttribute("patchName", currentPatchName());
    root->setAttribute("bankId", currentBankId_);
    root->setAttribute("patchIdx", currentPatchIdx_);
    root->setAttribute("patchDirty", patchDirty_.load(std::memory_order_acquire));
    root->setAttribute("engineMode", static_cast<int>(engineMode()));

    {
        std::scoped_lock lk(metaMutex_);
        if (loadedRomPath_.isNotEmpty())
            root->setAttribute("romPath", loadedRomPath_);
    }

    juce::ValueTree apvtsTree = apvts_.copyState();
    midiCc_.writeState(apvtsTree);
    if (auto apvtsXml = apvtsTree.createXml())
        root->addChildElement(apvtsXml.release());

    if (auto extXml = settings_.toXml())
        root->addChildElement(extXml.release());

    if (auto abXml = abSlots_.toXml())
        root->addChildElement(abXml.release());

    copyXmlToBinary(*root, destData);
}

void OpenAMCZ1Processor::setStateInformation(const void* data, int sizeInBytes) {
    if (lastSession_ && lastSession_->shouldIgnoreIncomingState())
        return;

    auto root = getXmlFromBinary(data, sizeInBytes);
    if (root == nullptr || !root->hasTagName("OpenAMCZ1State"))
        return;

    auto suppress = lastSession_
        ? std::make_optional(lastSession_->suppressMarkingDirty())
        : std::nullopt;

    const bool lockMaster = settings_.rt.lockMasterSection;
    const float prevVolDb = settings_.rt.masterVolumeDb;
    const int prevLimMode = settings_.rt.limiterMode;

    if (auto* extXml = root->getChildByName("OpenAMExtendedSettings")) {
        settings_.fromXml(extXml);
        if (lockMaster) {
            settings_.rt.masterVolumeDb = prevVolDb;
            settings_.rt.limiterMode    = prevLimMode;
            settings_.rt.lockMasterSection = true;
        }
        keybedVisible_.store(settings_.keyboardVisible, std::memory_order_release);
        rebuildCustomTuningTable();
    }

    const juce::String savedRom = root->getStringAttribute("romPath");
    if (savedRom.isNotEmpty() && !isSystemRomLoaded()) {
        const juce::File rf(savedRom);
        if (rf.exists()) {
            juce::String msg;
            loadRomOrCartridgeFile(rf, msg);
        }
    }

    if (auto* apvtsXml = root->getChildByName(apvts_.state.getType())) {
        suppressParamListener_.store(true, std::memory_order_release);
        const juce::ValueTree vt = juce::ValueTree::fromXml(*apvtsXml);
        apvts_.replaceState(vt);
        suite::resetMissingUnisonParams(apvts_, apvtsXml);
        for (auto* p : getParameters())
            if (auto* b = dynamic_cast<juce::AudioParameterBool*>(p))
                p->setValue(b->get() ? 1.0f : 0.0f);
        midiCc_.restoreState(vt);
        suppressParamListener_.store(false, std::memory_order_release);
    }

    if (auto* abXml = root->getChildByName("OpenAMAbCompare"))
        abSlots_.fromXml(abXml);

    {
        std::scoped_lock lk(metaMutex_);
        currentPatchName_ = root->getStringAttribute("patchName", currentPatchName_);
    }
    currentBankId_   = root->getStringAttribute("bankId", currentBankId_);
    currentPatchIdx_ = root->getIntAttribute("patchIdx", currentPatchIdx_);
    patchDirty_.store(root->getBoolAttribute("patchDirty", false), std::memory_order_release);

    const auto restoredMode = static_cast<EngineMode>(std::clamp(root->getIntAttribute("engineMode", 0), 0, 3));
    engineMode_.store(static_cast<uint8_t>(restoredMode), std::memory_order_release);

    pushRtSettings();
    updateReportedLatency();
    apvtsDirty_.store(true, std::memory_order_release);
    hwToneSyncPending_.store(true, std::memory_order_release);
    const cz1::Cz1Patch restoredPatch = readCurrentPatchFromApvts();
    standalone_.setPatch(restoredPatch);
    publishSnapshotRt(false, restoredPatch, 0.0f);
    suppress.reset();
    if (lastSession_)
        lastSession_->onExternalStateRestored();
}

juce::AudioProcessorEditor* OpenAMCZ1Processor::createEditor() {
    return new OpenAMCZ1Editor(*this);
}

} // namespace cz1_plugin

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new cz1_plugin::OpenAMCZ1Processor();
}
