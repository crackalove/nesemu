#include "nes/demo_rom.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace nes {

namespace {

constexpr uint8_t low_byte(uint16_t v) {
    return static_cast<uint8_t>(v & 0x00FFu);
}

constexpr uint8_t high_byte(uint16_t v) {
    return static_cast<uint8_t>((v >> 8) & 0x00FFu);
}

// ---------------------------------------------------------------------------
// Tiny two-pass assembler used only to generate the built-in demo ROM.
// It supports labels, absolute-address fixups and relative branch fixups.
// ---------------------------------------------------------------------------
class Asm6502 {
public:
    explicit Asm6502(uint16_t origin) : pc_(origin) {}

    void emit(std::initializer_list<uint8_t> bytes) {
        for (uint8_t value : bytes) {
            code_.push_back(value);
            pc_ = static_cast<uint16_t>(pc_ + 1u);
        }
    }

    void label(const char* name) {
        const auto [it, inserted] = labels_.emplace(name, pc_);
        (void)it;
        if (!inserted) {
            throw std::logic_error(std::string("demo_rom: duplicate label ") + name);
        }
    }

    void abs_label(uint8_t opcode, const char* target) {
        emit({opcode, 0x00, 0x00});
        fixups_.push_back(Fixup{code_.size() - 2u, target, false, 0});
    }

    void rel_label(uint8_t opcode, const char* target) {
        emit({opcode, 0x00});
        // pc_ is already the address following the operand byte.
        fixups_.push_back(Fixup{code_.size() - 1u, target, true, pc_});
    }

    void resolve() {
        for (const Fixup& fixup : fixups_) {
            const auto it = labels_.find(fixup.label);
            if (it == labels_.end()) {
                throw std::logic_error("demo_rom: unresolved label " + fixup.label);
            }
            const uint16_t target = it->second;
            if (fixup.relative) {
                const int offset = static_cast<int>(target) - static_cast<int>(fixup.branch_base);
                if (offset < -128 || offset > 127) {
                    throw std::logic_error("demo_rom: branch out of range to " + fixup.label);
                }
                code_[fixup.offset] = static_cast<uint8_t>(static_cast<int8_t>(offset));
            } else {
                code_[fixup.offset] = static_cast<uint8_t>(target & 0x00FFu);
                code_[fixup.offset + 1u] = static_cast<uint8_t>((target >> 8) & 0x00FFu);
            }
        }
    }

    uint16_t address(const char* name) const {
        const auto it = labels_.find(name);
        if (it == labels_.end()) {
            throw std::logic_error(std::string("demo_rom: unknown label ") + name);
        }
        return it->second;
    }

    const std::vector<uint8_t>& code() const { return code_; }

private:
    struct Fixup {
        std::size_t offset;
        std::string label;
        bool relative;
        uint16_t branch_base;
    };

    uint16_t pc_;
    std::vector<uint8_t> code_;
    std::unordered_map<std::string, uint16_t> labels_;
    std::vector<Fixup> fixups_;
};

// Fixed PRG addresses for demo data tables (CPU address = $8000 + PRG offset).
constexpr uint16_t kCodeOrigin = 0x8000;
constexpr uint16_t kPaletteAddr = 0x9000;
constexpr uint16_t kNametableAddr = 0x9100;
constexpr uint16_t kOamAddr = 0x9500;
constexpr uint16_t kBackdropTableAddr = 0x9600;
constexpr uint16_t kPlayerColorTableAddr = 0x9610;

// Zero-page variables.
constexpr uint8_t kPlayerX = 0x10;
constexpr uint8_t kPlayerY = 0x11;
constexpr uint8_t kPlayerDir = 0x12;
constexpr uint8_t kFrame = 0x13;
constexpr uint8_t kButtons = 0x14;
constexpr uint8_t kTemp = 0x15;
constexpr uint8_t kPtrLo = 0x00;
constexpr uint8_t kPtrHi = 0x01;

// Initial state (frame index 0, before any NMI).
constexpr uint8_t kInitialPlayerX = 120;
constexpr uint8_t kInitialPlayerY = 152;

using Tile = std::array<uint8_t, 64>;

Tile make_tile_from_rows(const std::array<const char*, 8>& rows) {
    Tile tile{};
    for (unsigned y = 0; y < 8u; ++y) {
        for (unsigned x = 0; x < 8u; ++x) {
            const char c = rows[y][x];
            tile[y * 8u + x] = (c >= '0' && c <= '3') ? static_cast<uint8_t>(c - '0') : 0u;
        }
    }
    return tile;
}

void write_chr_tile(std::vector<uint8_t>& chr_data, unsigned tile_index, const Tile& pixels) {
    // CHR layout: two 8-byte bitplanes per tile (plane 0 = low bit, plane 1 = high bit).
    const std::size_t base = static_cast<std::size_t>(tile_index) * 16u;
    for (unsigned y = 0; y < 8u; ++y) {
        uint8_t plane0 = 0;
        uint8_t plane1 = 0;
        for (unsigned x = 0; x < 8u; ++x) {
            const uint8_t color = static_cast<uint8_t>(pixels[y * 8u + x] & 0x03u);
            const unsigned shift = 7u - x;
            plane0 = static_cast<uint8_t>(plane0 | ((color & 0x01u) << shift));
            plane1 = static_cast<uint8_t>(plane1 | (((color >> 1) & 0x01u) << shift));
        }
        chr_data[base + y] = plane0;
        chr_data[base + 8u + y] = plane1;
    }
}

struct Glyph {
    char ch;
    uint8_t rows[7];
};

// 5x7 uppercase font for the demo's on-screen text. Columns 1..5 of each 8x8
// tile are used; pixels are drawn in color 3.
constexpr Glyph kGlyphs[] = {
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'J', {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
    {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}},
    {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}},
    {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'+', {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00}},
    {'=', {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00}},
    {'/', {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
};

constexpr unsigned kFirstGlyphTile = 8;

uint8_t glyph_tile(char c) {
    if (c == ' ') {
        return 0;
    }
    for (unsigned i = 0; i < std::size(kGlyphs); ++i) {
        if (kGlyphs[i].ch == c) {
            return static_cast<uint8_t>(kFirstGlyphTile + i);
        }
    }
    throw std::logic_error(std::string("demo_rom: missing glyph for '") + c + "'");
}

void build_chr(std::vector<uint8_t>& chr_data) {
    // Tile 0: blank (backdrop).
    // Tile 1: bordered panel.
    {
        Tile t{};
        for (unsigned y = 0; y < 8u; ++y) {
            for (unsigned x = 0; x < 8u; ++x) {
                const bool border = (x == 0 || x == 7 || y == 0 || y == 7);
                t[y * 8u + x] = border ? 2u : 1u;
            }
        }
        write_chr_tile(chr_data, 1, t);
    }
    // Tile 2: 2x2 checkerboard, colors 1/2.
    {
        Tile t{};
        for (unsigned y = 0; y < 8u; ++y) {
            for (unsigned x = 0; x < 8u; ++x) {
                t[y * 8u + x] = ((((x >> 1) + (y >> 1)) & 1u) != 0) ? 1u : 2u;
            }
        }
        write_chr_tile(chr_data, 2, t);
    }
    // Tile 3: diagonal stripes, colors 2/3.
    {
        Tile t{};
        for (unsigned y = 0; y < 8u; ++y) {
            for (unsigned x = 0; x < 8u; ++x) {
                t[y * 8u + x] = (((x + y) & 3u) < 2u) ? 2u : 3u;
            }
        }
        write_chr_tile(chr_data, 3, t);
    }
    // Tile 4: diamond gem, colors 1/2/3.
    {
        Tile t{};
        for (unsigned y = 0; y < 8u; ++y) {
            for (unsigned x = 0; x < 8u; ++x) {
                const unsigned dx = (x > 3u) ? (x - 3u) : (3u - x);
                const unsigned dy = (y > 3u) ? (y - 3u) : (3u - y);
                const unsigned d = dx + dy;
                if (d <= 1u) {
                    t[y * 8u + x] = 3u;
                } else if (d <= 3u) {
                    t[y * 8u + x] = 2u;
                } else {
                    t[y * 8u + x] = 1u;
                }
            }
        }
        write_chr_tile(chr_data, 4, t);
    }
    // Tile 5: outer border block, colors 1/2/3 rings.
    {
        Tile t{};
        for (unsigned y = 0; y < 8u; ++y) {
            for (unsigned x = 0; x < 8u; ++x) {
                uint8_t color = 3u;
                if (x == 0 || x == 7 || y == 0 || y == 7) {
                    color = 1u;
                } else if (x == 1 || x == 6 || y == 1 || y == 6) {
                    color = 2u;
                }
                t[y * 8u + x] = color;
            }
        }
        write_chr_tile(chr_data, 5, t);
    }
    // Tile 6: horizontal color bars.
    {
        Tile t{};
        for (unsigned y = 0; y < 8u; ++y) {
            for (unsigned x = 0; x < 8u; ++x) {
                t[y * 8u + x] = static_cast<uint8_t>((y / 2u) % 3u + 1u);
            }
        }
        write_chr_tile(chr_data, 6, t);
    }

    // Text glyphs.
    for (unsigned i = 0; i < std::size(kGlyphs); ++i) {
        Tile t{};
        for (unsigned row = 0; row < 7u; ++row) {
            for (unsigned col = 0; col < 5u; ++col) {
                if ((kGlyphs[i].rows[row] & (1u << (4u - col))) != 0) {
                    t[row * 8u + (col + 1u)] = 3u;
                }
            }
        }
        write_chr_tile(chr_data, kFirstGlyphTile + i, t);
    }

    // Sprite tiles live in pattern table 1, i.e. CHR indices 256 and 257.
    // Tile 256: glossy orb used by sprite 0. Colors: 1 outline, 2 body, 3 eyes.
    {
        const std::array<const char*, 8> rows = {
            "..1111..",
            ".112211.",
            "11222211",
            "12233221",
            "12233221",
            "11222211",
            ".112211.",
            "..1111..",
        };
        write_chr_tile(chr_data, 256u, make_tile_from_rows(rows));
    }
    // Tile 257: sparkle used by the animated stars. Colors: 2 center, 3 edge.
    {
        const std::array<const char*, 8> rows = {
            "...33...",
            "...33...",
            ".333333.",
            "33222233",
            "33222233",
            ".333333.",
            "...33...",
            "...33...",
        };
        write_chr_tile(chr_data, 257u, make_tile_from_rows(rows));
    }
}

std::array<uint8_t, 32> build_palette() {
    return {
        // Background palettes.
        0x0F, 0x11, 0x21, 0x30,
        0x0F, 0x0A, 0x1A, 0x2A,
        0x0F, 0x06, 0x16, 0x27,
        0x0F, 0x04, 0x14, 0x24,
        // Sprite palettes.
        0x0F, 0x16, 0x27, 0x30,
        0x0F, 0x12, 0x2C, 0x30,
        0x0F, 0x0A, 0x2A, 0x30,
        0x0F, 0x14, 0x24, 0x30,
    };
}

std::array<uint8_t, 1024> build_nametable() {
    std::array<uint8_t, 1024> nt{};
    nt.fill(0); // tile 0 = blank/backdrop

    const auto set_tile = [&nt](int row, int col, uint8_t tile) {
        if (row >= 0 && row < 30 && col >= 0 && col < 32) {
            nt[static_cast<std::size_t>(row * 32 + col)] = tile;
        }
    };

    // Frame border.
    for (int col = 0; col < 32; ++col) {
        set_tile(0, col, 5);
        set_tile(29, col, 5);
    }
    for (int row = 0; row < 30; ++row) {
        set_tile(row, 0, 5);
        set_tile(row, 31, 5);
    }

    // Text rows.
    const auto set_text = [&set_tile](int row, int col, const char* text) {
        int x = col;
        for (const char* p = text; *p != '\0'; ++p, ++x) {
            set_tile(row, x, glyph_tile(*p));
        }
    };
    set_text(2, 12, "NES DEMO");
    set_text(4, 10, "6502 + 2C02");
    set_text(6, 12, "MAPPER 0");
    set_text(8, 9, "ARROWS OR WASD");
    set_text(9, 10, "Z = A  X = B");
    set_text(10, 10, "ENTER = START");
    set_text(11, 9, "SHIFT = SELECT");

    // Decorative stripes, stage pillars, torches and checkerboard floor.
    for (int col = 1; col <= 30; ++col) {
        set_tile(12, col, 6);
        set_tile(13, col, 2);
        set_tile(14, col, 2);
        set_tile(25, col, 2);
        set_tile(26, col, 2);
        set_tile(27, col, 2);
    }
    for (int row = 15; row <= 24; ++row) {
        set_tile(row, 1, 3);
        set_tile(row, 2, 3);
        set_tile(row, 29, 3);
        set_tile(row, 30, 3);
    }
    set_tile(15, 4, 4);
    set_tile(15, 27, 4);
    set_tile(24, 4, 4);
    set_tile(24, 27, 4);

    // Attribute table: each 16x16 pixel cell cycles through palettes 0..3.
    for (int by = 0; by < 8; ++by) {
        for (int bx = 0; bx < 8; ++bx) {
            const auto cell_palette = [](int col2, int row2) -> uint8_t {
                return static_cast<uint8_t>((col2 + row2) & 3);
            };
            const uint8_t tl = cell_palette(bx * 2, by * 2);
            const uint8_t tr = cell_palette(bx * 2 + 1, by * 2);
            const uint8_t bl = cell_palette(bx * 2, by * 2 + 1);
            const uint8_t br = cell_palette(bx * 2 + 1, by * 2 + 1);
            nt[static_cast<std::size_t>(960 + by * 8 + bx)] =
                static_cast<uint8_t>(tl | (tr << 2) | (bl << 4) | (br << 6));
        }
    }
    return nt;
}

std::array<uint8_t, 256> build_oam_template() {
    std::array<uint8_t, 256> oam{};
    for (unsigned i = 0; i < 64u; ++i) {
        oam[i * 4u + 0u] = 0xFF; // hidden: Y=$FF puts the sprite fully above the screen
        oam[i * 4u + 1u] = 0;
        oam[i * 4u + 2u] = 0;
        oam[i * 4u + 3u] = 0;
    }

    // Sprite 0: player orb (OAM Y = top - 1).
    oam[0] = static_cast<uint8_t>(kInitialPlayerY - 1u);
    oam[1] = 0; // tile 0 of sprite pattern table $1000
    oam[2] = 0; // sprite palette 0, front priority, no flips
    oam[3] = kInitialPlayerX;

    // Sprites 1..4: stars (tile 1, sprite palette 1). Positions match frame 0.
    oam[4] = 143; oam[5] = 1; oam[6] = 1; oam[7] = 48;
    oam[8] = 167; oam[9] = 1; oam[10] = 1; oam[11] = 208;
    oam[12] = 207; oam[13] = 1; oam[14] = 1; oam[15] = 96;
    oam[16] = 199; oam[17] = 1; oam[18] = 1; oam[19] = 160;
    return oam;
}

std::vector<uint8_t> assemble_demo_code(uint16_t& nmi_address, uint16_t& irq_address) {
    Asm6502 a(kCodeOrigin);

    // NES reset entry point at $8000.
    a.label("reset");
    a.emit({0x78});                   // SEI
    a.emit({0xD8});                   // CLD
    a.emit({0xA2, 0x40});             // LDX #$40
    a.emit({0x8E, 0x17, 0x40});       // STX $4017  (APU frame IRQ off)
    a.emit({0xA2, 0xFF});             // LDX #$FF
    a.emit({0x9A});                   // TXS
    a.emit({0xE8});                   // INX        (X = 0)
    a.emit({0x8E, 0x00, 0x20});       // STX $2000  (NMI off)
    a.emit({0x8E, 0x01, 0x20});       // STX $2001  (rendering off)
    a.emit({0x8E, 0x10, 0x40});       // STX $4010  (DMC IRQ off)
    a.emit({0x2C, 0x02, 0x20});       // BIT $2002  (clear vblank latch)

    a.label("wait_vblank_1");
    a.emit({0x2C, 0x02, 0x20});       // BIT $2002
    a.rel_label(0x10, "wait_vblank_1"); // BPL wait_vblank_1

    // Initial animation state.
    a.emit({0xA9, kInitialPlayerX}); a.emit({0x85, kPlayerX}); // LDA #X ; STA player_x
    a.emit({0xA9, kInitialPlayerY}); a.emit({0x85, kPlayerY}); // LDA #Y ; STA player_y
    a.emit({0xA9, 0x01});            a.emit({0x85, kPlayerDir}); // dir = +1
    a.emit({0xA9, 0x00});            a.emit({0x85, kFrame});     // frame = 0
    a.emit({0x85, kButtons});                                      // buttons = 0

    // Upload 32 palette bytes to $3F00.
    a.emit({0xA9, 0x3F}); a.emit({0x8D, 0x06, 0x20}); // LDA #$3F ; STA $2006
    a.emit({0xA9, 0x00}); a.emit({0x8D, 0x06, 0x20}); // LDA #$00 ; STA $2006
    a.emit({0xA2, 0x00});                             // LDX #$00
    a.label("palette_loop");
    a.emit({0xBD, 0x00, high_byte(kPaletteAddr)});    // LDA palette_data,X
    a.emit({0x8D, 0x07, 0x20});                       // STA $2007
    a.emit({0xE8});                                   // INX
    a.emit({0xE0, 0x20});                             // CPX #32
    a.rel_label(0xD0, "palette_loop");                // BNE palette_loop

    // Upload 1024 bytes (nametable + attributes) from $9100 to $2000.
    a.emit({0xA9, low_byte(kNametableAddr)}); a.emit({0x85, kPtrLo});  // LDA #<$9100 ; STA $00
    a.emit({0xA9, high_byte(kNametableAddr)}); a.emit({0x85, kPtrHi}); // LDA #>$9100 ; STA $01
    a.emit({0xA9, 0x20}); a.emit({0x8D, 0x06, 0x20}); // LDA #$20 ; STA $2006
    a.emit({0xA9, 0x00}); a.emit({0x8D, 0x06, 0x20}); // LDA #$00 ; STA $2006
    a.emit({0xA2, 0x04});                             // LDX #4 (256-byte pages)
    a.label("nt_page");
    a.emit({0xA0, 0x00});                             // LDY #0
    a.label("nt_byte");
    a.emit({0xB1, kPtrLo});                           // LDA ($00),Y
    a.emit({0x8D, 0x07, 0x20});                       // STA $2007
    a.emit({0xC8});                                   // INY
    a.rel_label(0xD0, "nt_byte");                     // BNE nt_byte
    a.emit({0xE6, kPtrHi});                           // INC $01
    a.emit({0xCA});                                   // DEX
    a.rel_label(0xD0, "nt_page");                     // BNE nt_page

    // Copy the 256-byte OAM template to $0200 (CPU RAM shadow).
    a.emit({0xA2, 0x00});                             // LDX #0
    a.label("oam_copy");
    a.emit({0xBD, 0x00, high_byte(kOamAddr)});        // LDA $9500,X
    a.emit({0x9D, 0x00, 0x02});                       // STA $0200,X
    a.emit({0xE8});                                   // INX
    a.rel_label(0xD0, "oam_copy");                    // BNE oam_copy

    // Upload the initial OAM page before the first rendered frame.
    a.emit({0xA9, 0x00}); a.emit({0x8D, 0x03, 0x20}); // LDA #0 ; STA $2003 (OAMADDR=0)
    a.emit({0xA9, 0x02}); a.emit({0x8D, 0x14, 0x40}); // LDA #2 ; STA $4014 (OAM DMA page 2)

    // Reset PPU address/scroll latches, then enable rendering at vblank.
    a.emit({0x2C, 0x02, 0x20});                       // BIT $2002 (w = 0)
    a.emit({0xA9, 0x00});                             // LDA #0
    a.emit({0x8D, 0x06, 0x20});                       // STA $2006
    a.emit({0x8D, 0x06, 0x20});                       // STA $2006 (v = t = 0)
    a.emit({0x8D, 0x05, 0x20});                       // STA $2005
    a.emit({0x8D, 0x05, 0x20});                       // STA $2005 (scroll = 0)

    a.label("wait_vblank_2");
    a.emit({0x2C, 0x02, 0x20});                       // BIT $2002
    a.rel_label(0x10, "wait_vblank_2");               // BPL wait_vblank_2

    a.emit({0xA9, 0x88});                             // LDA #$88: NMI on, sprite table $1000
    a.emit({0x8D, 0x00, 0x20});                       // STA $2000
    a.emit({0xA9, 0x1E});                             // LDA #$1E: BG + sprites + left edges
    a.emit({0x8D, 0x01, 0x20});                       // STA $2001

    a.label("main_loop");
    a.abs_label(0x4C, "main_loop");                   // JMP main_loop

    // -----------------------------------------------------------------------
    // NMI handler: read pad, animate, OAM DMA, cycle palette, restore scroll.
    // -----------------------------------------------------------------------
    a.label("nmi");
    a.emit({0x48});                                   // PHA
    a.emit({0x8A, 0x48});                             // TXA ; PHA
    a.emit({0x98, 0x48});                             // TYA ; PHA

    // Strobe controller 1 and read 8 serial bits into kButtons.
    a.emit({0xA9, 0x01}); a.emit({0x8D, 0x16, 0x40}); // LDA #1 ; STA $4016
    a.emit({0xA9, 0x00}); a.emit({0x8D, 0x16, 0x40}); // LDA #0 ; STA $4016
    a.emit({0x85, kButtons});                         // STA buttons (clear)
    a.emit({0xA2, 0x08});                             // LDX #8
    a.label("read_buttons");
    a.emit({0xAD, 0x16, 0x40});                       // LDA $4016
    a.emit({0x4A});                                   // LSR A (bit 0 -> carry)
    a.emit({0x26, kButtons});                         // ROL buttons
    a.emit({0xCA});                                   // DEX
    a.rel_label(0xD0, "read_buttons");                // BNE read_buttons

    // Frame counter drives all animation and palette phases.
    a.emit({0xE6, kFrame});                           // INC frame

    // Auto motion: player_x += dir; bounce/clamp in [48, 200].
    a.emit({0xA5, kPlayerX});                         // LDA player_x
    a.emit({0x18});                                   // CLC
    a.emit({0x65, kPlayerDir});                       // ADC player_dir
    a.emit({0x85, kPlayerX});                         // STA player_x
    a.emit({0xC9, 48});                               // CMP #48
    a.rel_label(0xB0, "auto_right");                  // BCS auto_right
    a.emit({0xA9, 0x01}); a.emit({0x85, kPlayerDir}); // dir = +1
    a.emit({0xA9, 48});   a.emit({0x85, kPlayerX});   // player_x = 48
    a.abs_label(0x4C, "auto_done");                   // JMP auto_done
    a.label("auto_right");
    a.emit({0xA5, kPlayerX});                         // LDA player_x
    a.emit({0xC9, 200});                              // CMP #200
    a.rel_label(0x90, "auto_done");                   // BCC auto_done
    a.emit({0xA9, 0xFF}); a.emit({0x85, kPlayerDir}); // dir = -1
    a.emit({0xA9, 200});  a.emit({0x85, kPlayerX});   // player_x = 200
    a.label("auto_done");

    // Manual input: Left (bit 1), clamp x >= 24.
    a.emit({0xA5, kButtons}); a.emit({0x29, 0x02});   // LDA buttons ; AND #$02
    a.rel_label(0xF0, "not_left");                    // BEQ not_left
    a.emit({0xA5, kPlayerX});                         // LDA player_x
    a.emit({0x38});                                   // SEC
    a.emit({0xE9, 0x02});                             // SBC #2
    a.emit({0xC9, 24});                               // CMP #24
    a.rel_label(0xB0, "left_store");                  // BCS left_store
    a.emit({0xA9, 24});                               // LDA #24
    a.label("left_store");
    a.emit({0x85, kPlayerX});                         // STA player_x
    a.label("not_left");

    // Right (bit 0), clamp x <= 224.
    a.emit({0xA5, kButtons}); a.emit({0x29, 0x01});   // AND #$01
    a.rel_label(0xF0, "not_right");
    a.emit({0xA5, kPlayerX});
    a.emit({0x18});                                   // CLC
    a.emit({0x69, 0x02});                             // ADC #2
    a.emit({0xC9, 225});                              // CMP #225
    a.rel_label(0x90, "right_store");                 // BCC right_store
    a.emit({0xA9, 224});                              // LDA #224
    a.label("right_store");
    a.emit({0x85, kPlayerX});
    a.label("not_right");

    // Up (bit 3), clamp y >= 120.
    a.emit({0xA5, kButtons}); a.emit({0x29, 0x08});   // AND #$08
    a.rel_label(0xF0, "not_up");
    a.emit({0xA5, kPlayerY});
    a.emit({0x38});                                   // SEC
    a.emit({0xE9, 0x02});                             // SBC #2
    a.emit({0xC9, 120});                              // CMP #120
    a.rel_label(0xB0, "up_store");
    a.emit({0xA9, 120});
    a.label("up_store");
    a.emit({0x85, kPlayerY});
    a.label("not_up");

    // Down (bit 2), clamp y <= 184.
    a.emit({0xA5, kButtons}); a.emit({0x29, 0x04});   // AND #$04
    a.rel_label(0xF0, "not_down");
    a.emit({0xA5, kPlayerY});
    a.emit({0x18});                                   // CLC
    a.emit({0x69, 0x02});                             // ADC #2
    a.emit({0xC9, 185});                              // CMP #185
    a.rel_label(0x90, "down_store");
    a.emit({0xA9, 184});
    a.label("down_store");
    a.emit({0x85, kPlayerY});
    a.label("not_down");

    // Write player sprite into OAM shadow ($0200).
    a.emit({0xA5, kPlayerY});
    a.emit({0x38});                                   // SEC
    a.emit({0xE9, 0x01});                             // SBC #1 (OAM Y = top - 1)
    a.emit({0x8D, 0x00, 0x02});                       // STA $0200
    a.emit({0xA5, kPlayerX});
    a.emit({0x8D, 0x03, 0x02});                       // STA $0203

    // Animate four star sprites (sprites 1..4 at $0204..$0213).
    a.emit({0xA5, kFrame}); a.emit({0x29, 0x3F});     // frame & $3F
    a.emit({0x18}); a.emit({0x69, 48});               // + 48
    a.emit({0x8D, 0x07, 0x02});                       // star1 X -> $0207
    a.emit({0xA5, kFrame}); a.emit({0x29, 0x3F}); a.emit({0x85, kTemp});
    a.emit({0xA9, 208}); a.emit({0x38}); a.emit({0xE5, kTemp}); // 208 - (frame & $3F)
    a.emit({0x8D, 0x0B, 0x02});                       // star2 X -> $020B
    a.emit({0xA5, kFrame}); a.emit({0x29, 0x1F});     // frame & $1F
    a.emit({0x18}); a.emit({0x69, 96});               // + 96
    a.emit({0x8D, 0x0F, 0x02});                       // star3 X -> $020F
    a.emit({0xA5, kFrame}); a.emit({0x29, 0x1F}); a.emit({0x85, kTemp});
    a.emit({0xA9, 160}); a.emit({0x38}); a.emit({0xE5, kTemp}); // 160 - (frame & $1F)
    a.emit({0x8D, 0x13, 0x02});                       // star4 X -> $0213

    // OAM DMA: OAMADDR=0, then DMA page $02 (513/514 CPU cycles).
    a.emit({0xA9, 0x00}); a.emit({0x8D, 0x03, 0x20}); // LDA #0 ; STA $2003
    a.emit({0xA9, 0x02}); a.emit({0x8D, 0x14, 0x40}); // LDA #2 ; STA $4014

    // Palette phase = (frame >> 5) & 3. Update backdrop $3F00 and player outline $3F11.
    a.emit({0xA5, kFrame});
    for (int i = 0; i < 5; ++i) {
        a.emit({0x4A});                               // LSR A (x5)
    }
    a.emit({0x29, 0x03});                             // AND #3
    a.emit({0xAA});                                   // TAX
    a.emit({0xA9, 0x3F}); a.emit({0x8D, 0x06, 0x20}); // LDA #$3F ; STA $2006
    a.emit({0xA9, 0x00}); a.emit({0x8D, 0x06, 0x20}); // LDA #$00 ; STA $2006
    a.emit({0xBD, low_byte(kBackdropTableAddr), high_byte(kBackdropTableAddr)}); // LDA backdrop_table,X
    a.emit({0x8D, 0x07, 0x20});                       // STA $2007
    a.emit({0xA9, 0x3F}); a.emit({0x8D, 0x06, 0x20}); // LDA #$3F ; STA $2006
    a.emit({0xA9, 0x11}); a.emit({0x8D, 0x06, 0x20}); // LDA #$11 ; STA $2006
    a.emit({0xBD, low_byte(kPlayerColorTableAddr), high_byte(kPlayerColorTableAddr)}); // LDA player_color_table,X
    a.emit({0x8D, 0x07, 0x20});                       // STA $2007

    // Restore scroll zero (v = t = 0, fine X = 0, w = 0).
    a.emit({0xA9, 0x00});                             // LDA #0
    a.emit({0x8D, 0x06, 0x20});                       // STA $2006
    a.emit({0x8D, 0x06, 0x20});                       // STA $2006
    a.emit({0x8D, 0x05, 0x20});                       // STA $2005
    a.emit({0x8D, 0x05, 0x20});                       // STA $2005

    a.emit({0x68});                                   // PLA
    a.emit({0xA8});                                   // TAY
    a.emit({0x68});                                   // PLA
    a.emit({0xAA});                                   // TAX
    a.emit({0x68});                                   // PLA
    a.emit({0x40});                                   // RTI

    // IRQ/BRK handler: nothing in this demo raises IRQ, but return cleanly.
    a.label("irq");
    a.emit({0x40});                                   // RTI

    a.resolve();
    nmi_address = a.address("nmi");
    irq_address = a.address("irq");
    return a.code();
}

} // namespace

std::vector<uint8_t> make_demo_rom() {
    // Data tables.
    const std::array<uint8_t, 32> palette = build_palette();
    const std::array<uint8_t, 1024> nametable = build_nametable();
    std::array<uint8_t, 256> oam = build_oam_template();
    const std::array<uint8_t, 4> backdrop_table = {0x0F, 0x01, 0x0C, 0x08};
    const std::array<uint8_t, 4> player_color_table = {0x16, 0x1A, 0x12, 0x14};

    // PRG ROM = 32 KiB (NROM-256), CHR ROM = 8 KiB.
    std::vector<uint8_t> prg(32768u, 0u);
    std::vector<uint8_t> chr_data(8192u, 0u);
    build_chr(chr_data);

    uint16_t nmi_address = 0;
    uint16_t irq_address = 0;
    const std::vector<uint8_t> code = assemble_demo_code(nmi_address, irq_address);
    if (code.size() > static_cast<std::size_t>(kPaletteAddr - kCodeOrigin)) {
        throw std::logic_error("demo_rom: code overlaps data tables at $9000");
    }
    std::copy(code.begin(), code.end(), prg.begin());

    const auto write_prg = [&prg](uint16_t address, const auto& data) {
        const std::size_t offset = static_cast<std::size_t>(address - kCodeOrigin);
        std::copy(data.begin(), data.end(), prg.begin() + static_cast<std::ptrdiff_t>(offset));
    };
    write_prg(kPaletteAddr, palette);
    write_prg(kNametableAddr, nametable);
    write_prg(kOamAddr, oam);
    write_prg(kBackdropTableAddr, backdrop_table);
    write_prg(kPlayerColorTableAddr, player_color_table);

    // 6502 vectors at $FFFA-$FFFF.
    const auto put_vector = [&prg](std::size_t offset, uint16_t address) {
        prg[offset] = static_cast<uint8_t>(address & 0x00FFu);
        prg[offset + 1u] = static_cast<uint8_t>((address >> 8) & 0x00FFu);
    };
    put_vector(0x7FFAu, nmi_address);
    put_vector(0x7FFCu, kCodeOrigin);
    put_vector(0x7FFEu, irq_address);

    // iNES 1.0 header: 2 x 16 KiB PRG, 1 x 8 KiB CHR, mapper 0, vertical mirroring.
    std::vector<uint8_t> rom;
    rom.reserve(16u + prg.size() + chr_data.size());
    const std::array<uint8_t, 16> header = {
        'N', 'E', 'S', 0x1A,
        2,    // PRG ROM: 32 KiB
        1,    // CHR ROM: 8 KiB
        0x01, // flags 6: vertical mirroring, mapper low nibble = 0
        0x00, // flags 7: mapper high nibble = 0, iNES 1.0
        0, 0, 0, 0, 0, 0, 0, 0,
    };
    rom.insert(rom.end(), header.begin(), header.end());
    rom.insert(rom.end(), prg.begin(), prg.end());
    rom.insert(rom.end(), chr_data.begin(), chr_data.end());
    return rom;
}

} // namespace nes
