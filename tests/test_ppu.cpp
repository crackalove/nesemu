#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "nes/bus.hpp"
#include "nes/cartridge.hpp"
#include "nes/demo_rom.hpp"
#include "nes/nes.hpp"
#include "nes/ppu.hpp"

namespace {

using nes::Cartridge;
using nes::Ppu;
using nes::RomError;

using TilePixels = std::array<uint8_t, 64>;

constexpr uint32_t rgb(uint32_t value) {
    return 0xFF000000u | value;
}

// Independent copy of the 2C02 master palette for expected-value checks.
constexpr std::array<uint32_t, 64> kExpectedPalette = {
    rgb(0x666666), rgb(0x002A88), rgb(0x1412A7), rgb(0x3B00A4),
    rgb(0x5C007E), rgb(0x6E0040), rgb(0x6C0600), rgb(0x561D00),
    rgb(0x333500), rgb(0x0B4800), rgb(0x005200), rgb(0x004F08),
    rgb(0x00404D), rgb(0x000000), rgb(0x000000), rgb(0x000000),
    rgb(0xADADAD), rgb(0x155FD9), rgb(0x4240FF), rgb(0x7527FE),
    rgb(0xA01ACC), rgb(0xB71E7B), rgb(0xB53120), rgb(0x994E00),
    rgb(0x6B6D00), rgb(0x388700), rgb(0x0C9300), rgb(0x008F32),
    rgb(0x007C8D), rgb(0x000000), rgb(0x000000), rgb(0x000000),
    rgb(0xFFFEFF), rgb(0x64B0FF), rgb(0x9290FF), rgb(0xC676FF),
    rgb(0xF36AFF), rgb(0xFE6ECC), rgb(0xFE8170), rgb(0xEA9E22),
    rgb(0xBCBE00), rgb(0x88D800), rgb(0x5CE430), rgb(0x45E082),
    rgb(0x48CDDE), rgb(0x4F4F4F), rgb(0x000000), rgb(0x000000),
    rgb(0xFFFEFF), rgb(0xC0DFFF), rgb(0xD3D2FF), rgb(0xE8C8FF),
    rgb(0xFBC2FF), rgb(0xFEC4EA), rgb(0xFECCC5), rgb(0xF7D8A5),
    rgb(0xE4E594), rgb(0xCFEF96), rgb(0xBDF4AB), rgb(0xB3F3CC),
    rgb(0xB5EBF2), rgb(0xB8B8B8), rgb(0x000000), rgb(0x000000),
};

uint32_t expect_color(uint8_t master_index) {
    return kExpectedPalette[static_cast<std::size_t>(master_index & 0x3Fu)];
}

std::vector<uint8_t> make_test_rom_bytes(bool vertical_mirroring, bool chr_ram) {
    const uint8_t prg_units = 2;
    const uint8_t chr_units = chr_ram ? 0 : 1;
    const uint8_t flags6 = vertical_mirroring ? 0x01 : 0x00;
    std::vector<uint8_t> bytes(16u + static_cast<std::size_t>(prg_units) * 16384u +
                                   static_cast<std::size_t>(chr_units) * 8192u,
                               0u);
    bytes[0] = 'N';
    bytes[1] = 'E';
    bytes[2] = 'S';
    bytes[3] = 0x1A;
    bytes[4] = prg_units;
    bytes[5] = chr_units;
    bytes[6] = flags6;
    bytes[7] = 0x00;
    return bytes;
}

Cartridge make_test_cartridge(bool vertical_mirroring = true, bool chr_ram = true) {
    const std::vector<uint8_t> bytes = make_test_rom_bytes(vertical_mirroring, chr_ram);
    Cartridge cart;
    std::string error;
    const RomError result = Cartridge::parse(bytes, cart, error);
    REQUIRE(result == RomError::None);
    return cart;
}

struct PpuFixture {
    Cartridge cart;
    Ppu ppu;

    explicit PpuFixture(bool vertical_mirroring = true)
        : cart(make_test_cartridge(vertical_mirroring, true)) {
        ppu.set_cartridge(&cart);
        ppu.reset();
    }
};

TilePixels solid_tile(uint8_t color) {
    TilePixels pixels{};
    pixels.fill(static_cast<uint8_t>(color & 3u));
    return pixels;
}

TilePixels pattern_tile_xy() {
    TilePixels pixels{};
    for (unsigned y = 0; y < 8u; ++y) {
        for (unsigned x = 0; x < 8u; ++x) {
            pixels[y * 8u + x] = static_cast<uint8_t>((x + y) & 3u);
        }
    }
    return pixels;
}

void write_chr_tile(Ppu& ppu, uint16_t pattern_base, unsigned tile, const TilePixels& pixels) {
    for (unsigned y = 0; y < 8u; ++y) {
        uint8_t plane0 = 0;
        uint8_t plane1 = 0;
        for (unsigned x = 0; x < 8u; ++x) {
            const uint8_t color = static_cast<uint8_t>(pixels[y * 8u + x] & 3u);
            const unsigned shift = 7u - x;
            plane0 = static_cast<uint8_t>(plane0 | ((color & 1u) << shift));
            plane1 = static_cast<uint8_t>(plane1 | (((color >> 1) & 1u) << shift));
        }
        const uint16_t address = static_cast<uint16_t>(pattern_base + tile * 16u + y);
        ppu.ppu_write(address, plane0);
        ppu.ppu_write(static_cast<uint16_t>(address + 8u), plane1);
    }
}

void fill_nametable(Ppu& ppu, uint8_t tile) {
    for (int row = 0; row < 30; ++row) {
        for (int col = 0; col < 32; ++col) {
            ppu.ppu_write(static_cast<uint16_t>(0x2000 + row * 32 + col), tile);
        }
    }
    for (int i = 0; i < 64; ++i) {
        ppu.ppu_write(static_cast<uint16_t>(0x23C0 + i), 0);
    }
}

void clear_oam(std::array<uint8_t, 256>& oam) {
    for (unsigned i = 0; i < 64u; ++i) {
        oam[i * 4u + 0u] = 0xFF;
        oam[i * 4u + 1u] = 0;
        oam[i * 4u + 2u] = 0;
        oam[i * 4u + 3u] = 0;
    }
}

void set_oam_sprite(std::array<uint8_t, 256>& oam, unsigned index, uint8_t y, uint8_t tile,
                    uint8_t attr, uint8_t x) {
    oam[index * 4u + 0u] = y;
    oam[index * 4u + 1u] = tile;
    oam[index * 4u + 2u] = attr;
    oam[index * 4u + 3u] = x;
}

uint32_t pixel_at(const Ppu& ppu, int x, int y) {
    return ppu.framebuffer()[static_cast<std::size_t>(y) * Ppu::kWidth + static_cast<std::size_t>(x)];
}

// Finishes the current (warm-up) frame, then clocks through the visible part of
// the next frame up to scanline 240 dot 0. At that point the framebuffer holds a
// complete rendered frame and sprite status flags have not been cleared by the
// pre-render scanline yet.
void render_visible_frame(Ppu& ppu) {
    const uint64_t start = ppu.frame_count();
    uint64_t guard = 0;
    while (ppu.frame_count() == start && guard < 300000u) {
        ppu.clock();
        ++guard;
    }
    REQUIRE(ppu.frame_count() > start);

    guard = 0;
    while (!(ppu.scanline() == 240 && ppu.dot() == 0) && guard < 300000u) {
        ppu.clock();
        ++guard;
    }
    REQUIRE(ppu.scanline() == 240 && ppu.dot() == 0);
}

void clock_until_position(Ppu& ppu, int scanline, int dot) {
    uint64_t guard = 0;
    while (!(ppu.scanline() == scanline && ppu.dot() == dot) && guard < 200000u) {
        ppu.clock();
        ++guard;
    }
    REQUIRE(ppu.scanline() == scanline && ppu.dot() == dot);
}

uint32_t expected_bg0_pixel(int x, int y) {
    const uint8_t color = static_cast<uint8_t>(((x % 8) + (y % 8)) & 3);
    if (color == 0) {
        return expect_color(0x0F);
    }
    return expect_color(color); // BG palette 0 entries 1..3 are master colors 1..3
}

int find_demo_eye_x(const uint32_t* framebuffer) {
    // Player orb is at top y=152; its 2x2 white eyes occupy rows 155 and 156.
    // No text or star sprite covers those two rows inside the stage area.
    for (int x = 20; x < 228; ++x) {
        const uint32_t white = expect_color(0x30);
        if (framebuffer[155 * 256 + x] == white &&
            framebuffer[155 * 256 + x + 1] == white &&
            framebuffer[156 * 256 + x] == white &&
            framebuffer[156 * 256 + x + 1] == white) {
            return x;
        }
    }
    return -1;
}

} // namespace

// ---------------------------------------------------------------------------
// Registers, memory map, palette
// ---------------------------------------------------------------------------

TEST(PPU_LoopyRegisters) {
    PpuFixture fx;
    Ppu& p = fx.ppu;

    CHECK_EQ(p.vram_address(), 0);
    CHECK_EQ(p.temp_address(), 0);
    CHECK_EQ(p.fine_x(), 0);
    CHECK(!p.write_latch());

    p.cpu_write(0x00, 0x03); // PPUCTRL: nametable bits 0 and 1
    CHECK_EQ(static_cast<unsigned>(p.temp_address() & 0x0C00u), 0x0C00u);

    p.cpu_write(0x05, 0x7D); // PPUSCROLL first write: fine X=5, coarse X=15
    CHECK_EQ(p.fine_x(), 5);
    CHECK_EQ(static_cast<unsigned>(p.temp_address() & 0x001Fu), 0x0Fu);
    CHECK(p.write_latch());

    p.cpu_write(0x05, 0xF5); // second write: fine Y=5, coarse Y=30
    CHECK_EQ(static_cast<unsigned>((p.temp_address() >> 12) & 0x0007u), 5u);
    CHECK_EQ(static_cast<unsigned>((p.temp_address() >> 5) & 0x001Fu), 30u);
    CHECK_EQ(static_cast<unsigned>(p.temp_address() & 0x0C00u), 0x0C00u);
    CHECK(!p.write_latch());

    p.cpu_write(0x06, 0x2A); // PPUADDR first write: latch high bits into t
    CHECK(p.write_latch());
    CHECK_EQ(p.vram_address(), 0); // v is not modified by the first write
    p.cpu_write(0x06, 0x34); // second write: t low byte, v = t
    CHECK(!p.write_latch());
    CHECK_EQ(p.temp_address(), 0x2A34);
    CHECK_EQ(p.vram_address(), 0x2A34);

    // A partial $2006 write must not touch v; reading $2002 clears the latch.
    p.cpu_write(0x06, 0x21);
    CHECK(p.write_latch());
    CHECK_EQ(p.vram_address(), 0x2A34);
    (void)p.cpu_read(0x02);
    CHECK(!p.write_latch());
    CHECK_EQ(p.vram_address(), 0x2A34);

    // PPUCTRL during rendering updates only t's nametable bits.
    p.cpu_write(0x00, 0x00);
    CHECK_EQ(static_cast<unsigned>(p.temp_address() & 0x0C00u), 0u);
    CHECK_EQ(p.vram_address(), 0x2A34);
}

TEST(PPU_PaletteAndBufferedReads) {
    PpuFixture fx;
    Ppu& p = fx.ppu;

    const auto set_addr = [&p](uint16_t address) {
        p.cpu_write(0x06, static_cast<uint8_t>((address >> 8) & 0xFFu));
        p.cpu_write(0x06, static_cast<uint8_t>(address & 0xFFu));
    };
    const auto write_data = [&p](uint8_t value) { p.cpu_write(0x07, value); };
    const auto read_data = [&p]() { return p.cpu_read(0x07); };

    // Palette $3F10/$3F14/$3F18/$3F1C mirror $3F00/$3F04/$3F08/$3F0C.
    set_addr(0x3F00);
    write_data(0x0F);
    write_data(0x01);
    write_data(0x11);
    write_data(0x21);

    set_addr(0x3F10);
    CHECK_EQ(static_cast<unsigned>(read_data() & 0x3Fu), 0x0Fu); // immediate, mirrors entry 0
    set_addr(0x3F10); // PPUDATA read incremented v; point back at the mirror
    write_data(0x2A); // writes entry 0 through the mirror
    set_addr(0x3F00);
    CHECK_EQ(static_cast<unsigned>(read_data() & 0x3Fu), 0x2Au);

    set_addr(0x3F14);
    write_data(0x15);
    set_addr(0x3F04);
    CHECK_EQ(static_cast<unsigned>(read_data() & 0x3Fu), 0x15u);

    set_addr(0x3F18);
    write_data(0x19);
    CHECK_EQ(p.ppu_read(0x3F08), 0x19);
    set_addr(0x3F1C);
    write_data(0x1C);
    CHECK_EQ(p.ppu_read(0x3F0C), 0x1C);

    // $3F20-$3FFF mirrors $3F00-$3F1F; palette values are 6 bits wide.
    CHECK_EQ(p.ppu_read(0x3F20), p.ppu_read(0x3F00));
    CHECK_EQ(p.ppu_read(0x3F00), 0x2A);
    set_addr(0x3F01);
    write_data(0xFF);
    CHECK_EQ(p.ppu_read(0x3F01), 0x3F);
    set_addr(0x3F01);
    write_data(0x2A); // restore for the checks below

    // PPUDATA buffered reads.
    p.ppu_write(0x2000, 0x11);
    p.ppu_write(0x2001, 0x22);
    set_addr(0x2000);
    (void)read_data(); // stale buffer from earlier palette operations
    CHECK_EQ(static_cast<unsigned>(read_data()), 0x11u);
    CHECK_EQ(static_cast<unsigned>(read_data()), 0x22u);

    // Palette reads are immediate, fill the buffer from the nametable underneath
    // ($2F00), and combine their low 6 bits with open-bus upper bits.
    p.ppu_write(0x2F00, 0x5A);
    set_addr(0x3F00);
    const uint8_t palette_read = read_data();
    CHECK_EQ(static_cast<unsigned>(palette_read & 0x3Fu), 0x2Au);
    set_addr(0x2000);
    CHECK_EQ(static_cast<unsigned>(read_data()), 0x5Au); // buffer loaded from $2F00
    CHECK_EQ(static_cast<unsigned>(read_data()), 0x11u);

    // PPUCTRL bit 2: VRAM address increment 32.
    p.cpu_write(0x00, 0x04);
    set_addr(0x2000);
    write_data(0xAA);
    write_data(0xBB);
    CHECK_EQ(p.ppu_read(0x2000), 0xAA);
    CHECK_EQ(p.ppu_read(0x2020), 0xBB);
    CHECK_EQ(p.ppu_read(0x2001), 0x22);
}

TEST(PPU_NametableMirroring) {
    {
        PpuFixture fx(true); // vertical mirroring: NT0==NT2, NT1==NT3
        Ppu& p = fx.ppu;
        p.ppu_write(0x2000, 0xA1);
        CHECK_EQ(p.ppu_read(0x2800), 0xA1);
        CHECK_EQ(p.ppu_read(0x3000), 0xA1); // $3000-$3EFF mirrors $2000-$2EFF
        p.ppu_write(0x2400, 0xB2);
        CHECK_EQ(p.ppu_read(0x2C00), 0xB2);
        CHECK_EQ(p.ppu_read(0x2000), 0xA1);
        CHECK_EQ(p.ppu_read(0x2400), 0xB2);
        CHECK_NE(p.ppu_read(0x2000), p.ppu_read(0x2400));
        p.ppu_write(0x2BFF, 0xC3);
        CHECK_EQ(p.ppu_read(0x23FF), 0xC3);
    }
    {
        PpuFixture fx(false); // horizontal mirroring: NT0==NT1, NT2==NT3
        Ppu& p = fx.ppu;
        p.ppu_write(0x2000, 0xA1);
        CHECK_EQ(p.ppu_read(0x2400), 0xA1);
        p.ppu_write(0x2800, 0xB2);
        CHECK_EQ(p.ppu_read(0x2C00), 0xB2);
        CHECK_EQ(p.ppu_read(0x2000), 0xA1);
        CHECK_EQ(p.ppu_read(0x2800), 0xB2);
        CHECK_NE(p.ppu_read(0x2000), p.ppu_read(0x2800));
    }
}

// ---------------------------------------------------------------------------
// Background rendering
// ---------------------------------------------------------------------------

TEST(PPU_BackgroundPatternAndAttributes) {
    PpuFixture fx(true);
    Ppu& p = fx.ppu;

    write_chr_tile(p, 0x0000, 1, pattern_tile_xy());
    fill_nametable(p, 1);
    const uint8_t palette[8] = {0x0F, 0x01, 0x02, 0x03, 0x0F, 0x11, 0x21, 0x30};
    for (unsigned i = 0; i < 8u; ++i) {
        p.ppu_write(static_cast<uint16_t>(0x3F00 + i), palette[i]);
    }
    p.cpu_write(0x00, 0x00); // BG pattern table $0000
    p.cpu_write(0x01, 0x0A); // show BG + show leftmost 8 BG pixels
    p.cpu_write(0x05, 0x00);
    p.cpu_write(0x05, 0x00);

    render_visible_frame(p);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 32; ++x) {
            CHECK_EQ(pixel_at(p, x, y), expected_bg0_pixel(x, y));
        }
    }
    CHECK_EQ(pixel_at(p, 100, 100), expected_bg0_pixel(100, 100));
    CHECK_EQ(pixel_at(p, 200, 200), expected_bg0_pixel(200, 200));
    CHECK_EQ(pixel_at(p, 255, 239), expected_bg0_pixel(255, 239));

    // Attribute byte 0: TL quadrant (16x16 px) switched to BG palette 1.
    p.ppu_write(0x23C0, 0x01);
    render_visible_frame(p);
    CHECK_EQ(pixel_at(p, 1, 0), expect_color(0x11));   // color 1, palette 1 -> $3F05 = $11
    CHECK_EQ(pixel_at(p, 1, 9), expect_color(0x21));   // local y=1 -> color 2, palette 1 -> $3F06 = $21
    CHECK_EQ(pixel_at(p, 17, 0), expect_color(0x01));  // TR quadrant stays palette 0
    CHECK_EQ(pixel_at(p, 1, 16), expect_color(0x01));  // BL quadrant stays palette 0
    CHECK_EQ(pixel_at(p, 33, 0), expect_color(0x01));  // next attribute byte stays palette 0
}

TEST(PPU_BackgroundScrollingAndClipping) {
    // Coarse X and fine X with alternating solid-color tile columns.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x0000, 1, solid_tile(1));
        write_chr_tile(p, 0x0000, 2, solid_tile(2));
        for (int row = 0; row < 30; ++row) {
            for (int col = 0; col < 32; ++col) {
                p.ppu_write(static_cast<uint16_t>(0x2000 + row * 32 + col),
                            static_cast<uint8_t>((col & 1) != 0 ? 2 : 1));
            }
        }
        for (int i = 0; i < 64; ++i) {
            p.ppu_write(static_cast<uint16_t>(0x23C0 + i), 0);
        }
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F01, 0x01);
        p.ppu_write(0x3F02, 0x02);
        p.cpu_write(0x00, 0x00);
        p.cpu_write(0x01, 0x0A);
        p.cpu_write(0x05, 0x08); // coarse X = 1, fine X = 0
        p.cpu_write(0x05, 0x00);
        render_visible_frame(p);
        CHECK_EQ(pixel_at(p, 0, 0), expect_color(0x02));   // source col 1
        CHECK_EQ(pixel_at(p, 7, 0), expect_color(0x02));
        CHECK_EQ(pixel_at(p, 8, 0), expect_color(0x01));   // source col 2
        CHECK_EQ(pixel_at(p, 16, 0), expect_color(0x02));  // source col 3
        CHECK_EQ(pixel_at(p, 240, 100), expect_color(0x02)); // source col 31
        CHECK_EQ(pixel_at(p, 247, 100), expect_color(0x02));

        p.cpu_write(0x05, 0x0C); // coarse X = 1, fine X = 4
        p.cpu_write(0x05, 0x00);
        render_visible_frame(p);
        CHECK_EQ(pixel_at(p, 0, 0), expect_color(0x02));   // source col 1, fine 4..7
        CHECK_EQ(pixel_at(p, 3, 0), expect_color(0x02));
        CHECK_EQ(pixel_at(p, 4, 0), expect_color(0x01));   // source col 2
        CHECK_EQ(pixel_at(p, 11, 0), expect_color(0x01));
        CHECK_EQ(pixel_at(p, 12, 0), expect_color(0x02));  // source col 3
        CHECK_EQ(pixel_at(p, 19, 0), expect_color(0x02));
        CHECK_EQ(pixel_at(p, 20, 0), expect_color(0x01));  // source col 4
    }

    // Coarse Y scroll.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x0000, 1, solid_tile(1));
        write_chr_tile(p, 0x0000, 2, solid_tile(2));
        for (int row = 0; row < 30; ++row) {
            for (int col = 0; col < 32; ++col) {
                p.ppu_write(static_cast<uint16_t>(0x2000 + row * 32 + col),
                            static_cast<uint8_t>((row & 1) != 0 ? 2 : 1));
            }
        }
        for (int i = 0; i < 64; ++i) {
            p.ppu_write(static_cast<uint16_t>(0x23C0 + i), 0);
        }
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F01, 0x01);
        p.ppu_write(0x3F02, 0x02);
        p.cpu_write(0x00, 0x00);
        p.cpu_write(0x01, 0x0A);
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x08); // coarse Y = 1
        render_visible_frame(p);
        CHECK_EQ(pixel_at(p, 0, 0), expect_color(0x02));   // source row 1
        CHECK_EQ(pixel_at(p, 0, 7), expect_color(0x02));
        CHECK_EQ(pixel_at(p, 0, 8), expect_color(0x01));   // source row 2
        CHECK_EQ(pixel_at(p, 0, 15), expect_color(0x01));
        CHECK_EQ(pixel_at(p, 0, 16), expect_color(0x02));  // source row 3
        CHECK_EQ(pixel_at(p, 100, 100), expect_color(0x02)); // source row 13 (odd)
    }

    // Fine Y scroll: 4-pixel vertical offset inside rows.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x0000, 1, solid_tile(1));
        write_chr_tile(p, 0x0000, 2, solid_tile(2));
        for (int row = 0; row < 30; ++row) {
            for (int col = 0; col < 32; ++col) {
                p.ppu_write(static_cast<uint16_t>(0x2000 + row * 32 + col),
                            static_cast<uint8_t>((row & 1) != 0 ? 2 : 1));
            }
        }
        for (int i = 0; i < 64; ++i) {
            p.ppu_write(static_cast<uint16_t>(0x23C0 + i), 0);
        }
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F01, 0x01);
        p.ppu_write(0x3F02, 0x02);
        p.cpu_write(0x00, 0x00);
        p.cpu_write(0x01, 0x0A);
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x04); // fine Y = 4, coarse Y = 0
        render_visible_frame(p);
        CHECK_EQ(pixel_at(p, 0, 0), expect_color(0x01));   // bottom half of row 0
        CHECK_EQ(pixel_at(p, 0, 3), expect_color(0x01));
        CHECK_EQ(pixel_at(p, 0, 4), expect_color(0x02));   // row 1
        CHECK_EQ(pixel_at(p, 0, 11), expect_color(0x02));
        CHECK_EQ(pixel_at(p, 0, 12), expect_color(0x01));  // row 2
        CHECK_EQ(pixel_at(p, 0, 19), expect_color(0x01));
    }

    // Left-edge clipping and greyscale.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x0000, 1, pattern_tile_xy());
        fill_nametable(p, 1);
        const uint8_t palette[4] = {0x0F, 0x01, 0x02, 0x03};
        for (unsigned i = 0; i < 4u; ++i) {
            p.ppu_write(static_cast<uint16_t>(0x3F00 + i), palette[i]);
        }
        p.cpu_write(0x00, 0x00);
        p.cpu_write(0x01, 0x0A);
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);
        render_visible_frame(p);
        CHECK_EQ(pixel_at(p, 1, 0), expect_color(0x01)); // baseline: local x=1 -> color 1

        p.cpu_write(0x01, 0x08); // BG on, leftmost 8 pixels clipped
        render_visible_frame(p);
        CHECK_EQ(pixel_at(p, 0, 2), expect_color(0x0F)); // color 2 at x=0 would be clipped anyway
        CHECK_EQ(pixel_at(p, 1, 0), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 7, 2), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 9, 0), expect_color(0x01)); // x=9 is visible, local (1,0) -> color 1
        CHECK_EQ(pixel_at(p, 8, 2), expect_color(0x02)); // x=8 local (0,2) -> color 2

        p.cpu_write(0x01, 0x0B); // BG on + left on + greyscale
        render_visible_frame(p);
        CHECK_EQ(pixel_at(p, 0, 0), expect_color(0x00)); // $0F & $30 -> master 0
        CHECK_EQ(pixel_at(p, 1, 0), expect_color(0x00)); // $01 & $30 -> master 0
        CHECK_EQ(pixel_at(p, 3, 0), expect_color(0x00)); // $03 & $30 -> master 0
    }
}

// ---------------------------------------------------------------------------
// Sprites
// ---------------------------------------------------------------------------

TEST(PPU_SpritesPlacementTransparencyAndLimit) {
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;

        write_chr_tile(p, 0x1000, 0, solid_tile(1));
        write_chr_tile(p, 0x1000, 1, solid_tile(2));
        write_chr_tile(p, 0x1000, 2, solid_tile(3));
        TilePixels left_column{};
        for (unsigned y = 0; y < 8u; ++y) {
            left_column[y * 8u + 0u] = 1;
        }
        write_chr_tile(p, 0x1000, 3, left_column);

        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F01, 0x01);
        p.ppu_write(0x3F11, 0x16);
        p.ppu_write(0x3F12, 0x27);
        p.ppu_write(0x3F13, 0x30);
        p.ppu_write(0x3F15, 0x11);
        p.ppu_write(0x3F16, 0x21);
        p.ppu_write(0x3F17, 0x30);

        p.cpu_write(0x00, 0x08); // sprite pattern table $1000, 8x8 sprites
        p.cpu_write(0x01, 0x1E); // BG + sprites + left edges
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);

        std::array<uint8_t, 256> oam{};
        clear_oam(oam);
        set_oam_sprite(oam, 0, 49, 2, 0, 40);  // top=50, x=40, solid color 3
        set_oam_sprite(oam, 1, 99, 3, 0, 50);  // top=100, left column opaque color 1
        set_oam_sprite(oam, 2, 99, 1, 0, 50);  // top=100, solid color 2, lower OAM priority
        p.dma_oam(oam.data());

        render_visible_frame(p);

        // Basic placement and clip rectangle.
        CHECK_EQ(pixel_at(p, 40, 50), expect_color(0x30));
        CHECK_EQ(pixel_at(p, 47, 57), expect_color(0x30));
        CHECK_EQ(pixel_at(p, 39, 50), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 48, 50), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 40, 49), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 40, 58), expect_color(0x0F));

        // Lower-index sprite wins where opaque; transparent pixels fall through
        // to the next sprite in OAM order.
        CHECK_EQ(pixel_at(p, 50, 100), expect_color(0x16)); // sprite 1, color 1, palette 0
        CHECK_EQ(pixel_at(p, 51, 100), expect_color(0x27)); // sprite 2, color 2, palette 0
        CHECK_EQ(pixel_at(p, 57, 100), expect_color(0x27));
        CHECK_EQ(pixel_at(p, 49, 100), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 58, 100), expect_color(0x0F));

        // Sprite 0 over blank background: no sprite 0 hit, no overflow.
        CHECK((p.status() & 0x40u) == 0);
        CHECK((p.status() & 0x20u) == 0);
    }

    // Only the first eight sprites on a scanline are rendered; the ninth sets
    // the sprite overflow flag.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x1000, 2, solid_tile(3));
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F13, 0x30);
        p.cpu_write(0x00, 0x08);
        p.cpu_write(0x01, 0x1E);
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);

        std::array<uint8_t, 256> oam{};
        clear_oam(oam);
        for (unsigned i = 0; i < 9u; ++i) {
            set_oam_sprite(oam, i, 139, 2, 0, static_cast<uint8_t>(10 + 12 * i));
        }
        p.dma_oam(oam.data());
        render_visible_frame(p);

        for (unsigned i = 0; i < 8u; ++i) {
            const int x = 10 + 12 * static_cast<int>(i);
            CHECK_EQ(pixel_at(p, x, 140), expect_color(0x30));
            CHECK_EQ(pixel_at(p, x + 7, 140), expect_color(0x30));
        }
        CHECK_EQ(pixel_at(p, 10 + 12 * 8, 140), expect_color(0x0F));
        CHECK((p.status() & 0x20u) != 0); // sprite overflow
        CHECK((p.status() & 0x40u) == 0); // sprite 0 over transparent BG: no hit
    }
}

TEST(PPU_SpriteFlipsAnd8x16) {
    // 8x8 horizontal/vertical flips using an asymmetric L-shaped tile.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        TilePixels flip{};
        for (unsigned y = 0; y < 8u; ++y) {
            for (unsigned x = 0; x < 8u; ++x) {
                if (y == 0) {
                    flip[y * 8u + x] = 2;
                } else if (x == 0) {
                    flip[y * 8u + x] = 1;
                }
            }
        }
        write_chr_tile(p, 0x1000, 4, flip);
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F11, 0x16);
        p.ppu_write(0x3F12, 0x27);
        p.ppu_write(0x3F13, 0x30);
        p.cpu_write(0x00, 0x08);
        p.cpu_write(0x01, 0x1E);
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);

        std::array<uint8_t, 256> oam{};
        clear_oam(oam);
        set_oam_sprite(oam, 0, 99, 4, 0x00, 50);  // normal, top=100
        set_oam_sprite(oam, 1, 119, 4, 0x40, 50); // H flip, top=120
        set_oam_sprite(oam, 2, 139, 4, 0x80, 50); // V flip, top=140
        set_oam_sprite(oam, 3, 159, 4, 0xC0, 50); // H+V flip, top=160
        p.dma_oam(oam.data());
        render_visible_frame(p);

        // Normal: top row color 2, left column color 1.
        CHECK_EQ(pixel_at(p, 50, 100), expect_color(0x27));
        CHECK_EQ(pixel_at(p, 57, 100), expect_color(0x27));
        CHECK_EQ(pixel_at(p, 50, 101), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 51, 101), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 57, 101), expect_color(0x0F));

        // H flip: left column moves to the right edge, top row stays on top.
        CHECK_EQ(pixel_at(p, 50, 120), expect_color(0x27));
        CHECK_EQ(pixel_at(p, 57, 120), expect_color(0x27));
        CHECK_EQ(pixel_at(p, 57, 121), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 50, 121), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 56, 121), expect_color(0x0F));

        // V flip: top row moves to the bottom edge, left column stays left.
        CHECK_EQ(pixel_at(p, 50, 140), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 56, 140), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 50, 141), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 50, 147), expect_color(0x27));
        CHECK_EQ(pixel_at(p, 57, 147), expect_color(0x27));

        // H+V flip: top row at bottom, left column at right edge.
        CHECK_EQ(pixel_at(p, 50, 160), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 57, 160), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 57, 161), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 50, 167), expect_color(0x27));
        CHECK_EQ(pixel_at(p, 57, 167), expect_color(0x27));
    }

    // 8x16 sprites: tile-number bit 0 picks the pattern table, rows 0-7 use the
    // even tile and rows 8-15 the following odd tile; vertical flip swaps halves.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x0000, 0, solid_tile(1));
        write_chr_tile(p, 0x0000, 1, solid_tile(2));
        write_chr_tile(p, 0x1000, 2, solid_tile(3));
        write_chr_tile(p, 0x1000, 3, solid_tile(1));
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F15, 0x11);
        p.ppu_write(0x3F16, 0x21);
        p.ppu_write(0x3F17, 0x30);
        p.cpu_write(0x00, 0x20); // 8x16 sprites
        p.cpu_write(0x01, 0x14); // sprites + left sprites, BG disabled
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);

        std::array<uint8_t, 256> oam{};
        clear_oam(oam);
        set_oam_sprite(oam, 0, 79, 0x00, 0x01, 60);  // table $0000, tiles 0/1, palette 1
        set_oam_sprite(oam, 1, 99, 0x00, 0x81, 80);  // same + vertical flip
        set_oam_sprite(oam, 2, 119, 0x03, 0x01, 100); // table $1000, tiles 2/3, palette 1
        p.dma_oam(oam.data());
        render_visible_frame(p);

        CHECK_EQ(pixel_at(p, 60, 79), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 60, 80), expect_color(0x11)); // tile 0 color 1 -> $3F15 = $11
        CHECK_EQ(pixel_at(p, 67, 87), expect_color(0x11));
        CHECK_EQ(pixel_at(p, 60, 88), expect_color(0x21)); // tile 1 color 2 -> $3F16 = $21
        CHECK_EQ(pixel_at(p, 67, 95), expect_color(0x21));
        CHECK_EQ(pixel_at(p, 60, 96), expect_color(0x0F));

        CHECK_EQ(pixel_at(p, 80, 100), expect_color(0x21)); // flipped: tile 1 on top
        CHECK_EQ(pixel_at(p, 80, 107), expect_color(0x21));
        CHECK_EQ(pixel_at(p, 80, 108), expect_color(0x11)); // tile 0 on bottom
        CHECK_EQ(pixel_at(p, 80, 115), expect_color(0x11));

        CHECK_EQ(pixel_at(p, 100, 120), expect_color(0x30)); // tile 2 color 3 -> $3F17 = $30
        CHECK_EQ(pixel_at(p, 100, 127), expect_color(0x30));
        CHECK_EQ(pixel_at(p, 100, 128), expect_color(0x11)); // tile 3 color 1 -> $3F15 = $11
        CHECK_EQ(pixel_at(p, 100, 135), expect_color(0x11));
    }
}

TEST(PPU_SpritePriorityAndSpriteZeroHit) {
    // Front/behind-background priority and sprite 0 hit over opaque background.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x0000, 0, solid_tile(1));  // BG tile 0 is opaque color 1
        write_chr_tile(p, 0x1000, 0, solid_tile(1));  // sprite tile 0 is opaque color 1
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F01, 0x01); // BG palette 0 color 1 = $01
        p.ppu_write(0x3F11, 0x16); // sprite palette 0 color 1 = $16
        p.ppu_write(0x3F15, 0x11); // sprite palette 1 color 1 = $11
        p.cpu_write(0x00, 0x08);   // sprite pattern table $1000
        p.cpu_write(0x01, 0x1E);
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);

        std::array<uint8_t, 256> oam{};
        clear_oam(oam);
        set_oam_sprite(oam, 0, 49, 0, 0x00, 80); // front, palette 0, intersections with opaque BG
        set_oam_sprite(oam, 1, 69, 0, 0x20, 80); // behind BG, palette 0
        set_oam_sprite(oam, 2, 89, 0, 0x21, 80); // behind BG, palette 1
        p.dma_oam(oam.data());
        render_visible_frame(p);

        CHECK_EQ(pixel_at(p, 80, 50), expect_color(0x16)); // front sprite wins
        CHECK_EQ(pixel_at(p, 87, 57), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 79, 50), expect_color(0x01)); // BG color 1 outside sprite
        CHECK_EQ(pixel_at(p, 80, 70), expect_color(0x01)); // behind-BG sprite hidden
        CHECK_EQ(pixel_at(p, 80, 90), expect_color(0x01));
        CHECK((p.status() & 0x40u) != 0); // sprite 0 hit set
    }

    // Sprite 0 hit never triggers at x=255, even though the pixel is rendered.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x0000, 0, solid_tile(1));
        write_chr_tile(p, 0x1000, 0, solid_tile(1));
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F01, 0x01);
        p.ppu_write(0x3F11, 0x16);
        p.cpu_write(0x00, 0x08);
        p.cpu_write(0x01, 0x1E);
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);

        std::array<uint8_t, 256> oam{};
        clear_oam(oam);
        set_oam_sprite(oam, 0, 49, 0, 0x00, 255);
        p.dma_oam(oam.data());
        render_visible_frame(p);

        CHECK_EQ(pixel_at(p, 255, 50), expect_color(0x16)); // visible at the right edge
        CHECK((p.status() & 0x40u) == 0);                   // but no hit at x=255
    }

    // With background rendering disabled, sprite 0 cannot hit.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x0000, 0, solid_tile(1));
        write_chr_tile(p, 0x1000, 0, solid_tile(1));
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F11, 0x16);
        p.cpu_write(0x00, 0x08);
        p.cpu_write(0x01, 0x14); // sprites only, BG off
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);

        std::array<uint8_t, 256> oam{};
        clear_oam(oam);
        set_oam_sprite(oam, 0, 49, 0, 0x00, 80);
        p.dma_oam(oam.data());
        render_visible_frame(p);

        CHECK_EQ(pixel_at(p, 80, 50), expect_color(0x16));
        CHECK((p.status() & 0x40u) == 0);
    }
}

TEST(PPU_SpriteLeftClippingAndBehindBackgroundTransparency) {
    // Sprites in the leftmost 8 pixels are hidden unless PPUMASK bit 2 is set,
    // independently of the background left-edge bit.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        write_chr_tile(p, 0x1000, 0, solid_tile(1));
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F11, 0x16);
        p.cpu_write(0x00, 0x08); // sprite pattern table $1000
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);

        std::array<uint8_t, 256> oam{};
        clear_oam(oam);
        set_oam_sprite(oam, 0, 49, 0, 0x00, 2); // top=50, x=2..9
        p.dma_oam(oam.data());

        p.cpu_write(0x01, 0x10); // sprites on, left-column sprites clipped
        render_visible_frame(p);
        CHECK_EQ(pixel_at(p, 2, 50), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 7, 50), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 8, 50), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 9, 50), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 10, 50), expect_color(0x0F));

        p.cpu_write(0x01, 0x14); // sprites on, left-column sprites visible
        render_visible_frame(p);
        CHECK_EQ(pixel_at(p, 1, 50), expect_color(0x0F));
        CHECK_EQ(pixel_at(p, 2, 50), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 7, 50), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 9, 50), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 10, 50), expect_color(0x0F));
    }

    // A behind-background sprite still shows through transparent background
    // pixels and loses only where the background is opaque.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        TilePixels bg_tile{};
        for (unsigned y = 0; y < 8u; ++y) {
            for (unsigned x = 4u; x < 8u; ++x) {
                bg_tile[y * 8u + x] = 1; // left half transparent, right half opaque
            }
        }
        write_chr_tile(p, 0x0000, 1, bg_tile);
        write_chr_tile(p, 0x1000, 0, solid_tile(1));
        fill_nametable(p, 1);
        p.ppu_write(0x3F00, 0x0F);
        p.ppu_write(0x3F01, 0x01); // BG color 1 -> $01
        p.ppu_write(0x3F11, 0x16); // sprite color 1 -> $16
        p.cpu_write(0x00, 0x08);
        p.cpu_write(0x01, 0x1E);
        p.cpu_write(0x05, 0x00);
        p.cpu_write(0x05, 0x00);

        std::array<uint8_t, 256> oam{};
        clear_oam(oam);
        set_oam_sprite(oam, 0, 49, 0, 0x20, 80); // top=50, behind BG
        p.dma_oam(oam.data());
        render_visible_frame(p);

        CHECK_EQ(pixel_at(p, 79, 50), expect_color(0x01));  // BG opaque
        CHECK_EQ(pixel_at(p, 80, 50), expect_color(0x16));  // BG transparent -> sprite
        CHECK_EQ(pixel_at(p, 83, 50), expect_color(0x16));
        CHECK_EQ(pixel_at(p, 84, 50), expect_color(0x01));  // BG opaque wins
        CHECK_EQ(pixel_at(p, 87, 50), expect_color(0x01));
        CHECK_EQ(pixel_at(p, 88, 50), expect_color(0x0F));  // next BG tile, transparent left half
        CHECK_EQ(pixel_at(p, 92, 50), expect_color(0x01));  // next BG tile, opaque right half
        CHECK((p.status() & 0x40u) != 0);                   // sprite 0 hit over opaque BG
    }
}

// ---------------------------------------------------------------------------
// Timing, NMI/vblank, controller and OAM DMA
// ---------------------------------------------------------------------------

TEST(PPU_VBlankNmiAndOddFrameSkip) {
    // VBlank sets at scanline 241 dot 1, asserts NMI when enabled, and PPUSTATUS
    // read returns/clears the flag.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        p.cpu_write(0x00, 0x80); // NMI enable
        clock_until_position(p, 241, 1);
        CHECK((p.status() & 0x80u) == 0); // event at dot 1 not processed yet
        p.clock();                        // process scanline 241, dot 1
        CHECK((p.status() & 0x80u) != 0);
        CHECK(p.nmi_pending());

        const uint8_t status = p.cpu_read(0x02);
        CHECK((status & 0x80u) != 0);
        CHECK((p.status() & 0x80u) == 0); // cleared by read
        CHECK(p.nmi_pending());           // latched edge remains until CPU acknowledges
        p.consume_nmi();
        CHECK(!p.nmi_pending());
        CHECK((p.cpu_read(0x02) & 0x80u) == 0);
    }

    // VBlank flag and sprite flags are cleared at pre-render scanline dot 1.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        p.cpu_write(0x00, 0x80);
        clock_until_position(p, 241, 1);
        p.clock(); // vblank starts
        p.consume_nmi();
        clock_until_position(p, 261, 1);
        CHECK((p.status() & 0x80u) != 0); // still set before dot 1 is processed
        p.clock();
        CHECK((p.status() & 0x80u) == 0);
        CHECK(!p.nmi_pending());
    }

    // Enabling PPUCTRL.NMI while vblank is already set creates an NMI edge;
    // toggling it off/on again creates another edge; without vblank it does not.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        p.cpu_write(0x00, 0x00);
        clock_until_position(p, 241, 1);
        p.clock(); // vblank starts, NMI disabled
        CHECK((p.status() & 0x80u) != 0);
        CHECK(!p.nmi_pending());

        p.cpu_write(0x00, 0x80);
        CHECK(p.nmi_pending());
        p.consume_nmi();
        p.cpu_write(0x00, 0x00);
        p.cpu_write(0x00, 0x80);
        CHECK(p.nmi_pending());
        p.consume_nmi();

        (void)p.cpu_read(0x02); // clear vblank flag
        p.cpu_write(0x00, 0x00);
        p.cpu_write(0x00, 0x80);
        CHECK(!p.nmi_pending());
    }

    // Odd frame with rendering enabled is exactly one PPU dot shorter.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        p.cpu_write(0x01, 0x1E); // rendering enabled
        const auto clocks_to_next_frame = [&p]() -> uint64_t {
            const uint64_t start = p.frame_count();
            uint64_t clocks = 0;
            while (p.frame_count() == start && clocks < 200000u) {
                p.clock();
                ++clocks;
            }
            return clocks;
        };
        CHECK_EQ(clocks_to_next_frame(), 89342u); // frame 0 (even)
        CHECK_EQ(clocks_to_next_frame(), 89341u); // frame 1 (odd, skip dot 340)
        CHECK_EQ(clocks_to_next_frame(), 89342u); // frame 2 (even)

        p.cpu_write(0x01, 0x00); // rendering disabled: no skip even on odd frames
        CHECK_EQ(clocks_to_next_frame(), 89342u);
        CHECK_EQ(clocks_to_next_frame(), 89342u);
    }
}

TEST(PPU_VBlankRaceSuppression) {
    PpuFixture fx(true);
    Ppu& p = fx.ppu;
    p.cpu_write(0x00, 0x80); // NMI enable
    clock_until_position(p, 241, 1);
    CHECK((p.status() & 0x80u) == 0);
    // $2002 read in the race window returns 0 and suppresses this frame's
    // vblank flag and NMI edge.
    CHECK((p.cpu_read(0x02) & 0x80u) == 0);
    p.clock(); // process scanline 241 dot 1
    CHECK((p.status() & 0x80u) == 0);
    CHECK(!p.nmi_pending());
    p.clock();
    CHECK((p.status() & 0x80u) == 0);
    CHECK(!p.nmi_pending());

    // Reading just after the event sees vblank and clears the flag; the NMI
    // edge was already latched.
    PpuFixture fx2(true);
    Ppu& q = fx2.ppu;
    q.cpu_write(0x00, 0x80);
    clock_until_position(q, 241, 1);
    q.clock();
    CHECK((q.status() & 0x80u) != 0);
    CHECK(q.nmi_pending());
    const uint8_t status = q.cpu_read(0x02);
    CHECK((status & 0x80u) != 0);
    CHECK((q.status() & 0x80u) == 0);
    CHECK(q.nmi_pending());
}

TEST(PPU_PputdataDuringRenderingIncrementsScroll) {
    // During rendering (visible/pre-render line with BG or sprites enabled),
    // PPUDATA increments coarse X and Y together regardless of PPUCTRL bit 2.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        p.cpu_write(0x01, 0x08); // background rendering enabled
        p.cpu_write(0x00, 0x04); // increment +32 (must be ignored while rendering)
        p.cpu_write(0x06, 0x20);
        p.cpu_write(0x06, 0x00); // v = $2000
        CHECK_EQ(p.vram_address(), 0x2000u);
        p.cpu_write(0x07, 0x55); // PPUDATA write during visible line 0
        // $2000 -> coarse X +1 -> $2001; Y +1 -> fine Y=1, coarse X stays 1.
        CHECK_EQ(p.vram_address(), 0x3001u);
    }

    // Outside rendering (vblank) the normal +1/+32 increment is used even if
    // PPUMASK still has rendering bits set.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        p.cpu_write(0x01, 0x08);
        clock_until_position(p, 242, 5);
        p.cpu_write(0x00, 0x00); // +1
        p.cpu_write(0x06, 0x20);
        p.cpu_write(0x06, 0x00);
        p.cpu_write(0x07, 0x55);
        CHECK_EQ(p.vram_address(), 0x2001u);

        p.cpu_write(0x00, 0x04); // +32
        p.cpu_write(0x06, 0x20);
        p.cpu_write(0x06, 0x00);
        p.cpu_write(0x07, 0x55);
        CHECK_EQ(p.vram_address(), 0x2020u);
    }

    // The same applies to PPUDATA reads.
    {
        PpuFixture fx(true);
        Ppu& p = fx.ppu;
        p.cpu_write(0x01, 0x10); // sprite rendering enabled
        p.cpu_write(0x06, 0x20);
        p.cpu_write(0x06, 0x00);
        (void)p.cpu_read(0x07);
        CHECK_EQ(p.vram_address(), 0x3001u);
    }
}

TEST(PPU_ResetPreservesVideoMemory) {
    PpuFixture fx(true);
    Ppu& p = fx.ppu;
    p.ppu_write(0x2000, 0x5A); // nametable VRAM
    p.cpu_write(0x06, 0x3F);
    p.cpu_write(0x06, 0x00);
    p.cpu_write(0x07, 0x0F);   // palette $3F00
    p.cpu_write(0x03, 0x00);
    p.cpu_write(0x04, 0xAB);   // OAM[0]
    p.cpu_write(0x00, 0x80);   // NMI enable
    p.cpu_write(0x01, 0x1E);
    clock_until_position(p, 241, 2); // vblank + pending NMI
    REQUIRE(p.nmi_pending());

    p.reset();
    CHECK_EQ(p.ppu_read(0x2000), 0x5Au);
    CHECK_EQ(static_cast<unsigned>(p.palette()[0]), 0x0Fu);
    CHECK_EQ(static_cast<unsigned>(p.oam()[0]), 0xABu);
    CHECK_EQ(p.control(), 0);
    CHECK_EQ(p.mask(), 0);
    CHECK_EQ(static_cast<unsigned>(p.status()), 0u);
    CHECK_EQ(p.vram_address(), 0);
    CHECK_EQ(p.temp_address(), 0);
    CHECK_EQ(static_cast<unsigned>(p.oam_address()), 0u);
    CHECK(!p.write_latch());
    CHECK(!p.nmi_pending());
    CHECK_EQ(p.frame_count(), 0u);
    CHECK_EQ(p.scanline(), 0);
    CHECK_EQ(p.dot(), 0);

    p.power_on();
    CHECK_EQ(p.ppu_read(0x2000), 0u);
    CHECK_EQ(static_cast<unsigned>(p.palette()[0]), 0u);
    CHECK_EQ(static_cast<unsigned>(p.oam()[0]), 0u);
}

TEST(PPU_ControllerAndOamDmaBus) {
    Ppu ppu;
    nes::Bus bus(ppu);
    bus.reset();

    // Open bus: undriven reads return the last CPU data-bus value.
    bus.write(0x4000, 0xA5); // ignored APU write still drives the bus
    CHECK_EQ(static_cast<unsigned>(bus.read(0x5000)), 0xA5u);
    CHECK_EQ(static_cast<unsigned>(bus.read(0x4015)), 0xA5u);
    bus.write(0x8000, 0x3C); // no cartridge: write ignored, bus latch updated
    CHECK_EQ(static_cast<unsigned>(bus.read(0x6000)), 0x3Cu);

    // Controller 1: A (bit 0), Select (bit 2), Right (bit 7) -> serial 1,0,1,0,0,0,0,1.
    // Controller 2: B (bit 1), Start (bit 3)              -> serial 0,1,0,1,0,0,0,0.
    // Standard pads drive only bit 0; upper bits come from the open-bus latch.
    bus.set_controller_buttons(0, 0x85);
    bus.set_controller_buttons(1, 0x0A);

    bus.write(0x4016, 0x01);
    bus.write(0x4016, 0x00);
    bus.write(0x4000, 0x40); // upper bits as left by a typical LDA $4016 high byte

    constexpr uint8_t kExpected0[8] = {1, 0, 1, 0, 0, 0, 0, 1};
    constexpr uint8_t kExpected1[8] = {0, 1, 0, 1, 0, 0, 0, 0};
    for (unsigned i = 0; i < 8u; ++i) {
        CHECK_EQ(static_cast<unsigned>(bus.read(0x4016)), static_cast<unsigned>(0x40u | kExpected0[i]));
    }
    CHECK_EQ(static_cast<unsigned>(bus.read(0x4016)), 0x41u); // after 8 bits: 1s
    bus.write(0x4000, 0x40);
    for (unsigned i = 0; i < 8u; ++i) {
        CHECK_EQ(static_cast<unsigned>(bus.read(0x4017)), static_cast<unsigned>(0x40u | kExpected1[i]));
    }
    CHECK_EQ(static_cast<unsigned>(bus.read(0x4017)), 0x41u);

    // Strobe high reloads continuously and returns the A button without shifting.
    bus.write(0x4016, 0x01);
    CHECK_EQ(static_cast<unsigned>(bus.read(0x4016)), 0x01u); // upper open bus is 0
    bus.write(0x4000, 0x40);
    CHECK_EQ(static_cast<unsigned>(bus.read(0x4016)), 0x41u);
    CHECK_EQ(static_cast<unsigned>(bus.read(0x4016)), 0x41u);
    CHECK_EQ(static_cast<unsigned>(bus.read(0x4017)), 0x40u);
    bus.set_controller_buttons(0, 0x00);
    CHECK_EQ(static_cast<unsigned>(bus.read(0x4016)), 0x40u);
    bus.write(0x4016, 0x00);
    bus.write(0x4000, 0x00); // clear open-bus upper bits
    for (unsigned i = 0; i < 8u; ++i) {
        CHECK_EQ(static_cast<unsigned>(bus.read(0x4016)), 0x00u); // new state is all released
    }

    // Internal RAM mirroring and PPU register mirroring in the CPU memory map.
    bus.write(0x0005, 0xAB);
    CHECK_EQ(bus.read(0x1805), 0xAB);
    CHECK_EQ(bus.read(0x0005), 0xAB);
    bus.write(0x2008, 0x08); // $2008 mirrors PPUCTRL ($2000)
    CHECK_EQ(ppu.control(), 0x08);
    bus.write(0x3FF8, 0x00); // $3FF8 mirrors PPUCTRL again
    CHECK_EQ(ppu.control(), 0x00);

    // $4014 OAM DMA: the write cycle only latches the request; the transfer
    // starts on the next CPU read cycle and halts the CPU for 513/514 cycles.
    std::array<uint8_t, 256> pattern{};
    for (unsigned i = 0; i < 256u; ++i) {
        pattern[i] = static_cast<uint8_t>((i * 37u + 11u) & 0xFFu);
        bus.write(static_cast<uint16_t>(0x0200u + i), pattern[i]);
    }
    ppu.cpu_write(0x03, 0x00); // OAMADDR = 0
    ppu.cpu_write(0x04, 0xEE); // sentinel at OAM[0], OAMADDR -> 1
    ppu.cpu_write(0x03, 0x00); // OAMADDR = 0 again
    const uint64_t cycles_before = bus.cpu_cycles();
    bus.write(0x4014, 0x02);
    CHECK_EQ(bus.cpu_cycles() - cycles_before, 1u); // write cycle only, no DMA yet
    CHECK_EQ(static_cast<unsigned>(ppu.oam()[0]), 0xEEu); // transfer has not started
    (void)bus.read(0x0000); // next CPU read cycle starts the DMA, then completes
    const uint64_t delta = bus.cpu_cycles() - cycles_before;
    // write(1) + DMA stall (513 + odd/even alignment from start cycle index) + read(1)
    const uint64_t expected_delta = 1u + 513u + ((cycles_before + 1u) & 1u) + 1u;
    CHECK_EQ(delta, expected_delta);
    for (unsigned i = 0; i < 256u; ++i) {
        CHECK_EQ(ppu.oam()[i], pattern[i]);
    }

    // DMA wraps in OAM when OAMADDR is nonzero and leaves OAMADDR unchanged mod 256.
    ppu.cpu_write(0x03, 0x10);
    bus.write(0x0200, 0x99);
    const uint64_t wrap_before = bus.cpu_cycles();
    bus.write(0x4014, 0x02);
    (void)bus.read(0x0000);
    CHECK_EQ(bus.cpu_cycles() - wrap_before, 1u + 513u + ((wrap_before + 1u) & 1u) + 1u);
    CHECK_EQ(ppu.oam()[0x10], 0x99);
    CHECK_EQ(ppu.oam()[0x00], pattern[0xF0]);
    CHECK_EQ(ppu.oam()[0x0F], pattern[0xFF]);
    CHECK_EQ(ppu.oam()[0x11], pattern[0x01]);
    CHECK_EQ(ppu.oam_address(), 0x10);

    // Two writes before the next read (as in INC $4014 RMW): both writes finish,
    // no DMA runs between them, and one DMA uses the final page value ($03).
    bus.write(0x0200, 0x22);
    bus.write(0x0300, 0x33);
    ppu.cpu_write(0x03, 0x00); // OAMADDR = 0
    ppu.cpu_write(0x04, 0xEE); // sentinel at OAM[0]
    ppu.cpu_write(0x03, 0x00);
    const uint64_t rw_before = bus.cpu_cycles();
    bus.write(0x4014, 0x02);
    bus.write(0x4014, 0x03);
    CHECK_EQ(bus.cpu_cycles() - rw_before, 2u); // both RMW writes, still no DMA
    CHECK_EQ(static_cast<unsigned>(ppu.oam()[0]), 0xEEu);
    (void)bus.read(0x0000);
    CHECK_EQ(bus.cpu_cycles() - rw_before, 2u + 513u + ((rw_before + 2u) & 1u) + 1u);
    CHECK_EQ(static_cast<unsigned>(ppu.oam()[0]), 0x33u); // final page $03 was transferred
    CHECK_EQ(static_cast<unsigned>(ppu.oam()[1]), 0x00u);

    // Source reads during DMA are real bus cycles with side effects: page $20
    // hits PPU registers, and $2002 (offset 2) clears the $2005/$2006 latch.
    ppu.cpu_write(0x03, 0x00);
    ppu.cpu_write(0x06, 0x21); // first write sets w_ = true
    CHECK(ppu.write_latch());
    const uint64_t side_before = bus.cpu_cycles();
    bus.write(0x4014, 0x20);
    (void)bus.read(0x0000);
    CHECK(!ppu.write_latch()); // $2002 read during DMA cleared the latch
    CHECK_EQ(bus.cpu_cycles() - side_before, 1u + 513u + ((side_before + 1u) & 1u) + 1u);
}

TEST(PPU_PeekExposesStatusWithoutSideEffects) {
    Ppu ppu;
    nes::Bus bus(ppu);
    bus.reset();
    ppu.cpu_write(0x00, 0x00); // NMI off, vblank flag still sets
    clock_until_position(ppu, 241, 1);
    ppu.clock(); // process vblank set
    CHECK((ppu.status() & 0x80u) != 0);
    CHECK((bus.peek(0x2002) & 0x80u) != 0); // sees vblank
    CHECK((ppu.status() & 0x80u) != 0);     // and does not clear it
    CHECK(!ppu.write_latch());
    const uint8_t status = bus.read(0x2002);
    CHECK((status & 0x80u) != 0);
    CHECK((ppu.status() & 0x80u) == 0);     // real read clears it
}

TEST(PPU_SystemNmiIntegration) {
    // Minimal ROM: enable NMI, spin in INC $01; NMI handler does INC $00; RTI.
    std::vector<uint8_t> rom(16u + 32768u + 8192u, 0u);
    rom[0] = 'N'; rom[1] = 'E'; rom[2] = 'S'; rom[3] = 0x1A;
    rom[4] = 2;    // 32 KiB PRG
    rom[5] = 1;    // 8 KiB CHR ROM
    rom[6] = 0x01; // vertical mirroring, mapper 0
    rom[7] = 0x00;

    const uint8_t code[] = {
        0x78,                   // SEI
        0xD8,                   // CLD
        0xA2, 0xFF,             // LDX #$FF
        0x9A,                   // TXS
        0xA9, 0x00,             // LDA #0
        0x8D, 0x00, 0x20,       // STA $2000 (NMI off)
        0x2C, 0x02, 0x20,       // BIT $2002 (clear vblank)
        0xA9, 0x80,             // LDA #$80
        0x8D, 0x00, 0x20,       // STA $2000 (NMI on)
        0xE6, 0x01,             // loop: INC $01   (offset 0x12 -> $8012)
        0x4C, 0x12, 0x80,       // JMP loop
    };
    std::copy(std::begin(code), std::end(code), rom.begin() + 16);
    const std::size_t prg = 16u;
    rom[prg + 0x0100] = 0xE6; // $8100: INC $00
    rom[prg + 0x0101] = 0x00;
    rom[prg + 0x0102] = 0x40; // $8102: RTI
    rom[prg + 0x7FFA] = 0x00; rom[prg + 0x7FFB] = 0x81; // NMI -> $8100
    rom[prg + 0x7FFC] = 0x00; rom[prg + 0x7FFD] = 0x80; // RESET -> $8000
    rom[prg + 0x7FFE] = 0x02; rom[prg + 0x7FFF] = 0x81; // IRQ -> $8102 (RTI)

    nes::Nes nes;
    std::string error;
    REQUIRE(nes.load_rom(rom, error) == RomError::None);
    CHECK_EQ(nes.peek_cpu(0x0000), 0);

    for (uint64_t frame = 1; frame <= 3; ++frame) {
        nes.run_frame();
        CHECK_EQ(nes.frame_count(), frame);
        CHECK_EQ(nes.peek_cpu(0x0000), static_cast<uint8_t>(frame));
    }
    CHECK(nes.peek_cpu(0x0001) != 0); // main loop executed

    nes.reset();
    CHECK_EQ(nes.frame_count(), 0u);
    CHECK_EQ(nes.peek_cpu(0x0000), 3); // hardware reset preserves CPU RAM
    CHECK(nes.peek_cpu(0x0001) != 0);
    nes.run_frame();
    CHECK_EQ(nes.frame_count(), 1u);
    CHECK_EQ(nes.peek_cpu(0x0000), 4); // ROM restarts from reset vector; NMI runs again
}

// ---------------------------------------------------------------------------
// Built-in demo ROM running on the full system
// ---------------------------------------------------------------------------

TEST(DemoRom_RenderAndPaletteCycle) {
    nes::Nes nes;
    std::string error;
    REQUIRE(nes.load_demo(error) == RomError::None);
    CHECK_EQ(nes.mapper(), 0);
    CHECK_EQ(std::string(nes.mirroring_name()), std::string("Vertical"));

    // Frame 0: reset/setup. Frame 1: setup finishes and rendering is enabled.
    // Frame 2: first fully rendered frame with animation state 0.
    nes.run_frame();
    nes.run_frame();
    nes.run_frame();
    CHECK_EQ(nes.frame_count(), 3u);

    const uint32_t* fb = nes.framebuffer();
    const auto px = [fb](int x, int y) -> uint32_t {
        return fb[static_cast<std::size_t>(y) * 256u + static_cast<std::size_t>(x)];
    };

    // Background pixels: border tile, blank backdrop, glyph 'N' with attribute palette.
    CHECK_EQ(px(0, 0), expect_color(0x11));  // border outer ring, BG palette 0 color 1
    CHECK_EQ(px(4, 4), expect_color(0x30));  // border inner area, BG palette 0 color 3
    CHECK_EQ(px(8, 8), expect_color(0x0F));  // blank tile -> universal backdrop
    CHECK_EQ(px(97, 16), expect_color(0x24)); // glyph 'N' pixel, BG palette 3 color 3 ($24)

    // Player orb at top-left (120, 152), palette phase 0.
    CHECK_EQ(px(120, 152), expect_color(0x0F)); // transparent corner -> backdrop
    CHECK_EQ(px(123, 152), expect_color(0x16)); // outline color 1 -> $3F11 = $16
    CHECK_EQ(px(123, 154), expect_color(0x27)); // body color 2 -> $3F12 = $27
    CHECK_EQ(px(123, 155), expect_color(0x30)); // eye color 3 -> $3F13 = $30
    CHECK_EQ(px(124, 156), expect_color(0x30));

    // The rendered frame must not be empty and must contain many palette colors.
    std::array<bool, 64> seen{};
    int non_backdrop = 0;
    for (int y = 0; y < 240; ++y) {
        for (int x = 0; x < 256; ++x) {
            const uint32_t c = px(x, y);
            if (c != expect_color(0x0F)) {
                ++non_backdrop;
            }
            for (std::size_t i = 0; i < kExpectedPalette.size(); ++i) {
                if (c == kExpectedPalette[i]) {
                    seen[i] = true;
                }
            }
        }
    }
    int distinct_colors = 0;
    for (bool b : seen) {
        if (b) {
            ++distinct_colors;
        }
    }
    CHECK(distinct_colors >= 10);
    CHECK(non_backdrop > 5000);

    // Next frame: NMI #1 moved the player one pixel to the right (top-left X=121).
    std::vector<uint32_t> frame_state0(fb, fb + 256 * 240);
    nes.run_frame();
    std::vector<uint32_t> frame_state1(fb, fb + 256 * 240);
    CHECK(frame_state0 != frame_state1);
    CHECK_EQ(px(124, 155), expect_color(0x30)); // new eye left column (121+3)
    CHECK_EQ(px(125, 156), expect_color(0x30));
    CHECK_EQ(px(123, 155), expect_color(0x27)); // old eye location is now orb body

    // Advance to animation frame 32: palette phase 1 (backdrop $0F -> $01,
    // player outline $16 -> $1A), player X = 120 + 32 = 152.
    for (int i = 0; i < 31; ++i) {
        nes.run_frame();
    }
    CHECK_EQ(nes.frame_count(), 35u);
    CHECK_EQ(px(8, 8), expect_color(0x01));     // backdrop phase 1 = $01
    CHECK_EQ(px(155, 152), expect_color(0x1A)); // outline color 1 -> $3F11 = $1A at X+3
    CHECK_EQ(px(155, 155), expect_color(0x30)); // eye still white
    CHECK_EQ(px(4, 4), expect_color(0x30));     // static background unchanged
    CHECK_EQ(px(97, 16), expect_color(0x24));   // static text unchanged
}

TEST(DemoRom_ControllerInput) {
    nes::Nes nes;
    std::string error;
    REQUIRE(nes.load_demo(error) == RomError::None);

    nes.run_frame();
    nes.run_frame();
    nes.run_frame(); // animation state 0: player X = 120, eyes start at x = 123
    CHECK_EQ(find_demo_eye_x(nes.framebuffer()), 123);

    // Hold Right for five frames. A frame's NMI updates OAM for the *next*
    // displayed frame, so the first of these calls only shows NMI #1 (which ran
    // before Right was pressed: +1 auto). The next four displayed frames each
    // reflect +1 auto and +2 manual = +3, i.e. eye x = 123 + 1 + 4*3 = 136.
    for (int i = 0; i < 5; ++i) {
        nes.set_controller_buttons(0, nes::buttons::Right);
        nes.run_frame();
    }
    CHECK_EQ(find_demo_eye_x(nes.framebuffer()), 123 + 1 + 4 * 3);

    // Release before this call. The displayed frame now reflects NMI #6, which
    // ran at the end of the previous call while Right was still held (+3).
    nes.set_controller_buttons(0, 0);
    nes.run_frame();
    CHECK_EQ(find_demo_eye_x(nes.framebuffer()), 123 + 1 + 4 * 3 + 3);

    // Controller 2 is not wired to the demo player; the displayed frame reflects
    // NMI #7 with no pad 1 input (+1 auto only).
    nes.set_controller_buttons(1, nes::buttons::Left);
    nes.run_frame();
    CHECK_EQ(find_demo_eye_x(nes.framebuffer()), 123 + 1 + 4 * 3 + 3 + 1);
    nes.set_controller_buttons(1, 0);
}
