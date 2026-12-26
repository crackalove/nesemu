#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "nes/bus.hpp"
#include "nes/cartridge.hpp"
#include "nes/cpu.hpp"
#include "nes/ppu.hpp"

namespace nes {

// Controller button bit masks in serial read order (A is shifted out first).
namespace buttons {
inline constexpr uint8_t A = 0x01;
inline constexpr uint8_t B = 0x02;
inline constexpr uint8_t Select = 0x04;
inline constexpr uint8_t Start = 0x08;
inline constexpr uint8_t Up = 0x10;
inline constexpr uint8_t Down = 0x20;
inline constexpr uint8_t Left = 0x40;
inline constexpr uint8_t Right = 0x80;
} // namespace buttons

// High-level emulator facade. Owns PPU, cartridge, bus and CPU; exposes only
// ROM loading, reset, frame stepping, framebuffer and controller input.
class Nes {
public:
    static constexpr int kScreenWidth = Ppu::kWidth;
    static constexpr int kScreenHeight = Ppu::kHeight;

    Nes();
    Nes(const Nes&) = delete;
    Nes& operator=(const Nes&) = delete;
    Nes(Nes&&) = delete;
    Nes& operator=(Nes&&) = delete;

    // Replaces the current ROM on success (cold power-on). On failure the
    // previous ROM (if any) stays loaded and `error` contains the reason.
    RomError load_rom(std::span<const uint8_t> data, std::string& error);
    RomError load_demo(std::string& error);

    // Hardware-style reset: preserves RAM/VRAM/palette/OAM, resets CPU/PPU
    // registers and runs the 7-cycle reset sequence.
    void reset();
    void run_frame();

    void set_controller_buttons(int port, uint8_t buttons);

    const uint32_t* framebuffer() const { return ppu_.framebuffer().data(); }
    bool rom_loaded() const { return rom_loaded_; }
    const Cartridge& cartridge() const { return cartridge_; }
    int mapper() const { return cartridge_.mapper(); }
    const char* mirroring_name() const { return cartridge_.mirroring_name(); }
    uint64_t frame_count() const { return ppu_.frame_count(); }

    // Side-effect-free CPU address-space peek for tests/debugging.
    uint8_t peek_cpu(uint16_t address) const { return bus_.peek(address); }

private:
    Ppu ppu_;
    Cartridge cartridge_;
    Bus bus_;
    Cpu cpu_;
    bool rom_loaded_ = false;
};

} // namespace nes
