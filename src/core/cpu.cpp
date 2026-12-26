#include "nes/cpu.hpp"

#include <array>

namespace nes {

Cpu::Cpu(CpuBus& bus) : bus_(bus) {}

const std::array<Cpu::OpcodeInfo, 256>& Cpu::opcode_table() {
    static const std::array<OpcodeInfo, 256> table = [] {
        std::array<OpcodeInfo, 256> t{};
        for (auto& entry : t) {
            entry = OpcodeInfo{Operation::Illegal, AddrMode::Imp, 2, false, false};
        }

        const auto set = [&t](uint8_t code, Operation op, AddrMode mode, uint8_t cycles,
                              bool page_penalty = false, bool official = true) {
            t[code] = OpcodeInfo{op, mode, cycles, page_penalty, official};
        };

        struct ReadGroup {
            uint8_t base;
            Operation op;
        };
        constexpr ReadGroup kReadGroups[] = {
            {0x00, Operation::ORA}, {0x20, Operation::AND}, {0x40, Operation::EOR},
            {0x60, Operation::ADC}, {0xA0, Operation::LDA}, {0xC0, Operation::CMP},
            {0xE0, Operation::SBC},
        };
        for (const ReadGroup& g : kReadGroups) {
            const uint8_t b = g.base;
            set(static_cast<uint8_t>(b + 0x01), g.op, AddrMode::IndX, 6);
            set(static_cast<uint8_t>(b + 0x05), g.op, AddrMode::Zp, 3);
            set(static_cast<uint8_t>(b + 0x09), g.op, AddrMode::Imm, 2);
            set(static_cast<uint8_t>(b + 0x0D), g.op, AddrMode::Abs, 4);
            set(static_cast<uint8_t>(b + 0x11), g.op, AddrMode::IndY, 5, true);
            set(static_cast<uint8_t>(b + 0x15), g.op, AddrMode::ZpX, 4);
            set(static_cast<uint8_t>(b + 0x19), g.op, AddrMode::AbsY, 4, true);
            set(static_cast<uint8_t>(b + 0x1D), g.op, AddrMode::AbsX, 4, true);
        }

        // STA: indexed stores always pay the extra cycle, even without page crossing.
        set(0x81, Operation::STA, AddrMode::IndX, 6);
        set(0x85, Operation::STA, AddrMode::Zp, 3);
        set(0x8D, Operation::STA, AddrMode::Abs, 4);
        set(0x91, Operation::STA, AddrMode::IndY, 6);
        set(0x95, Operation::STA, AddrMode::ZpX, 4);
        set(0x99, Operation::STA, AddrMode::AbsY, 5);
        set(0x9D, Operation::STA, AddrMode::AbsX, 5);

        struct ShiftGroup {
            uint8_t base;
            Operation op;
        };
        constexpr ShiftGroup kShiftGroups[] = {
            {0x00, Operation::ASL}, {0x20, Operation::ROL},
            {0x40, Operation::LSR}, {0x60, Operation::ROR},
        };
        for (const ShiftGroup& g : kShiftGroups) {
            const uint8_t b = g.base;
            set(static_cast<uint8_t>(b + 0x06), g.op, AddrMode::Zp, 5);
            set(static_cast<uint8_t>(b + 0x0A), g.op, AddrMode::Acc, 2);
            set(static_cast<uint8_t>(b + 0x0E), g.op, AddrMode::Abs, 6);
            set(static_cast<uint8_t>(b + 0x16), g.op, AddrMode::ZpX, 6);
            set(static_cast<uint8_t>(b + 0x1E), g.op, AddrMode::AbsX, 7);
        }

        constexpr ShiftGroup kIncDecGroups[] = {
            {0xC0, Operation::DEC}, {0xE0, Operation::INC},
        };
        for (const ShiftGroup& g : kIncDecGroups) {
            const uint8_t b = g.base;
            set(static_cast<uint8_t>(b + 0x06), g.op, AddrMode::Zp, 5);
            set(static_cast<uint8_t>(b + 0x0E), g.op, AddrMode::Abs, 6);
            set(static_cast<uint8_t>(b + 0x16), g.op, AddrMode::ZpX, 6);
            set(static_cast<uint8_t>(b + 0x1E), g.op, AddrMode::AbsX, 7);
        }

        // LDX / LDY / STX / STY.
        set(0xA2, Operation::LDX, AddrMode::Imm, 2);
        set(0xA6, Operation::LDX, AddrMode::Zp, 3);
        set(0xAE, Operation::LDX, AddrMode::Abs, 4);
        set(0xB6, Operation::LDX, AddrMode::ZpY, 4);
        set(0xBE, Operation::LDX, AddrMode::AbsY, 4, true);

        set(0xA0, Operation::LDY, AddrMode::Imm, 2);
        set(0xA4, Operation::LDY, AddrMode::Zp, 3);
        set(0xAC, Operation::LDY, AddrMode::Abs, 4);
        set(0xB4, Operation::LDY, AddrMode::ZpX, 4);
        set(0xBC, Operation::LDY, AddrMode::AbsX, 4, true);

        set(0x86, Operation::STX, AddrMode::Zp, 3);
        set(0x8E, Operation::STX, AddrMode::Abs, 4);
        set(0x96, Operation::STX, AddrMode::ZpY, 4);

        set(0x84, Operation::STY, AddrMode::Zp, 3);
        set(0x8C, Operation::STY, AddrMode::Abs, 4);
        set(0x94, Operation::STY, AddrMode::ZpX, 4);

        // Compare X/Y and BIT.
        set(0xE0, Operation::CPX, AddrMode::Imm, 2);
        set(0xE4, Operation::CPX, AddrMode::Zp, 3);
        set(0xEC, Operation::CPX, AddrMode::Abs, 4);
        set(0xC0, Operation::CPY, AddrMode::Imm, 2);
        set(0xC4, Operation::CPY, AddrMode::Zp, 3);
        set(0xCC, Operation::CPY, AddrMode::Abs, 4);
        set(0x24, Operation::BIT, AddrMode::Zp, 3);
        set(0x2C, Operation::BIT, AddrMode::Abs, 4);

        // Branches (page_penalty marks the optional taken+page-cross cycle).
        set(0x10, Operation::BPL, AddrMode::Rel, 2, true);
        set(0x30, Operation::BMI, AddrMode::Rel, 2, true);
        set(0x50, Operation::BVC, AddrMode::Rel, 2, true);
        set(0x70, Operation::BVS, AddrMode::Rel, 2, true);
        set(0x90, Operation::BCC, AddrMode::Rel, 2, true);
        set(0xB0, Operation::BCS, AddrMode::Rel, 2, true);
        set(0xD0, Operation::BNE, AddrMode::Rel, 2, true);
        set(0xF0, Operation::BEQ, AddrMode::Rel, 2, true);

        // Jumps, calls, returns, interrupts.
        set(0x00, Operation::BRK, AddrMode::Imp, 7);
        set(0x20, Operation::JSR, AddrMode::Abs, 6);
        set(0x40, Operation::RTI, AddrMode::Imp, 6);
        set(0x4C, Operation::JMP, AddrMode::Abs, 3);
        set(0x60, Operation::RTS, AddrMode::Imp, 6);
        set(0x6C, Operation::JMP, AddrMode::Ind, 5);

        // Stack.
        set(0x08, Operation::PHP, AddrMode::Imp, 3);
        set(0x28, Operation::PLP, AddrMode::Imp, 4);
        set(0x48, Operation::PHA, AddrMode::Imp, 3);
        set(0x68, Operation::PLA, AddrMode::Imp, 4);

        // Implied transfers, increments/decrements, flag operations and NOP.
        struct ImpliedGroup {
            uint8_t code;
            Operation op;
        };
        constexpr ImpliedGroup kImplied[] = {
            {0x88, Operation::DEY}, {0x8A, Operation::TXA}, {0x98, Operation::TYA},
            {0x9A, Operation::TXS}, {0xA8, Operation::TAY}, {0xAA, Operation::TAX},
            {0xBA, Operation::TSX}, {0xCA, Operation::DEX}, {0xE8, Operation::INX},
            {0xC8, Operation::INY}, {0x18, Operation::CLC}, {0x38, Operation::SEC},
            {0x58, Operation::CLI}, {0x78, Operation::SEI}, {0xB8, Operation::CLV},
            {0xD8, Operation::CLD}, {0xF8, Operation::SED}, {0xEA, Operation::NOP},
        };
        for (const ImpliedGroup& g : kImplied) {
            set(g.code, g.op, AddrMode::Imp, 2);
        }

        // Stable undocumented NOPs. They perform the documented dummy reads and
        // consume the documented cycles, but never change architectural state.
        constexpr uint8_t kStableNopImplied[] = {0x1A, 0x3A, 0x5A, 0x7A, 0xDA, 0xFA};
        for (uint8_t code : kStableNopImplied) {
            set(code, Operation::NOP, AddrMode::Imp, 2, false, false);
        }
        constexpr uint8_t kStableNopImm[] = {0x80, 0x82, 0x89, 0xC2, 0xE2};
        for (uint8_t code : kStableNopImm) {
            set(code, Operation::NOP, AddrMode::Imm, 2, false, false);
        }
        constexpr uint8_t kStableNopZp[] = {0x04, 0x44, 0x64};
        for (uint8_t code : kStableNopZp) {
            set(code, Operation::NOP, AddrMode::Zp, 3, false, false);
        }
        constexpr uint8_t kStableNopZpX[] = {0x14, 0x34, 0x54, 0x74, 0xD4, 0xF4};
        for (uint8_t code : kStableNopZpX) {
            set(code, Operation::NOP, AddrMode::ZpX, 4, false, false);
        }
        set(0x0C, Operation::NOP, AddrMode::Abs, 4, false, false);
        constexpr uint8_t kStableNopAbsX[] = {0x1C, 0x3C, 0x5C, 0x7C, 0xDC, 0xFC};
        for (uint8_t code : kStableNopAbsX) {
            set(code, Operation::NOP, AddrMode::AbsX, 4, true, false);
        }

        return t;
    }();
    return table;
}

bool Cpu::is_official_opcode(uint8_t opcode) {
    return opcode_table()[opcode].official;
}

uint8_t Cpu::base_cycles(uint8_t opcode) {
    return opcode_table()[opcode].cycles;
}

void Cpu::power_on() {
    a_ = 0;
    x_ = 0;
    y_ = 0;
    sp_ = 0;
    p_ = static_cast<uint8_t>(kFlagU | kFlagI);
    pc_ = 0;
    poll_i_ = true;
    delay_irq_poll_ = false;
    run_reset_sequence();
}

void Cpu::reset() {
    // Warm reset preserves A/X/Y and RAM; SP is decremented by three dummy
    // stack reads, I is set, and PC is loaded from the reset vector.
    poll_i_ = true;
    delay_irq_poll_ = false;
    run_reset_sequence();
}

void Cpu::run_reset_sequence() {
    cycles_ = 0;
    // 6502 reset sequence (7 cycles): two discarded reads at PC, three stack
    // reads that decrement S without writing, then the reset vector fetch.
    (void)read(pc_);
    (void)read(pc_);
    for (int i = 0; i < 3; ++i) {
        (void)read(static_cast<uint16_t>(0x0100u | sp_));
        sp_ = static_cast<uint8_t>(sp_ - 1u);
    }
    const uint8_t lo = read(kResetVector);
    const uint8_t hi = read(static_cast<uint16_t>(kResetVector + 1u));
    p_ = static_cast<uint8_t>((p_ | kFlagI | kFlagU) & static_cast<uint8_t>(~kFlagB));
    pc_ = static_cast<uint16_t>(static_cast<uint16_t>(hi) << 8 | lo);
    cycles_ = 0;
}

uint8_t Cpu::read(uint16_t address) {
    ++cycles_;
    return bus_.read(address);
}

void Cpu::write(uint16_t address, uint8_t value) {
    ++cycles_;
    bus_.write(address, value);
}

uint16_t Cpu::fetch16() {
    const uint16_t lo = read(pc_);
    pc_ = static_cast<uint16_t>(pc_ + 1);
    const uint16_t hi = read(pc_);
    pc_ = static_cast<uint16_t>(pc_ + 1);
    return static_cast<uint16_t>((hi << 8) | lo);
}

void Cpu::set_flag(uint8_t flag, bool on) {
    if (on) {
        p_ = static_cast<uint8_t>(p_ | flag);
    } else {
        p_ = static_cast<uint8_t>(p_ & static_cast<uint8_t>(~flag));
    }
}

void Cpu::set_nz(uint8_t value) {
    set_flag(kFlagZ, value == 0);
    set_flag(kFlagN, (value & 0x80u) != 0);
}

uint8_t Cpu::status_for_stack(bool brk) const {
    // B is not a physical flag: pushes from PHP/BRK set it, IRQ/NMI pushes clear it.
    // U (bit 5) always reads as 1 on the stack.
    uint8_t value = static_cast<uint8_t>((p_ & static_cast<uint8_t>(~kFlagB)) | kFlagU);
    if (brk) {
        value = static_cast<uint8_t>(value | kFlagB);
    }
    return value;
}

void Cpu::push(uint8_t value) {
    write(static_cast<uint16_t>(0x0100u | sp_), value);
    sp_ = static_cast<uint8_t>(sp_ - 1u);
}

uint8_t Cpu::pull() {
    sp_ = static_cast<uint8_t>(sp_ + 1u);
    return read(static_cast<uint16_t>(0x0100u | sp_));
}

void Cpu::adc(uint8_t value) {
    const uint16_t sum = static_cast<uint16_t>(a_) + static_cast<uint16_t>(value) +
                         ((p_ & kFlagC) != 0 ? 1u : 0u);
    const bool overflow = ((~(a_ ^ value) & (a_ ^ sum) & 0x80u) != 0);
    set_flag(kFlagC, sum > 0xFFu);
    set_flag(kFlagV, overflow);
    a_ = static_cast<uint8_t>(sum);
    set_nz(a_);
}

void Cpu::sbc(uint8_t value) {
    // Binary-mode SBC is ADC with the operand inverted. Decimal mode is
    // intentionally ignored: the 2A03 has no BCD arithmetic.
    adc(static_cast<uint8_t>(~value));
}

void Cpu::compare(uint8_t reg, uint8_t value) {
    set_flag(kFlagC, reg >= value);
    set_nz(static_cast<uint8_t>(reg - value));
}

uint8_t Cpu::apply_rmw(Operation op, uint8_t value) {
    uint8_t result = value;
    switch (op) {
    case Operation::ASL:
        set_flag(kFlagC, (value & 0x80u) != 0);
        result = static_cast<uint8_t>(value << 1);
        break;
    case Operation::LSR:
        set_flag(kFlagC, (value & 0x01u) != 0);
        result = static_cast<uint8_t>(value >> 1);
        break;
    case Operation::ROL: {
        const bool old_carry = (p_ & kFlagC) != 0;
        set_flag(kFlagC, (value & 0x80u) != 0);
        result = static_cast<uint8_t>((value << 1) | (old_carry ? 1u : 0u));
        break;
    }
    case Operation::ROR: {
        const bool old_carry = (p_ & kFlagC) != 0;
        set_flag(kFlagC, (value & 0x01u) != 0);
        result = static_cast<uint8_t>((value >> 1) | (old_carry ? 0x80u : 0u));
        break;
    }
    case Operation::INC:
        result = static_cast<uint8_t>(value + 1u);
        break;
    case Operation::DEC:
        result = static_cast<uint8_t>(value - 1u);
        break;
    default:
        break;
    }
    set_nz(result);
    return result;
}

void Cpu::apply_read_op(Operation op, uint8_t value) {
    switch (op) {
    case Operation::ORA:
        a_ = static_cast<uint8_t>(a_ | value);
        set_nz(a_);
        break;
    case Operation::AND:
        a_ = static_cast<uint8_t>(a_ & value);
        set_nz(a_);
        break;
    case Operation::EOR:
        a_ = static_cast<uint8_t>(a_ ^ value);
        set_nz(a_);
        break;
    case Operation::ADC:
        adc(value);
        break;
    case Operation::SBC:
        sbc(value);
        break;
    case Operation::CMP:
        compare(a_, value);
        break;
    case Operation::CPX:
        compare(x_, value);
        break;
    case Operation::CPY:
        compare(y_, value);
        break;
    case Operation::BIT:
        set_flag(kFlagZ, (a_ & value) == 0);
        set_flag(kFlagN, (value & 0x80u) != 0);
        set_flag(kFlagV, (value & 0x40u) != 0);
        break;
    case Operation::LDA:
        a_ = value;
        set_nz(a_);
        break;
    case Operation::LDX:
        x_ = value;
        set_nz(x_);
        break;
    case Operation::LDY:
        y_ = value;
        set_nz(y_);
        break;
    case Operation::NOP:
    default:
        break;
    }
}

Cpu::EffectiveAddress Cpu::fetch_operand(AddrMode mode, bool force_dummy_read) {
    switch (mode) {
    case AddrMode::Imm: {
        const uint8_t value = read(pc_);
        pc_ = static_cast<uint16_t>(pc_ + 1);
        return EffectiveAddress{0, value, true};
    }
    case AddrMode::Zp: {
        const uint16_t address = read(pc_);
        pc_ = static_cast<uint16_t>(pc_ + 1);
        return EffectiveAddress{address, 0, false};
    }
    case AddrMode::ZpX:
    case AddrMode::ZpY: {
        const uint8_t base = read(pc_);
        pc_ = static_cast<uint16_t>(pc_ + 1);
        // NMOS 6502 performs a dummy read of the unindexed zero-page address.
        (void)read(base);
        const uint8_t index = (mode == AddrMode::ZpX) ? x_ : y_;
        return EffectiveAddress{static_cast<uint16_t>(static_cast<uint8_t>(base + index)), 0, false};
    }
    case AddrMode::Abs: {
        return EffectiveAddress{fetch16(), 0, false};
    }
    case AddrMode::AbsX:
    case AddrMode::AbsY: {
        const uint16_t base = fetch16();
        const uint16_t index = (mode == AddrMode::AbsX) ? x_ : y_;
        const uint16_t address = static_cast<uint16_t>(base + index);
        if (force_dummy_read || ((base ^ address) & 0xFF00u) != 0) {
            // 6502 reads from the un-carried-high-byte address before fixing it.
            (void)read(static_cast<uint16_t>((base & 0xFF00u) | (address & 0x00FFu)));
        }
        return EffectiveAddress{address, 0, false};
    }
    case AddrMode::IndX: {
        uint8_t ptr = read(pc_);
        pc_ = static_cast<uint16_t>(pc_ + 1);
        // Dummy read of the unindexed zero-page pointer before adding X.
        (void)read(ptr);
        ptr = static_cast<uint8_t>(ptr + x_);
        const uint8_t lo = read(ptr);
        const uint8_t hi = read(static_cast<uint8_t>(ptr + 1u));
        return EffectiveAddress{static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo), 0, false};
    }
    case AddrMode::IndY: {
        const uint8_t ptr = read(pc_);
        pc_ = static_cast<uint16_t>(pc_ + 1);
        const uint8_t lo = read(ptr);
        const uint8_t hi = read(static_cast<uint8_t>(ptr + 1u));
        const uint16_t base = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
        const uint16_t address = static_cast<uint16_t>(base + y_);
        if (force_dummy_read || ((base ^ address) & 0xFF00u) != 0) {
            (void)read(static_cast<uint16_t>((base & 0xFF00u) | (address & 0x00FFu)));
        }
        return EffectiveAddress{address, 0, false};
    }
    default:
        return EffectiveAddress{0, 0, false};
    }
}

void Cpu::enter_interrupt(uint16_t vector) {
    // Interrupt entry: two discarded reads at PC, push PCH/PCL/P (B clear),
    // then fetch the vector. An NMI asserted before the vector fetch hijacks
    // an IRQ entry while preserving the already-pushed frame.
    (void)read(pc_);
    (void)read(pc_);
    push(static_cast<uint8_t>(pc_ >> 8));
    push(static_cast<uint8_t>(pc_ & 0x00FFu));
    push(status_for_stack(false));
    if (vector != kNmiVector && bus_.nmi_pending()) {
        bus_.clear_nmi();
        vector = kNmiVector;
    }
    const uint8_t lo = read(vector);
    const uint8_t hi = read(static_cast<uint16_t>(vector + 1u));
    p_ = static_cast<uint8_t>((p_ | kFlagI | kFlagU) & static_cast<uint8_t>(~kFlagB));
    pc_ = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
}

uint32_t Cpu::step() {
    cycles_ = 0;

    // Interrupts are polled at the instruction boundary using the I-flag value
    // visible at the previous instruction's poll point. NMI has priority.
    if (bus_.nmi_pending()) {
        bus_.clear_nmi();
        enter_interrupt(kNmiVector);
        poll_i_ = (p_ & kFlagI) != 0;
        return cycles_;
    }
    if (bus_.irq_line() && !poll_i_) {
        enter_interrupt(kIrqVector);
        poll_i_ = (p_ & kFlagI) != 0;
        return cycles_;
    }

    const bool old_i = (p_ & kFlagI) != 0;
    delay_irq_poll_ = false;
    const uint32_t used_cycles = execute_instruction();
    if (delay_irq_poll_) {
        // CLI/SEI/PLP change I too late for this instruction's IRQ poll.
        poll_i_ = old_i;
    } else {
        poll_i_ = (p_ & kFlagI) != 0;
    }
    return used_cycles;
}

uint32_t Cpu::execute_instruction() {
    const uint8_t opcode = read(pc_);
    pc_ = static_cast<uint16_t>(pc_ + 1);
    const OpcodeInfo& info = opcode_table()[opcode];
    const Operation op = info.op;
    const AddrMode mode = info.mode;

    switch (op) {
    case Operation::BRK: {
        // BRK is a two-byte instruction: skip the padding byte, push PC+2.
        (void)read(pc_);
        pc_ = static_cast<uint16_t>(pc_ + 1);
        push(static_cast<uint8_t>(pc_ >> 8));
        push(static_cast<uint8_t>(pc_ & 0x00FFu));
        push(status_for_stack(true));
        uint16_t vector = kIrqVector;
        if (bus_.nmi_pending()) {
            bus_.clear_nmi();
            vector = kNmiVector;
        }
        const uint8_t lo = read(vector);
        const uint8_t hi = read(static_cast<uint16_t>(vector + 1u));
        p_ = static_cast<uint8_t>((p_ | kFlagI | kFlagU) & static_cast<uint8_t>(~kFlagB));
        pc_ = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
        return cycles_;
    }
    case Operation::JSR: {
        const uint16_t lo = read(pc_);
        pc_ = static_cast<uint16_t>(pc_ + 1); // pc now points at the high operand byte
        (void)read(static_cast<uint16_t>(0x0100u | sp_)); // internal stack read
        push(static_cast<uint8_t>(pc_ >> 8));
        push(static_cast<uint8_t>(pc_ & 0x00FFu));
        const uint16_t hi = read(pc_); // PC is already at the pushed address
        pc_ = static_cast<uint16_t>((hi << 8) | lo);
        return cycles_;
    }
    case Operation::RTS: {
        (void)read(pc_); // dummy read of the next instruction byte
        (void)read(static_cast<uint16_t>(0x0100u | sp_)); // internal stack read
        const uint8_t lo = pull();
        const uint8_t hi = pull();
        const uint16_t pulled = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
        (void)read(pulled); // dummy read at the pulled return address
        pc_ = static_cast<uint16_t>(pulled + 1u);
        return cycles_;
    }
    case Operation::RTI: {
        (void)read(pc_); // dummy read of the next instruction byte
        (void)read(static_cast<uint16_t>(0x0100u | sp_)); // internal stack read
        const uint8_t status = pull();
        p_ = static_cast<uint8_t>((status & 0xCFu) | kFlagU);
        const uint8_t lo = pull();
        const uint8_t hi = pull();
        pc_ = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
        return cycles_;
    }
    case Operation::JMP: {
        if (mode == AddrMode::Abs) {
            pc_ = fetch16();
        } else {
            const uint16_t ptr = fetch16();
            const uint8_t lo = read(ptr);
            // NMOS 6502 page-wrap bug: the high byte is read from the same page.
            const uint8_t hi = read(static_cast<uint16_t>((ptr & 0xFF00u) | ((ptr + 1u) & 0x00FFu)));
            pc_ = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
        }
        return cycles_;
    }
    case Operation::PHA:
        (void)read(pc_); // dummy read of the next instruction byte
        push(a_);
        return cycles_;
    case Operation::PHP:
        (void)read(pc_); // dummy read of the next instruction byte
        push(status_for_stack(true));
        return cycles_;
    case Operation::PLA:
        (void)read(pc_); // dummy read of the next instruction byte
        (void)read(static_cast<uint16_t>(0x0100u | sp_)); // internal stack read
        a_ = pull();
        set_nz(a_);
        return cycles_;
    case Operation::PLP:
        (void)read(pc_); // dummy read of the next instruction byte
        (void)read(static_cast<uint16_t>(0x0100u | sp_)); // internal stack read
        p_ = static_cast<uint8_t>((pull() & 0xCFu) | kFlagU);
        delay_irq_poll_ = true; // I changes too late for this instruction's poll
        return cycles_;
    case Operation::BPL:
    case Operation::BMI:
    case Operation::BVC:
    case Operation::BVS:
    case Operation::BCC:
    case Operation::BCS:
    case Operation::BNE:
    case Operation::BEQ: {
        bool take = false;
        switch (op) {
        case Operation::BPL: take = (p_ & kFlagN) == 0; break;
        case Operation::BMI: take = (p_ & kFlagN) != 0; break;
        case Operation::BVC: take = (p_ & kFlagV) == 0; break;
        case Operation::BVS: take = (p_ & kFlagV) != 0; break;
        case Operation::BCC: take = (p_ & kFlagC) == 0; break;
        case Operation::BCS: take = (p_ & kFlagC) != 0; break;
        case Operation::BNE: take = (p_ & kFlagZ) == 0; break;
        case Operation::BEQ: take = (p_ & kFlagZ) != 0; break;
        default: break;
        }
        const uint8_t raw_offset = read(pc_);
        pc_ = static_cast<uint16_t>(pc_ + 1);
        if (take) {
            // Taken branch: dummy read of the opcode following the branch.
            (void)read(pc_);
            const int8_t offset = static_cast<int8_t>(raw_offset);
            const uint16_t target = static_cast<uint16_t>(static_cast<int>(pc_) + static_cast<int>(offset));
            if (((target ^ pc_) & 0xFF00u) != 0) {
                // Page-cross fixup: read from the wrong-page address first.
                (void)read(static_cast<uint16_t>((pc_ & 0xFF00u) | (target & 0x00FFu)));
            }
            pc_ = target;
        }
        return cycles_;
    }
    case Operation::TAX:
        (void)read(pc_); x_ = a_; set_nz(x_); return cycles_;
    case Operation::TXA:
        (void)read(pc_); a_ = x_; set_nz(a_); return cycles_;
    case Operation::TAY:
        (void)read(pc_); y_ = a_; set_nz(y_); return cycles_;
    case Operation::TYA:
        (void)read(pc_); a_ = y_; set_nz(a_); return cycles_;
    case Operation::TSX:
        (void)read(pc_); x_ = sp_; set_nz(x_); return cycles_;
    case Operation::TXS:
        (void)read(pc_); sp_ = x_; return cycles_;
    case Operation::INX:
        (void)read(pc_); x_ = static_cast<uint8_t>(x_ + 1u); set_nz(x_); return cycles_;
    case Operation::INY:
        (void)read(pc_); y_ = static_cast<uint8_t>(y_ + 1u); set_nz(y_); return cycles_;
    case Operation::DEX:
        (void)read(pc_); x_ = static_cast<uint8_t>(x_ - 1u); set_nz(x_); return cycles_;
    case Operation::DEY:
        (void)read(pc_); y_ = static_cast<uint8_t>(y_ - 1u); set_nz(y_); return cycles_;
    case Operation::CLC:
        (void)read(pc_); set_flag(kFlagC, false); return cycles_;
    case Operation::SEC:
        (void)read(pc_); set_flag(kFlagC, true); return cycles_;
    case Operation::CLI:
        (void)read(pc_); set_flag(kFlagI, false); delay_irq_poll_ = true; return cycles_;
    case Operation::SEI:
        (void)read(pc_); set_flag(kFlagI, true); delay_irq_poll_ = true; return cycles_;
    case Operation::CLV:
        (void)read(pc_); set_flag(kFlagV, false); return cycles_;
    case Operation::CLD:
        (void)read(pc_); set_flag(kFlagD, false); return cycles_;
    case Operation::SED:
        (void)read(pc_); set_flag(kFlagD, true); return cycles_;
    case Operation::NOP:
        if (mode == AddrMode::Imp) {
            (void)read(pc_);
            return cycles_;
        }
        break; // memory-operand NOPs go through the generic read path
    case Operation::Illegal:
        // Unimplemented undocumented opcode: behave as a harmless 2-cycle NOP.
        (void)read(pc_);
        return cycles_;
    case Operation::ASL:
    case Operation::ROL:
    case Operation::LSR:
    case Operation::ROR:
        if (mode == AddrMode::Acc) {
            (void)read(pc_);
            a_ = apply_rmw(op, a_);
            return cycles_;
        }
        break;
    default:
        break;
    }

    if (op == Operation::STA || op == Operation::STX || op == Operation::STY) {
        const EffectiveAddress ea = fetch_operand(mode, true);
        uint8_t value = a_;
        if (op == Operation::STX) {
            value = x_;
        } else if (op == Operation::STY) {
            value = y_;
        }
        write(ea.address, value);
        return cycles_;
    }

    if (op == Operation::ASL || op == Operation::ROL || op == Operation::LSR ||
        op == Operation::ROR || op == Operation::INC || op == Operation::DEC) {
        const EffectiveAddress ea = fetch_operand(mode, true);
        const uint8_t old_value = read(ea.address);
        write(ea.address, old_value); // NMOS RMW writes the old value back first
        const uint8_t new_value = apply_rmw(op, old_value);
        write(ea.address, new_value);
        return cycles_;
    }

    const EffectiveAddress ea = fetch_operand(mode, false);
    const uint8_t value = ea.immediate ? ea.value : read(ea.address);
    apply_read_op(op, value);
    return cycles_;
}

} // namespace nes
