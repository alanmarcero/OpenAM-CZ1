// SPDX-License-Identifier: MPL-2.0
#include "hw/CpuUpd7810.h"

#include <utility>

namespace cz1 {

namespace {

constexpr uint8_t parity7(uint8_t n) noexcept {
    return static_cast<uint8_t>(((n >> 6) ^ (n >> 5) ^ (n >> 4) ^ (n >> 3) ^ (n >> 2) ^ (n >> 1) ^ n) & 1u);
}

constexpr uint8_t parity8(uint8_t n) noexcept {
    return static_cast<uint8_t>(((n >> 7) ^ parity7(n)) & 1u);
}

// Base opcode L0/L1 clear mask: all clear L0|L1 except LXI H,w (0x34) & MVI L,xx (0x6F) which preserve L0,
// and MVI A,xx (0x69) which preserves L1.
constexpr uint8_t clearMaskForBaseOp(uint8_t op) noexcept {
    if (op == 0x34 || op == 0x6F)
        return CpuUpd7810::kFlagL1;
    if (op == 0x69)
        return CpuUpd7810::kFlagL0;
    return CpuUpd7810::kFlagL0 | CpuUpd7810::kFlagL1;
}

constexpr uint8_t baseOpLen(uint8_t op) noexcept {
    switch (op) {
        case 0x04: case 0x05: case 0x14: case 0x15: case 0x24: case 0x25:
        case 0x34: case 0x35: case 0x40: case 0x44: case 0x45: case 0x54:
        case 0x55: case 0x65: case 0x71: case 0x75:
            return 3;
        case 0x01: case 0x07: case 0x16: case 0x17: case 0x20: case 0x26:
        case 0x27: case 0x30: case 0x36: case 0x37: case 0x46: case 0x47:
        case 0x49: case 0x4A: case 0x4B: case 0x4E: case 0x4F: case 0x56:
        case 0x57: case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C:
        case 0x5D: case 0x5E: case 0x5F: case 0x63: case 0x66: case 0x67:
        case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D:
        case 0x6E: case 0x6F: case 0x76: case 0x77:
        case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D:
        case 0x7E: case 0x7F:
        case 0xAB: case 0xAF: case 0xBB: case 0xBF:
            return 2;
        default:
            return 1;
    }
}

constexpr uint8_t baseSkipCycles(uint8_t op) noexcept {
    const uint8_t len = baseOpLen(op);
    if (len == 3)
        return 10;
    if (len == 2)
        return 7;
    if (op >= 0xAC && op <= 0xAE)
        return 7;
    if (op >= 0xBC && op <= 0xBE)
        return 7;
    return 4;
}

constexpr bool isPrefixOp(uint8_t op) noexcept {
    return op == 0x48 || op == 0x4C || op == 0x4D || op == 0x60
        || op == 0x64 || op == 0x70 || op == 0x74;
}

} // namespace

CpuUpd7810::CpuUpd7810() {
    reset();
}

void CpuUpd7810::reset() {
    const auto paPull = s_.paPullups;
    const auto pbPull = s_.pbPullups;
    const auto pcPull = s_.pcPullups;
    const auto pdPull = s_.pdPullups;
    const auto pfPull = s_.pfPullups;
    const auto prevIram = s_.iram;
    s_ = State{};
    s_.paPullups = paPull;
    s_.pbPullups = pbPull;
    s_.pcPullups = pcPull;
    s_.pdPullups = pdPull;
    s_.pfPullups = pfPull;
    s_.iram = prevIram;
    s_.mm = 0x08;
    s_.ma = 0xFF;
    s_.mb = 0xFF;
    s_.mc = 0xFF;
    s_.mf = 0xFF;
    s_.tmm = 0xFF;
    s_.etmm = 0xFF;
    s_.panm = 0xFF;
    s_.mkl = 0xFF;
    s_.mkh = 0xFF;
    s_.int2Phys = 1;
    s_.rxd = 1;
    s_.txd = 1;
    s_.rxs = 0xFFFF;
}

uint8_t CpuUpd7810::readMem(uint16_t addr) const {
    if (addr >= 0xFF00 && (s_.mm & 0x08) != 0)
        return s_.iram[addr & 0xFF];
    if (onMemRead)
        return onMemRead(addr);
    return 0xFF;
}

void CpuUpd7810::writeMem(uint16_t addr, uint8_t val) {
    if (addr >= 0xFF00 && (s_.mm & 0x08) != 0) {
        s_.iram[addr & 0xFF] = val;
        return;
    }
    if (onMemWrite)
        onMemWrite(addr, val);
}

uint8_t CpuUpd7810::fetch8() {
    const uint8_t v = readMem(s_.pc);
    s_.pc = static_cast<uint16_t>(s_.pc + 1);
    return v;
}

uint16_t CpuUpd7810::fetch16() {
    const uint8_t lo = fetch8();
    const uint8_t hi = fetch8();
    return static_cast<uint16_t>((uint16_t(hi) << 8) | lo);
}

void CpuUpd7810::push8(uint8_t v) {
    s_.sp = static_cast<uint16_t>(s_.sp - 1);
    writeMem(s_.sp, v);
}

void CpuUpd7810::push16(uint16_t w) {
    push8(static_cast<uint8_t>(w >> 8));
    push8(static_cast<uint8_t>(w & 0xFF));
}

uint8_t CpuUpd7810::pop8() {
    const uint8_t v = readMem(s_.sp);
    s_.sp = static_cast<uint16_t>(s_.sp + 1);
    return v;
}

uint16_t CpuUpd7810::pop16() {
    const uint8_t lo = pop8();
    const uint8_t hi = pop8();
    return static_cast<uint16_t>((uint16_t(hi) << 8) | lo);
}

uint8_t& CpuUpd7810::reg8ByIndex(uint8_t idx) noexcept {
    switch (idx & 7u) {
        case 0: return s_.v;
        case 1: return s_.a;
        case 2: return s_.b;
        case 3: return s_.c;
        case 4: return s_.d;
        case 5: return s_.e;
        case 6: return s_.h;
        default: return s_.l;
    }
}

uint8_t CpuUpd7810::readPortC() {
    uint8_t inVal = 0xFF;
    if (s_.mc != 0 && onPortRead)
        inVal = onPortRead(Port::C);
    uint8_t data = static_cast<uint8_t>((inVal & s_.mc) | (s_.pcOut & ~s_.mc));
    if (s_.mcc & 0x01) data = static_cast<uint8_t>((data & ~0x01) | ((s_.txd & 1) ? 0x01 : 0x00));
    if (s_.mcc & 0x02) {
        if (onRxdRead)
            s_.rxd = static_cast<uint8_t>(onRxdRead() & 1);
        data = static_cast<uint8_t>((data & ~0x02) | ((s_.rxd & 1) ? 0x02 : 0x00));
    }
    if (s_.mcc & 0x04) data = static_cast<uint8_t>((data & ~0x04) | ((s_.sck & 1) ? 0x04 : 0x00));
    if (s_.mcc & 0x08) data = static_cast<uint8_t>((data & ~0x08) | ((s_.int2Phys & 1) ? 0x08 : 0x00));
    if (s_.mcc & 0x10) data = static_cast<uint8_t>((data & ~0x10) | ((s_.to & 1) ? 0x10 : 0x00));
    if (s_.mcc & 0x20) data = static_cast<uint8_t>((data & ~0x20) | ((s_.ci & 1) ? 0x20 : 0x00));
    if (s_.mcc & 0x40) data = static_cast<uint8_t>((data & ~0x40) | ((s_.co0 & 1) ? 0x40 : 0x00));
    if (s_.mcc & 0x80) data = static_cast<uint8_t>((data & ~0x80) | ((s_.co1 & 1) ? 0x80 : 0x00));
    return data;
}

void CpuUpd7810::writePortC(uint8_t data) {
    data = static_cast<uint8_t>((data & ~s_.mc) | (s_.pcPullups & s_.mc));
    if (s_.mcc & 0x01) data = static_cast<uint8_t>((data & ~0x01) | ((s_.txd & 1) ? 0x01 : 0x00));
    if (s_.mcc & 0x02) data = static_cast<uint8_t>((data & ~0x02) | ((s_.rxd & 1) ? 0x02 : 0x00));
    if (s_.mcc & 0x04) data = static_cast<uint8_t>((data & ~0x04) | ((s_.sck & 1) ? 0x04 : 0x00));
    if (s_.mcc & 0x08) data = static_cast<uint8_t>((data & ~0x08) | ((s_.int2Phys & 1) ? 0x08 : 0x00));
    if (s_.mcc & 0x10) data = static_cast<uint8_t>((data & ~0x10) | ((s_.to & 1) ? 0x10 : 0x00));
    if (s_.mcc & 0x20) data = static_cast<uint8_t>((data & ~0x20) | ((s_.ci & 1) ? 0x20 : 0x00));
    if (s_.mcc & 0x40) data = static_cast<uint8_t>((data & ~0x40) | ((s_.co0 & 1) ? 0x40 : 0x00));
    if (s_.mcc & 0x80) data = static_cast<uint8_t>((data & ~0x80) | ((s_.co1 & 1) ? 0x80 : 0x00));
    if (onPortWrite)
        onPortWrite(Port::C, data);
}

uint8_t CpuUpd7810::readPort(Port p) {
    switch (p) {
        case Port::A: {
            const uint8_t inVal = (s_.ma != 0 && onPortRead) ? onPortRead(Port::A) : 0xFF;
            return static_cast<uint8_t>((inVal & s_.ma) | (s_.paOut & ~s_.ma));
        }
        case Port::B: {
            const uint8_t inVal = (s_.mb != 0 && onPortRead) ? onPortRead(Port::B) : 0xFF;
            return static_cast<uint8_t>((inVal & s_.mb) | (s_.pbOut & ~s_.mb));
        }
        case Port::C:
            return readPortC();
        case Port::D: {
            if ((s_.mm & 0x07) == 0x00)
                return onPortRead ? onPortRead(Port::D) : 0xFF;
            if ((s_.mm & 0x07) == 0x01)
                return s_.pdOut;
            return 0xFF;
        }
        case Port::F: {
            const uint8_t inVal = (s_.mf != 0 && onPortRead) ? onPortRead(Port::F) : 0xFF;
            uint8_t data = static_cast<uint8_t>((inVal & s_.mf) | (s_.pfOut & ~s_.mf));
            const uint8_t mode = static_cast<uint8_t>(s_.mm & 0x06);
            if (mode == 0x02) data |= 0x0F;
            if (mode == 0x04) data |= 0x3F;
            if (mode == 0x06) data = 0xFF;
            return data;
        }
        case Port::T:
            return onPortRead ? onPortRead(Port::T) : 0x00;
    }
    return 0xFF;
}

void CpuUpd7810::writePort(Port p, uint8_t data) {
    switch (p) {
        case Port::A: {
            s_.paOut = data;
            const uint8_t out = static_cast<uint8_t>((data & ~s_.ma) | (s_.paPullups & s_.ma));
            if (onPortWrite) onPortWrite(Port::A, out);
            return;
        }
        case Port::B: {
            s_.pbOut = data;
            const uint8_t out = static_cast<uint8_t>((data & ~s_.mb) | (s_.pbPullups & s_.mb));
            if (onPortWrite) onPortWrite(Port::B, out);
            return;
        }
        case Port::C:
            s_.pcOut = data;
            writePortC(data);
            return;
        case Port::D: {
            s_.pdOut = data;
            if ((s_.mm & 0x07) == 0x00) {
                if (onPortWrite) onPortWrite(Port::D, s_.pdPullups);
                return;
            }
            if ((s_.mm & 0x07) == 0x01) {
                if (onPortWrite) onPortWrite(Port::D, s_.pdOut);
            }
            return;
        }
        case Port::F: {
            s_.pfOut = data;
            uint8_t out = static_cast<uint8_t>((data & ~s_.mf) | (s_.pfPullups & s_.mf));
            const uint8_t mode = static_cast<uint8_t>(s_.mm & 0x06);
            if (mode == 0x02) out |= 0x0F;
            if (mode == 0x04) out |= 0x3F;
            if (mode == 0x06) out |= 0xFF;
            if (onPortWrite) onPortWrite(Port::F, out);
            return;
        }
        case Port::T:
            return;
    }
}

void CpuUpd7810::writeSmh(uint8_t data) {
    if (((s_.smh & 0x04) == 0) && ((data & 0x04) != 0))
        s_.irr |= kIntFST;
    s_.smh = data;
}

void CpuUpd7810::writeEom(uint8_t data) {
    s_.eom = data;
    if ((s_.eom & 0x0C) == 0x04) {
        s_.lv0 = 0;
        s_.eom &= 0xFB;
    } else if ((s_.eom & 0x0C) == 0x08) {
        s_.lv0 = 1;
        s_.eom &= 0xF7;
    }
    if (s_.eom & 0x01) {
        co0OutputChange();
        s_.eom &= 0xFE;
    }
    if ((s_.eom & 0xC0) == 0x40) {
        s_.lv1 = 0;
        s_.eom &= 0xBF;
    } else if ((s_.eom & 0xC0) == 0x80) {
        s_.lv1 = 1;
        s_.eom &= 0x7F;
    }
    if (s_.eom & 0x10) {
        co1OutputChange();
        s_.eom &= 0xEF;
    }
}

void CpuUpd7810::writeTxb(uint8_t data) {
    s_.txb = data;
    s_.txbuf = 1;
    if (onSerialTxByte && (s_.smh & 0x04) != 0)
        onSerialTxByte(data);
}

uint8_t CpuUpd7810::readSpecial4C(uint8_t op2) {
    switch (op2) {
        case 0xC0: return readPort(Port::A);
        case 0xC1: return readPort(Port::B);
        case 0xC2: return readPort(Port::C);
        case 0xC3: return readPort(Port::D);
        case 0xC5: return readPort(Port::F);
        case 0xC6: return s_.mkh;
        case 0xC7: return s_.mkl;
        case 0xC8: return s_.anm;
        case 0xC9: return s_.smh;
        case 0xCB: return s_.eom;
        case 0xCD: return s_.tmm;
        case 0xCE: return readPort(Port::T);
        case 0xD9: return s_.rxb;
        case 0xE0: return s_.cr[0];
        case 0xE1: return s_.cr[1];
        case 0xE2: return s_.cr[2];
        case 0xE3: return s_.cr[3];
        default:   return 0xFF;
    }
}

void CpuUpd7810::writeSpecial4D(uint8_t op2, uint8_t val) {
    switch (op2) {
        case 0xC0: writePort(Port::A, val); return;
        case 0xC1: writePort(Port::B, val); return;
        case 0xC2: writePort(Port::C, val); return;
        case 0xC3: writePort(Port::D, val); return;
        case 0xC5: writePort(Port::F, val); return;
        case 0xC6: s_.mkh = val; return;
        case 0xC7: s_.mkl = val; return;
        case 0xC8: s_.anm = val; return;
        case 0xC9: writeSmh(val); return;
        case 0xCA: s_.sml = val; return;
        case 0xCB: writeEom(val); return;
        case 0xCC: s_.etmm = val; return;
        case 0xCD: s_.tmm = val; return;
        case 0xD0: s_.mm = val; return;
        case 0xD1: s_.mcc = val; writePortC(s_.pcOut); return;
        case 0xD2: s_.ma = val; writePort(Port::A, s_.paOut); return;
        case 0xD3: s_.mb = val; writePort(Port::B, s_.pbOut); return;
        case 0xD4: s_.mc = val; writePortC(s_.pcOut); return;
        case 0xD7: s_.mf = val; writePort(Port::F, s_.pfOut); return;
        case 0xD8: writeTxb(val); return;
        case 0xDA: s_.tm0 = val; return;
        case 0xDB: s_.tm1 = val; return;
        case 0xE5: s_.mt = val; return;
        case 0xE8: s_.zcm = val; return;
        default:   return;
    }
}

bool CpuUpd7810::decodeSpecial64(uint8_t op2, uint8_t& outSfrCode) const noexcept {
    // 4-bit sr2 code = (bit7 << 3) | bits2..0
    const uint8_t code = static_cast<uint8_t>(((op2 & 0x80u) >> 4) | (op2 & 0x07u));
    switch (code) {
        case 0x0: // PA
        case 0x1: // PB
        case 0x2: // PC
        case 0x3: // PD
        case 0x5: // PF
        case 0x6: // MKH
        case 0x7: // MKL
        case 0x8: // ANM
        case 0x9: // SMH
        case 0xB: // EOM
        case 0xD: // TMM
            outSfrCode = code;
            return true;
        default:
            return false;
    }
}

uint8_t CpuUpd7810::readSpecial64(uint8_t sfrCode) {
    return readSpecial4C(static_cast<uint8_t>(0xC0u | sfrCode));
}

void CpuUpd7810::writeSpecial64(uint8_t sfrCode, uint8_t val) {
    writeSpecial4D(static_cast<uint8_t>(0xC0u | sfrCode), val);
}

void CpuUpd7810::setZ(uint16_t val) noexcept {
    if (val == 0)
        s_.psw |= kFlagZ;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagZ);
}

void CpuUpd7810::zhcAdd8(uint8_t after, uint8_t before, uint8_t carry) noexcept {
    setZ(after);
    if (after == before)
        s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (carry & kFlagCY));
    else if (after < before)
        s_.psw |= kFlagCY;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagCY);

    if ((after & 0x0Fu) < (before & 0x0Fu))
        s_.psw |= kFlagHC;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagHC);
}

void CpuUpd7810::zhcSub8(uint8_t after, uint8_t before, uint8_t carry) noexcept {
    setZ(after);
    if (after == before)
        s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (carry & kFlagCY));
    else if (after > before)
        s_.psw |= kFlagCY;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagCY);

    if ((after & 0x0Fu) > (before & 0x0Fu))
        s_.psw |= kFlagHC;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagHC);
}

void CpuUpd7810::zhcSubWide(uint32_t after, uint32_t before, uint8_t carry, uint32_t zeroMask) noexcept {
    if ((after & zeroMask) == 0)
        s_.psw |= kFlagZ;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagZ);

    if (after == before)
        s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (carry & kFlagCY));
    else if (after > before)
        s_.psw |= kFlagCY;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagCY);

    if ((after & 0x0Fu) > (before & 0x0Fu))
        s_.psw |= kFlagHC;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagHC);
}

void CpuUpd7810::zhcAdd16(uint16_t after, uint16_t before, uint8_t carry) noexcept {
    setZ(after);
    if (after == before)
        s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (carry & kFlagCY));
    else if (after < before)
        s_.psw |= kFlagCY;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagCY);

    if ((after & 0x0Fu) < (before & 0x0Fu))
        s_.psw |= kFlagHC;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagHC);
}

void CpuUpd7810::zhcSub16(uint16_t after, uint16_t before, uint8_t carry) noexcept {
    setZ(after);
    if (after == before)
        s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (carry & kFlagCY));
    else if (after > before)
        s_.psw |= kFlagCY;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagCY);

    if ((after & 0x0Fu) > (before & 0x0Fu))
        s_.psw |= kFlagHC;
    else
        s_.psw &= static_cast<uint8_t>(~kFlagHC);
}

// Unified 8-bit ALU operation across groups 0..15:
// 0=?, 1=ANA/ANI, 2=XRA/XRI, 3=ORA/ORI, 4=ADDNC/ADINC, 5=GTA/GTI, 6=SUBNB/SUINB, 7=LTA/LTI,
// 8=ADD/ADI, 9=ONA/ONI, 10=ADC/ACI, 11=OFFA/OFFI, 12=SUB/SUI, 13=NEA/NEI, 14=SBB/SBI, 15=EQA/EQI
uint8_t CpuUpd7810::aluOp8(uint8_t opKind, uint8_t lhs, uint8_t rhs, bool& writeBack) {
    writeBack = true;
    switch (opKind & 0x0Fu) {
        case 0x0:
            return rhs; // MVI
        case 0x1: { // ANA / ANI
            const uint8_t r = static_cast<uint8_t>(lhs & rhs);
            setZ(r);
            return r;
        }
        case 0x2: { // XRA / XRI
            const uint8_t r = static_cast<uint8_t>(lhs ^ rhs);
            setZ(r);
            return r;
        }
        case 0x3: { // ORA / ORI
            const uint8_t r = static_cast<uint8_t>(lhs | rhs);
            setZ(r);
            return r;
        }
        case 0x4: { // ADDNC / ADINC
            const uint8_t r = static_cast<uint8_t>(lhs + rhs);
            zhcAdd8(r, lhs, 0);
            if ((s_.psw & kFlagCY) == 0)
                s_.psw |= kFlagSK;
            return r;
        }
        case 0x5: { // GTA / GTI
            writeBack = false;
            const uint16_t tmp = static_cast<uint16_t>(uint16_t(lhs) - uint16_t(rhs) - 1u);
            zhcSubWide(tmp, lhs, 0, 0xFFFFu);
            if ((s_.psw & kFlagCY) == 0)
                s_.psw |= kFlagSK;
            return lhs;
        }
        case 0x6: { // SUBNB / SUINB
            const uint8_t r = static_cast<uint8_t>(lhs - rhs);
            zhcSub8(r, lhs, 0);
            if ((s_.psw & kFlagCY) == 0)
                s_.psw |= kFlagSK;
            return r;
        }
        case 0x7: { // LTA / LTI
            writeBack = false;
            const uint8_t tmp = static_cast<uint8_t>(lhs - rhs);
            zhcSub8(tmp, lhs, 0);
            if ((s_.psw & kFlagCY) != 0)
                s_.psw |= kFlagSK;
            return lhs;
        }
        case 0x8: { // ADD / ADI
            const uint8_t r = static_cast<uint8_t>(lhs + rhs);
            zhcAdd8(r, lhs, 0);
            return r;
        }
        case 0x9: { // ONA / ONI
            writeBack = false;
            const uint8_t r = static_cast<uint8_t>(lhs & rhs);
            setZ(r);
            if ((s_.psw & kFlagZ) == 0)
                s_.psw |= kFlagSK;
            return lhs;
        }
        case 0xA: { // ADC / ACI
            const uint8_t cy = static_cast<uint8_t>(s_.psw & kFlagCY);
            const uint8_t r = static_cast<uint8_t>(lhs + rhs + cy);
            zhcAdd8(r, lhs, cy);
            return r;
        }
        case 0xB: { // OFFA / OFFI
            writeBack = false;
            const uint8_t r = static_cast<uint8_t>(lhs & rhs);
            setZ(r);
            if ((s_.psw & kFlagZ) != 0)
                s_.psw |= kFlagSK;
            return lhs;
        }
        case 0xC: { // SUB / SUI
            const uint8_t r = static_cast<uint8_t>(lhs - rhs);
            zhcSub8(r, lhs, 0);
            return r;
        }
        case 0xD: { // NEA / NEI
            writeBack = false;
            const uint8_t tmp = static_cast<uint8_t>(lhs - rhs);
            zhcSub8(tmp, lhs, 0);
            if ((s_.psw & kFlagZ) == 0)
                s_.psw |= kFlagSK;
            return lhs;
        }
        case 0xE: { // SBB / SBI
            const uint8_t cy = static_cast<uint8_t>(s_.psw & kFlagCY);
            const uint8_t r = static_cast<uint8_t>(lhs - rhs - cy);
            zhcSub8(r, lhs, cy);
            return r;
        }
        default: { // 0xF: EQA / EQI
            writeBack = false;
            const uint8_t tmp = static_cast<uint8_t>(lhs - rhs);
            zhcSub8(tmp, lhs, 0);
            if ((s_.psw & kFlagZ) != 0)
                s_.psw |= kFlagSK;
            return lhs;
        }
    }
}

void CpuUpd7810::aluOp16(uint8_t opKind, uint16_t rhs) {
    switch (opKind & 0x0Fu) {
        case 0x1: // DAN
            s_.ea = static_cast<uint16_t>(s_.ea & rhs);
            setZ(s_.ea);
            return;
        case 0x2: // DXR
            s_.ea = static_cast<uint16_t>(s_.ea ^ rhs);
            setZ(s_.ea);
            return;
        case 0x3: // DOR
            s_.ea = static_cast<uint16_t>(s_.ea | rhs);
            setZ(s_.ea);
            return;
        case 0x4: { // DADDNC
            const uint16_t r = static_cast<uint16_t>(s_.ea + rhs);
            zhcAdd16(r, s_.ea, 0);
            s_.ea = r;
            if ((s_.psw & kFlagCY) == 0)
                s_.psw |= kFlagSK;
            return;
        }
        case 0x5: { // DGT
            const uint32_t tmp = uint32_t(s_.ea) - uint32_t(rhs) - 1u;
            zhcSubWide(tmp, s_.ea, 0, 0xFFFFFFFFu);
            if ((s_.psw & kFlagCY) == 0)
                s_.psw |= kFlagSK;
            return;
        }
        case 0x6: { // DSUBNB
            const uint16_t r = static_cast<uint16_t>(s_.ea - rhs);
            zhcSub16(r, s_.ea, 0);
            s_.ea = r;
            if ((s_.psw & kFlagCY) == 0)
                s_.psw |= kFlagSK;
            return;
        }
        case 0x7: { // DLT
            const uint16_t tmp = static_cast<uint16_t>(s_.ea - rhs);
            zhcSub16(tmp, s_.ea, 0);
            if ((s_.psw & kFlagCY) != 0)
                s_.psw |= kFlagSK;
            return;
        }
        case 0x8: { // DADD
            const uint16_t r = static_cast<uint16_t>(s_.ea + rhs);
            zhcAdd16(r, s_.ea, 0);
            s_.ea = r;
            return;
        }
        case 0x9: // DON
            if ((s_.ea & rhs) != 0)
                s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagZ) | kFlagSK);
            else
                s_.psw |= kFlagZ;
            return;
        case 0xA: { // DADC
            const uint8_t cy = static_cast<uint8_t>(s_.psw & kFlagCY);
            const uint16_t r = static_cast<uint16_t>(s_.ea + rhs + cy);
            zhcAdd16(r, s_.ea, cy);
            s_.ea = r;
            return;
        }
        case 0xB: // DOFF
            if ((s_.ea & rhs) != 0)
                s_.psw &= static_cast<uint8_t>(~kFlagZ);
            else
                s_.psw = static_cast<uint8_t>(s_.psw | kFlagZ | kFlagSK);
            return;
        case 0xC: { // DSUB
            const uint16_t r = static_cast<uint16_t>(s_.ea - rhs);
            zhcSub16(r, s_.ea, 0);
            s_.ea = r;
            return;
        }
        case 0xD: { // DNE
            const uint16_t tmp = static_cast<uint16_t>(s_.ea - rhs);
            zhcSub16(tmp, s_.ea, 0);
            if ((s_.psw & kFlagZ) == 0)
                s_.psw |= kFlagSK;
            return;
        }
        case 0xE: { // DSBB
            const uint8_t cy = static_cast<uint8_t>(s_.psw & kFlagCY);
            const uint16_t r = static_cast<uint16_t>(s_.ea - rhs - cy);
            zhcSub16(r, s_.ea, cy);
            s_.ea = r;
            return;
        }
        default: { // 0xF: DEQ
            const uint16_t tmp = static_cast<uint16_t>(s_.ea - rhs);
            zhcSub16(tmp, s_.ea, 0);
            if ((s_.psw & kFlagZ) != 0)
                s_.psw |= kFlagSK;
            return;
        }
    }
}

int CpuUpd7810::skipInstruction(uint8_t op) {
    if (!isPrefixOp(op)) {
        s_.pc = static_cast<uint16_t>(s_.pc + (baseOpLen(op) - 1));
        return baseSkipCycles(op);
    }
    const uint8_t op2 = fetch8();
    switch (op) {
        case 0x48:
            if (op2 == 0x8B || op2 == 0x8F || op2 == 0x9B || op2 == 0x9F) {
                s_.pc = static_cast<uint16_t>(s_.pc + 1);
                return 11;
            }
            if ((op2 >= 0x8C && op2 <= 0x8E) || (op2 >= 0x9C && op2 <= 0x9E))
                return 11;
            return 8;
        case 0x4C:
        case 0x4D:
        case 0x60:
            return 8;
        case 0x64:
            s_.pc = static_cast<uint16_t>(s_.pc + 1);
            return 11;
        case 0x70:
            if (op2 == 0x0E || op2 == 0x0F || op2 == 0x1E || op2 == 0x1F ||
                op2 == 0x2E || op2 == 0x2F || op2 == 0x3E || op2 == 0x3F ||
                (op2 >= 0x68 && op2 <= 0x7F)) {
                s_.pc = static_cast<uint16_t>(s_.pc + 2);
                return 14;
            }
            return 8;
        case 0x74:
            if (op2 < 0x80 || (op2 >= 0x88 && (op2 & 0x07) == 0)) {
                s_.pc = static_cast<uint16_t>(s_.pc + 1);
                return 11;
            }
            return 8;
        default:
            return 8;
    }
}

int CpuUpd7810::exec48(uint8_t op2) {
    auto regABC = [&](uint8_t low2) -> uint8_t& {
        if (low2 == 1) return s_.a;
        if (low2 == 2) return s_.b;
        return s_.c;
    };

    switch (op2) {
        case 0x01: case 0x02: case 0x03: { // SLRC A/B/C
            uint8_t& r = regABC(op2 & 3u);
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (r & kFlagCY));
            r >>= 1;
            if (s_.psw & kFlagCY) s_.psw |= kFlagSK;
            return 8;
        }
        case 0x05: case 0x06: case 0x07: { // SLLC A/B/C
            uint8_t& r = regABC(op2 & 3u);
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | ((r >> 7) & kFlagCY));
            r <<= 1;
            if (s_.psw & kFlagCY) s_.psw |= kFlagSK;
            return 8;
        }
        case 0x08: return 8; // SK NV
        case 0x0A: if (s_.psw & kFlagCY) s_.psw |= kFlagSK; return 8;
        case 0x0B: if (s_.psw & kFlagHC) s_.psw |= kFlagSK; return 8;
        case 0x0C: if (s_.psw & kFlagZ)  s_.psw |= kFlagSK; return 8;
        case 0x18: s_.psw |= kFlagSK; return 8; // SKN NV
        case 0x1A: if ((s_.psw & kFlagCY) == 0) s_.psw |= kFlagSK; return 8;
        case 0x1B: if ((s_.psw & kFlagHC) == 0) s_.psw |= kFlagSK; return 8;
        case 0x1C: if ((s_.psw & kFlagZ)  == 0) s_.psw |= kFlagSK; return 8;

        case 0x21: case 0x22: case 0x23: { // SLR A/B/C
            uint8_t& r = regABC(op2 & 3u);
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (r & kFlagCY));
            r >>= 1;
            return 8;
        }
        case 0x25: case 0x26: case 0x27: { // SLL A/B/C
            uint8_t& r = regABC(op2 & 3u);
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | ((r >> 7) & kFlagCY));
            r <<= 1;
            return 8;
        }
        case 0x28: s_.pc = s_.ea; return 8; // JEA
        case 0x29: push16(s_.pc); s_.pc = regBC(); return 17; // CALB
        case 0x2A: s_.psw &= static_cast<uint8_t>(~kFlagCY); return 8; // CLC
        case 0x2B: s_.psw |= kFlagCY; return 8; // STC
        case 0x2D: case 0x2E: case 0x2F: { // MUL A/B/C
            const uint8_t r = regABC(op2 & 3u);
            s_.ea = static_cast<uint16_t>(uint16_t(s_.a) * uint16_t(r));
            return 32;
        }
        case 0x31: case 0x32: case 0x33: { // RLR A/B/C
            uint8_t& r = regABC(op2 & 3u);
            const uint8_t cy = static_cast<uint8_t>((s_.psw & kFlagCY) << 7);
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (r & kFlagCY));
            r = static_cast<uint8_t>((r >> 1) | cy);
            return 8;
        }
        case 0x35: case 0x36: case 0x37: { // RLL A/B/C
            uint8_t& r = regABC(op2 & 3u);
            const uint8_t cy = static_cast<uint8_t>(s_.psw & kFlagCY);
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | ((r >> 7) & kFlagCY));
            r = static_cast<uint8_t>((r << 1) | cy);
            return 8;
        }
        case 0x38: { // RLD
            const uint16_t hl = regHL();
            const uint8_t m = readMem(hl);
            const uint8_t tmp = static_cast<uint8_t>((m << 4) | (s_.a & 0x0F));
            s_.a = static_cast<uint8_t>((s_.a & 0xF0) | (m >> 4));
            writeMem(hl, tmp);
            return 17;
        }
        case 0x39: { // RRD
            const uint16_t hl = regHL();
            const uint8_t m = readMem(hl);
            const uint8_t tmp = static_cast<uint8_t>((s_.a << 4) | (m >> 4));
            s_.a = static_cast<uint8_t>((s_.a & 0xF0) | (m & 0x0F));
            writeMem(hl, tmp);
            return 17;
        }
        case 0x3A: s_.a = static_cast<uint8_t>(~s_.a + 1u); return 8; // NEGA
        case 0x3B: case 0xBB: s_.halt = 1; return 12; // HLT / STOP
        case 0x3D: case 0x3E: case 0x3F: { // DIV A/B/C
            uint8_t& r = regABC(op2 & 3u);
            const uint8_t div = r;
            if (div != 0) {
                const uint8_t rem = static_cast<uint8_t>(s_.ea % div);
                s_.ea = static_cast<uint16_t>(s_.ea / div);
                r = rem;
            } else {
                r = static_cast<uint8_t>(s_.ea & 0xFF);
                s_.ea = 0xFFFF;
            }
            return 59;
        }
        // SKIT (0x40..0x54) & SKNIT (0x60..0x74)
        case 0x40:
            if (s_.nmiLine == 0) s_.psw |= kFlagSK;
            return 8;
        case 0x60:
            if (s_.nmiLine != 0) s_.psw |= kFlagSK;
            return 8;
        case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46:
        case 0x47: case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: {
            const uint16_t mask = static_cast<uint16_t>(1u << (op2 - 0x40));
            if (s_.irr & mask) s_.psw |= kFlagSK;
            s_.irr &= static_cast<uint16_t>(~mask);
            return 8;
        }
        case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66:
        case 0x67: case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: {
            const uint16_t mask = static_cast<uint16_t>(1u << (op2 - 0x60));
            if ((s_.irr & mask) == 0) s_.psw |= kFlagSK;
            s_.irr &= static_cast<uint16_t>(~mask);
            return 8;
        }
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: {
            const uint16_t mask = static_cast<uint16_t>(1u << (op2 - 0x50));
            if (s_.itf & mask) s_.psw |= kFlagSK;
            s_.itf &= static_cast<uint16_t>(~mask);
            return 8;
        }
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: {
            const uint16_t mask = static_cast<uint16_t>(1u << (op2 - 0x70));
            if ((s_.itf & mask) == 0) s_.psw |= kFlagSK;
            s_.itf &= static_cast<uint16_t>(~mask);
            return 8;
        }
        // LDEAX / STEAX
        case 0x82: case 0x83: case 0x84: case 0x85: {
            uint16_t addr = (op2 & 1) ? regHL() : regDE();
            const uint8_t lo = readMem(addr);
            const uint8_t hi = readMem(static_cast<uint16_t>(addr + 1));
            s_.ea = static_cast<uint16_t>((uint16_t(hi) << 8) | lo);
            if (op2 >= 0x84) {
                addr = static_cast<uint16_t>(addr + 2);
                if (op2 & 1) setRegHL(addr); else setRegDE(addr);
            }
            return 14;
        }
        case 0x8B: case 0x8C: case 0x8D: case 0x8E: case 0x8F: {
            uint16_t addr = 0;
            if (op2 == 0x8B) addr = static_cast<uint16_t>(regDE() + fetch8());
            else if (op2 == 0x8C) addr = static_cast<uint16_t>(regHL() + s_.a);
            else if (op2 == 0x8D) addr = static_cast<uint16_t>(regHL() + s_.b);
            else if (op2 == 0x8E) addr = static_cast<uint16_t>(regHL() + s_.ea);
            else addr = static_cast<uint16_t>(regHL() + fetch8());
            const uint8_t lo = readMem(addr);
            const uint8_t hi = readMem(static_cast<uint16_t>(addr + 1));
            s_.ea = static_cast<uint16_t>((uint16_t(hi) << 8) | lo);
            return 20;
        }
        case 0x92: case 0x93: case 0x94: case 0x95: {
            uint16_t addr = (op2 & 1) ? regHL() : regDE();
            writeMem(addr, static_cast<uint8_t>(s_.ea & 0xFF));
            writeMem(static_cast<uint16_t>(addr + 1), static_cast<uint8_t>(s_.ea >> 8));
            if (op2 >= 0x94) {
                addr = static_cast<uint16_t>(addr + 2);
                if (op2 & 1) setRegHL(addr); else setRegDE(addr);
            }
            return 14;
        }
        case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F: {
            uint16_t addr = 0;
            if (op2 == 0x9B) addr = static_cast<uint16_t>(regDE() + fetch8());
            else if (op2 == 0x9C) addr = static_cast<uint16_t>(regHL() + s_.a);
            else if (op2 == 0x9D) addr = static_cast<uint16_t>(regHL() + s_.b);
            else if (op2 == 0x9E) addr = static_cast<uint16_t>(regHL() + s_.ea);
            else addr = static_cast<uint16_t>(regHL() + fetch8());
            writeMem(addr, static_cast<uint8_t>(s_.ea & 0xFF));
            writeMem(static_cast<uint16_t>(addr + 1), static_cast<uint8_t>(s_.ea >> 8));
            return 20;
        }
        case 0xA0: // DSLR EA
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (s_.ea & kFlagCY));
            s_.ea >>= 1;
            return 8;
        case 0xA4: // DSLL EA
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | ((s_.ea >> 15) & kFlagCY));
            s_.ea <<= 1;
            return 8;
        case 0xA8: { // TABLE
            const uint16_t addr = static_cast<uint16_t>(s_.pc + s_.a + 1);
            s_.c = readMem(addr);
            s_.b = readMem(static_cast<uint16_t>(addr + 1));
            return 17;
        }
        case 0xAC: { // EXA
            std::swap(s_.ea, s_.ea2);
            const uint16_t va = regVA();
            setRegVA(s_.va2);
            s_.va2 = va;
            return 8;
        }
        case 0xAD: { // EXR
            std::swap(s_.ea, s_.ea2);
            const uint16_t va = regVA(), bc = regBC(), de = regDE(), hl = regHL();
            setRegVA(s_.va2); s_.va2 = va;
            setRegBC(s_.bc2); s_.bc2 = bc;
            setRegDE(s_.de2); s_.de2 = de;
            setRegHL(s_.hl2); s_.hl2 = hl;
            return 8;
        }
        case 0xAE: { // EXH
            const uint16_t hl = regHL();
            setRegHL(s_.hl2);
            s_.hl2 = hl;
            return 8;
        }
        case 0xAF: { // EXX
            const uint16_t bc = regBC(), de = regDE(), hl = regHL();
            setRegBC(s_.bc2); s_.bc2 = bc;
            setRegDE(s_.de2); s_.de2 = de;
            setRegHL(s_.hl2); s_.hl2 = hl;
            return 8;
        }
        case 0xB0: { // DRLR EA
            const uint16_t cy = static_cast<uint16_t>((s_.psw & kFlagCY) << 15);
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | (s_.ea & kFlagCY));
            s_.ea = static_cast<uint16_t>((s_.ea >> 1) | cy);
            return 8;
        }
        case 0xB4: { // DRLL EA
            const uint16_t cy = static_cast<uint16_t>(s_.psw & kFlagCY);
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | ((s_.ea >> 15) & kFlagCY));
            s_.ea = static_cast<uint16_t>((s_.ea << 1) | cy);
            return 8;
        }
        case 0xC0: s_.ea = s_.ecnt; return 14; // DMOV EA, ECNT
        case 0xC1: s_.ea = s_.ecpt; return 14; // DMOV EA, ECPT
        case 0xD2: s_.etm0 = s_.ea; return 14; // DMOV ETM0, EA
        case 0xD3: s_.etm1 = s_.ea; return 14; // DMOV ETM1, EA
        default:   return 8;
    }
}

int CpuUpd7810::exec4C(uint8_t op2) {
    s_.a = readSpecial4C(op2);
    return 10;
}

int CpuUpd7810::exec4D(uint8_t op2) {
    writeSpecial4D(op2, s_.a);
    return 10;
}

int CpuUpd7810::exec60(uint8_t op2) {
    const uint8_t opKind = static_cast<uint8_t>((op2 >> 3) & 0x0Fu);
    if (opKind == 0)
        return 8;
    uint8_t& reg = reg8ByIndex(op2 & 7u);
    bool wb = false;
    if ((op2 & 0x80u) == 0) {
        // op reg, A
        if (opKind == 9 || opKind == 11)
            return 8; // ONA/OFFA only exist for A, reg (0xC8..0xDF)
        const uint8_t res = aluOp8(opKind, reg, s_.a, wb);
        if (wb)
            reg = res;
        return 8;
    }
    // op A, reg
    const uint8_t res = aluOp8(opKind, s_.a, reg, wb);
    if (wb)
        s_.a = res;
    return 8;
}

int CpuUpd7810::exec64(uint8_t op2) {
    const uint8_t imm = fetch8();
    uint8_t sfrCode = 0;
    if (!decodeSpecial64(op2, sfrCode))
        return 14;
    const uint8_t opKind = static_cast<uint8_t>((op2 >> 3) & 0x0Fu);
    if (opKind == 0) {
        writeSpecial64(sfrCode, imm);
        return 14;
    }
    const uint8_t cur = readSpecial64(sfrCode);
    bool wb = false;
    const uint8_t res = aluOp8(opKind, cur, imm, wb);
    if (wb) {
        writeSpecial64(sfrCode, res);
        return 20;
    }
    return 14;
}

int CpuUpd7810::exec70(uint8_t op2) {
    switch (op2) {
        case 0x0E: { const uint16_t a = fetch16(); writeMem(a, uint8_t(s_.sp & 0xFF)); writeMem(uint16_t(a + 1), uint8_t(s_.sp >> 8)); return 20; }
        case 0x0F: { const uint16_t a = fetch16(); s_.sp = uint16_t(readMem(a) | (uint16_t(readMem(uint16_t(a + 1))) << 8)); return 20; }
        case 0x1E: { const uint16_t a = fetch16(); writeMem(a, s_.c); writeMem(uint16_t(a + 1), s_.b); return 20; }
        case 0x1F: { const uint16_t a = fetch16(); s_.c = readMem(a); s_.b = readMem(uint16_t(a + 1)); return 20; }
        case 0x2E: { const uint16_t a = fetch16(); writeMem(a, s_.e); writeMem(uint16_t(a + 1), s_.d); return 20; }
        case 0x2F: { const uint16_t a = fetch16(); s_.e = readMem(a); s_.d = readMem(uint16_t(a + 1)); return 20; }
        case 0x3E: { const uint16_t a = fetch16(); writeMem(a, s_.l); writeMem(uint16_t(a + 1), s_.h); return 20; }
        case 0x3F: { const uint16_t a = fetch16(); s_.l = readMem(a); s_.h = readMem(uint16_t(a + 1)); return 20; }
        case 0x41: case 0x42: case 0x43: { // EADD EA, A/B/C
            const uint8_t r = (op2 == 0x41) ? s_.a : (op2 == 0x42 ? s_.b : s_.c);
            const uint16_t res = static_cast<uint16_t>(s_.ea + r);
            zhcAdd16(res, s_.ea, 0);
            s_.ea = res;
            return 11;
        }
        case 0x61: case 0x62: case 0x63: { // ESUB EA, A/B/C
            const uint8_t r = (op2 == 0x61) ? s_.a : (op2 == 0x62 ? s_.b : s_.c);
            const uint16_t res = static_cast<uint16_t>(s_.ea - r);
            zhcSub16(res, s_.ea, 0);
            s_.ea = res;
            return 11;
        }
        default:
            break;
    }

    if (op2 >= 0x68 && op2 <= 0x6F) {
        const uint16_t addr = fetch16();
        reg8ByIndex(op2 & 7u) = readMem(addr);
        return 17;
    }
    if (op2 >= 0x78 && op2 <= 0x7F) {
        const uint16_t addr = fetch16();
        writeMem(addr, reg8ByIndex(op2 & 7u));
        return 17;
    }
    if (op2 >= 0x88) {
        const uint8_t mode = static_cast<uint8_t>(op2 & 7u);
        if (mode == 0)
            return 8;
        uint16_t addr = 0;
        switch (mode) {
            case 1: addr = regBC(); break;
            case 2: addr = regDE(); break;
            case 3: addr = regHL(); break;
            case 4: addr = regDE(); setRegDE(static_cast<uint16_t>(addr + 1)); break;
            case 5: addr = regHL(); setRegHL(static_cast<uint16_t>(addr + 1)); break;
            case 6: addr = regDE(); setRegDE(static_cast<uint16_t>(addr - 1)); break;
            default: addr = regHL(); setRegHL(static_cast<uint16_t>(addr - 1)); break;
        }
        const uint8_t m = readMem(addr);
        const uint8_t opKind = static_cast<uint8_t>((op2 >> 3) & 0x0Fu);
        bool wb = false;
        const uint8_t res = aluOp8(opKind, s_.a, m, wb);
        if (wb)
            s_.a = res;
        return 11;
    }
    return 8;
}

int CpuUpd7810::exec74(uint8_t op2) {
    if (op2 < 0x80) {
        const uint8_t opKind = static_cast<uint8_t>((op2 >> 3) & 0x0Fu);
        const uint8_t imm = fetch8();
        if (opKind == 0 || opKind == 9 || opKind == 11) {
            // 0x48..0x4F is ONI r,xx (opKind==9), 0x58..0x5F is OFFI r,xx (opKind==11)
            if (opKind == 0)
                return 11;
        }
        uint8_t& reg = reg8ByIndex(op2 & 7u);
        bool wb = false;
        const uint8_t res = aluOp8(opKind, reg, imm, wb);
        if (wb)
            reg = res;
        return 11;
    }
    const uint8_t opKind = static_cast<uint8_t>((op2 >> 3) & 0x0Fu);
    const uint8_t sub = static_cast<uint8_t>(op2 & 7u);
    if (sub == 0) {
        // Working-register memory op: ANAW/XRAW/ORAW/ADDNCW/GTAW/SUBNBW/LTAW/ADDW/ONAW/ADCW/OFFAW/SUBW/NEAW/SBBW/EQAW wa
        const uint8_t m = readMem(workingAddr(fetch8()));
        bool wb = false;
        const uint8_t res = aluOp8(opKind, s_.a, m, wb);
        if (wb)
            s_.a = res;
        return 14;
    }
    if (sub >= 5) {
        const uint16_t rhs = (sub == 5) ? regBC() : (sub == 6 ? regDE() : regHL());
        aluOp16(opKind, rhs);
        return 11;
    }
    return 8;
}

int CpuUpd7810::execBase(uint8_t op) {
    if (op >= 0xC0) { // JR disp6
        const int8_t disp = static_cast<int8_t>(static_cast<int8_t>(op << 2) >> 2);
        s_.pc = static_cast<uint16_t>(s_.pc + disp);
        return 10;
    }
    if (op >= 0x80 && op <= 0x9F) { // CALT
        const uint16_t tbl = static_cast<uint16_t>(0x0080u + 2u * (op & 0x1Fu));
        push16(s_.pc);
        const uint8_t lo = readMem(tbl);
        const uint8_t hi = readMem(static_cast<uint16_t>(tbl + 1));
        s_.pc = static_cast<uint16_t>((uint16_t(hi) << 8) | lo);
        return 16;
    }
    if (op >= 0x78 && op <= 0x7F) { // CALF
        const uint8_t lo = fetch8();
        const uint16_t target = static_cast<uint16_t>((uint16_t(0x08u + (op & 7u)) << 8) | lo);
        push16(s_.pc);
        s_.pc = target;
        return 13;
    }
    if (op >= 0x58 && op <= 0x5F) { // BIT b, wa
        const uint8_t bit = static_cast<uint8_t>(1u << (op & 7u));
        const uint8_t m = readMem(workingAddr(fetch8()));
        if (m & bit)
            s_.psw |= kFlagSK;
        return 10;
    }

    switch (op) {
        case 0x00: return 4; // NOP
        case 0x01: s_.a = readMem(workingAddr(fetch8())); return 10; // LDAW wa
        case 0x02: s_.sp = static_cast<uint16_t>(s_.sp + 1); return 7; // INX SP
        case 0x03: s_.sp = static_cast<uint16_t>(s_.sp - 1); return 7; // DCX SP
        case 0x04: s_.sp = fetch16(); return 10; // LXI SP, w
        case 0x05: { // ANIW wa, xx
            const uint16_t addr = workingAddr(fetch8());
            const uint8_t r = static_cast<uint8_t>(readMem(addr) & fetch8());
            writeMem(addr, r);
            setZ(r);
            return 19;
        }
        case 0x07: s_.a &= fetch8(); setZ(s_.a); return 7; // ANI A, xx
        case 0x08: s_.a = static_cast<uint8_t>(s_.ea >> 8); return 4; // MOV A, EAH
        case 0x09: s_.a = static_cast<uint8_t>(s_.ea & 0xFF); return 4; // MOV A, EAL
        case 0x0A: s_.a = s_.b; return 4;
        case 0x0B: s_.a = s_.c; return 4;
        case 0x0C: s_.a = s_.d; return 4;
        case 0x0D: s_.a = s_.e; return 4;
        case 0x0E: s_.a = s_.h; return 4;
        case 0x0F: s_.a = s_.l; return 4;
        case 0x10: { // EXA
            std::swap(s_.ea, s_.ea2);
            const uint16_t va = regVA();
            setRegVA(s_.va2);
            s_.va2 = va;
            return 4;
        }
        case 0x11: { // EXX
            const uint16_t bc = regBC(), de = regDE(), hl = regHL();
            setRegBC(s_.bc2); s_.bc2 = bc;
            setRegDE(s_.de2); s_.de2 = de;
            setRegHL(s_.hl2); s_.hl2 = hl;
            return 4;
        }
        case 0x12: setRegBC(static_cast<uint16_t>(regBC() + 1)); return 7;
        case 0x13: setRegBC(static_cast<uint16_t>(regBC() - 1)); return 7;
        case 0x14: setRegBC(fetch16()); return 10;
        case 0x15: { // ORIW wa, xx
            const uint16_t addr = workingAddr(fetch8());
            const uint8_t r = static_cast<uint8_t>(readMem(addr) | fetch8());
            writeMem(addr, r);
            setZ(r);
            return 19;
        }
        case 0x16: s_.a ^= fetch8(); setZ(s_.a); return 7;
        case 0x17: s_.a |= fetch8(); setZ(s_.a); return 7;
        case 0x18: s_.ea = static_cast<uint16_t>((uint16_t(s_.a) << 8) | (s_.ea & 0xFF)); return 4;
        case 0x19: s_.ea = static_cast<uint16_t>((s_.ea & 0xFF00) | s_.a); return 4;
        case 0x1A: s_.b = s_.a; return 4;
        case 0x1B: s_.c = s_.a; return 4;
        case 0x1C: s_.d = s_.a; return 4;
        case 0x1D: s_.e = s_.a; return 4;
        case 0x1E: s_.h = s_.a; return 4;
        case 0x1F: s_.l = s_.a; return 4;
        case 0x20: { // INRW wa
            const uint16_t addr = workingAddr(fetch8());
            const uint8_t m = readMem(addr);
            const uint8_t oldCy = static_cast<uint8_t>(s_.psw & kFlagCY);
            const uint8_t r = static_cast<uint8_t>(m + 1);
            zhcAdd8(r, m, 0);
            writeMem(addr, r);
            if (s_.psw & kFlagCY) s_.psw |= kFlagSK;
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | oldCy);
            return 16;
        }
        case 0x21: s_.pc = regBC(); return 4; // JB
        case 0x22: setRegDE(static_cast<uint16_t>(regDE() + 1)); return 7;
        case 0x23: setRegDE(static_cast<uint16_t>(regDE() - 1)); return 7;
        case 0x24: setRegDE(fetch16()); return 10;
        case 0x25: { // GTIW wa, xx
            const uint8_t m = readMem(workingAddr(fetch8()));
            bool wb = false;
            aluOp8(5, m, fetch8(), wb);
            return 13;
        }
        case 0x26: { bool wb = false; s_.a = aluOp8(4, s_.a, fetch8(), wb); return 7; } // ADINC A, xx
        case 0x27: { bool wb = false; aluOp8(5, s_.a, fetch8(), wb); return 7; } // GTI A, xx
        case 0x29: s_.a = readMem(regBC()); return 7;
        case 0x2A: s_.a = readMem(regDE()); return 7;
        case 0x2B: s_.a = readMem(regHL()); return 7;
        case 0x2C: { const uint16_t a = regDE(); s_.a = readMem(a); setRegDE(uint16_t(a + 1)); return 7; }
        case 0x2D: { const uint16_t a = regHL(); s_.a = readMem(a); setRegHL(uint16_t(a + 1)); return 7; }
        case 0x2E: { const uint16_t a = regDE(); s_.a = readMem(a); setRegDE(uint16_t(a - 1)); return 7; }
        case 0x2F: { const uint16_t a = regHL(); s_.a = readMem(a); setRegHL(uint16_t(a - 1)); return 7; }
        case 0x30: { // DCRW wa
            const uint16_t addr = workingAddr(fetch8());
            const uint8_t m = readMem(addr);
            const uint8_t oldCy = static_cast<uint8_t>(s_.psw & kFlagCY);
            const uint8_t r = static_cast<uint8_t>(m - 1);
            zhcSub8(r, m, 0);
            writeMem(addr, r);
            if (s_.psw & kFlagCY) s_.psw |= kFlagSK;
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | oldCy);
            return 16;
        }
        case 0x31: { // BLOCK
            const uint16_t de = regDE();
            const uint16_t hl = regHL();
            writeMem(de, readMem(hl));
            setRegDE(static_cast<uint16_t>(de + 1));
            setRegHL(static_cast<uint16_t>(hl + 1));
            s_.c = static_cast<uint8_t>(s_.c - 1);
            if (s_.c == 0xFF) {
                s_.psw |= kFlagCY;
            } else {
                s_.psw &= static_cast<uint8_t>(~kFlagCY);
                s_.pc = static_cast<uint16_t>(s_.pc - 1);
            }
            return 13;
        }
        case 0x32: setRegHL(static_cast<uint16_t>(regHL() + 1)); return 7;
        case 0x33: setRegHL(static_cast<uint16_t>(regHL() - 1)); return 7;
        case 0x34: { // LXI H, w (with L0 overlay)
            if (s_.psw & kFlagL0) {
                s_.pc = static_cast<uint16_t>(s_.pc + 2);
                return 10;
            }
            setRegHL(fetch16());
            s_.psw |= kFlagL0;
            return 10;
        }
        case 0x35: { // LTIW wa, xx
            const uint8_t m = readMem(workingAddr(fetch8()));
            bool wb = false;
            aluOp8(7, m, fetch8(), wb);
            return 13;
        }
        case 0x36: { bool wb = false; s_.a = aluOp8(6, s_.a, fetch8(), wb); return 7; } // SUINB A, xx
        case 0x37: { bool wb = false; aluOp8(7, s_.a, fetch8(), wb); return 7; } // LTI A, xx
        case 0x39: writeMem(regBC(), s_.a); return 7;
        case 0x3A: writeMem(regDE(), s_.a); return 7;
        case 0x3B: writeMem(regHL(), s_.a); return 7;
        case 0x3C: { const uint16_t a = regDE(); writeMem(a, s_.a); setRegDE(uint16_t(a + 1)); return 7; }
        case 0x3D: { const uint16_t a = regHL(); writeMem(a, s_.a); setRegHL(uint16_t(a + 1)); return 7; }
        case 0x3E: { const uint16_t a = regDE(); writeMem(a, s_.a); setRegDE(uint16_t(a - 1)); return 7; }
        case 0x3F: { const uint16_t a = regHL(); writeMem(a, s_.a); setRegHL(uint16_t(a - 1)); return 7; }
        case 0x40: { const uint16_t t = fetch16(); push16(s_.pc); s_.pc = t; return 16; } // CALL w
        case 0x41: case 0x42: case 0x43: { // INR A/B/C
            uint8_t& r = (op == 0x41) ? s_.a : (op == 0x42 ? s_.b : s_.c);
            const uint8_t oldCy = static_cast<uint8_t>(s_.psw & kFlagCY);
            const uint8_t res = static_cast<uint8_t>(r + 1);
            zhcAdd8(res, r, 0);
            r = res;
            if (s_.psw & kFlagCY) s_.psw |= kFlagSK;
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | oldCy);
            return 4;
        }
        case 0x44: s_.ea = fetch16(); return 10; // LXI EA, w
        case 0x45: { // ONIW wa, xx
            const uint8_t m = readMem(workingAddr(fetch8()));
            bool wb = false;
            aluOp8(9, m, fetch8(), wb);
            return 13;
        }
        case 0x46: { bool wb = false; s_.a = aluOp8(8, s_.a, fetch8(), wb); return 7; } // ADI A, xx
        case 0x47: { bool wb = false; aluOp8(9, s_.a, fetch8(), wb); return 7; } // ONI A, xx
        case 0x48: return exec48(fetch8());
        case 0x49: writeMem(regBC(), fetch8()); return 10; // MVIX BC, xx
        case 0x4A: writeMem(regDE(), fetch8()); return 10; // MVIX DE, xx
        case 0x4B: writeMem(regHL(), fetch8()); return 10; // MVIX HL, xx
        case 0x4C: return exec4C(fetch8());
        case 0x4D: return exec4D(fetch8());
        case 0x4E: { const uint8_t d = fetch8(); s_.pc = static_cast<uint16_t>(s_.pc + d); return 10; } // JRE +
        case 0x4F: { const uint8_t d = fetch8(); s_.pc = static_cast<uint16_t>(s_.pc - (256u - d)); return 10; } // JRE -
        case 0x50: { const uint16_t hl = regHL(); setRegHL(s_.hl2); s_.hl2 = hl; return 4; } // EXH
        case 0x51: case 0x52: case 0x53: { // DCR A/B/C
            uint8_t& r = (op == 0x51) ? s_.a : (op == 0x52 ? s_.b : s_.c);
            const uint8_t oldCy = static_cast<uint8_t>(s_.psw & kFlagCY);
            const uint8_t res = static_cast<uint8_t>(r - 1);
            zhcSub8(res, r, 0);
            r = res;
            if (s_.psw & kFlagCY) s_.psw |= kFlagSK;
            s_.psw = static_cast<uint8_t>((s_.psw & ~kFlagCY) | oldCy);
            return 4;
        }
        case 0x54: s_.pc = fetch16(); return 10; // JMP w
        case 0x55: { // OFFIW wa, xx
            const uint8_t m = readMem(workingAddr(fetch8()));
            bool wb = false;
            aluOp8(11, m, fetch8(), wb);
            return 13;
        }
        case 0x56: { bool wb = false; s_.a = aluOp8(10, s_.a, fetch8(), wb); return 7; } // ACI A, xx
        case 0x57: { bool wb = false; aluOp8(11, s_.a, fetch8(), wb); return 7; } // OFFI A, xx
        case 0x60: return exec60(fetch8());
        case 0x61: { // DAA
            const uint8_t l = static_cast<uint8_t>(s_.a & 0x0F);
            const uint8_t h = static_cast<uint8_t>(s_.a >> 4);
            uint8_t adj = 0x00;
            const uint8_t oldCy = static_cast<uint8_t>(s_.psw & kFlagCY);
            if ((s_.psw & kFlagHC) == 0) {
                if (l < 10) {
                    if (!(h < 10 && oldCy == 0))
                        adj = 0x60;
                } else {
                    adj = (h < 9 && oldCy == 0) ? 0x06 : 0x66;
                }
            } else if (l < 4) {
                adj = (h < 10 && oldCy == 0) ? 0x06 : 0x66;
            }
            const uint8_t tmp = static_cast<uint8_t>(s_.a + adj);
            zhcAdd8(tmp, s_.a, oldCy);
            s_.psw |= oldCy;
            s_.a = tmp;
            return 4;
        }
        case 0x62: { // RETI
            s_.pc = pop16();
            s_.psw = pop8();
            return 13;
        }
        case 0x63: writeMem(workingAddr(fetch8()), s_.a); return 10; // STAW wa
        case 0x64: return exec64(fetch8());
        case 0x65: { // NEIW wa, xx
            const uint8_t m = readMem(workingAddr(fetch8()));
            bool wb = false;
            aluOp8(13, m, fetch8(), wb);
            return 13;
        }
        case 0x66: { bool wb = false; s_.a = aluOp8(12, s_.a, fetch8(), wb); return 7; } // SUI A, xx
        case 0x67: { bool wb = false; aluOp8(13, s_.a, fetch8(), wb); return 7; } // NEI A, xx
        case 0x68: s_.v = fetch8(); return 7;
        case 0x69: { // MVI A, xx (with L1 overlay)
            if (s_.psw & kFlagL1) {
                s_.pc = static_cast<uint16_t>(s_.pc + 1);
                return 7;
            }
            s_.a = fetch8();
            s_.psw |= kFlagL1;
            return 7;
        }
        case 0x6A: s_.b = fetch8(); return 7;
        case 0x6B: s_.c = fetch8(); return 7;
        case 0x6C: s_.d = fetch8(); return 7;
        case 0x6D: s_.e = fetch8(); return 7;
        case 0x6E: s_.h = fetch8(); return 7;
        case 0x6F: { // MVI L, xx (with L0 overlay)
            if (s_.psw & kFlagL0) {
                s_.pc = static_cast<uint16_t>(s_.pc + 1);
                return 7;
            }
            s_.l = fetch8();
            s_.psw |= kFlagL0;
            return 7;
        }
        case 0x70: return exec70(fetch8());
        case 0x71: { const uint16_t a = workingAddr(fetch8()); writeMem(a, fetch8()); return 13; } // MVIW wa, xx
        case 0x72: { // SOFTI (never skipped!)
            push8(s_.psw);
            push16(s_.pc);
            s_.iff = 0;
            s_.iffPending = 0;
            s_.psw &= static_cast<uint8_t>(~(kFlagSK | kFlagL0 | kFlagL1));
            s_.pc = 0x0060;
            return 16;
        }
        case 0x74: return exec74(fetch8());
        case 0x75: { // EQIW wa, xx
            const uint8_t m = readMem(workingAddr(fetch8()));
            bool wb = false;
            aluOp8(15, m, fetch8(), wb);
            return 13;
        }
        case 0x76: { bool wb = false; s_.a = aluOp8(14, s_.a, fetch8(), wb); return 7; } // SBI A, xx
        case 0x77: { bool wb = false; aluOp8(15, s_.a, fetch8(), wb); return 7; } // EQI A, xx
        case 0xA0: setRegVA(pop16()); return 10;
        case 0xA1: setRegBC(pop16()); return 10;
        case 0xA2: setRegDE(pop16()); return 10;
        case 0xA3: setRegHL(pop16()); return 10;
        case 0xA4: s_.ea = pop16(); return 10;
        case 0xA5: s_.ea = regBC(); return 4;
        case 0xA6: s_.ea = regDE(); return 4;
        case 0xA7: s_.ea = regHL(); return 4;
        case 0xA8: s_.ea = static_cast<uint16_t>(s_.ea + 1); return 7;
        case 0xA9: s_.ea = static_cast<uint16_t>(s_.ea - 1); return 7;
        case 0xAA: s_.iffPending = 1; return 4; // EI (takes effect after next instruction)
        case 0xAB: s_.a = readMem(static_cast<uint16_t>(regDE() + fetch8())); return 13;
        case 0xAC: s_.a = readMem(static_cast<uint16_t>(regHL() + s_.a)); return 13;
        case 0xAD: s_.a = readMem(static_cast<uint16_t>(regHL() + s_.b)); return 13;
        case 0xAE: s_.a = readMem(static_cast<uint16_t>(regHL() + s_.ea)); return 13;
        case 0xAF: s_.a = readMem(static_cast<uint16_t>(regHL() + fetch8())); return 13;
        case 0xB0: push16(regVA()); return 13;
        case 0xB1: push16(regBC()); return 13;
        case 0xB2: push16(regDE()); return 13;
        case 0xB3: push16(regHL()); return 13;
        case 0xB4: push16(s_.ea); return 13;
        case 0xB5: setRegBC(s_.ea); return 4;
        case 0xB6: setRegDE(s_.ea); return 4;
        case 0xB7: setRegHL(s_.ea); return 4;
        case 0xB8: s_.pc = pop16(); return 10; // RET
        case 0xB9: s_.pc = pop16(); s_.psw |= kFlagSK; return 10; // RETS
        case 0xBA: s_.iff = 0; s_.iffPending = 0; return 4; // DI
        case 0xBB: writeMem(static_cast<uint16_t>(regDE() + fetch8()), s_.a); return 13;
        case 0xBC: writeMem(static_cast<uint16_t>(regHL() + s_.a), s_.a); return 13;
        case 0xBD: writeMem(static_cast<uint16_t>(regHL() + s_.b), s_.a); return 13;
        case 0xBE: writeMem(static_cast<uint16_t>(regHL() + s_.ea), s_.a); return 13;
        case 0xBF: writeMem(static_cast<uint16_t>(regHL() + fetch8()), s_.a); return 13;
        default:   return 4;
    }
}

void CpuUpd7810::toOutputChange(uint8_t state) {
    if ((s_.smh & 0x03) == 0x00 && state != s_.to)
        updateSio(1);
    s_.to = state;
    if (onToWrite)
        onToWrite(s_.to);
    if (s_.mcc & 0x10)
        writePortC(s_.pcOut);
}

void CpuUpd7810::co0OutputChange() {
    s_.co0 = s_.lv0;
    if (s_.eom & 0x02)
        s_.lv0 ^= 1;
    if (onCo0Write)
        onCo0Write(s_.co0);
    if (s_.mcc & 0x40)
        writePortC(s_.pcOut);
}

void CpuUpd7810::co1OutputChange() {
    s_.co1 = s_.lv1;
    if (s_.eom & 0x20)
        s_.lv1 ^= 1;
    if (onCo1Write)
        onCo1Write(s_.co1);
    if (s_.mcc & 0x80)
        writePortC(s_.pcOut);
}

void CpuUpd7810::handleTimer0(int cycles, int clkDiv) {
    s_.ovc0 += cycles;
    while (s_.ovc0 >= clkDiv) {
        s_.ovc0 -= clkDiv;
        s_.cnt0 = static_cast<uint8_t>(s_.cnt0 + 1);
        if (s_.cnt0 == s_.tm0) {
            s_.cnt0 = 0;
            s_.irr |= kIntFT0;
            if ((s_.tmm & 0x03) == 0x00)
                toOutputChange(s_.to ^ 1u);
            if ((s_.tmm & 0xE0) == 0x60) {
                s_.cnt1 = static_cast<uint8_t>(s_.cnt1 + 1);
                if (s_.cnt1 == s_.tm1) {
                    s_.cnt1 = 0;
                    s_.irr |= kIntFT1;
                    if ((s_.tmm & 0x03) == 0x01)
                        toOutputChange(s_.to ^ 1u);
                }
            }
        }
    }
}

void CpuUpd7810::handleTimer1(int cycles, int clkDiv) {
    s_.ovc1 += cycles;
    while (s_.ovc1 >= clkDiv) {
        s_.ovc1 -= clkDiv;
        s_.cnt1 = static_cast<uint8_t>(s_.cnt1 + 1);
        if (s_.cnt1 == s_.tm1) {
            s_.cnt1 = 0;
            s_.irr |= kIntFT1;
            if ((s_.tmm & 0x03) == 0x01)
                toOutputChange(s_.to ^ 1u);
        }
    }
}

void CpuUpd7810::etimerCount() {
    s_.ecnt = static_cast<uint16_t>(s_.ecnt + 1);
    if (s_.etm0 == s_.ecnt) s_.irr |= kIntFE0;
    if (s_.etm1 == s_.ecnt) s_.irr |= kIntFE1;

    const uint8_t m0 = static_cast<uint8_t>(s_.etmm & 0x30);
    if (((m0 == 0x00 || m0 == 0x20) && s_.etm0 == s_.ecnt) ||
        (m0 == 0x30 && (s_.etm0 == s_.ecnt || s_.etm1 == s_.ecnt))) {
        co0OutputChange();
    }
    const uint8_t m1 = static_cast<uint8_t>(s_.etmm & 0xC0);
    if (((m1 == 0x00 || m1 == 0x80) && s_.etm1 == s_.ecnt) ||
        (m1 == 0xC0 && (s_.etm0 == s_.ecnt || s_.etm1 == s_.ecnt))) {
        co1OutputChange();
    }
    switch (s_.etmm & 0x0C) {
        case 0x04:
            if (s_.ecnt == 0)
                s_.irr |= kIntOV;
            break;
        case 0x0C:
            if (s_.etm1 == s_.ecnt)
                s_.ecnt = 0;
            break;
        default:
            break;
    }
}

void CpuUpd7810::sioOutput() {
    if (s_.txcnt > 0) {
        if ((s_.sml & 0x03) == 0 && (s_.smh & 0x20) != 0) {
            s_.txd = static_cast<uint8_t>((s_.txs >> 7) & 1u);
            s_.txs <<= 1;
        } else {
            s_.txd = static_cast<uint8_t>(s_.txs & 1u);
            s_.txs >>= 1;
        }
        if (onTxdWrite)
            onTxdWrite(s_.txd);
        if (s_.mcc & 0x01)
            writePortC(s_.pcOut);
        --s_.txcnt;
        if (s_.txcnt == 0)
            s_.irr |= kIntFST;
        return;
    }
    if ((s_.smh & 0x04) == 0 || s_.txbuf == 0)
        return;
    s_.txbuf = 0;
    if ((s_.sml & 0x03) == 0) {
        s_.txs = s_.txb;
        s_.txcnt = 8;
        return;
    }
    const bool eightBit = (s_.sml & 0x04) != 0;
    const bool parityOn = (s_.sml & 0x10) != 0;
    const bool evenPar  = (s_.sml & 0x20) != 0;
    const bool twoStop  = (s_.sml & 0x80) != 0;
    const uint8_t dMask = eightBit ? 0xFF : 0x7F;
    const uint16_t dVal = static_cast<uint16_t>(s_.txb & dMask);
    uint8_t bitPos = eightBit ? 9 : 8;
    uint16_t frame = static_cast<uint16_t>(dVal << 1); // start bit 0 in bit 0
    if (parityOn) {
        uint8_t p = eightBit ? parity8(s_.txb) : parity7(s_.txb);
        if (evenPar) p ^= 1u;
        frame |= static_cast<uint16_t>(uint16_t(p) << bitPos);
        ++bitPos;
    }
    frame |= static_cast<uint16_t>((twoStop ? 3u : 1u) << bitPos);
    s_.txs = frame;
    s_.txcnt = static_cast<uint8_t>(bitPos + (twoStop ? 2 : 1));
}

void CpuUpd7810::sioInput() {
    if (s_.rxcnt == 0 && (s_.smh & 0x48) == 0x48 && (s_.sml & 0x03) == 0)
        s_.rxcnt = 8;

    if (s_.rxcnt > 0) {
        s_.rxd = static_cast<uint8_t>(onRxdRead ? (onRxdRead() & 1) : 1);
        if ((s_.sml & 0x03) == 0 && (s_.smh & 0x20) != 0)
            s_.rxs = static_cast<uint16_t>((s_.rxs << 1) | s_.rxd);
        else
            s_.rxs = static_cast<uint16_t>((s_.rxs >> 1) | (uint16_t(s_.rxd) << 15));
        --s_.rxcnt;
        if (s_.rxcnt == 0) {
            s_.smh &= static_cast<uint8_t>(~0x40u);
            s_.irr |= kIntFSR;
            if ((s_.sml & 0x03) != 0) {
                const bool eightBit = (s_.sml & 0x04) != 0;
                const bool parityOn = (s_.sml & 0x10) != 0;
                const bool twoStop  = (s_.sml & 0x80) != 0;
                const uint8_t totalBits = static_cast<uint8_t>(1 + (eightBit ? 8 : 7) + (parityOn ? 1 : 0) + (twoStop ? 2 : 1));
                s_.rxs >>= (16 - totalBits);
                s_.rxs |= static_cast<uint16_t>(~0u << totalBits);
                s_.rxb = static_cast<uint8_t>((s_.rxs >> 1) & (eightBit ? 0xFF : 0x7F));
            } else if (s_.smh & 0x20) {
                s_.rxb = static_cast<uint8_t>(s_.rxs & 0xFF);
            } else {
                s_.rxb = static_cast<uint8_t>(s_.rxs >> 8);
            }
        }
        return;
    }

    if ((s_.smh & 0x08) != 0 && (s_.sml & 0x03) != 0) {
        s_.rxd = static_cast<uint8_t>(onRxdRead ? (onRxdRead() & 1) : 1);
        s_.rxs = static_cast<uint16_t>((s_.rxs >> 1) | (uint16_t(s_.rxd) << 15));
        if ((s_.rxs & 0xC000) != 0x4000)
            return;
        const bool eightBit = (s_.sml & 0x04) != 0;
        const bool parityOn = (s_.sml & 0x10) != 0;
        const bool twoStop  = (s_.sml & 0x80) != 0;
        const uint8_t totalBits = static_cast<uint8_t>(1 + (eightBit ? 8 : 7) + (parityOn ? 1 : 0) + (twoStop ? 2 : 1));
        s_.rxcnt = static_cast<uint8_t>(totalBits - 1);
    }
}

void CpuUpd7810::updateSio(int cycles) {
    static constexpr int kDivider[4]  = { 2, 384 / 3, 24 / 3, 2 };
    static constexpr int kPrescale[4] = { 1, 1, 16, 64 };
    const int interval = kDivider[s_.smh & 0x03] * kPrescale[s_.sml & 0x03];
    const int half = (interval > 1) ? (interval / 2) : 1;

    s_.ovcs += cycles;
    while (s_.ovcs >= half) {
        s_.ovcs -= half;
        s_.edges ^= 1u;
        if (s_.edges == 0)
            sioInput();
        else
            sioOutput();
    }
}

void CpuUpd7810::setSckLine(int state) {
    const uint8_t next = static_cast<uint8_t>(state ? 1 : 0);
    if ((s_.smh & 0x03) == 0x03 && next != s_.sck) {
        if (s_.sml & 0x03)
            updateSio(1);
        else if (next)
            sioInput();
        else
            sioOutput();
    }
    s_.sck = next;
}

void CpuUpd7810::setCiLine(int state) {
    const uint8_t next = static_cast<uint8_t>(state ? 1 : 0);
    if (s_.ci && !next && (s_.etmm & 0x0C) &&
        ((s_.etmm & 0x03) == 0x02 || ((s_.etmm & 0x03) == 0x03 && s_.to))) {
        etimerCount();
    }
    s_.ci = next;
}

void CpuUpd7810::injectSerialRxByte(uint8_t byte) noexcept {
    if ((s_.smh & 0x08) == 0)
        return;
    s_.rxb = byte;
    s_.irr |= kIntFSR;
}

void CpuUpd7810::handleTimers(int cycles) {
    if (s_.tmm & 0x10) {
        s_.cnt0 = 0;
    } else {
        const uint8_t src0 = static_cast<uint8_t>(s_.tmm & 0x0C);
        if (src0 == 0x00) handleTimer0(cycles, 4);
        else if (src0 == 0x04) handleTimer0(cycles, 128);
    }

    if (s_.tmm & 0x80) {
        s_.cnt1 = 0;
    } else {
        const uint8_t src1 = static_cast<uint8_t>(s_.tmm & 0x60);
        if (src1 == 0x00) handleTimer1(cycles, 4);
        else if (src1 == 0x20) handleTimer1(cycles, 128);
    }

    if ((s_.tmm & 0x03) == 0x02) {
        s_.ovcf += cycles;
        while (s_.ovcf >= 1) {
            toOutputChange(s_.to ^ 1u);
            s_.ovcf -= 1;
        }
    }

    if ((s_.etmm & 0x0C) == 0x00) {
        s_.ecnt = 0;
    } else if ((s_.etmm & 0x03) == 0x00 || ((s_.etmm & 0x03) == 0x01 && s_.ci)) {
        s_.ovce += cycles;
        while (s_.ovce >= 4) {
            s_.ovce -= 4;
            etimerCount();
        }
    }

    if ((s_.smh & 0x03) == 0x01 || (s_.smh & 0x03) == 0x02)
        updateSio(cycles);

    // 8-bit 8-channel ADC (select & 4-channel scan modes)
    s_.adcnt = static_cast<uint16_t>(s_.adcnt + cycles);
    if (s_.panm != s_.anm) {
        s_.adcnt = 0;
        s_.adtot = (s_.anm & 0x10) ? 144 : 192;
        s_.adout = 0;
        s_.shdone = 0;
        if (s_.anm & 0x01) {
            s_.adin = static_cast<uint8_t>((s_.anm >> 1) & 0x07);
        } else {
            s_.adin = 0;
            s_.adrange = static_cast<uint8_t>((s_.anm >> 1) & 0x04);
        }
        s_.panm = s_.anm;
    }
    if (s_.adtot == 0)
        s_.adtot = 192;

    if (s_.anm & 0x01) {
        if (s_.shdone == 0) {
            s_.tmpcr = onAdcRead ? onAdcRead(s_.adin) : 0x00;
            s_.shdone = 1;
        }
        while (s_.adcnt > s_.adtot) {
            s_.adcnt = static_cast<uint16_t>(s_.adcnt - s_.adtot);
            s_.cr[s_.adout] = s_.tmpcr;
            s_.adout = static_cast<uint8_t>((s_.adout + 1) & 0x03);
            if (s_.adout == 0)
                s_.irr |= kIntFAD;
            s_.tmpcr = onAdcRead ? onAdcRead(s_.adin) : 0x00;
        }
    } else {
        if (s_.shdone == 0) {
            s_.tmpcr = onAdcRead ? onAdcRead(static_cast<uint8_t>(s_.adin | s_.adrange)) : 0x00;
            s_.shdone = 1;
        }
        while (s_.adcnt > s_.adtot) {
            s_.adcnt = static_cast<uint16_t>(s_.adcnt - s_.adtot);
            s_.cr[s_.adout] = s_.tmpcr;
            s_.adin = static_cast<uint8_t>((s_.adin + 1) & 0x03);
            s_.adout = static_cast<uint8_t>((s_.adout + 1) & 0x03);
            if (s_.adout == 0)
                s_.irr |= kIntFAD;
            s_.tmpcr = onAdcRead ? onAdcRead(static_cast<uint8_t>(s_.adin | s_.adrange)) : 0x00;
        }
    }
}

void CpuUpd7810::setIrqLine(IrqLine line, bool asserted) noexcept {
    const uint8_t st = asserted ? 1 : 0;
    switch (line) {
        case IrqLine::Nmi:
            if (s_.nmiLine == 0 && st == 1)
                s_.irr |= kIntFNMI;
            s_.nmiLine = st;
            return;
        case IrqLine::Int1:
            if (s_.int1Line == 0 && st == 1)
                s_.irr |= kIntF1;
            s_.int1Line = st;
            return;
        case IrqLine::Int2: {
            const uint8_t prevLogical = static_cast<uint8_t>(!s_.int2Phys);
            if (prevLogical == 0 && st == 1)
                s_.irr |= kIntF2;
            s_.int2Phys = static_cast<uint8_t>(!st);
            return;
        }
    }
}

void CpuUpd7810::checkInterrupts() {
    uint16_t vector = 0;
    uint16_t clearMask = 0;

    if (s_.irr & kIntFNMI) {
        vector = 0x0004;
        clearMask = kIntFNMI;
    } else if ((s_.irr & kIntFT0) && (s_.mkl & 0x02) == 0) {
        vector = 0x0008;
        if (s_.mkl & 0x04) clearMask = kIntFT0;
    } else if ((s_.irr & kIntFT1) && (s_.mkl & 0x04) == 0) {
        vector = 0x0008;
        if (s_.mkl & 0x02) clearMask = kIntFT1;
    } else if ((s_.irr & kIntF1) && (s_.mkl & 0x08) == 0) {
        vector = 0x0010;
        if (s_.mkl & 0x10) clearMask = kIntF1;
    } else if ((s_.irr & kIntF2) && (s_.mkl & 0x10) == 0) {
        vector = 0x0010;
        if (s_.mkl & 0x08) clearMask = kIntF2;
    } else if ((s_.irr & kIntFE0) && (s_.mkl & 0x20) == 0) {
        vector = 0x0018;
        if (s_.mkl & 0x40) clearMask = kIntFE0;
    } else if ((s_.irr & kIntFE1) && (s_.mkl & 0x40) == 0) {
        vector = 0x0018;
        if (s_.mkl & 0x20) clearMask = kIntFE1;
    } else if ((s_.irr & kIntFEIN) && (s_.mkl & 0x80) == 0) {
        vector = 0x0020;
        if (s_.mkh & 0x01) clearMask = kIntFEIN;
    } else if ((s_.irr & kIntFAD) && (s_.mkh & 0x01) == 0) {
        vector = 0x0020;
        if (s_.mkl & 0x80) clearMask = kIntFAD;
    } else if ((s_.irr & kIntFSR) && (s_.mkh & 0x02) == 0) {
        vector = 0x0028;
        if (s_.mkh & 0x04) clearMask = kIntFSR;
    } else if ((s_.irr & kIntFST) && (s_.mkh & 0x04) == 0) {
        vector = 0x0028;
        if (s_.mkh & 0x02) clearMask = kIntFST;
    }

    if (vector == 0)
        return;

    s_.halt = 0;
    if (s_.iff == 0 && (s_.irr & kIntFNMI) == 0)
        return;

    push8(s_.psw);
    push16(s_.pc);
    s_.iff = 0;
    s_.iffPending = 0;
    s_.irr &= static_cast<uint16_t>(~clearMask);
    s_.psw &= static_cast<uint8_t>(~(kFlagSK | kFlagL0 | kFlagL1));
    s_.pc = vector;
}

int CpuUpd7810::step() {
    if (s_.halt) {
        handleTimers(1);
        checkInterrupts();
        return 1;
    }

    s_.ppc = s_.pc;
    const uint8_t op = fetch8();
    s_.psw &= static_cast<uint8_t>(~clearMaskForBaseOp(op));

    int cycles = 0;
    if ((s_.psw & kFlagSK) != 0 && op != 0x72) {
        cycles = skipInstruction(op);
        s_.psw &= static_cast<uint8_t>(~kFlagSK);
        handleTimers(cycles);
    } else {
        // Execute instruction and advance peripherals by its machine states
        cycles = execBase(op);
        handleTimers(cycles);
    }

    checkInterrupts();
    s_.iff = s_.iffPending;
    return cycles;
}

int CpuUpd7810::execute(int targetCycles) {
    int ran = 0;
    while (ran < targetCycles)
        ran += step();
    return ran;
}

} // namespace cz1
