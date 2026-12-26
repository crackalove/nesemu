#include <windows.h>

#include <shellapi.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "nes/nes.hpp"
#include "win32_window.hpp"

namespace {

constexpr double kTargetFps = 60.0988; // NTSC 2C02 frame rate

struct Options {
    bool help = false;
    bool demo = false;
    std::wstring rom_path;
    std::wstring error;
};

std::wstring widen_utf8(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return L"(нечитаемая ошибка)";
    }
    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length);
    return result;
}

std::wstring format_win32_error(DWORD code) {
    LPWSTR buffer = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD length = FormatMessageW(flags,
                                        nullptr,
                                        code,
                                        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                        reinterpret_cast<LPWSTR>(&buffer),
                                        0,
                                        nullptr);
    std::wstring message;
    if (length != 0 && buffer != nullptr) {
        message.assign(buffer, length);
        LocalFree(buffer);
        while (!message.empty()) {
            const wchar_t c = message.back();
            if (c == L'\r' || c == L'\n' || c == L' ' || c == L'.') {
                message.pop_back();
            } else {
                break;
            }
        }
    } else {
        if (buffer != nullptr) {
            LocalFree(buffer);
        }
        message = L"код ошибки Windows " + std::to_wstring(code);
    }
    return message;
}

std::wstring usage_text() {
    return LR"(Использование:
  nesemu.exe [rom.nes]        загрузить iNES ROM (mapper 0 / NROM)
  nesemu.exe --demo           запустить встроенный демо-ROM
  nesemu.exe --help           показать эту справку

Без аргументов запускается встроенный демо-ROM.

Управление:
  Стрелки или WASD   D-pad
  Z                  A
  X                  B
  Enter              Start
  Shift              Select
  Ctrl+O / F5 / P    открыть ROM / сброс / пауза
)";
}

Options parse_options() {
    Options options;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == nullptr) {
        return options; // no usable command line: fall back to demo
    }

    bool saw_demo = false;
    bool saw_path = false;
    bool saw_help = false;

    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--demo") {
            saw_demo = true;
        } else if (arg == L"--help" || arg == L"-h" || arg == L"/?") {
            saw_help = true;
        } else if (!arg.empty() && arg[0] == L'-') {
            options.error = L"Неизвестный параметр: " + arg;
        } else if (saw_path) {
            options.error = L"Указано больше одного ROM-файла.";
        } else {
            options.rom_path = arg;
            saw_path = true;
        }
    }
    LocalFree(argv);

    if (saw_help) {
        options.help = true;
        return options;
    }
    if (!options.error.empty()) {
        return options;
    }
    if (saw_demo && saw_path) {
        options.error = L"Нельзя одновременно указывать --demo и путь к ROM.";
        return options;
    }
    // --demo, a ROM path, or no arguments (built-in demo).
    options.demo = !saw_path;
    return options;
}

// Reads a ROM file using Win32 so the core stays free of file-system/Win32 code.
bool read_file_bytes(const std::wstring& path, std::vector<uint8_t>& out, std::wstring& error) {
    error.clear();
    out.clear();

    HANDLE file = CreateFileW(path.c_str(),
                              GENERIC_READ,
                              FILE_SHARE_READ,
                              nullptr,
                              OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"Не удалось открыть файл: " + format_win32_error(GetLastError());
        return false;
    }

    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) == 0) {
        error = L"Не удалось определить размер файла: " + format_win32_error(GetLastError());
        CloseHandle(file);
        return false;
    }
    constexpr LONGLONG kMaxFileSize = 16LL * 1024LL * 1024LL;
    if (size.QuadPart < 0 || size.QuadPart > kMaxFileSize) {
        error = L"Файл слишком большой для iNES ROM (предел 16 МиБ).";
        CloseHandle(file);
        return false;
    }

    out.resize(static_cast<size_t>(size.QuadPart));
    size_t offset = 0;
    while (offset < out.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(out.size() - offset, 1024u * 1024u));
        DWORD bytes_read = 0;
        if (ReadFile(file, out.data() + offset, chunk, &bytes_read, nullptr) == 0) {
            error = L"Ошибка чтения файла: " + format_win32_error(GetLastError());
            CloseHandle(file);
            out.clear();
            return false;
        }
        if (bytes_read == 0) {
            error = L"Неожиданный конец файла при чтении.";
            CloseHandle(file);
            out.clear();
            return false;
        }
        offset += bytes_read;
    }

    CloseHandle(file);
    return true;
}

bool load_rom_into_nes(nes::Nes& nes,
                       Win32Window& window,
                       const std::wstring& path,
                       std::wstring& display_name) {
    std::vector<uint8_t> bytes;
    std::wstring error_text;
    if (!read_file_bytes(path, bytes, error_text)) {
        window.show_error(L"Ошибка открытия ROM",
                          L"Не удалось загрузить ROM:\n" + path + L"\n\n" + error_text);
        return false;
    }

    std::string core_error;
    const nes::RomError result = nes.load_rom(bytes, core_error);
    if (result != nes::RomError::None) {
        window.show_error(L"Ошибка ROM",
                          L"Не удалось загрузить ROM:\n" + path + L"\n\n" + widen_utf8(core_error));
        return false;
    }

    std::filesystem::path file_path(path);
    display_name = file_path.filename().wstring();
    if (display_name.empty()) {
        display_name = path;
    }
    return true;
}

uint8_t controller_mask(const InputState& input) {
    uint8_t mask = 0;
    if (input.a) mask |= nes::buttons::A;
    if (input.b) mask |= nes::buttons::B;
    if (input.select) mask |= nes::buttons::Select;
    if (input.start) mask |= nes::buttons::Start;
    if (input.up) mask |= nes::buttons::Up;
    if (input.down) mask |= nes::buttons::Down;
    if (input.left) mask |= nes::buttons::Left;
    if (input.right) mask |= nes::buttons::Right;
    return mask;
}

HANDLE create_high_resolution_timer() {
    HANDLE timer = CreateWaitableTimerExW(nullptr,
                                          nullptr,
                                          CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_ALL_ACCESS);
    if (timer == nullptr) {
        // Fallback for systems without high-resolution waitable timers.
        timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    return timer;
}

// Sleeps until `seconds` elapsed or a window message arrives. Uses a
// high-resolution waitable timer when available so QPC pacing is sub-millisecond
// without any busy-waiting.
void wait_for_next_event(HANDLE timer, double seconds) {
    if (seconds <= 0.0) {
        return;
    }
    if (timer != nullptr) {
        LONGLONG ticks = static_cast<LONGLONG>(seconds * 10000000.0 + 0.5);
        if (ticks < 1) {
            ticks = 1;
        }
        LARGE_INTEGER due{};
        due.QuadPart = -ticks; // relative due time in 100 ns units
        if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) != 0) {
            HANDLE handles[1] = {timer};
            MsgWaitForMultipleObjectsEx(1, handles, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            return;
        }
    }

    DWORD wait_ms = static_cast<DWORD>(seconds * 1000.0 + 0.999);
    if (wait_ms == 0) {
        wait_ms = 1;
    }
    MsgWaitForMultipleObjectsEx(0, nullptr, wait_ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

int run_application(HINSTANCE instance, int show_command, const Options& options) {
    nes::Nes nes;
    Win32Window window;
    if (!window.create(instance, show_command, L"nesemu")) {
        MessageBoxW(nullptr,
                    L"Не удалось создать главное окно.",
                    L"nesemu",
                    MB_OK | MB_ICONERROR);
        return 1;
    }

    std::wstring display_name;
    if (options.demo) {
        std::string core_error;
        if (nes.load_demo(core_error) != nes::RomError::None) {
            window.show_error(L"Ошибка встроенного ROM", widen_utf8(core_error));
            return 1;
        }
        display_name = L"demo.nes (встроенный)";
    } else {
        if (!load_rom_into_nes(nes, window, options.rom_path, display_name)) {
            return 1;
        }
    }

    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    const auto now_seconds = [&frequency]() -> double {
        LARGE_INTEGER counter{};
        QueryPerformanceCounter(&counter);
        return static_cast<double>(counter.QuadPart) / static_cast<double>(frequency.QuadPart);
    };
    const double frame_period = 1.0 / kTargetFps;

    bool paused = false;
    double fps_value = 0.0;
    uint32_t fps_frames = 0;
    double fps_window_start = now_seconds();
    double next_frame = fps_window_start;
    window.set_paused(false);

    const auto update_title = [&]() {
        wchar_t fps_text[32] = {};
        swprintf_s(fps_text, L"%.1f FPS", fps_value);
        std::wstring title = L"nesemu — " + display_name + L" | Mapper " +
                             std::to_wstring(nes.mapper()) + L" | ";
        title += paused ? L"PAUSED" : fps_text;
        window.set_title(title);
    };
    update_title();
    window.present(nes.framebuffer());

    const auto reset_pacing = [&]() {
        const double t = now_seconds();
        next_frame = t;
        fps_window_start = t;
        fps_frames = 0;
        fps_value = 0.0;
    };

    const auto open_requested_rom = [&](const std::wstring& path) {
        std::wstring new_name;
        if (!load_rom_into_nes(nes, window, path, new_name)) {
            return;
        }
        display_name = new_name;
        paused = false;
        window.set_paused(false);
        reset_pacing();
        update_title();
        window.present(nes.framebuffer());
    };

    HANDLE timer = create_high_resolution_timer();

    while (window.pump_messages()) {
        std::wstring path;
        while (window.take_open_request(path)) {
            open_requested_rom(path);
        }

        if (window.take_reset_request()) {
            nes.reset();
            reset_pacing();
            update_title();
            window.present(nes.framebuffer());
        }

        if (window.take_pause_toggle()) {
            paused = !paused;
            window.set_paused(paused);
            reset_pacing();
            update_title();
        }

        if (window.quit_requested()) {
            break;
        }

        if (paused) {
            // Frozen emulator: stay responsive to menus and repaint requests
            // without consuming CPU in a spin loop.
            MsgWaitForMultipleObjectsEx(0, nullptr, 20, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            continue;
        }

        const double now = now_seconds();
        if (now - next_frame > 0.25) {
            // A modal dialog or system stall put us far behind; resync instead
            // of fast-forwarding through a burst of frames.
            next_frame = now;
            fps_window_start = now;
            fps_frames = 0;
        }

        if (now >= next_frame) {
            // Poll the keyboard once per frame, just before emulating it.
            const InputState input = window.poll_input();
            nes.set_controller_buttons(0, controller_mask(input));
            nes.set_controller_buttons(1, 0);

            nes.run_frame();
            window.present(nes.framebuffer());

            next_frame += frame_period;
            ++fps_frames;

            const double after = now_seconds();
            if (after - fps_window_start >= 0.5) {
                fps_value = static_cast<double>(fps_frames) / (after - fps_window_start);
                fps_frames = 0;
                fps_window_start = after;
                update_title();
            }
            continue;
        }

        wait_for_next_event(timer, next_frame - now);
    }

    if (timer != nullptr) {
        CloseHandle(timer);
    }
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE /*previous_instance*/, PWSTR /*command_line*/, int show_command) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const Options options = parse_options();
    if (options.help) {
        MessageBoxW(nullptr, usage_text().c_str(), L"nesemu — справка", MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    if (!options.error.empty()) {
        const std::wstring text = options.error + L"\n\n" + usage_text();
        MessageBoxW(nullptr, text.c_str(), L"nesemu — ошибка аргументов", MB_OK | MB_ICONERROR);
        return 2;
    }
    return run_application(instance, show_command, options);
}
