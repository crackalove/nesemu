#include "nes/nes.hpp"

#include <utility>

#include "nes/demo_rom.hpp"

namespace nes {

Nes::Nes() : ppu_(), cartridge_(), bus_(ppu_), cpu_(bus_) {}

RomError Nes::load_rom(std::span<const uint8_t> data, std::string& error) {
    Cartridge parsed;
    const RomError result = Cartridge::parse(data, parsed, error);
    if (result != RomError::None) {
        return result;
    }

    cartridge_ = std::move(parsed);
    ppu_.set_cartridge(&cartridge_);
    bus_.set_cartridge(&cartridge_);

    bus_.power_on();
    cpu_.power_on();
    rom_loaded_ = true;
    return RomError::None;
}

RomError Nes::load_demo(std::string& error) {
    const std::vector<uint8_t> rom = make_demo_rom();
    return load_rom(rom, error);
}

void Nes::reset() {
    if (!rom_loaded_) {
        return;
    }
    bus_.reset();
    cpu_.reset();
}

void Nes::run_frame() {
    if (!rom_loaded_) {
        return;
    }
    const uint64_t target_frame = ppu_.frame_count() + 1u;
    while (ppu_.frame_count() < target_frame) {
        cpu_.step();
    }
}

void Nes::set_controller_buttons(int port, uint8_t buttons_mask) {
    bus_.set_controller_buttons(port, buttons_mask);
}

} // namespace nes
