#pragma once

#include <cstdint>
#include <vector>

namespace nes {

// Builds a complete, valid iNES 1.0 ROM image in memory (mapper 0, 32 KiB PRG
// ROM, 8 KiB CHR ROM, vertical mirroring). The 6502 program initializes the
// PPU, uploads palette/nametable/OAM and runs an NMI-driven animation loop.
std::vector<uint8_t> make_demo_rom();

} // namespace nes
