#pragma once

#include <array>
#include <cstdint>

#include "nes/cpu.hpp"

namespace nes {

class Ppu;
class Cartridge;

// Standard NES controller shift register (A, B, Select, Start, Up, Down, Left, Right).
class Controller {
public:
    void power_on();
    void reset();
    void set_buttons(uint8_t buttons);
    void write_strobe(bool high);
    // Returns the serial data bit driven on bit 0 of $4016/$4017.
    uint8_t read();
    // Returns the serial data bit without advancing the shift register.
    uint8_t peek() const;

private:
    uint8_t buttons_ = 0;
    uint8_t shift_ = 0;
    bool strobe_ = false;
};

// CPU memory map:
//   $0000-$1FFF  2 KiB RAM mirrored
//   $2000-$3FFF  PPU registers mirrored every 8 bytes
//   $4014        OAM DMA (write latches a request; the transfer starts on the
//                next CPU read cycle and halts the CPU for 513/514 cycles)
//   $4016/$4017  controller strobe / serial reads
//   $8000-$FFFF  cartridge PRG ROM
class Bus final : public CpuBus {
public:
    explicit Bus(Ppu& ppu);
    Bus(const Bus&) = delete;
    Bus& operator=(const Bus&) = delete;
    Bus(Bus&&) = delete;
    Bus& operator=(Bus&&) = delete;

    void set_cartridge(Cartridge* cartridge);

    // Cold power-on: clears RAM, controllers' latched state, open-bus latch,
    // pending DMA and PPU memory/registers.
    void power_on();

    // Hardware reset: resets PPU registers/timing and controller strobe/pending
    // DMA while preserving CPU RAM, PPU VRAM/palette/OAM and the open-bus latch.
    void reset();

    uint8_t read(uint16_t address) override;
    void write(uint16_t address, uint8_t value) override;
    void idle() override;

    bool irq_line() const override;
    bool nmi_pending() const override;
    void clear_nmi() override;

    void set_controller_buttons(int port, uint8_t buttons);

    // Side-effect-free CPU address-space peek used by tests and debug helpers.
    uint8_t peek(uint16_t address) const;
    uint64_t cpu_cycles() const { return cpu_cycles_; }

private:
    void tick_cpu_cycle();
    void tick_cpu_cycles(uint32_t count);
    uint8_t read_device(uint16_t address);
    void perform_oam_dma();

    Ppu& ppu_;
    Cartridge* cartridge_ = nullptr;
    std::array<uint8_t, 2048> ram_{};
    std::array<Controller, 2> controllers_{};
    uint64_t cpu_cycles_ = 0;
    uint8_t open_bus_ = 0;
    bool dma_pending_ = false;
    uint8_t dma_page_ = 0;
};

} // namespace nes
