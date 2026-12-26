#pragma once

#include <windows.h>
#include <shellapi.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Platform-neutral snapshot of the emulator keys currently held down.
struct InputState {
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool a = false;
    bool b = false;
    bool start = false;
    bool select = false;
};

// Win32 + GDI window layer. It knows nothing about CPU/PPU internals: main.cpp
// feeds it finished 256x240 XRGB frames and translates InputState to the NES
// controller bit mask.
class Win32Window {
public:
    Win32Window() = default;
    ~Win32Window();

    Win32Window(const Win32Window&) = delete;
    Win32Window& operator=(const Win32Window&) = delete;

    bool create(HINSTANCE instance, int show_command, const wchar_t* title);
    HWND handle() const { return hwnd_; }

    // Drains the message queue. Returns false once the application should exit.
    bool pump_messages();

    // Copies the 256x240 XRGB frame into the cached DIB and blits it with
    // integer nearest-neighbour scaling.
    void present(const uint32_t* framebuffer);

    void set_title(const std::wstring& title);
    void set_paused(bool paused);
    void show_error(const std::wstring& title, const std::wstring& message) const;

    // Input polling and focus handling.
    InputState poll_input() const;
    void release_input();

    // Requests queued by menu commands and WM_DROPFILES.
    bool take_open_request(std::wstring& path);
    bool take_reset_request();
    bool take_pause_toggle();
    bool quit_requested() const { return quit_requested_; }

private:
    static constexpr UINT kCommandOpen = 101;
    static constexpr UINT kCommandReset = 102;
    static constexpr UINT kCommandPause = 103;
    static constexpr UINT kCommandExit = 104;

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT handle_message(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);

    HMENU build_menu() const;
    bool create_backbuffer();
    void destroy_backbuffer();
    void present_to_dc(HDC hdc, const RECT& client);
    void open_rom_dialog();
    void handle_drop(HDROP drop);
    void queue_open_path(const std::wstring& path);
    void handle_key_down(WPARAM key, LPARAM key_lparam);
    void handle_key_up(WPARAM key, LPARAM key_lparam);
    void enforce_aspect_ratio(RECT* window_rect, WPARAM edge) const;
    void fill_min_track_size(MINMAXINFO* info) const;

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HMENU menu_ = nullptr;
    HACCEL accelerators_ = nullptr;

    HDC dib_dc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ old_bitmap_ = nullptr;
    void* dib_bits_ = nullptr;
    BITMAPINFO bitmap_info_{};
    bool has_frame_ = false;
    bool paused_ = false;

    std::array<bool, 256> keys_{};

    bool quit_requested_ = false;
    bool reset_requested_ = false;
    bool pause_toggle_requested_ = false;
    std::vector<std::wstring> open_queue_;
};
