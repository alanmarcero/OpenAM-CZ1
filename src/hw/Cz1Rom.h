// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cz1 {

struct Cz1RomChipInfo {
    bool present = false;
    std::string sourceName;
    uint32_t crc32 = 0u;
    std::string sha256;
    size_t size = 0u;
};

struct Cz1RomSet {
    static constexpr size_t kMainRomSize = 32768u;
    static constexpr size_t kSubRomSize  = 16384u;
    static constexpr size_t kCartSize    = 16384u;

    // Verified factory ROM & cartridge CRC32s
    static constexpr uint32_t kCrcMainRomA154 = 0xa970ee65u;
    static constexpr uint32_t kCrcSubRom      = 0x3cf23c4eu;
    static constexpr uint32_t kCrcCartRc10_32 = 0xd1f1c6a6u;
    static constexpr uint32_t kCrcCartRc30_32 = 0xb54454a7u;

    std::array<uint8_t, kMainRomSize> mainRom{};
    std::array<uint8_t, kSubRomSize>  subRom{};
    std::array<uint8_t, kCartSize>    cartRc10{};
    std::array<uint8_t, kCartSize>    cartRc30{};
    std::array<uint8_t, kCartSize>    cartCustom{};

    Cz1RomChipInfo mainInfo{};
    Cz1RomChipInfo subInfo{};
    Cz1RomChipInfo rc10Info{};
    Cz1RomChipInfo rc30Info{};
    Cz1RomChipInfo customCartInfo{};

    std::string firmwareRevision;
    std::string warning;

    bool hasSystemRoms() const noexcept { return mainInfo.present && subInfo.present; }
    bool hasAnyCartridge() const noexcept {
        return rc10Info.present || rc30Info.present || customCartInfo.present;
    }
    void clear() noexcept { *this = Cz1RomSet{}; }
};

uint32_t computeCrc32(const uint8_t* data, size_t len) noexcept;
std::string computeSha256Hex(const uint8_t* data, size_t len);
std::string formatHex32(uint32_t v);

bool ingestRomBlob(Cz1RomSet& set, const std::string& sourceName,
                   const uint8_t* data, size_t len);
int ingestZipBytes(Cz1RomSet& set, const uint8_t* zipData, size_t zipLen);
bool ingestRomPath(Cz1RomSet& set, const std::string& path);

} // namespace cz1
