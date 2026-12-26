#include "win32_window.hpp"

#include <commdlg.h>
#include <shellapi.h>

#include <algorithm>
#include <cstring>

namespace {

constexpr wchar_t kWindowClassName[] = L"NesEmuMainWindow";
constexpr int kScreenWidth = 256;
constexpr int kScreenHeight = 240;
constexpr int kInitialScale = 3; // 768x720 client area

// wParam edge values for WM_SIZING, mapped to the corner/edge being dragged.
bool is_vertical_only_edge(WPARAM edge) {
    return edge == WMSZ_TOP || edge == WMSZ_BOTTOM;
}

bool is_shift_key(WPARAM key) {
    return key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT;
}

bool is_right_shift(WPARAM key, LPARAM key_lparam) {
    if (key == VK_RSHIFT) {
        return true;
    }
    if (key == VK_LSHIFT) {
        return false;
    }
    // WM_KEYDOWN/WM_KEYUP for VK_SHIFT identify the physical side via the scan code.
    const UINT scan_code = (static_cast<UINT>(key_lparam) >> 16) & 0xFFu;
    return scan_code == 0x36u;
}

} // namespace

Win32Window::~Win32Window() {
    destroy_backbuffer();
    if (accelerators_ != nullptr) {
        DestroyAcceleratorTable(accelerators_);
        accelerators_ = nullptr;
    }
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (menu_ != nullptr) {
        DestroyMenu(menu_);
        menu_ = nullptr;
    }
}

HMENU Win32Window::build_menu() const {
    HMENU bar = CreateMenu();
    if (bar == nullptr) {
        return nullptr;
    }
    HMENU file_menu = CreatePopupMenu();
    if (file_menu == nullptr) {
        DestroyMenu(bar);
        return nullptr;
    }

    AppendMenuW(file_menu, MF_STRING, kCommandOpen, L"&Open ROM...\tCtrl+O");
    AppendMenuW(file_menu, MF_STRING, kCommandReset, L"&Reset\tF5");
    AppendMenuW(file_menu, MF_STRING, kCommandPause, L"&Pause\tP");
    AppendMenuW(file_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(file_menu, MF_STRING, kCommandExit, L"E&xit\tAlt+F4");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(file_menu), L"&File");
    return bar;
}

bool Win32Window::create_backbuffer() {
    HDC window_dc = GetDC(hwnd_);
    if (window_dc == nullptr) {
        return false;
    }
    dib_dc_ = CreateCompatibleDC(window_dc);
    ReleaseDC(hwnd_, window_dc);
    if (dib_dc_ == nullptr) {
        return false;
    }

    bitmap_info_ = {};
    bitmap_info_.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmap_info_.bmiHeader.biWidth = kScreenWidth;
    bitmap_info_.bmiHeader.biHeight = -kScreenHeight; // top-down DIB
    bitmap_info_.bmiHeader.biPlanes = 1;
    bitmap_info_.bmiHeader.biBitCount = 32;
    bitmap_info_.bmiHeader.biCompression = BI_RGB;

    dib_ = CreateDIBSection(dib_dc_, &bitmap_info_, DIB_RGB_COLORS, &dib_bits_, nullptr, 0);
    if (dib_ == nullptr || dib_bits_ == nullptr) {
        destroy_backbuffer();
        return false;
    }
    old_bitmap_ = SelectObject(dib_dc_, dib_);
    if (old_bitmap_ == nullptr || old_bitmap_ == HGDI_ERROR) {
        old_bitmap_ = nullptr;
        destroy_backbuffer();
        return false;
    }
    std::memset(dib_bits_, 0, static_cast<size_t>(kScreenWidth) * kScreenHeight * sizeof(uint32_t));
    return true;
}

void Win32Window::destroy_backbuffer() {
    if (dib_dc_ != nullptr) {
        if (old_bitmap_ != nullptr) {
            SelectObject(dib_dc_, old_bitmap_);
            old_bitmap_ = nullptr;
        }
        if (dib_ != nullptr) {
            DeleteObject(dib_);
            dib_ = nullptr;
        }
        DeleteDC(dib_dc_);
        dib_dc_ = nullptr;
    } else if (dib_ != nullptr) {
        DeleteObject(dib_);
        dib_ = nullptr;
    }
    dib_bits_ = nullptr;
}

bool Win32Window::create(HINSTANCE instance, int show_command, const wchar_t* title) {
    instance_ = instance;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Win32Window::window_proc;
    wc.hInstance = instance_;
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kWindowClassName;

    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    menu_ = build_menu();
    if (menu_ == nullptr) {
        return false;
    }

    // Initial client area is 3x (768x720). Non-client metrics are DPI-aware.
    const UINT system_dpi = GetDpiForSystem();
    RECT initial_rect{0, 0, kScreenWidth * kInitialScale, kScreenHeight * kInitialScale};
    AdjustWindowRectExForDpi(&initial_rect, WS_OVERLAPPEDWINDOW, TRUE, WS_EX_ACCEPTFILES, system_dpi);
    const int window_width = initial_rect.right - initial_rect.left;
    const int window_height = initial_rect.bottom - initial_rect.top;

    hwnd_ = CreateWindowExW(
        WS_EX_ACCEPTFILES,
        kWindowClassName,
        title,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        window_width,
        window_height,
        nullptr,
        menu_,
        instance_,
        this);
    if (hwnd_ == nullptr) {
        DestroyMenu(menu_);
        menu_ = nullptr;
        return false;
    }

    DragAcceptFiles(hwnd_, TRUE);

    ACCEL accels[3] = {};
    accels[0].fVirt = FVIRTKEY | FCONTROL;
    accels[0].key = 'O';
    accels[0].cmd = kCommandOpen;
    accels[1].fVirt = FVIRTKEY;
    accels[1].key = VK_F5;
    accels[1].cmd = kCommandReset;
    accels[2].fVirt = FVIRTKEY;
    accels[2].key = 'P';
    accels[2].cmd = kCommandPause;
    accelerators_ = CreateAcceleratorTableW(accels, 3);

    if (!create_backbuffer()) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }

    ShowWindow(hwnd_, show_command);
    UpdateWindow(hwnd_);
    return true;
}

void Win32Window::set_title(const std::wstring& title) {
    if (hwnd_ != nullptr) {
        SetWindowTextW(hwnd_, title.c_str());
    }
}

void Win32Window::set_paused(bool paused) {
    paused_ = paused;
    if (menu_ != nullptr) {
        CheckMenuItem(menu_, kCommandPause, MF_BYCOMMAND | (paused_ ? MF_CHECKED : MF_UNCHECKED));
    }
}

void Win32Window::show_error(const std::wstring& title, const std::wstring& message) const {
    MessageBoxW(hwnd_, message.c_str(), title.c_str(), MB_OK | MB_ICONERROR);
}

bool Win32Window::pump_messages() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE) != 0) {
        if (msg.message == WM_QUIT) {
            quit_requested_ = true;
            return false;
        }
        if (accelerators_ == nullptr || TranslateAcceleratorW(hwnd_, accelerators_, &msg) == 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return !quit_requested_;
}

void Win32Window::present_to_dc(HDC hdc, const RECT& client) {
    if (hdc == nullptr || dib_bits_ == nullptr) {
        return;
    }
    const int client_width = client.right - client.left;
    const int client_height = client.bottom - client.top;
    if (client_width <= 0 || client_height <= 0) {
        return;
    }

    HBRUSH black = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    FillRect(hdc, &client, black);

    // Integer-only nearest-neighbour scaling; the 256x240 image lands on exact
    // pixel multiples of the source, centered inside the 16:15 client area.
    const int scale = std::max(1, std::min(client_width / kScreenWidth, client_height / kScreenHeight));
    const int dest_width = kScreenWidth * scale;
    const int dest_height = kScreenHeight * scale;
    const int dest_x = client.left + (client_width - dest_width) / 2;
    const int dest_y = client.top + (client_height - dest_height) / 2;

    SetStretchBltMode(hdc, COLORONCOLOR);
    StretchDIBits(hdc,
                  dest_x,
                  dest_y,
                  dest_width,
                  dest_height,
                  0,
                  0,
                  kScreenWidth,
                  kScreenHeight,
                  dib_bits_,
                  &bitmap_info_,
                  DIB_RGB_COLORS,
                  SRCCOPY);
}

void Win32Window::present(const uint32_t* framebuffer) {
    if (framebuffer == nullptr || dib_bits_ == nullptr || hwnd_ == nullptr) {
        return;
    }
    std::memcpy(dib_bits_,
                framebuffer,
                static_cast<size_t>(kScreenWidth) * kScreenHeight * sizeof(uint32_t));
    has_frame_ = true;

    RECT client{};
    GetClientRect(hwnd_, &client);
    HDC hdc = GetDC(hwnd_);
    if (hdc != nullptr) {
        present_to_dc(hdc, client);
        ReleaseDC(hwnd_, hdc);
    }
}

void Win32Window::open_rom_dialog() {
    std::vector<wchar_t> buffer(32768, L'\0');
    static constexpr wchar_t kFilter[] =
        L"iNES ROMs (*.nes)\0*.nes\0All files (*.*)\0*.*\0\0";

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = kFilter;
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = buffer.data();
    ofn.nMaxFile = static_cast<DWORD>(buffer.size());
    ofn.lpstrTitle = L"Открыть NES ROM";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn) != 0) {
        queue_open_path(buffer.data());
    }
}

void Win32Window::handle_drop(HDROP drop) {
    if (drop == nullptr) {
        return;
    }
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        const UINT length = DragQueryFileW(drop, i, nullptr, 0);
        if (length == 0) {
            continue;
        }
        std::vector<wchar_t> buffer(static_cast<size_t>(length) + 1u, L'\0');
        if (DragQueryFileW(drop, i, buffer.data(), length + 1u) != 0) {
            queue_open_path(buffer.data());
        }
    }
    DragFinish(drop);
}

void Win32Window::queue_open_path(const std::wstring& path) {
    if (!path.empty()) {
        open_queue_.push_back(path);
    }
}

bool Win32Window::take_open_request(std::wstring& path) {
    if (open_queue_.empty()) {
        return false;
    }
    path = open_queue_.front();
    open_queue_.erase(open_queue_.begin());
    return true;
}

bool Win32Window::take_reset_request() {
    if (!reset_requested_) {
        return false;
    }
    reset_requested_ = false;
    return true;
}

bool Win32Window::take_pause_toggle() {
    if (!pause_toggle_requested_) {
        return false;
    }
    pause_toggle_requested_ = false;
    return true;
}

void Win32Window::release_input() {
    keys_.fill(false);
}

void Win32Window::handle_key_down(WPARAM key, LPARAM key_lparam) {
    if (is_shift_key(key)) {
        const size_t vk = is_right_shift(key, key_lparam) ? VK_RSHIFT : VK_LSHIFT;
        keys_[vk] = true;
        return;
    }
    keys_[static_cast<size_t>(key & 0xFFu)] = true;
}

void Win32Window::handle_key_up(WPARAM key, LPARAM key_lparam) {
    if (is_shift_key(key)) {
        const size_t vk = is_right_shift(key, key_lparam) ? VK_RSHIFT : VK_LSHIFT;
        keys_[vk] = false;
        return;
    }
    keys_[static_cast<size_t>(key & 0xFFu)] = false;
}

InputState Win32Window::poll_input() const {
    const auto down = [this](int vk) {
        return vk >= 0 && vk < 256 && keys_[static_cast<size_t>(vk)];
    };

    InputState input;
    input.left = down(VK_LEFT) || down('A');
    input.right = down(VK_RIGHT) || down('D');
    input.up = down(VK_UP) || down('W');
    input.down = down(VK_DOWN) || down('S');
    input.a = down('Z');
    input.b = down('X');
    input.start = down(VK_RETURN);
    input.select = down(VK_LSHIFT) || down(VK_RSHIFT);
    return input;
}

void Win32Window::fill_min_track_size(MINMAXINFO* info) const {
    if (info == nullptr || hwnd_ == nullptr) {
        return;
    }
    const UINT dpi = GetDpiForWindow(hwnd_);
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
    const DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
    RECT rect{0, 0, kScreenWidth, kScreenHeight};
    if (AdjustWindowRectExForDpi(&rect, style, TRUE, ex_style, dpi) != 0) {
        info->ptMinTrackSize.x = rect.right - rect.left;
        info->ptMinTrackSize.y = rect.bottom - rect.top;
    }
}

void Win32Window::enforce_aspect_ratio(RECT* window_rect, WPARAM edge) const {
    if (window_rect == nullptr || hwnd_ == nullptr) {
        return;
    }

    const UINT dpi = GetDpiForWindow(hwnd_);
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
    const DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));

    RECT nonclient{0, 0, 0, 0};
    if (AdjustWindowRectExForDpi(&nonclient, style, TRUE, ex_style, dpi) == 0) {
        return;
    }
    const int extra_width = nonclient.right - nonclient.left;
    const int extra_height = nonclient.bottom - nonclient.top;

    const int proposed_width = window_rect->right - window_rect->left - extra_width;
    const int proposed_height = window_rect->bottom - window_rect->top - extra_height;

    // Quantize the client area to exact 16:15 units (16x15 pixels each), with a
    // minimum of 16 units (256x240). That keeps the aspect ratio exactly 16:15
    // and makes integer scaling predictable for every window size.
    int units = 16;
    if (is_vertical_only_edge(edge)) {
        units = std::max(16, proposed_height / 15);
    } else {
        units = std::max(16, proposed_width / 16);
    }

    const int client_width = units * 16;
    const int client_height = units * 15;
    const int new_width = client_width + extra_width;
    const int new_height = client_height + extra_height;

    RECT result = *window_rect;
    switch (edge) {
    case WMSZ_LEFT:
        result.left = result.right - new_width;
        result.bottom = result.top + new_height;
        break;
    case WMSZ_RIGHT:
        result.right = result.left + new_width;
        result.bottom = result.top + new_height;
        break;
    case WMSZ_TOP:
        result.top = result.bottom - new_height;
        result.right = result.left + new_width;
        break;
    case WMSZ_BOTTOM:
        result.bottom = result.top + new_height;
        result.right = result.left + new_width;
        break;
    case WMSZ_TOPLEFT:
        result.left = result.right - new_width;
        result.top = result.bottom - new_height;
        break;
    case WMSZ_TOPRIGHT:
        result.right = result.left + new_width;
        result.top = result.bottom - new_height;
        break;
    case WMSZ_BOTTOMLEFT:
        result.left = result.right - new_width;
        result.bottom = result.top + new_height;
        break;
    case WMSZ_BOTTOMRIGHT:
        result.right = result.left + new_width;
        result.bottom = result.top + new_height;
        break;
    default:
        break;
    }
    *window_rect = result;
}

LRESULT CALLBACK Win32Window::window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        auto* self = static_cast<Win32Window*>(create->lpCreateParams);
        if (self != nullptr) {
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return TRUE;
    }

    auto* self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self != nullptr) {
        return self->handle_message(hwnd, message, wparam, lparam);
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT Win32Window::handle_message(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_COMMAND: {
        switch (LOWORD(wparam)) {
        case kCommandOpen:
            open_rom_dialog();
            return 0;
        case kCommandReset:
            reset_requested_ = true;
            return 0;
        case kCommandPause:
            pause_toggle_requested_ = true;
            return 0;
        case kCommandExit:
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        default:
            break;
        }
        break;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        hwnd_ = nullptr;
        quit_requested_ = true;
        PostQuitMessage(0);
        return 0;
    case WM_DROPFILES:
        handle_drop(reinterpret_cast<HDROP>(wparam));
        return 0;
    case WM_KEYDOWN:
        handle_key_down(wparam, lparam);
        return 0;
    case WM_KEYUP:
        handle_key_up(wparam, lparam);
        return 0;
    case WM_KILLFOCUS:
        release_input();
        return 0;
    case WM_SETFOCUS:
        release_input();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT client{};
        GetClientRect(hwnd, &client);
        if (has_frame_ && dib_bits_ != nullptr) {
            present_to_dc(hdc, client);
        } else {
            FillRect(hdc, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_GETMINMAXINFO:
        fill_min_track_size(reinterpret_cast<MINMAXINFO*>(lparam));
        return 0;
    case WM_SIZING:
        enforce_aspect_ratio(reinterpret_cast<RECT*>(lparam), wparam);
        return TRUE;
    case WM_DPICHANGED: {
        const auto* suggested = reinterpret_cast<const RECT*>(lparam);
        if (suggested != nullptr) {
            SetWindowPos(hwnd,
                         nullptr,
                         suggested->left,
                         suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}
