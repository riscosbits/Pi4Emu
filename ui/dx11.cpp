/*
 * dx11.cpp — the native Windows front end for the emulated Pi 4.
 *
 * Sprint U1: the guest framebuffer, decoded on the GPU.  Each frame the
 * UI thread pulls the fb view over ui/dx11.h's boundary (config snapshot
 * plus host pointers into guest RAM, no locks), uploads the raw bytes to
 * a dynamic texture, decodes them to linear RGB with a per-format pixel
 * shader, and fits the decoded surface to the window —
 * the window is the monitor, so every mode fills it, as the Pi's GPU
 * fills a real display.  8 bpp palette and 32 bpp are the two formats
 * RISC OS's BCMVideo ever asks for; the rest of the decoder set is the
 * same source with different constants.
 *
 * This file includes no QEMU headers — they are C, not C++ — and talks
 * to the emulation only through ui/dx11.h's extern "C" boundary.
 */

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <windowsx.h>
#include <d3d11.h>
#include <dxgi.h>
#include <dxgi1_3.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#include <shellapi.h>
#include <zlib.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "ui/dx11.h"

/* ------------------------------------------------------------------ */
/* State, owned by the UI thread only                                  */

static struct {
    HWND hwnd;
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    IDXGISwapChain *swap;
    ID3D11RenderTargetView *rtv;
    /* The flip chain is waitable: the frame-latency slot is waited for
     * with MsgWaitForMultipleObjectsEx so the message pump keeps running
     * while Present would otherwise block on DWM.  A plain Present(1)
     * that stalls five seconds gets the window ghosted by Windows, DWM
     * stops flipping it and the block becomes permanent.  Blt-model
     * fallback chains have no waitable object (swap_wait is null). */
    HANDLE swap_wait;
    UINT swap_flags;
    bool ready;
    bool lost;
    /* mouse messages forwarded, for the debug log */
    unsigned mouse_moves;
    unsigned mouse_buttons;
} dx11;

/* -display dx11 options, set once at init: how the guest screen is
 * magnified to the client area (sharp-bilinear by default) and whether
 * an optional CRT scanline mask rides on top at 2x+ magnification. */
enum Dx11Scaling { DX11_SCALING_LINEAR = 0, DX11_SCALING_SHARP, DX11_SCALING_NEAREST };
static struct {
    int scaling;                    /* Dx11Scaling */
    bool scanlines;
} video_opts = { DX11_SCALING_SHARP, false };

extern "C" void dx11_glue_video_opts(int scaling, int scanlines)
{
    if (scaling >= DX11_SCALING_LINEAR && scaling <= DX11_SCALING_NEAREST) {
        video_opts.scaling = scaling;
    }
    video_opts.scanlines = scanlines != 0;
}

/* The per-mode pipeline: everything that depends on the fb config. */
static struct {
    uint32_t generation;
    uint32_t bpp;
    uint32_t xres, yres, pitch, rows;

    /*
     * Two copies of the guest bytes, not one.  A copy the guest wrote
     * into while we were reading it splices two guest states together,
     * and during a window move that puts part of the window where it
     * used to be.  So the fresh copy goes into the buffer we are not
     * showing, and only becomes the shown one if it came out whole;
     * otherwise the previous good frame stays up and we try again.
     */
    ID3D11Buffer *raw[2];           /* guest bytes, pitch * rows, flat */
    ID3D11ShaderResourceView *raw_srv[2];
    unsigned raw_cur;               /* the one being displayed */
    bool have_good;                 /* a whole frame has been captured */
    ID3D11Texture2D *palette;       /* 256 x 1 RGBA8 */
    ID3D11ShaderResourceView *pal_srv;
    uint8_t pal_cache[256 * 4];

    uint8_t *shadow;                 /* packed visible 32-bit rows */
    bool packed, shadow_valid, mips_ready;
    bool auto_mips;                  /* decoder format supports GenerateMips */
    ID3D11Texture2D *decoded;       /* linear RGB, xres x yres */
    ID3D11Texture2D *move_temp;     /* overlapping copies need a separate source */
    bool no_moves;
    ID3D11ShaderResourceView *fit_mips;
    UINT fit_levels;
    ID3D11RenderTargetView *dec_rtv;
    ID3D11ShaderResourceView *dec_srv;

    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;          /* per-format decode */
    ID3D11PixelShader *scale_ps;
    ID3D11Buffer *cbuf;
    ID3D11SamplerState *linear;
    ID3D11SamplerState *wrap;      /* backdrop tiles repeat */
    bool up;
} fb;

/* The guest's pointer sprite: a pipeline and a texture that do not
 * depend on the guest's mode, built once beside the scale pass.  The
 * VCHIQ peer answers the dispmanx requests the ROM sends for its
 * hardware pointer, so the sprite is composited here on top of the
 * scaled frame -- never written to guest RAM, sharp at any window
 * scale, and without the scanline mask: on a real Acorn machine the
 * sprite lay over the CRT, it was not part of its raster. */
#define DX11_CURSOR_TEXELS 64     /* words per side, as the peer defines */
static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Texture2D *image;        /* DX11_CURSOR_TEXELS^2, BGRA8 */
    ID3D11ShaderResourceView *image_srv;
    ID3D11Buffer *rect_cbuf;       /* float4: the NDC dest rect, VS b1 */
    ID3D11Buffer *dim_cbuf;        /* uint2: sprite size, PS b1 */
    ID3D11BlendState *blend;       /* straight source alpha */
    bool up;
    bool visible;
    uint32_t generation;
    int32_t x, y, w, h;            /* dest rect, display pixels */
    int32_t img_w, img_h;          /* the sprite's own resolution */
    int32_t disp_w, disp_h;        /* the display the rect is measured in */
    uint32_t shadow[DX11_CURSOR_TEXELS * DX11_CURSOR_TEXELS];
    uint32_t staging[DX11_CURSOR_TEXELS * DX11_CURSOR_TEXELS];
    uint32_t uploads;
    uint32_t dim[2];
    float rect[4];
    bool rect_valid;
} ptr;

static const wchar_t DX11_CLASS[] = L"qemu-dx11";
static const wchar_t DX11_TITLE[] = L"RISC OS 5 — Raspberry Pi 4 (QEMU)";

/* System-menu id for the snapshot entry (SC_* ids live at 0xF000+). */
#define DX11_SC_LOADSNAP 0x0100
#define DX11_SC_NATIVE   0x0130
#define DX11_SC_FULLSCREEN 0x0140
#define DX11_SC_CENTRE   0x0150

/* ... and for the HostNet switch, and the note under it. */
#define DX11_SC_HOSTNET      0x0110
#define DX11_SC_HOSTNET_NOTE 0x0120

/* Development log: dx11-debug.txt next to the CWD, one line per notable
 * event, so failures on a windowed app are not lost to OutputDebugString. */
static void dx11_log(const char *fmt, ...)
{
    FILE *f = fopen("dx11-debug.txt", "a");
    if (!f) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

void dx11_screenshot(void);     /* PrintScreen: ask for the composited frame */
static bool comp_requested(void);
static void comp_capture(void);  /* ... which the frame loop answers */
static void comp_init(void);

/* The Backdrop submenu, defined with the rest of the backdrop below;
 * the window procedure above it opens and answers the menu. */
static void backdrop_build_menu(void);
static bool backdrop_command(UINT id);
static void backdrop_attach_menu(void);
static HMENU backdrop_menu_handle(void);

/* The HostNet switch in the window menu, defined after the Backdrop menu. */
static void hostnet_build_menu(HMENU sm);
static void hostnet_command(void);

/* ------------------------------------------------------------------ */
/* Grab: the guest owns the keyboard and the pointer until Ctrl+Alt+G  */

static struct {
    bool on;
} kbd;

static void dx11_mouse_centre(HWND h);
static void dx11_mouse_send_abs(int gx, int gy);
/* mouse state, see the Mouse section */
static struct {
    bool have_last;
    int last_x, last_y;
    /* the guest pointer position we last sent, in guest pixels: the
     * anchor for relative motion while grabbed (absolute while not) */
    int gx, gy;
    bool have_guest;
    unsigned buttons;            /* only downs sent to the guest */
    int gxres, gyres;            /* guest screen size, from the fb view */
} mouse;

/* Fit the complete guest screen with square pixels, to the nearest
 * host pixel. Rendering, pointer hit-testing and tablet input share it. */
struct GuestView {
    int x, y, w, h;

    bool contains(int px, int py) const
    {
        return px >= x && py >= y && px < x + w && py < y + h;
    }
};

static bool fullscreen;
static bool centre_native;
static GuestView guest_view(RECT client, int gw, int gh)
{
    int cw = client.right - client.left, ch = client.bottom - client.top;
    if (cw <= 0 || ch <= 0 || gw <= 0 || gh <= 0) {
        return {};
    }
    /* Fit both larger and smaller windows. The native-size command
     * resizes the client itself. Input uses this same fitted rectangle. */
    if (centre_native && !fullscreen && cw >= gw && ch >= gh) {
        return { (cw - gw) / 2, (ch - gh) / 2, gw, gh };
    }
    int w = cw, h = ch;
    if ((int64_t)cw * gh > (int64_t)ch * gw) {
        w = (int)(((int64_t)ch * gw + gh / 2) / gh);
        if (w < 1) w = 1;
    } else {
        h = (int)(((int64_t)cw * gh + gw / 2) / gw);
        if (h < 1) h = 1;
    }
    return { (cw - w) / 2, (ch - h) / 2, w, h };
}

static GuestView mouse_view(HWND h)
{
    RECT c = {};
    GetClientRect(h, &c);
    return guest_view(c, mouse.gxres, mouse.gyres);
}

static int guest_coord(int pos, int length, int resolution)
{
    if (length <= 1) return resolution / 2;
    if (pos <= 0) return 0;
    if (pos >= length - 1) return resolution - 1;
    return (int)(((int64_t)pos * (resolution - 1) + (length - 1) / 2)
                 / (length - 1));
}

static void mouse_at(const GuestView &view, int x, int y)
{
    dx11_mouse_send_abs(guest_coord(x - view.x, view.w, mouse.gxres),
                        guest_coord(y - view.y, view.h, mouse.gyres));
}

static void dx11_set_grab(bool on)
{
    if (on == kbd.on) {
        return;
    }
    kbd.on = on;
    dx11_glue_grab(on);             /* hook swallows Alt+Tab / Win keys */
    if (on) {
        RECT r;
        GetWindowRect(dx11.hwnd, &r);
        ClipCursor(&r);             /* the pointer lives in the window */
        ShowCursor(FALSE);
        if (!mouse.have_guest && mouse.gxres > 1) {
            mouse.gx = mouse.gxres / 2;
            mouse.gy = mouse.gyres / 2;
            mouse.have_guest = true;
        }
        dx11_mouse_centre(dx11.hwnd);
    } else {
        ClipCursor(nullptr);
        ShowCursor(TRUE);
        mouse.have_last = false;
        /* Re-align the guest arrow with the host cursor, which is where
         * the grab left it (the centre), not where motion ended. */
        if (mouse.have_guest) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(dx11.hwnd, &p);
            GuestView view = mouse_view(dx11.hwnd);
            if (view.w && view.h) {
                mouse_at(view, p.x, p.y);
            }
        }
    }
    dx11_log("grab %s", on ? "on" : "off");
}

/* ------------------------------------------------------------------ */
/* Mouse: ordinary window messages.  The guest device is an absolute   */
/* tablet, so the pointer position is always sent as a coordinate:     */
/* ungrabbed that is simply the host cursor's place in the client area */
/* scaled to the guest screen (the two arrows never diverge); grabbed */
/* the host cursor is warped back to the centre after every move so    */
/* motion is unbounded, and the deltas accumulate into a virtual       */
/* position that is sent absolutely -- it cannot drift.                */

static void dx11_mouse_centre(HWND h)
{
    RECT r;
    POINT c;

    GetClientRect(h, &r);
    c.x = (r.right - r.left) / 2;
    c.y = (r.bottom - r.top) / 2;
    mouse.last_x = c.x;
    mouse.last_y = c.y;
    mouse.have_last = true;
    ClientToScreen(h, &c);
    SetCursorPos(c.x, c.y);
}

/* Window thread only. Use a brief interactive scan rate after input.
 * A burst of high-rate mouse messages must not cause a scan per event. */
static uint64_t input_until;
static int wheel_delta;
static bool guest_keys[512];        /* scan code plus E0 flag */

/* GetTickCount64 can advance in increments longer than a fast scroll
 * update. Use the same high-resolution clock for wakeups and sampling. */
static uint64_t display_us()
{
    /* Only the window thread uses this clock. Keep the initialiser
     * constant so a pure C link does not acquire C++ guard symbols. */
    static LARGE_INTEGER frequency;
    if (!frequency.QuadPart) {
        QueryPerformanceFrequency(&frequency);
    }
    const uint64_t freq = (uint64_t)frequency.QuadPart;
    LARGE_INTEGER ticks;
    QueryPerformanceCounter(&ticks);
    uint64_t t = (uint64_t)ticks.QuadPart;
    return (t / freq) * 1000000 + (t % freq) * 1000000 / freq;
}

static void note_input(void)
{
    input_until = display_us() + 220000;
}

/* Menu on the keyboard and the physical middle button drive one guest
 * button. Key repeat and overlapping presses must not generate extra
 * edges. A keyboard press uses the current guest pointer position. */
static bool menu_key_down;

static void dx11_sync_menu()
{
    static bool sent;
    bool down = menu_key_down || (mouse.buttons & MK_MBUTTON);

    if (down != sent) {
        sent = down;
        note_input();
        dx11_glue_mouse_btn(1, down);
        if (down) {
            dx11.mouse_buttons++;
        }
    }
}

static void dx11_mouse_send_abs(int gx, int gy)
{
    if (mouse.gxres > 1 && mouse.gyres > 1) {
        if (gx < 0) gx = 0;
        if (gy < 0) gy = 0;
        if (gx > mouse.gxres - 1) gx = mouse.gxres - 1;
        if (gy > mouse.gyres - 1) gy = mouse.gyres - 1;
        if (mouse.buttons) {
            note_input();
        }
        dx11_glue_mouse_abs(gx, gy, mouse.gxres, mouse.gyres);
        mouse.gx = gx;
        mouse.gy = gy;
        mouse.have_guest = true;
        dx11.mouse_moves++;
    }
}

static void dx11_mouse_move(HWND h, int x, int y)
{
    if (mouse.gxres < 2 || mouse.gyres < 2) {
        return;                     /* no guest screen to map onto yet */
    }
    RECT c;
    GetClientRect(h, &c);
    GuestView view = guest_view(c, mouse.gxres, mouse.gyres);
    if (!view.w || !view.h) {
        return;
    }
    if (!kbd.on) {
        /* Ungrabbed: host cursor and guest arrow coincide. */
        if (view.contains(x, y) || mouse.buttons) {
            mouse_at(view, x, y);  /* clamp drags at the guest edge */
        }
        mouse.have_last = false;
        return;
    }
    /* Grabbed: delta from the last position, accumulated into the
     * virtual guest position — scaled by guest-per-host pixels, so a
     * window larger than the guest screen does not run the pointer
     * into the edges at double speed.  The warp-to-centre after each
     * move bounds the host cursor without ending the motion. */
    if (mouse.have_last) {
        int dx = x - mouse.last_x, dy = y - mouse.last_y;
        if (dx || dy) {
            int gdx = (int)((long long)dx * mouse.gxres / view.w);
            int gdy = (int)((long long)dy * mouse.gyres / view.h);
            dx11_mouse_send_abs(mouse.gx + gdx, mouse.gy + gdy);
        }
    }
    mouse.last_x = x;
    mouse.last_y = y;
    mouse.have_last = true;
    if (x != (c.right - c.left) / 2 || y != (c.bottom - c.top) / 2) {
        dx11_mouse_centre(h);       /* its own WM_MOUSEMOVE is a zero delta */
    }
}

/* ------------------------------------------------------------------ */
/* An owned popup stays above both swap chain models and does not
 * become part of the guest image or move the guest pointer. */
static HWND exit_button;
static ULONGLONG exit_deadline;
static ULONGLONG fullscreen_key_time;

static LRESULT CALLBACK exit_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_LBUTTONDOWN:
        SetCapture(h);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h) {
            RECT r;
            POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            ReleaseCapture();
            GetClientRect(h, &r);
            if (fullscreen && PtInRect(&r, pt)) {
                PostMessageW(dx11.hwnd, WM_SYSCOMMAND, DX11_SC_FULLSCREEN, 0);
            }
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        SetDCBrushColor(dc, RGB(32, 43, 56));
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        HGDIOBJ old = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
        DrawTextW(dc, L"Exit full screen", -1, &r,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER: {
        RECT r;
        POINT pt;
        if (GetTickCount64() >= exit_deadline && GetCapture() != h &&
            GetWindowRect(h, &r) && (!GetCursorPos(&pt) || !PtInRect(&r, pt))) {
            KillTimer(h, 1);
            ShowWindow(h, SW_HIDE);
        }
        return 0;
    }
    }
    return DefWindowProcW(h, msg, w, l);
}

static void fullscreen_button(bool show)
{
    if (!show) {
        if (exit_button) {
            KillTimer(exit_button, 1);
            ShowWindow(exit_button, SW_HIDE);
        }
        return;
    }
    if (!exit_button) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = exit_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Pi4Emu.ExitFullscreen";
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32649));
        RegisterClassW(&wc);
        exit_button = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            wc.lpszClassName, L"Exit full screen", WS_POPUP, 0, 0, 0, 0,
            dx11.hwnd, nullptr, wc.hInstance, nullptr);
        if (!exit_button) {
            dx11_log("exit control creation failed %lu", GetLastError());
            return;
        }
    }
    RECT r;
    GetWindowRect(dx11.hwnd, &r);
    exit_deadline = GetTickCount64() + 2200;
    SetWindowPos(exit_button, HWND_TOP, (r.left+r.right)/2 - 88,
                 r.top, 176, 38, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(exit_button, 1, 200, nullptr);
}

/* Use a borderless window. Leave the monitor mode and guest mode
 * alone and restore the previous normal or maximised placement. */
static void dx11_toggle_fullscreen(void)
{
    static WINDOWPLACEMENT wp = { sizeof(wp) };
    static LONG normal_style;
    HWND h = dx11.hwnd;
    const UINT update = SWP_NOOWNERZORDER | SWP_FRAMECHANGED;

    if (!fullscreen) {
        MONITORINFO mi = { sizeof(mi) };
        if (!GetWindowPlacement(h, &wp) ||
            !GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
            dx11_log("fullscreen monitor query failed");
            return;
        }
        normal_style = GetWindowLongW(h, GWL_STYLE) & ~WS_MAXIMIZE;
        if (IsZoomed(h)) {
            ShowWindow(h, SW_RESTORE);
        }
        dx11_set_grab(false);
        fullscreen = true;
        SetWindowLongW(h, GWL_STYLE, (normal_style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        RECT r = mi.rcMonitor;
        if (SetWindowPos(h, HWND_TOP, r.left, r.top,
                         r.right - r.left, r.bottom - r.top, update)) {
            fullscreen_button(true);
            dx11_log("fullscreen on");
            return;
        }
        dx11_log("fullscreen positioning failed, restoring window");
    }
    fullscreen_button(false);
    fullscreen = false;
    SetWindowLongW(h, GWL_STYLE, normal_style);
    SetWindowPlacement(h, &wp);
    SetWindowPos(h, nullptr, 0, 0, 0, 0, update | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    dx11_log("fullscreen off");
}

/* If a window manager or display driver consumes the key message,
 * detect a held chord only while our display is in the foreground.
 * Never repeat the toggle for a chord already handled by the window. */
static void fullscreen_keys(void)
{
    static ULONGLONG held;
    static bool fired;
    if (GetForegroundWindow() != dx11.hwnd ||
        !(GetAsyncKeyState(VK_LMENU) & 0x8000) ||
        !((GetAsyncKeyState(VK_RETURN) & 0x8000) ||
          ((GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
           (GetAsyncKeyState('F') & 0x8000)))) {
        held = 0;
        fired = false;
        return;
    }
    ULONGLONG now = GetTickCount64();
    if (!held) {
        held = now;
        fired = now - fullscreen_key_time < 350;
    }
    if (!fired && now - held >= 150) {
        fired = true;
        if (fullscreen_key_time < held) {
            fullscreen_key_time = now;
            dx11_toggle_fullscreen();
        }
    }
}

/* ------------------------------------------------------------------ */
/* Window                                                              */

/* Track real mode changes through the boot splash. A manual resize
 * takes ownership of the window until Native size is selected. */
static bool manual_size;
static bool repaint = true;
static uint32_t presented;

static void native_size(HWND h, int gw, int gh)
{
    RECT r, c;
    MONITORINFO mi = { sizeof(mi) };
    if (!h || gw <= 0 || gh <= 0 || IsIconic(h) || IsZoomed(h) ||
        !(GetWindowLongW(h, GWL_STYLE) & WS_OVERLAPPEDWINDOW) ||
        !GetWindowRect(h, &r) || !GetClientRect(h, &c) ||
        !GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
        return;
    }
    /* Use actual non-client dimensions, including per-monitor DPI. */
    RECT a = mi.rcWork;
    int w = gw + (r.right - r.left) - c.right;
    int height = gh + (r.bottom - r.top) - c.bottom;
    if (w > a.right - a.left) w = a.right - a.left;
    if (height > a.bottom - a.top) height = a.bottom - a.top;
    int x = r.left, y = r.top;
    if (x + w > a.right) x = a.right - w;
    if (y + height > a.bottom) y = a.bottom - height;
    if (x < a.left) x = a.left;
    if (y < a.top) y = a.top;
    SetWindowPos(h, nullptr, x, y, w, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT CALLBACK dx11_wndproc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_DESTROY:
        dx11.lost = true;
        PostQuitMessage(0);
        return 0;
    case WM_SIZING:
        manual_size = true;
        return DefWindowProcW(h, msg, w, l);
    case WM_PAINT:
    case WM_DISPLAYCHANGE:
        repaint = true;
        return DefWindowProcW(h, msg, w, l);
    case WM_SIZE:
        repaint = true;
        if (dx11.swap && w != SIZE_MINIMIZED) {
            /* The blt-model swap chain can retain the old render target
             * on the immediate context even after Present. */
            dx11.context->OMSetRenderTargets(0, nullptr, nullptr);
            if (dx11.rtv) {
                dx11.rtv->Release();
                dx11.rtv = nullptr;
            }
            HRESULT hr = dx11.swap->ResizeBuffers(0, LOWORD(l), HIWORD(l),
                                                  DXGI_FORMAT_B8G8R8A8_UNORM,
                                                  dx11.swap_flags);
            if (FAILED(hr)) {
                dx11_log("ResizeBuffers failed hr=%08lx", (unsigned long)hr);
            }
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) {
            dx11_set_grab(false);   /* never hold the host pointer hostage */
        }
        /* DefWindowProc gives an activated window the keyboard focus;
         * without it the window is foreground but focusless, and raw
         * mouse input is not delivered to it. */
        return DefWindowProcW(h, msg, w, l);
    case WM_KILLFOCUS:
        menu_key_down = false;
        dx11_sync_menu();
        fullscreen_button(false);
        wheel_delta = 0;
        /* A chord may finish in a different window. Send releases in
         * queue order so modifiers cannot stick after switching away. */
        for (unsigned i = 0; i < ARRAYSIZE(guest_keys); i++) {
            if (guest_keys[i]) {
                guest_keys[i] = false;
                dx11_glue_key(false, i << 16);
            }
        }
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (l & (1u << 30)) {
            return 0;               /* guest handles key repeat */
        }
        if (w == VK_APPS) {
            menu_key_down = true;
            dx11_sync_menu();
            return 0;
        }
        /* Ctrl+Alt generates WM_KEYDOWN. For Alt+Enter prefer the
         * event's Alt context over the queue state during a fast tap. */
        if ((w == VK_RETURN && ((l & (1u << 29)) || guest_keys[0x38] ||
                                (GetKeyState(VK_MENU) & 0x8000))) ||
            (w == 'F' && (guest_keys[0x38] || (GetKeyState(VK_LMENU) & 0x8000)) &&
             (guest_keys[0x1d] || guest_keys[0x11d] ||
              (GetKeyState(VK_CONTROL) & 0x8000)))) {
            fullscreen_key_time = GetTickCount64();
            dx11_toggle_fullscreen();
            repaint = true;
            return 0;
        }
        /* Ctrl+Alt+G is the release, and never reaches the guest */
        if (w == 'G' && (GetKeyState(VK_CONTROL) & 0x8000)
                     && (GetKeyState(VK_MENU) & 0x8000)) {
            dx11_set_grab(!kbd.on);
            return 0;
        }
        if (w == VK_SNAPSHOT) {
            return 0;               /* PrintScreen acts on the up event */
        }
        note_input();
        guest_keys[(l >> 16) & 511] = true;
        dx11_glue_key(true, l);
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (w == VK_APPS) {
            menu_key_down = false;
            dx11_sync_menu();
            return 0;
        }
        /* PrintScreen only ever arrives as an up event; no down precedes
         * it, so the screenshot hook lives here. */
        if (w == VK_SNAPSHOT) {
            dx11_screenshot();
            return 0;
        }
        if (guest_keys[(l >> 16) & 511]) {
            guest_keys[(l >> 16) & 511] = false;
            dx11_glue_key(false, l);
            note_input();
        }
        return 0;
    case WM_MOUSEMOVE:
        if (fullscreen && !mouse.buttons && !kbd.on &&
            GET_Y_LPARAM(l) >= 0 && GET_Y_LPARAM(l) < 6) {
            RECT rc;
            GetClientRect(h, &rc);
            int x = GET_X_LPARAM(l);
            if (x >= rc.right / 2 - 88 && x < rc.right / 2 + 88) {
                fullscreen_button(true);
            }
        }
        dx11_mouse_move(h, GET_X_LPARAM(l), GET_Y_LPARAM(l));
        return 0;
    case WM_LBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_RBUTTONDOWN:
        /*
         * All three buttons belong to the guest.  RISC OS is built on
         * them -- Select, Menu, Adjust -- and Menu is the middle one,
         * the button the desktop uses most: a front end that keeps it
         * for itself leaves the guest unable to open a menu at all.
         * The grab is Ctrl+Alt+G, and since the tablet keeps the host
         * and guest pointers together there is nothing to grab for in
         * ordinary use anyway.
         */
        if (!kbd.on) {
            if (!mouse_view(h).contains(GET_X_LPARAM(l), GET_Y_LPARAM(l))) {
                return 0;
            }
            dx11_mouse_move(h, GET_X_LPARAM(l), GET_Y_LPARAM(l));
        }
        note_input();
        mouse.buttons |= msg == WM_LBUTTONDOWN ? MK_LBUTTON
                         : msg == WM_MBUTTONDOWN ? MK_MBUTTON : MK_RBUTTON;
        SetCapture(h);                  /* the up arrives even outside */
        if (msg == WM_MBUTTONDOWN) {
            dx11_sync_menu();
        } else {
            dx11_glue_mouse_btn(msg == WM_LBUTTONDOWN ? 0 : 2, true);
            dx11.mouse_buttons++;
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_MBUTTONUP:
    case WM_RBUTTONUP: {
        unsigned mask = msg == WM_LBUTTONUP ? MK_LBUTTON
                         : msg == WM_MBUTTONUP ? MK_MBUTTON : MK_RBUTTON;
        if (!(mouse.buttons & mask)) {
            return 0;
        }
        note_input();
        mouse.buttons &= ~mask;
        if (msg == WM_MBUTTONUP) {
            dx11_sync_menu();
        } else {
            dx11_glue_mouse_btn(msg == WM_LBUTTONUP ? 0 : 2, false);
        }
        if (!mouse.buttons && GetCapture() == h) {
            ReleaseCapture();
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (mouse.buttons & MK_LBUTTON) dx11_glue_mouse_btn(0, false);
        if (mouse.buttons & MK_RBUTTON) dx11_glue_mouse_btn(2, false);
        mouse.buttons = 0;
        dx11_sync_menu();
        return 0;
    case WM_MOUSEWHEEL:
        if (!kbd.on) {
            POINT pos = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            ScreenToClient(h, &pos);
            if (!mouse_view(h).contains(pos.x, pos.y)) {
                return 0;
            }
        }
        note_input();
        /* Touchpads and precision wheels can send several small deltas
         * per detent. Retain the signed remainder across messages. */
        wheel_delta += GET_WHEEL_DELTA_WPARAM(w);
        if (wheel_delta >= WHEEL_DELTA || wheel_delta <= -WHEEL_DELTA) {
            dx11_glue_mouse_wheel(wheel_delta / WHEEL_DELTA);
            wheel_delta %= WHEEL_DELTA;
        }
        return 0;
    case WM_INITMENUPOPUP:
        /* The Backdrop submenu is read from the folder each time it opens,
         * so an image dropped in there is listed without a restart. */
        if ((HMENU)w == backdrop_menu_handle()) {
            backdrop_build_menu();
            return 0;
        }
        /* The window menu itself: HostNet's item follows its module file,
         * which Explorer or RISC OS can move as easily as the menu can.
         * The system still gets the message, to grey Move, Size and the
         * rest as it always does. */
        if (HIWORD(l) && (HMENU)w == GetSystemMenu(h, FALSE)) {
            hostnet_build_menu((HMENU)w);
        }
        return DefWindowProcW(h, msg, w, l);
    case WM_SYSCOMMAND:
        if ((w & 0xfff0) == DX11_SC_FULLSCREEN) {
            dx11_toggle_fullscreen();
            repaint = true;
            return 0;
        }
        if ((w & 0xfff0) == DX11_SC_CENTRE) {
            centre_native = !centre_native;
            CheckMenuItem(GetSystemMenu(h, FALSE), DX11_SC_CENTRE,
                          MF_BYCOMMAND | (centre_native ? MF_CHECKED : MF_UNCHECKED));
            repaint = true;
            return 0;
        }
        if ((w & 0xfff0) == DX11_SC_NATIVE) {
            if (IsZoomed(h)) ShowWindow(h, SW_RESTORE);
            manual_size = false;
            native_size(h, mouse.gxres, mouse.gyres);
            return 0;
        }
        if ((w & 0xfff0) == DX11_SC_LOADSNAP) {
            dx11_glue_load_snapshot();
            return 0;
        }
        if ((w & 0xfff0) == DX11_SC_HOSTNET) {
            hostnet_command();
            return 0;
        }
        if (backdrop_command((UINT)(w & 0xfff0))) {
            return 0;
        }
        return DefWindowProcW(h, msg, w, l);
    default:
        return DefWindowProcW(h, msg, w, l);
    }
}

static bool dx11_create_window(void)
{
    WNDCLASSW wc = {};
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = dx11_wndproc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon         = LoadIconW(nullptr, IDI_APPLICATION);
    /* without a class brush the pre-first-Present client area is whatever
     * the desktop left behind -- the white flash; own it as black */
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = DX11_CLASS;
    if (!RegisterClassW(&wc)) {
        return false;
    }

    RECT r = { 0, 0, 800, 600 };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    dx11.hwnd = CreateWindowExW(
        0, DX11_CLASS, DX11_TITLE, WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        r.right - r.left, r.bottom - r.top,
        nullptr, nullptr, wc.hInstance, nullptr);
    if (!dx11.hwnd) {
        return false;
    }
    /* The window menu carries the dev-loop convenience: a click on
     * "Load snapshot" rewinds the machine to the saved desktop. */
    HMENU sm = GetSystemMenu(dx11.hwnd, FALSE);
    if (sm) {
        AppendMenuW(sm, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sm, MF_STRING, DX11_SC_FULLSCREEN, L"Full screen\tCtrl+Alt+F");
        AppendMenuW(sm, MF_STRING, DX11_SC_CENTRE, L"Centre at 1:1 in larger windows");
        AppendMenuW(sm, MF_STRING, DX11_SC_NATIVE, L"Native size (1:1)");
        AppendMenuW(sm, MF_STRING, DX11_SC_LOADSNAP, L"Load snapshot\tDesktop");
    }
    /*
     * The first ShowWindow of a process honours wShowWindow from
     * STARTUPINFO over its argument -- a launcher started with "hidden"
     * steals this call and leaves the window invisible. Call it twice:
     * the first absorbs the override, the second shows for real.
     */
    ShowWindow(dx11.hwnd, SW_SHOW);
    ShowWindow(dx11.hwnd, SW_SHOW);
    UpdateWindow(dx11.hwnd);

    return true;
}

/* ------------------------------------------------------------------ */
/* D3D11: device, flip-model swap chain                                */

static bool dx11_create_device(void)
{
    /* DX11_DEBUG=1 asks for the debug layer (needs the Graphics Tools
     * feature): the runtime then names the exact offending call. */
    UINT flags = getenv("DX11_DEBUG") ? D3D11_CREATE_DEVICE_DEBUG : 0;
    D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        nullptr, 0, D3D11_SDK_VERSION,
        &dx11.device, &fl, &dx11.context);
    if (FAILED(hr)) {
        /* WARP fallback: software rendering, correctness first (U3). */
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            nullptr, 0, D3D11_SDK_VERSION,
            &dx11.device, &fl, &dx11.context);
        if (FAILED(hr)) {
            return false;
        }
    }

    /* Both vertex shaders generate a triangle from SV_VertexID.
     * A fresh D3D11 context has undefined primitive topology. */
    dx11.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    RECT client;
    GetClientRect(dx11.hwnd, &client);

    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferDesc.Width  = client.right;
    scd.BufferDesc.Height = client.bottom;
    scd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.SampleDesc.Count  = 1;
    scd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount       = 2;
    scd.OutputWindow      = dx11.hwnd;
    scd.Windowed          = TRUE;
    scd.SwapEffect        = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd.Flags             = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    dx11.swap_flags       = scd.Flags;

    /* The factory must come from the device's adapter or ResizeBuffers
     * is refused later: IDXGIDevice -> IDXGIAdapter -> IDXGIFactory. */
    IDXGIDevice *dxdev = nullptr;
    IDXGIAdapter *adapter = nullptr;
    IDXGIFactory *factory = nullptr;
    if (SUCCEEDED(dx11.device->QueryInterface(IID_PPV_ARGS(&dxdev)))
        && SUCCEEDED(dxdev->GetAdapter(&adapter))
        && SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
        adapter->Release();
    } else {
        if (adapter) adapter->Release();
        if (dxdev) dxdev->Release();
        CreateDXGIFactory(IID_PPV_ARGS(&factory));
    }
    if (dxdev) dxdev->Release();
    hr = factory->CreateSwapChain(dx11.device, &scd, &dx11.swap);
    factory->Release();
    if (SUCCEEDED(hr)) {
        /* Make the chain waitable: one latency slot, and the handle the
         * frame loop blocks on instead of blocking inside Present. */
        IDXGISwapChain2 *swap2 = nullptr;
        if (FAILED(dx11.swap->QueryInterface(IID_PPV_ARGS(&swap2)))) {
            dx11_log("swap chain: no IDXGISwapChain2 (hr=%08lx), "
                     "falling back to blt model", (unsigned long)hr);
            dx11.swap->Release();
            dx11.swap = nullptr;
        } else {
            HRESULT hrl = swap2->SetMaximumFrameLatency(1);
            dx11.swap_wait = swap2->GetFrameLatencyWaitableObject();
            if (FAILED(hrl) || dx11.swap_wait == nullptr) {
                dx11_log("swap chain: waitable setup failed, "
                         "falling back to blt model");
                if (dx11.swap_wait) {
                    CloseHandle(dx11.swap_wait);
                    dx11.swap_wait = nullptr;
                }
                swap2->Release();
                dx11.swap->Release();
                dx11.swap = nullptr;
            } else {
                swap2->Release();
            }
        }
    }
    if (!dx11.swap) {
        /* Older drivers: the blt model still clears a window, and its
         * Present copies rather than flips so it cannot wedge on DWM;
         * it just has no waitable object to pace on. */
        scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        scd.Flags      = 0;
        dx11.swap_flags = 0;
        IDXGIFactory *f2 = nullptr;
        CreateDXGIFactory(IID_PPV_ARGS(&f2));
        hr = f2->CreateSwapChain(dx11.device, &scd, &dx11.swap);
        f2->Release();
        if (FAILED(hr)) {
            return false;
        }
    }
    /* DXGI must not intercept Alt+Enter before the window procedure.
     * Apply to the active factory, including the fallback swap chain. */
    IDXGIFactory *owner = nullptr;
    if (SUCCEEDED(dx11.swap->GetParent(IID_PPV_ARGS(&owner)))) {
        HRESULT assoc = owner->MakeWindowAssociation(dx11.hwnd, DXGI_MWA_NO_ALT_ENTER);
        if (FAILED(assoc)) {
            dx11_log("Alt+Enter association failed hr=%08lx", (unsigned long)assoc);
        }
        owner->Release();
    }
    return true;
}

static bool dx11_acquire_target(void)
{
    if (dx11.rtv) {
        return true;
    }
    ID3D11Texture2D *back = nullptr;
    if (FAILED(dx11.swap->GetBuffer(0, IID_PPV_ARGS(&back)))) {
        return false;
    }
    HRESULT hr = dx11.device->CreateRenderTargetView(
        back, nullptr, &dx11.rtv);
    back->Release();
    return SUCCEEDED(hr);
}

/* ------------------------------------------------------------------ */
/* ------------------------------------------------------------------ */
/* The backdrop layer                                                   */

/*
 * -display dx11,backdrop=: a layer the host draws beneath the guest's
 * desktop (ROS_PRIVATE docs/hostnet.md's sibling, MACOS.md "The backdrop
 * layer").  The guest opts pixels in through the transfer byte of a 32bpp
 * pixel -- RISC OS's supremacy byte, which everything the OS draws leaves
 * at zero:
 *
 *   bits 7-6  the layer tag: 10 below (the layer beneath shows through),
 *             01 above (reserved: a layer drawn over the pixel), 00 and
 *             11 nothing, so the &FF some sprite tools write means nothing
 *   bits 5-0  reserved, zero
 *
 * A below pixel must also be the backdrop key colour, the Acorn theme's
 * sage, so an EOR drag box drawn over the backdrop changes the colour,
 * drops out of the key and stays visible.  The guest paints the tag by
 * tiling a sprite whose pixels carry it (riscos-pi4/tools/mkbacktile.py);
 * no RISC OS code changes.
 *
 * This is the Windows half of the Metal front end's feature, drawing the
 * same scene from the same numbers.
 */
enum Dx11Backdrop { DX11_BACKDROP_OFF = 0, DX11_BACKDROP_ACORN,
                    DX11_BACKDROP_ACORN_LIVE, DX11_BACKDROP_PICTURE,
                    DX11_BACKDROP_TILE };
#define DX11_BACKDROP_KEY   0x00B4C0B7u  /* 0x00BBGGRR: #B7C0B4 */
#define DX11_ICONBAR_PX     66u          /* guest px, square-pixel modes */

/* The shader constants, in the shape ui/dx11.cpp's HLSL `Params` reads. */
struct Dx11Params {
    uint32_t dim[4];
    uint32_t misc[4];
    uint32_t post[4];
    uint32_t bd[4];     /* backdrop: key 0x00BBGGRR, time ms, icon bar, mode */
    uint32_t bx[4];     /* tile scale x1000, direct decode, viewport origin x/y */
};

static struct {
    bool enabled;                   /* the gate: backdrop= other than off */
    int mode;                       /* which scene, Dx11Backdrop */
    ID3D11Texture2D *image;         /* tile or picture, if any */
    ID3D11ShaderResourceView *image_srv;
    double image_scale;             /* 2 for an @2x tile, else 1 */
    ULONGLONG t0;                   /* the live scene's clock origin, ms */
    char spec[512];
} backdrop = { false, DX11_BACKDROP_OFF, nullptr, nullptr, 1.0, 0, "off" };

/*
 * The backdrop's share of the shader constants: the key, a clock on the
 * scene's half-hour loop, the icon bar the acorn is centred above, and
 * which scene.  The loop keeps the float time small enough that the live
 * scene's sines do not lose precision after a long session.
 */
static void backdrop_params(Dx11Params *p)
{
    p->bd[0] = DX11_BACKDROP_KEY;
    p->bd[1] = (uint32_t)((GetTickCount64() - backdrop.t0) % 1800000ULL);
    p->bd[2] = DX11_ICONBAR_PX;
    p->bd[3] = (uint32_t)backdrop.mode;
    /* An output pixel per image pixel, or half of one for an @2x tile. */
    p->bx[0] = (uint32_t)(1000.0 / backdrop.image_scale + 0.5);
}

/*
 * An image for backdrop=<file>: anything WIC reads, converted to straight
 * BGRA8 and drawn over the key colour, so a transparent PNG sits on sage
 * rather than on black.  Capped at 4096 a side, as the Metal side caps it.
 * Returns false and leaves the texture null if the file cannot be read.
 */
#define DX11_BACKDROP_MAXPX 4096

static bool backdrop_load_image(const char *path)
{
    IWICImagingFactory *fac = nullptr;
    IWICBitmapDecoder *dec = nullptr;
    IWICBitmapFrameDecode *frame = nullptr;
    IWICFormatConverter *conv = nullptr;
    wchar_t wpath[MAX_PATH];
    UINT w = 0, h = 0;
    uint8_t *pix = nullptr;
    bool ok = false;
    HRESULT hr;

    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, MAX_PATH) == 0) {
        return false;
    }
    /* The UI thread may or may not have COM up; either answer is fine, and
     * a second initialise is balanced by the uninitialise below. */
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                          IID_PPV_ARGS(&fac));
    if (SUCCEEDED(hr)) {
        hr = fac->CreateDecoderFromFilename(wpath, nullptr, GENERIC_READ,
                                            WICDecodeMetadataCacheOnDemand,
                                            &dec);
    }
    if (SUCCEEDED(hr)) {
        hr = dec->GetFrame(0, &frame);
    }
    if (SUCCEEDED(hr)) {
        hr = frame->GetSize(&w, &h);
    }
    if (SUCCEEDED(hr) && (w == 0 || h == 0 ||
                          w > DX11_BACKDROP_MAXPX || h > DX11_BACKDROP_MAXPX)) {
        dx11_log("backdrop: %s is %ux%u, past the %u limit", path, w, h,
                 DX11_BACKDROP_MAXPX);
        hr = E_FAIL;
    }
    if (SUCCEEDED(hr)) {
        hr = fac->CreateFormatConverter(&conv);
    }
    if (SUCCEEDED(hr)) {
        /* Straight (not premultiplied) BGRA: the shader composites the
         * image as opaque colour, and the fill below removes any alpha. */
        hr = conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
                              WICBitmapDitherTypeNone, nullptr, 0.0,
                              WICBitmapPaletteTypeCustom);
    }
    if (SUCCEEDED(hr)) {
        pix = (uint8_t *)malloc((size_t)w * h * 4);
        hr = pix ? conv->CopyPixels(nullptr, w * 4, w * h * 4, pix) : E_OUTOFMEMORY;
    }
    if (SUCCEEDED(hr)) {
        /* Over the key colour, so transparency lands on sage. */
        for (size_t i = 0, n = (size_t)w * h; i < n; i++) {
            uint8_t *q = pix + i * 4;
            unsigned a = q[3];
            q[0] = (uint8_t)((q[0] * a + 0xB4 * (255 - a)) / 255);
            q[1] = (uint8_t)((q[1] * a + 0xC0 * (255 - a)) / 255);
            q[2] = (uint8_t)((q[2] * a + 0xB7 * (255 - a)) / 255);
            q[3] = 0xff;
        }
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd = { pix, w * 4, 0 };
        hr = dx11.device->CreateTexture2D(&td, &sd, &backdrop.image);
        if (SUCCEEDED(hr)) {
            hr = dx11.device->CreateShaderResourceView(backdrop.image, nullptr,
                                                       &backdrop.image_srv);
        }
        if (SUCCEEDED(hr)) {
            dx11_log("backdrop: image %s (%ux%u)", path, w, h);
            ok = true;
        }
    }
    free(pix);
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    if (fac) fac->Release();
    if (SUCCEEDED(co)) {
        CoUninitialize();
    }
    if (!ok) {
        if (backdrop.image_srv) { backdrop.image_srv->Release(); }
        if (backdrop.image) { backdrop.image->Release(); }
        backdrop.image_srv = nullptr;
        backdrop.image = nullptr;
    }
    return ok;
}

/*
 * backdrop=off | none | acorn | acorn-live | tile:<file> | picture:<file>
 * | <file> (a bare path is a picture).  A tile whose leaf name carries
 * @2x before its extension covers half an output pixel per image pixel.
 * An unreadable image falls back to the acorn rather than to nothing,
 * so the window is never a mystery black.
 */
static bool tile_is_2x(const char *path)
{
    const char *leaf = strrchr(path, '/');
    const char *bs = strrchr(path, '\\');
    const char *dot, *p;
    size_t stem;

    if (bs && (!leaf || bs > leaf)) {
        leaf = bs;                      /* Windows separators too */
    }
    leaf = leaf ? leaf + 1 : path;
    dot = strrchr(leaf, '.');
    stem = (dot && dot != leaf) ? (size_t)(dot - leaf) : strlen(leaf);
    for (p = leaf; p + 3 <= leaf + stem; p++) {
        if (p[0] == '@' && p[1] == '2' && p[2] == 'x') {
            return true;
        }
    }
    return false;
}

static void backdrop_set_scene(const char *spec)
{
    int mode = DX11_BACKDROP_OFF;
    const char *path = nullptr;

    if (backdrop.image_srv) { backdrop.image_srv->Release(); }
    if (backdrop.image) { backdrop.image->Release(); }
    backdrop.image_srv = nullptr;
    backdrop.image = nullptr;
    backdrop.image_scale = 1.0;

    if (!spec || !*spec || !strcmp(spec, "none") || !strcmp(spec, "off")) {
        mode = DX11_BACKDROP_OFF;
        spec = "none";
    } else if (!strcmp(spec, "acorn")) {
        mode = DX11_BACKDROP_ACORN;
    } else if (!strcmp(spec, "acorn-live")) {
        mode = DX11_BACKDROP_ACORN_LIVE;
    } else if (!strncmp(spec, "tile:", 5)) {
        mode = DX11_BACKDROP_TILE;
        path = spec + 5;
    } else if (!strncmp(spec, "picture:", 8)) {
        mode = DX11_BACKDROP_PICTURE;
        path = spec + 8;
    } else {
        mode = DX11_BACKDROP_PICTURE;
        path = spec;
    }
    if (path) {
        if (backdrop_load_image(path)) {
            if (mode == DX11_BACKDROP_TILE && tile_is_2x(path)) {
                backdrop.image_scale = 2.0;
            }
        } else {
            mode = DX11_BACKDROP_ACORN;
            spec = "acorn";
            dx11_log("backdrop: cannot read %s; using acorn", path);
        }
    }
    backdrop.mode = mode;
    snprintf(backdrop.spec, sizeof(backdrop.spec), "%s", spec);
}

/*
 * The gate, from -display dx11,backdrop=.  "off" leaves the feature out
 * entirely: the decode ignores the transfer byte, nothing is drawn beneath
 * the desktop, and the Backdrop menu is not built.
 */
extern "C" void dx11_glue_backdrop(const char *spec)
{
    backdrop.t0 = GetTickCount64();
    if (!spec || !*spec || !strcmp(spec, "off")) {
        backdrop.enabled = false;
        backdrop.mode = DX11_BACKDROP_OFF;
        snprintf(backdrop.spec, sizeof(backdrop.spec), "off");
        return;
    }
    backdrop.enabled = true;
    backdrop_set_scene(spec);
    backdrop_attach_menu();
    dx11_log("backdrop: %s", backdrop.spec);
}


/* ------------------------------------------------------------------ */
/* The Backdrop menu                                                    */

/*
 * The window menu's Backdrop submenu, the Metal front end's twin (its
 * menuNeedsUpdate): the Acorn scenes, None, and Tiles and Pictures
 * listing the images in the backdrops folder -- rebuilt each time it
 * opens, so a file dropped into the folder is there next time.  A choice
 * applies at once.
 *
 * Items in a window menu report through WM_SYSCOMMAND, whose low four
 * bits the system reserves, so every identifier here is a multiple of 16.
 */
#define DX11_SC_BD_ACORN  0x0200
#define DX11_SC_BD_LIVE   0x0210
#define DX11_SC_BD_NONE   0x0220
#define DX11_SC_BD_OPEN   0x0230
#define DX11_SC_BD_IMG0   0x0300        /* one per listed image, step 16 */
#define DX11_SC_BD_IMGS   200           /* as many as the Metal menu lists */

static HMENU backdrop_menu;                       /* the submenu, if built */

static HMENU backdrop_menu_handle(void)
{
    return backdrop_menu;
}

/*
 * Hang the submenu on the window menu.  Called from dx11_glue_backdrop,
 * because the window is created before the display options are read and
 * this is the first moment we know the feature is wanted at all.
 */
static void backdrop_attach_menu(void)
{
    HMENU sm = dx11.hwnd ? GetSystemMenu(dx11.hwnd, FALSE) : nullptr;

    if (sm && !backdrop_menu) {
        backdrop_menu = CreatePopupMenu();
        AppendMenuW(sm, MF_POPUP, (UINT_PTR)backdrop_menu, L"Backdrop");
    }
}

static char *backdrop_menu_spec[DX11_SC_BD_IMGS]; /* what each item selects */

/* The folder the menu lists, Tiles and Pictures inside it. */
static void backdrop_folder(wchar_t *out, size_t n)
{
    wchar_t home[MAX_PATH];

    if (GetEnvironmentVariableW(L"QEMU_BACKDROPS", out, (DWORD)n)) {
        return;
    }
    if (!GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH)) {
        home[0] = 0;
    }
    _snwprintf(out, n, L"%ls\\Pictures\\RISC OS Backdrops", home);
}

/* Explorer's own order: digits as numbers, case ignored. */
static bool backdrop_name_before(const wchar_t *a, const wchar_t *b)
{
    int r = CompareStringEx(LOCALE_NAME_USER_DEFAULT,
                            SORT_DIGITSASNUMBERS | NORM_IGNORECASE,
                            a, -1, b, -1, nullptr, nullptr, 0);

    return r == CSTR_LESS_THAN;
}

static bool backdrop_is_image(const wchar_t *name)
{
    static const wchar_t *ext[] = { L".png", L".jpg", L".jpeg", L".tif",
                                    L".tiff", L".gif", L".bmp", L".heic",
                                    L".heif", L".webp" };
    const wchar_t *dot = wcsrchr(name, L'.');

    if (!dot) {
        return false;
    }
    for (size_t i = 0; i < sizeof(ext) / sizeof(ext[0]); i++) {
        if (!_wcsicmp(dot, ext[i])) {
            return true;
        }
    }
    return false;
}

/*
 * Fill `menu` with the images in `dir`, each selecting "<kind>:<path>".
 * `next` is the identifier to hand out, moved on as they are used, so the
 * two lists share one run of identifiers.
 */
static void backdrop_list(HMENU menu, const wchar_t *dir, const char *kind,
                          const wchar_t *title, UINT *next)
{
    wchar_t pattern[MAX_PATH];
    wchar_t (*names)[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int n = 0;

    names = (wchar_t (*)[MAX_PATH])calloc(DX11_SC_BD_IMGS, sizeof(*names));
    if (!names) {
        return;
    }
    _snwprintf(pattern, MAX_PATH, L"%ls\\*", dir);
    h = FindFirstFileW(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                && fd.cFileName[0] != L'.'
                && backdrop_is_image(fd.cFileName)
                && n < DX11_SC_BD_IMGS) {
                wcsncpy(names[n], fd.cFileName, MAX_PATH - 1);
                n++;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    /* few enough that an insertion sort is the whole story */
    for (int i = 1; i < n; i++) {
        wchar_t tmp[MAX_PATH];
        int j = i;

        wcsncpy(tmp, names[i], MAX_PATH);
        while (j > 0 && backdrop_name_before(tmp, names[j - 1])) {
            wcsncpy(names[j], names[j - 1], MAX_PATH);
            j--;
        }
        wcsncpy(names[j], tmp, MAX_PATH);
    }

    for (int i = 0; i < n && *next < DX11_SC_BD_IMG0 + DX11_SC_BD_IMGS * 16;
         i++) {
        wchar_t path[MAX_PATH], label[MAX_PATH];
        char spec[MAX_PATH * 2];
        size_t used;
        int slot = (int)((*next - DX11_SC_BD_IMG0) / 16);
        wchar_t *dot;

        _snwprintf(path, MAX_PATH, L"%ls\\%ls", dir, names[i]);
        _snprintf(spec, sizeof(spec), "%s:", kind);
        used = strlen(spec);
        if (!WideCharToMultiByte(CP_UTF8, 0, path, -1, spec + used,
                                 (int)(sizeof(spec) - used), nullptr, nullptr)) {
            continue;                   /* a path we could not carry */
        }
        free(backdrop_menu_spec[slot]);
        backdrop_menu_spec[slot] = _strdup(spec);

        wcsncpy(label, names[i], MAX_PATH - 1);
        label[MAX_PATH - 1] = 0;
        dot = wcsrchr(label, L'.');
        if (dot) {
            *dot = 0;                   /* the name, not the file name */
        }
        AppendMenuW(menu, MF_STRING, *next, label);
        if (backdrop_menu_spec[slot]
            && !strcmp(backdrop_menu_spec[slot], backdrop.spec)) {
            CheckMenuItem(menu, *next, MF_BYCOMMAND | MF_CHECKED);
        }
        *next += 16;
    }
    if (n == 0) {
        wchar_t note[160];

        _snwprintf(note, 160, L"No images in the %ls folder", title);
        AppendMenuW(menu, MF_STRING | MF_GRAYED | MF_DISABLED, 0, note);
    }
    free(names);
}

/*
 * Whether RISC OS is painting the below tag in the key colour right now,
 * for the menu's hint: 1 yes, 0 no, -1 not a 32bpp mode, -2 no frame yet.
 * Sampled on a coarse grid from the guest's own bytes, as the Metal front
 * end samples its newest uploaded frame.
 */
static int backdrop_guest_state(void)
{
    Dx11FbView v;

    if (!fb.up || !dx11_glue_fb_view(&v) || !v.fb) {
        return -2;
    }
    if (v.bpp != 32) {
        return -1;
    }
    for (uint32_t y = 0; y < v.yres && y + v.yoffset < v.rows; y += 7) {
        const uint8_t *row = (const uint8_t *)v.fb
                           + (size_t)(y + v.yoffset) * v.pitch;

        for (uint32_t x = 0; x < v.xres; x += 7) {
            const uint8_t *px = row + (size_t)(x + v.xoffset) * 4;
            uint32_t rgb = v.pixo ? (px[0] | px[1] << 8 | px[2] << 16)
                                  : (px[2] | px[1] << 8 | px[0] << 16);

            if ((px[3] & 0xC0) == 0x80 && rgb == DX11_BACKDROP_KEY) {
                return 1;
            }
        }
    }
    return 0;
}

/* One scene item, ticked when it is the scene in force. */
static void backdrop_scene_item(HMENU menu, const wchar_t *label,
                                const char *spec, UINT id)
{
    AppendMenuW(menu, MF_STRING, id, label);
    if (!strcmp(spec, backdrop.spec)) {
        CheckMenuItem(menu, id, MF_BYCOMMAND | MF_CHECKED);
    }
}

/* Rebuilt each time the submenu opens, so the folder is read afresh. */
static void backdrop_build_menu(void)
{
    wchar_t dir[MAX_PATH], sub[MAX_PATH];
    HMENU tiles, pictures;
    UINT next = DX11_SC_BD_IMG0;

    if (!backdrop_menu) {
        return;
    }
    while (DeleteMenu(backdrop_menu, 0, MF_BYPOSITION)) {
        /* emptied from the top */
    }
    switch (backdrop_guest_state()) {
    case 0:
        AppendMenuW(backdrop_menu, MF_STRING | MF_GRAYED | MF_DISABLED, 0,
                    L"RISC OS is not drawing a backdrop to show through");
        AppendMenuW(backdrop_menu, MF_SEPARATOR, 0, nullptr);
        break;
    case -1:
        AppendMenuW(backdrop_menu, MF_STRING | MF_GRAYED | MF_DISABLED, 0,
                    L"Backdrops need a 16 million colour screen mode");
        AppendMenuW(backdrop_menu, MF_SEPARATOR, 0, nullptr);
        break;
    default:
        break;
    }
    backdrop_scene_item(backdrop_menu, L"Acorn", "acorn", DX11_SC_BD_ACORN);
    backdrop_scene_item(backdrop_menu, L"Acorn, Moving", "acorn-live",
                        DX11_SC_BD_LIVE);
    backdrop_scene_item(backdrop_menu, L"None", "none", DX11_SC_BD_NONE);
    AppendMenuW(backdrop_menu, MF_SEPARATOR, 0, nullptr);

    backdrop_folder(dir, MAX_PATH);
    tiles = CreatePopupMenu();
    _snwprintf(sub, MAX_PATH, L"%ls\\Tiles", dir);
    backdrop_list(tiles, sub, "tile", L"Tiles", &next);
    AppendMenuW(backdrop_menu, MF_POPUP, (UINT_PTR)tiles, L"Tiles");

    pictures = CreatePopupMenu();
    _snwprintf(sub, MAX_PATH, L"%ls\\Pictures", dir);
    backdrop_list(pictures, sub, "picture", L"Pictures", &next);
    AppendMenuW(backdrop_menu, MF_POPUP, (UINT_PTR)pictures, L"Pictures");

    AppendMenuW(backdrop_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(backdrop_menu, MF_STRING, DX11_SC_BD_OPEN,
                L"Open Backdrops Folder");
}

/*
 * A choice from the menu: apply it at once.  Returns false for anything
 * that is not ours, so the window procedure passes it on.
 */
static bool backdrop_command(UINT id)
{
    if (!backdrop.enabled) {
        return false;
    }
    switch (id) {
    case DX11_SC_BD_ACORN:
        backdrop_set_scene("acorn");
        return true;
    case DX11_SC_BD_LIVE:
        backdrop_set_scene("acorn-live");
        return true;
    case DX11_SC_BD_NONE:
        backdrop_set_scene("none");
        return true;
    case DX11_SC_BD_OPEN: {
        wchar_t dir[MAX_PATH], sub[MAX_PATH];

        /* The folder is the invitation: make it, with the two folders the
         * menu lists, rather than opening something that is not there. */
        backdrop_folder(dir, MAX_PATH);
        CreateDirectoryW(dir, nullptr);
        _snwprintf(sub, MAX_PATH, L"%ls\\Tiles", dir);
        CreateDirectoryW(sub, nullptr);
        _snwprintf(sub, MAX_PATH, L"%ls\\Pictures", dir);
        CreateDirectoryW(sub, nullptr);
        ShellExecuteW(nullptr, L"open", dir, nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }
    default:
        break;
    }
    if (id >= DX11_SC_BD_IMG0 && id < DX11_SC_BD_IMG0 + DX11_SC_BD_IMGS * 16
        && (id - DX11_SC_BD_IMG0) % 16 == 0) {
        char *spec = backdrop_menu_spec[(id - DX11_SC_BD_IMG0) / 16];

        if (spec) {
            backdrop_set_scene(spec);
            return true;
        }
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* The HostNet switch                                                   */

/*
 * One item in the window menu, ticked while HostNet is on.  The switch is
 * where HostNet's module sits on the share -- Modules or Modules\Disabled
 * (ui/dx11.c has the detail) -- so the item is there only when the module
 * is in one of the two, and a machine with nothing to switch shows none.
 *
 * Rebuilt each time the window menu opens.  Under it, greyed, a note
 * whenever what the menu says is not what RISC OS is running -- which the
 * device knows, because HostNet rings it fifty times a second.
 */
static void hostnet_build_menu(HMENU sm)
{
    int state = dx11_glue_hostnet_state();
    const wchar_t *note = nullptr;

    DeleteMenu(sm, DX11_SC_HOSTNET, MF_BYCOMMAND);
    DeleteMenu(sm, DX11_SC_HOSTNET_NOTE, MF_BYCOMMAND);
    if (state == DX11_HOSTNET_NONE) {
        return;
    }

    bool on = state & DX11_HOSTNET_ON;
    bool lit = state & DX11_HOSTNET_LIT;
    bool running = state & DX11_HOSTNET_RUNNING;

    AppendMenuW(sm, MF_STRING | (on ? MF_CHECKED : MF_UNCHECKED),
                DX11_SC_HOSTNET, L"HostNet");
    if (on && !running) {
        /* Dark only if the file was moved by hand rather than from this
         * menu; the launcher lights it at the next start. */
        note = lit ? L"On when RISC OS next starts"
                   : L"On when you quit and start again";
    } else if (!on && running) {
        note = L"Off when RISC OS next starts";
    }
    if (note) {
        AppendMenuW(sm, MF_STRING | MF_GRAYED | MF_DISABLED,
                    DX11_SC_HOSTNET_NOTE, note);
    }
}

static void hostnet_command(void)
{
    int state = dx11_glue_hostnet_state();
    bool on;
    char why[1024];

    if (state == DX11_HOSTNET_NONE) {
        return;                     /* moved away since the menu opened */
    }
    on = !(state & DX11_HOSTNET_ON);
    if (dx11_glue_hostnet_switch(on, why, sizeof(why)) == 0) {
        dx11_log("hostnet: switched %s", on ? "on" : "off");
        return;
    }
    dx11_log("hostnet: %s", why);

    wchar_t wwhy[1024];

    if (!MultiByteToWideChar(CP_UTF8, 0, why, -1, wwhy, 1024)) {
        wcscpy(wwhy, L"The module could not be moved.");
    }
    MessageBoxW(dx11.hwnd, wwhy, L"HostNet", MB_ICONWARNING | MB_OK);
}

/* Shaders: one source, one decode variant per format                  */

static const char SHADER_SRC[] = R"xxx(

struct Params {
    uint4 dim;     /* xres, yres, pitch(bytes), bpp */
    uint4 misc;    /* xoffset(px), yoffset(rows), pixo, unused */
    uint4 post;    /* client w, client h, scaling, scanlines */
    uint4 bd;      /* backdrop: key 0x00BBGGRR, time ms, icon bar px, mode */
    uint4 bx;      /* tile scale x1000, direct decode, viewport origin x/y */
};

struct VSOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOut vs_main(uint id : SV_VertexID)
{
    /* one big triangle covering the target; uv happens to be the same
     * (0..2) coordinates the position is built from, so the interpolated
     * uv runs 0..1 across the visible area with y=0 at the top */
    VSOut o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = t;
    return o;
}

/* The pointer sprite's quad: one triangle covering the NDC rectangle
 * R = {x0, y0, x1, y1}, vertices overshooting to 2x the rectangle's
 * span so no pixel of the rectangle lands on the hypotenuse (a
 * corner-exact triangle loses its lower right half to the top-left
 * fill rule).  uv runs 0..1 across the rectangle; the overhang
 * samples past 1 and the fragment discards it. */
cbuffer rect : register(b1) { float4 R; }

VSOut vs_rect(uint id : SV_VertexID)
{
    VSOut o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.pos = float4(R.xy + t * (R.zw - R.xy), 0, 1);
    o.uv = t;
    return o;
}

#ifdef DECODE

/* The raw guest bytes as one flat store indexed by byte address --
 * the Metal read's twin.  A Texture2D tops out at 16384 texels wide,
 * which a 3840-wide 32 bpp mode's 15360-byte pitch sits just inside
 * of but anything wider overflows; a ByteAddressBuffer has no such
 * ceiling, and the pitch is arbitrary.  Loads are uint-granular, so
 * each bpp case extracts its bytes from aligned words. */
ByteAddressBuffer  raw : register(t0);
Texture2D<float4> pal : register(t1);

cbuffer params : register(b0) { Params P; }

uint fb_word(uint row, uint byte_off)
{
    return raw.Load(row * P.dim.z + (byte_off & ~3u));
}

uint fb_byte(uint row, uint byte_off)
{
    return (fb_word(row, byte_off) >> ((byte_off & 3u) * 8)) & 0xff;
}

float4 ps_main(VSOut v) : SV_Target
{
    uint x = (uint)v.pos.x - (P.bx.y ? P.bx.z : 0u);
    uint y = (uint)v.pos.y - (P.bx.y ? P.bx.w : 0u);

    /* visible pixel -> buffer coordinates, pan included */
    uint bx = x + P.misc.x;
    uint by = y + P.misc.y;

    uint r = 0, g = 0, b = 0;   /* palettised returns early; fxc still
                                 * compiles the tail return and rejects
                                 * uninitialised reads (X4000) */
#if BPP == 32
    uint w = fb_word(by, bx * 4);          /* aligned by construction */
    r = w & 0xff;
    g = (w >> 8) & 0xff;
    b = (w >> 16) & 0xff;
    if (P.misc.z == 0) { uint t = r; r = b; b = t; }   /* BGR order */

    /* The transfer byte's layer tag, bits 7-6: 10 is below, and a below
     * pixel in the backdrop key colour is a hole the layer beneath shows
     * through -- transparent, premultiplied, so the scale pass's filter
     * blends the edge the way it blends everything else. */
    if (P.bd.w != 0 && ((w >> 24) & 0xC0) == 0x80
        && (r | (g << 8) | (b << 16)) == P.bd.x) {
        return float4(0, 0, 0, 0);
    }
#elif BPP == 24
    /* three bytes from a possibly unaligned offset; the per-byte
     * helper loads its own aligned word, and the compiler merges the
     * loads that land in the same word */
    uint o = bx * 3;
    r = fb_byte(by, o);
    g = fb_byte(by, o + 1);
    b = fb_byte(by, o + 2);
#elif BPP == 16
    uint w = fb_word(by, bx * 2);          /* two pixels per word */
    uint sh = (bx & 1u) * 16;              /* odd pixel is the high half */
    w >>= sh;
    r = ((w >> 11) & 31) * 255 / 31;
    g = ((w >>  5) & 63) * 255 / 63;
    b = ((w      ) & 31) * 255 / 31;
#else
    /* palettised: 8 bpp, or sub-byte 1/2/4 with LSB-first packing */
    uint bpp = P.dim.w;
    uint byte = fb_byte(by, bx * bpp / 8);
    uint idx = (byte >> ((bx * bpp) & 7)) & ((1u << bpp) - 1);
    float4 c = pal.Load(int3(idx, 0, 0));
    return float4(c.rgb, 1);
#endif
    return float4(r / 255.0, g / 255.0, b / 255.0, 1);
}

#else /* the scale pass: decoded surface in the fitted viewport */

Texture2D<float4> src : register(t0);
Texture2D<float4> bgimg : register(t1);      /* backdrop image, if any */
SamplerState lin : register(s0);
SamplerState rep : register(s1);             /* wrapping, for tiles */

cbuffer params : register(b0) { Params P; }

/* The Acorn mark (design/art/acorn.svg) as a signed distance, in the
 * SVG's own units about its centre, y down, positive inside.  The mark is
 * the union of the cap, a quadratic dome, and the nut, a cubic egg, grown
 * by the half-width of the outline stroke and clipped to the SVG's
 * 34-unit view box -- which is why the watermark the pinboard draws has a
 * flat top and a flat bottom.  Distances to the curved sides are
 * horizontal offsets corrected by the curve's slope.
 *
 * Ported from the Metal front end (ui/metal.m); the maths is the same
 * scene, so the two displays draw the same acorn. */
static float acorn_distance(float2 q)
{
    const float grow = 0.8;
    float ax = abs(q.x);

    /* Nothing of the mark reaches past 16 units across or 17 down, so a
     * pixel a unit clear of that box is plainly outside: say so, and skip
     * the curve solve below, which is most of the scene's cost. */
    float outside = max(ax - 16.0, abs(q.y) - 17.0);
    if (outside > 1.0) {
        return -outside;
    }

    /* cap: right side (0,-20) Q (16,-20) (15,-7): x = 32t - 17t^2, y = -20 + 13t^2 */
    float cy = clamp(q.y, -20.0, -7.0);
    float ct = sqrt((cy + 20.0) / 13.0);
    float cxb = 32.0 * ct - 17.0 * ct * ct;
    float ck = (32.0 - 34.0 * ct) / max(26.0 * ct, 1e-3);
    float cap = min((cxb - ax) / sqrt(1.0 + ck * ck), -7.0 - q.y);

    /* nut: right side (0,18) C (9,18) (15,7) (13,-7); y falls as t rises */
    float ny = clamp(q.y, -7.0, 18.0);
    float lo = 0.0, hi = 1.0;
    for (int i = 0; i < 18; i++) {
        float tt = 0.5 * (lo + hi), uu = 1.0 - tt;
        float by = uu * uu * uu * 18.0 + 3.0 * uu * uu * tt * 18.0
                 + 3.0 * uu * tt * tt * 7.0 - tt * tt * tt * 7.0;
        if (by > ny) { lo = tt; } else { hi = tt; }
    }
    float t = 0.5 * (lo + hi), u = 1.0 - t;
    float nxb = 3.0 * u * u * t * 9.0 + 3.0 * u * t * t * 15.0 + t * t * t * 13.0;
    float ndx = 3.0 * (u * u * 9.0 + 2.0 * u * t * 6.0 - t * t * 2.0);
    float ndy = 3.0 * (2.0 * u * t * -11.0 - t * t * 14.0);
    float nk = ndx / min(ndy, -1e-3);
    float nut = min(min((nxb - ax) / sqrt(1.0 + nk * nk), 18.0 - q.y), q.y + 7.0);

    return min(max(cap, nut) + grow, 17.0 - abs(q.y));
}

static float3 backdrop_scene(float2 px, float2 outPx, float2 srcPx)
{
    const float3 ground = float3(183.0, 192.0, 180.0) / 255.0;   /* #B7C0B4 */
    const float3 ghost  = float3(173.0, 183.0, 168.0) / 255.0;   /* #ADB7A8 */
    /* Fitted pixels per guest pixel after rounding to whole pixels. */
    float2 k = outPx / srcPx;
    /* 220 guest px for the SVG's 34 units, centred above the icon bar,
     * exactly where *Backdrop -Centre put the watermark sprite; the
     * centre follows the stretch, the mark keeps its shape */
    const float unitPx = 220.0 / 34.0;
    float2 centre = float2(srcPx.x * 0.5, (srcPx.y - float(P.bd.z)) * 0.5) * k;
    float d = acorn_distance((px - centre) / (unitPx * k.y));
    float cover = clamp(d * unitPx * k.y + 0.5, 0.0, 1.0);
    float3 c = lerp(ground, ghost, cover);

    if (P.bd.w == 2) {
        /* acorn-live: two soft lights drifting over the ground, one cool
         * and one warm, on a half-hour loop so the float time never loses
         * precision; and a faint vignette */
        float tau = 6.2831853 * float(P.bd.y) / 1800000.0;
        float2 uv = px / outPx;
        float aspect = outPx.x / outPx.y;
        float2 l1 = float2(0.5 + 0.34 * sin(7.0 * tau), 0.42 + 0.22 * sin(5.0 * tau + 1.3));
        float2 l2 = float2(0.5 + 0.34 * sin(11.0 * tau + 2.1), 0.58 + 0.22 * cos(9.0 * tau));
        float2 d1 = (uv - l1) * float2(aspect, 1.0);
        float2 d2 = (uv - l2) * float2(aspect, 1.0);
        c += 0.075 * exp(-dot(d1, d1) * 3.5) * float3(1.0, 1.0, 0.96);
        c += 0.05 * exp(-dot(d2, d2) * 4.5) * float3(0.95, 0.72, 0.42);
        float2 v = (uv - 0.5) * float2(aspect, 1.0);
        c *= 1.0 - 0.07 * dot(v, v);
        /* gradients this gentle band in 8 bits: dither them by less than
         * a level, with interleaved gradient noise */
        float n = frac(52.9829189 * frac(dot(px, float2(0.06711056, 0.00583715))));
        c += (n - 0.5) / 255.0;
    }
    return c;
}

float4 ps_main(VSOut v) : SV_Target
{
    float2 px = v.pos.xy - float2(P.bx.zw);
    float2 outPx = float2(P.post.xy);         /* viewport size */
    float2 srcPx = float2(P.dim.xy);          /* decoded size */
    float2 st = px / outPx * srcPx;     /* source-pixel coords */
#if SCALING == 1
    /* Sharp bilinear: within each source texel the bilinear transition
     * is narrowed to a 1/ratio-wide band at the texel edge, so at 1:1
     * the image passes through untouched and at 2x+ it is crisp with
     * just enough filtering to avoid hard staircases. */
    float2 ratio = max(outPx / srcPx, 1.0);
    float2 halfw = 0.5 - 0.5 / ratio;         /* half the band width */
    float2 i = floor(st);
    float2 f = st - i - 0.5;                  /* -0.5..0.5 in-texel */
    st = i + 0.5 + clamp(f, -halfw, halfw);
#elif SCALING == 2
    st = floor(st) + 0.5;                     /* nearest */
#endif
    /* Native presentation must not mix neighbouring texels. */
    float4 c = all(P.post.xy == P.dim.xy)
        ? src.Load(int3(int2(px), 0)) : src.Sample(lin, st / srcPx);
#if SCANLINES
    /* CRT flavour, only when magnified enough for a line to be two */
    if (P.post.w && outPx.y >= srcPx.y * 1.99) {
        if ((uint(px.y) & 1)) {
            c.rgb *= 0.8;
        }
    }
#endif
    if (P.bd.w == 0) {
        /* Packed 32-bit rows are sampled without a separate decode draw.
         * The transfer byte is not alpha when the backdrop is disabled. */
        return float4(P.misc.w && !P.misc.z ? c.bgr : c.rgb, 1);
    }

    float3 bg;
    if (P.bd.w >= 3) {
        float iw, ih;
        bgimg.GetDimensions(iw, ih);
        float2 isz = float2(iw, ih);
        if (P.bd.w == 4) {
            /* tile: from the top left, each image pixel covering an
             * output pixel (half of one for an @2x tile) -- repeated by
             * the sampler, so the seams filter like the rest */
            float2 uv = px / (isz * float(P.bx.x) / 1000.0);
            bg = bgimg.Sample(rep, uv).rgb;
        } else {
            /* picture: fill the view, centred, cropping the overhang */
            float s = max(outPx.x / isz.x, outPx.y / isz.y);
            float2 uv = (px - 0.5 * outPx) / (s * isz) + 0.5;
            bg = bgimg.Sample(lin, uv).rgb;
        }
    } else {
        bg = backdrop_scene(px, outPx, srcPx);
    }
    /* The decoded texel is premultiplied, so this is "over": where the
     * guest tagged a hole its alpha is 0 and the layer shows whole, and
     * at a filtered edge it shows in proportion. */
    return float4(c.rgb + bg * (1.0 - c.a), 1);
}

#endif

#ifdef POINTER

/* The guest's pointer sprite.  The words are little-endian
 * 0xAARRGGBB, so in memory the bytes run B,G,R,A -- exactly what
 * DXGI_FORMAT_B8G8R8A8_UNORM describes, and the format does the
 * channel ordering for us.  So this is a float4 read returning the
 * colour already in 0..1 and already channel-correct: no swizzle
 * (that is the Metal twin's job, because it reads raw bytes) and no
 * divide.  Declaring the texture uint4 against a UNORM view is a
 * type mismatch the runtime answers with undefined data, which is
 * what once drew the sprite as garbage.  The triangle's overhang
 * past uv 1 is dropped here, and the blend is straight alpha so the
 * ROM's anti-fringe fill (transparent pixels carrying the
 * neighbouring colour at alpha 0) behaves exactly as it does
 * against the firmware's compositor. */
Texture2D<float4> img : register(t0);

cbuffer ptrdim : register(b1) { uint2 dim; }

float4 ps_pointer(VSOut v) : SV_Target
{
    if (v.uv.x > 1.0f || v.uv.y > 1.0f) {
        discard;
    }
    uint2 t = min((uint2)(v.uv * (float2)dim), (uint2)dim - 1u);
    return img.Load(int3(t, 0));
}

#endif
)xxx";

static ID3D11PixelShader *compile_ps(const char *target,
                                     const char **defines /* name,value pairs */,
                                     size_t npairs)
{
    D3D_SHADER_MACRO macros[8] = {};
    size_t n = 0;
    for (size_t i = 0; i + 1 < 2 * npairs && n + 1 < 7; i += 2) {
        macros[n].Name = defines[i];
        macros[n].Definition = defines[i + 1];
        n++;
    }

    ID3DBlob *code = nullptr, *errs = nullptr;
    HRESULT hr = D3DCompile(SHADER_SRC, strlen(SHADER_SRC), nullptr, macros,
                            nullptr, "ps_main", target, 0, 0, &code, &errs);
    if (FAILED(hr)) {
        dx11_log("ps compile failed: %#x", (unsigned)hr);
        if (errs) {
            dx11_log("ps compile: %s", (const char *)errs->GetBufferPointer());
            errs->Release();
        }
        return nullptr;
    }
    ID3D11PixelShader *ps = nullptr;
    hr = dx11.device->CreatePixelShader(code->GetBufferPointer(),
                                        code->GetBufferSize(), nullptr, &ps);
    code->Release();
    if (FAILED(hr)) {
        dx11_log("CreatePixelShader failed: %#x", (unsigned)hr);
    }
    return ps;
}

static ID3D11PixelShader *compile_ps_entry(const char *target,
                                           const char **defines,
                                           size_t npairs, const char *entry);
static ID3D11VertexShader *compile_vs_entry(const char *entry);

static ID3D11VertexShader *compile_vs(void)
{
    ID3DBlob *code = nullptr, *errs = nullptr;
    HRESULT hr = D3DCompile(SHADER_SRC, strlen(SHADER_SRC), nullptr, nullptr,
                            nullptr, "vs_main", "vs_4_0", 0, 0, &code, &errs);
    if (FAILED(hr)) {
        dx11_log("vs compile failed: %#x", (unsigned)hr);
        if (errs) {
            dx11_log("vs compile: %s", (const char *)errs->GetBufferPointer());
            errs->Release();
        }
        return nullptr;
    }
    ID3D11VertexShader *vs = nullptr;
    hr = dx11.device->CreateVertexShader(code->GetBufferPointer(),
                                         code->GetBufferSize(), nullptr, &vs);
    code->Release();
    if (FAILED(hr)) {
        dx11_log("CreateVertexShader failed: %#x", (unsigned)hr);
    }
    return vs;
}


/* Entry-point variants for the pointer pass, which lives in the same
 * shader source behind POINTER. */
static ID3D11PixelShader *compile_ps_entry(const char *target,
                                           const char **defines,
                                           size_t npairs, const char *entry)
{
    D3D_SHADER_MACRO macros[8] = {};
    size_t n = 0;
    for (size_t i = 0; i + 1 < 2 * npairs && n + 1 < 7; i += 2) {
        macros[n].Name = defines[i];
        macros[n].Definition = defines[i + 1];
        n++;
    }
    ID3DBlob *code = nullptr, *errs = nullptr;
    HRESULT hr = D3DCompile(SHADER_SRC, strlen(SHADER_SRC), nullptr, macros,
                            nullptr, entry, target, 0, 0, &code, &errs);
    if (FAILED(hr)) {
        dx11_log("%s compile failed: %#x", entry, (unsigned)hr);
        if (errs) {
            dx11_log("%s compile: %s", entry,
                     (const char *)errs->GetBufferPointer());
            errs->Release();
        }
        return nullptr;
    }
    ID3D11PixelShader *ps = nullptr;
    hr = dx11.device->CreatePixelShader(code->GetBufferPointer(),
                                        code->GetBufferSize(), nullptr, &ps);
    code->Release();
    if (FAILED(hr)) {
        dx11_log("CreatePixelShader %s failed: %#x", entry, (unsigned)hr);
    }
    return ps;
}

static ID3D11VertexShader *compile_vs_entry(const char *entry)
{
    ID3DBlob *code = nullptr, *errs = nullptr;
    HRESULT hr = D3DCompile(SHADER_SRC, strlen(SHADER_SRC), nullptr, nullptr,
                            nullptr, entry, "vs_4_0", 0, 0, &code, &errs);
    if (FAILED(hr)) {
        dx11_log("%s compile failed: %#x", entry, (unsigned)hr);
        if (errs) {
            dx11_log("%s compile: %s", entry,
                     (const char *)errs->GetBufferPointer());
            errs->Release();
        }
        return nullptr;
    }
    ID3D11VertexShader *vs = nullptr;
    hr = dx11.device->CreateVertexShader(code->GetBufferPointer(),
                                         code->GetBufferSize(), nullptr, &vs);
    code->Release();
    if (FAILED(hr)) {
        dx11_log("CreateVertexShader %s failed: %#x", entry, (unsigned)hr);
    }
    return vs;
}

/* The pointer pass: shaders, the sprite texture, its constant buffers
 * and the straight-alpha blend state.  None of it depends on the
 * guest's mode, so it is built once at start-up. */
static bool ptr_build(void)
{
    const char *pdef[] = { "POINTER", "1" };

    ptr.vs = compile_vs_entry("vs_rect");
    ptr.ps = compile_ps_entry("ps_4_0", pdef, 1, "ps_pointer");
    if (!ptr.vs || !ptr.ps) {
        return false;
    }

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = DX11_CURSOR_TEXELS;
    td.Height = DX11_CURSOR_TEXELS;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;    /* the words are BGRA */
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = dx11.device->CreateTexture2D(&td, nullptr, &ptr.image);
    if (FAILED(hr)) {
        dx11_log("pointer texture failed: %#x", (unsigned)hr);
        return false;
    }
    hr = dx11.device->CreateShaderResourceView(ptr.image, nullptr,
                                               &ptr.image_srv);
    if (FAILED(hr)) {
        dx11_log("pointer SRV failed: %#x", (unsigned)hr);
        return false;
    }

    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = 0;
    bd.ByteWidth = 16;                     /* float4 / uint2+pad */
    hr = dx11.device->CreateBuffer(&bd, nullptr, &ptr.rect_cbuf);
    if (FAILED(hr)) {
        dx11_log("pointer rect cbuf failed: %#x", (unsigned)hr);
        return false;
    }
    hr = dx11.device->CreateBuffer(&bd, nullptr, &ptr.dim_cbuf);
    if (FAILED(hr)) {
        dx11_log("pointer dim cbuf failed: %#x", (unsigned)hr);
        return false;
    }

    D3D11_BLEND_DESC bld = {};
    bld.RenderTarget[0].BlendEnable = TRUE;
    bld.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bld.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bld.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = dx11.device->CreateBlendState(&bld, &ptr.blend);
    if (FAILED(hr)) {
        dx11_log("pointer blend state failed: %#x", (unsigned)hr);
        return false;
    }

    ptr.up = true;
    return true;
}

static void ptr_release(void)
{
    if (ptr.vs) ptr.vs->Release();
    if (ptr.ps) ptr.ps->Release();
    if (ptr.image_srv) ptr.image_srv->Release();
    if (ptr.image) ptr.image->Release();
    if (ptr.rect_cbuf) ptr.rect_cbuf->Release();
    if (ptr.dim_cbuf) ptr.dim_cbuf->Release();
    if (ptr.blend) ptr.blend->Release();
    memset(&ptr, 0, sizeof(ptr));
}
/* ------------------------------------------------------------------ */
/* The per-mode pipeline                                               */

static void fb_release_pipeline(void)
{
    for (unsigned i = 0; i < 2; i++) {
        if (fb.raw_srv[i]) fb.raw_srv[i]->Release();
        if (fb.raw[i]) fb.raw[i]->Release();
        fb.raw_srv[i] = nullptr;
        fb.raw[i] = nullptr;
    }
    if (fb.pal_srv) fb.pal_srv->Release();
    if (fb.palette) fb.palette->Release();
    if (fb.dec_srv) fb.dec_srv->Release();
    if (fb.fit_mips) fb.fit_mips->Release();
    if (fb.move_temp) fb.move_temp->Release();
    fb.fit_mips = nullptr;
    fb.fit_levels = 0;
    fb.move_temp = nullptr;
    fb.no_moves = false;
    if (fb.dec_rtv) fb.dec_rtv->Release();
    if (fb.decoded) fb.decoded->Release();
    free(fb.shadow);
    fb.shadow = nullptr;
    fb.packed = fb.shadow_valid = fb.mips_ready = false;
    if (fb.ps) fb.ps->Release();
    fb.raw_cur = 0;
    fb.have_good = false;
    fb.pal_srv = nullptr;
    fb.palette = nullptr;
    fb.dec_srv = nullptr;
    fb.dec_rtv = nullptr;
    fb.decoded = nullptr;
    fb.ps = nullptr;
    fb.up = false;
    memset(fb.pal_cache, 0xaa, sizeof(fb.pal_cache)); /* force re-upload */
}

/* The decoder set: RISC OS only ever asks for 8 and 32 bpp, the rest are
 * the same source with different constants and cost nothing to keep. All
 * variants are compiled up front, so a broken decoder is a start-up log
 * line rather than a blank screen on the first mode change. */
static const uint32_t FB_BPPS[] = { 32, 8, 16, 24, 4, 2, 1 };
static ID3D11PixelShader *fb_ps_all[7];

static bool fb_compile_shaders(void)
{
    char bppval[16];
    const char *defines[] = { "DECODE", "1", "BPP", bppval };
    const char *sdef[] = { "SCALING", nullptr, "SCANLINES", nullptr };
    char scal[8], scan[8];
    size_t ok = 0;

    snprintf(scal, sizeof(scal), "%d", video_opts.scaling);
    snprintf(scan, sizeof(scan), "%d", video_opts.scanlines ? 1 : 0);
    sdef[1] = scal;
    sdef[3] = scan;

    fb.vs = compile_vs();
    fb.scale_ps = compile_ps("ps_4_0", sdef, 2);
    if (!fb.vs || !fb.scale_ps) {
        return false;                   /* nothing works without these */
    }
    /*
     * Compile every variant, not just up to the first failure: a later
     * mode must find its decoder either present or logged-absent, never
     * a half-filled table behind an early return.
     */
    for (size_t i = 0; i < sizeof(FB_BPPS) / sizeof(FB_BPPS[0]); i++) {
        snprintf(bppval, sizeof(bppval), "%u", FB_BPPS[i]);
        fb_ps_all[i] = compile_ps("ps_4_0", defines, 2);
        if (fb_ps_all[i]) {
            ok++;
        } else {
            dx11_log("decoder for %u bpp failed to compile", FB_BPPS[i]);
        }
    }
    dx11_log("%zu of %zu decoders compiled", ok,
             sizeof(FB_BPPS) / sizeof(FB_BPPS[0]));
    return ok > 0;
}

static bool fb_damage_gate(void);

static bool fb_build_pipeline(const Dx11FbView *v)
{
    HRESULT hr;

    fb_release_pipeline();

    /* shaders first: the decoders are picked from the pre-compiled set
     * below, which must exist before anything references them */
    if (!fb.vs && !fb_compile_shaders()) {
        return false;
    }

    /* raw guest bytes: one flat buffer indexed by byte address, the
     * Metal read's twin.  A Texture2D topped out at 16384 texels wide
     * (a 3840-wide 32 bpp pitch sits just inside, anything wider
     * overflows) and forced a row-pitched upload; the buffer takes
     * any pitch and uploads as one memcpy. */
    {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = ((v->pitch * v->rows) + 3u) & ~3u;  /* words */
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
        sd.Format = DXGI_FORMAT_R32_TYPELESS;
        sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
        sd.BufferEx.FirstElement = 0;
        sd.BufferEx.NumElements = bd.ByteWidth / 4;
        sd.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
        for (unsigned i = 0; i < 2; i++) {
            hr = dx11.device->CreateBuffer(&bd, nullptr, &fb.raw[i]);
            if (FAILED(hr)) {
                dx11_log("raw buffer %u %ux%u failed: %#x", i, v->pitch,
                         v->rows, (unsigned)hr);
                fb_release_pipeline();
                return false;
            }
            hr = dx11.device->CreateShaderResourceView(fb.raw[i], &sd,
                                                       &fb.raw_srv[i]);
            if (FAILED(hr)) {
                dx11_log("raw SRV %u failed: %#x", i, (unsigned)hr);
                fb_release_pipeline();
                return false;
            }
        }
        fb.raw_cur = 0;
        fb.have_good = false;
    }

    /* the palette at the VideoCore RAM base: 0x00BBGGRR words, which as
     * little-endian bytes are R,G,B,x — an RGBA8 texture straight copy */
    D3D11_TEXTURE2D_DESC pd = {};
    pd.Width = 256;
    pd.Height = 1;
    pd.MipLevels = 1;
    pd.ArraySize = 1;
    pd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    pd.SampleDesc.Count = 1;
    pd.Usage = D3D11_USAGE_DYNAMIC;
    pd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    pd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = dx11.device->CreateTexture2D(&pd, nullptr, &fb.palette);
    if (FAILED(hr)) {
        dx11_log("palette texture failed: %#x", (unsigned)hr);
        fb_release_pipeline();
        return false;
    }
    hr = dx11.device->CreateShaderResourceView(fb.palette, nullptr, &fb.pal_srv);
    if (FAILED(hr)) {
        dx11_log("palette SRV failed: %#x", (unsigned)hr);
        fb_release_pipeline();
        return false;
    }

    /* the decoded, linear-RGB surface the decoders render into */
    D3D11_TEXTURE2D_DESC dd = {};
    dd.Width = v->xres;
    dd.Height = v->yres;
    dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    dd.SampleDesc.Count = 1;
    /* Some adapters cannot populate the mip chain. Allocate only
     * level zero in that case, so the scaler never samples blank levels. */
    UINT support = 0;
    fb.auto_mips = SUCCEEDED(dx11.device->CheckFormatSupport(dd.Format, &support))
                   && (support & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN);
    dd.MipLevels = fb.auto_mips ? 0 : 1;
    dd.Usage = D3D11_USAGE_DEFAULT;
    dd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    dd.MiscFlags = fb.auto_mips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
    hr = dx11.device->CreateTexture2D(&dd, nullptr, &fb.decoded);
    if (FAILED(hr)) {
        dx11_log("decoded texture %ux%u failed: %#x", v->xres, v->yres, (unsigned)hr);
        fb_release_pipeline();
        return false;
    }
    hr = dx11.device->CreateRenderTargetView(fb.decoded, nullptr, &fb.dec_rtv);
    if (FAILED(hr)) {
        dx11_log("decoded RTV failed: %#x", (unsigned)hr);
        fb_release_pipeline();
        return false;
    }
    hr = dx11.device->CreateShaderResourceView(fb.decoded, nullptr, &fb.dec_srv);
    if (FAILED(hr)) {
        dx11_log("decoded SRV failed: %#x", (unsigned)hr);
        fb_release_pipeline();
        return false;
    }

    if (v->bpp == 32 && fb_damage_gate()) {
        /* Allocation is optional. Keep the raw path as the fallback. */
        fb.shadow = (uint8_t *)malloc((size_t)v->xres * 4 * v->yres);
    }

    /* the decoder for this mode */
    size_t i;
    for (i = 0; i < sizeof(FB_BPPS) / sizeof(FB_BPPS[0]); i++) {
        if (FB_BPPS[i] == v->bpp) {
            break;
        }
    }
    if (i == sizeof(FB_BPPS) / sizeof(FB_BPPS[0])) {
        dx11_log("no decoder for bpp=%u", v->bpp);
        fb_release_pipeline();
        return false;
    }
    if (!fb_ps_all[i]) {
        dx11_log("decoder for bpp=%u did not compile (see log)", v->bpp);
        fb_release_pipeline();
        return false;                   /* logged clear-screen, never a call */
    }
    fb.ps = fb_ps_all[i];
    fb.ps->AddRef();             /* released by fb_release_pipeline */

    /* constant buffer: dim/misc per config; the post-transform half
     * (client size and the scaling options) is refreshed every frame in
     * dx11_render_frame, because the client size moves with resizes */
    Dx11Params cb = {
        { v->xres, v->yres, v->pitch, v->bpp },
        { v->xoffset, v->yoffset, v->pixo, 0 },
        { 0, 0, (uint32_t)video_opts.scaling, video_opts.scanlines ? 1u : 0u },
        { 0, 0, 0, 0 },
        { 0, 0, 0, 0 },
    };
    backdrop_params(&cb);
    if (fb.cbuf) {
        dx11.context->UpdateSubresource(fb.cbuf, 0, nullptr, &cb, 0, 0);
    } else {
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(cb);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        hr = dx11.device->CreateBuffer(&bd, nullptr, &fb.cbuf);
        if (FAILED(hr)) {
            dx11_log("constant buffer failed: %#x", (unsigned)hr);
            fb_release_pipeline();
            return false;
        }
        dx11.context->UpdateSubresource(fb.cbuf, 0, nullptr, &cb, 0, 0);
    }

    if (fb.linear) {
        /* sampler kept across modes */
    } else {
        D3D11_SAMPLER_DESC sd = {};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        hr = dx11.device->CreateSamplerState(&sd, &fb.linear);
        if (FAILED(hr)) {
            dx11_log("sampler failed: %#x", (unsigned)hr);
            fb_release_pipeline();
            return false;
        }
        /* The same filtering, wrapping: a backdrop tile repeats from the
         * top left, and its seams should filter like everything else. */
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        hr = dx11.device->CreateSamplerState(&sd, &fb.wrap);
        if (FAILED(hr)) {
            dx11_log("wrap sampler failed: %#x", (unsigned)hr);
            fb_release_pipeline();
            return false;
        }
    }

    fb.generation = v->generation;
    fb.bpp = v->bpp;
    fb.xres = v->xres;
    fb.yres = v->yres;
    fb.pitch = v->pitch;
    fb.rows = v->rows;
    fb.up = true;
    dx11_log("pipeline built: gen %u, %ux%u, pitch %u, bpp %u, pan %u,%u, "
             "base 0x%llx",
             v->generation, v->xres, v->yres, v->pitch, v->bpp,
             v->xoffset, v->yoffset, (unsigned long long)v->gbase);
    return true;
}

/* The generation a failed build was tried against, so a failure is not
 * retried every frame (three texture allocations at 60 Hz for as long as
 * the mode lasts); a new mode clears it. */
static uint32_t fb_failed_generation;
static bool fb_failed;


/* One frame of the guest's screen.  Returns false if there is nothing to
 * show yet (clear instead). */
static uint32_t frame_count;

static uint32_t fb_uploads;          /* frames copied */
static uint32_t fb_skipped;          /* frames the copy was skipped */
static uint32_t fb_dropped;          /* copies dropped, guest drew during */
static bool fb_seen_damage;          /* the blitter has ever reported */
static uint64_t fb_copy_us;          /* time actually spent copying */
static uint64_t gpu_moved_bytes, host_upload_bytes;
static uint32_t gpu_moves;

/* Drop hints instead of delaying either thread. Addresses are just keys:
 * earlier moves, reused RAM and a mode change are all harmless because we
 * verify every pixel against the previous texture's CPU shadow. */
struct MoveHint {
    uintptr_t src, dst;
    unsigned bytes, rows, pitch;
};
static SRWLOCK move_lock = SRWLOCK_INIT;
static MoveHint latest_move;

extern "C" void dx11_note_copy(uintptr_t src, uintptr_t dst, unsigned width,
                                unsigned rows, unsigned pitch)
{
    if (TryAcquireSRWLockExclusive(&move_lock)) {
        latest_move = {src, dst, width, rows, pitch};
        ReleaseSRWLockExclusive(&move_lock);
    }
}

struct ScreenMove {
    unsigned sx, sy, x, y, w, h;
};

static bool fb_find_move(const Dx11FbView *v, const uint8_t *base,
                         unsigned l, unsigned t, unsigned r, unsigned b,
                         ScreenMove &m)
{
    if (!fb.shadow_valid || fb.no_moves ||
        (uint64_t)(r - l) * (b - t) < 32768 ||
        !TryAcquireSRWLockExclusive(&move_lock)) {
        return false;
    }
    MoveHint h = latest_move;
    latest_move = {};
    ReleaseSRWLockExclusive(&move_lock);
    const uintptr_t start = (uintptr_t)base;
    if (!h.bytes || !h.rows || h.pitch != v->pitch || h.bytes % 4 ||
        h.src < start || h.dst < start) {
        return false;
    }
    auto locate = [&](uintptr_t addr, unsigned &x, unsigned &y) {
        uintptr_t offset = addr - start;
        uintptr_t col = offset % h.pitch;
        if (offset / h.pitch >= v->yres || col % 4 ||
            col + h.bytes > (size_t)v->xres * 4) return false;
        x = (unsigned)(col / 4);
        y = (unsigned)(offset / h.pitch);
        return h.rows <= v->yres - y;
    };
    if (!locate(h.src, m.sx, m.sy) || !locate(h.dst, m.x, m.y)) return false;
    unsigned endx = m.x + h.bytes / 4;
    unsigned endy = m.y + h.rows;
    if (endx > r) endx = r;
    if (endy > b) endy = b;
    if (l > m.x) { m.sx += l - m.x; m.x = l; }
    if (t > m.y) { m.sy += t - m.y; m.y = t; }
    if (endx <= m.x || endy <= m.y) return false;
    m.w = endx - m.x;
    m.h = endy - m.y;
    if ((uint64_t)m.w * m.h < 32768) return false;

    /* A second DMA, an ARM store or a masked sprite can change the moved
     * area before presentation. Fall back without touching the shadow. */
    size_t row = (size_t)v->xres * 4;
    for (unsigned i = 0; i < m.h; ++i) {
        if (memcmp(fb.shadow + (m.sy + i) * row + m.sx * 4,
                   base + (size_t)(m.y + i) * h.pitch + m.x * 4, m.w * 4)) {
            return false;
        }
    }
    if (!fb.move_temp) {
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = v->xres;
        td.Height = v->yres;
        td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.Usage = D3D11_USAGE_DEFAULT;
        if (FAILED(dx11.device->CreateTexture2D(&td, nullptr, &fb.move_temp))) {
            fb.no_moves = true;
            return false;
        }
    }
    /* Mirror exactly what the GPU will do, even if guest RAM changes
     * between verification and capture. Do not reread the moved pixels. */
    for (unsigned i = 0; i < m.h; ++i) {
        unsigned j = m.y > m.sy ? m.h - 1 - i : i;
        memmove(fb.shadow + (m.y + j) * row + m.x * 4,
                fb.shadow + (m.sy + j) * row + m.sx * 4, m.w * 4);
    }
    return true;
}

/*
 * How long the copy may be deferred while waiting for the guest to stop
 * drawing.  Bounded for two reasons, both the Metal twin's: continuous
 * drawing -- a drag, a scroll -- never settles and still has to animate,
 * and text and lines are plotted straight to memory without passing
 * through the blitter, so nothing raises the flag for them.
 */
#define FB_SETTLE_MAX 4              /* frames */

/*
 * A switch for measuring.  With DX11_NO_DAMAGE set the screen is copied
 * every presented frame the way it was before, so the two behaviours can
 * be compared inside one binary instead of across two builds.
 */
static bool fb_damage_gate(void)
{
    static int on = -1;

    if (on < 0) {
        const char *e = getenv("DX11_NO_DAMAGE");
        on = !(e && *e && *e != '0');
    }
    return on != 0;
}

/*
 * Save the full shadow comparison on unchanged frames and small edits.
 * This inspects Windows' own write-watch state, independently of TCG's
 * dirty bits. Query and reset together BEFORE reading the pixels, so a
 * racing store is also reported by the next query. Dense writes cost
 * more to track than to scan. Back off until the desktop settles.
 */
static struct {
    int enabled;
    const uint8_t *base;
    unsigned pitch, generation;
    uint64_t cool_until, audit;
    unsigned polls, unchanged;
    void *pages[8192];
} watch_fb = { -1 };

static void fb_narrow_rows(const Dx11FbView *v, const uint8_t *base,
                           unsigned &top, unsigned &bottom)
{
    auto &w = watch_fb;
    if (w.enabled < 0) {
        const char *s = getenv("RISCOS_PI4_WATCH");
        w.enabled = s && !strcmp(s, "1");
    }
    if (!w.enabled || !v->yres || !v->pitch) {
        return;
    }
    const uint64_t now = display_us();
    const bool changed = w.base != base || w.pitch != v->pitch ||
                         w.generation != v->generation || !fb.shadow_valid;
    if (changed) {
        w.base = base;
        w.pitch = v->pitch;
        w.generation = v->generation;
        w.cool_until = 0;
    }
    if (now < w.cool_until) {
        return;
    }
    const uintptr_t start = (uintptr_t)base;
    const uintptr_t first = start & ~(uintptr_t)4095;
    const size_t extent = (size_t)(v->yres - 1) * v->pitch + (size_t)v->xres * 4;
    const size_t span = (extent + (start - first) + 4095) & ~(size_t)4095;
    ULONG_PTR count = sizeof(w.pages) / sizeof(w.pages[0]);
    if (!span || span / 4096 > count) {
        return;
    }
    DWORD granularity = 0;
    if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, (void *)first, span, w.pages,
                      &count, &granularity) || granularity != 4096) {
        dx11_log("write tracking unavailable, using complete comparisons");
        w.enabled = 0;
        return;
    }
    w.polls++;
    if (count * 4096 > span / 3) {
        w.cool_until = now + 250000;
    }
    if (changed || now >= w.audit) {
        w.audit = now + 250000;
        return;
    }
    if (count == 0) {
        w.unchanged++;
        top = bottom;
        return;
    }
    uintptr_t lo = first + span, hi = first;
    for (ULONG_PTR i = 0; i < count; i++) {
        uintptr_t p = (uintptr_t)w.pages[i];
        if (p < first || p >= first + span) {
            return;
        }
        if (p < lo) lo = p;
        if (p > hi) hi = p;
    }
    if (lo > start) top = (unsigned)((lo - start) / v->pitch);
    if (hi + 4096 < start + extent) {
        bottom = (unsigned)((hi + 4095 - start) / v->pitch) + 1;
    }
}

/*
 * The RISC OS transfer byte is ignored for a plain 32-bit desktop. Keep
 * the visible rectangle in an RGBA texture and let the scaler do the
 * channel swap. Compare complete rows so direct ARM writes are detected
 * even if no blitter operation was reported. Upload only the rectangle
 * containing changed pixels. The shadow never aliases guest RAM.
 */
static bool fb_upload_packed(const Dx11FbView *v, bool gate, bool &pending,
                             unsigned &held)
{
    const size_t row = (size_t)v->xres * 4;
    const uint8_t *base = (const uint8_t *)v->fb +
                          (size_t)v->yoffset * v->pitch + (size_t)v->xoffset * 4;
    unsigned top = 0, bottom = v->yres;
    unsigned left = 0, right = v->xres;
    auto same = [&](unsigned y) {
        return memcmp(fb.shadow + y * row, base + (size_t)y * v->pitch, row) == 0;
    };

    if (fb.shadow_valid) {
        fb_narrow_rows(v, base, top, bottom);
        while (top < bottom && same(top)) {
            top++;
        }
        if (top == bottom) {
            pending = false;
            held = 0;
            fb_skipped++;
            return false;
        }
        while (bottom > top + 1 && same(bottom - 1)) {
            bottom--;
        }
        /*
         * Extend the first dirty row's box only where another row differs
         * outside it. On a full repaint both edges fail immediately. Use
         * 32-pixel increments to keep the small-update path inexpensive.
         */
        constexpr unsigned step = 32;
        left = v->xres;
        for (unsigned y = top; y < bottom && (left || right < v->xres); y++) {
            const uint8_t *old = fb.shadow + y * row;
            const uint8_t *now = base + (size_t)y * v->pitch;
            if (left && (y == top || memcmp(old, now, left * 4))) {
                unsigned x = 0;
                while (x + step < left &&
                       !memcmp(old + x * 4, now + x * 4, step * 4)) {
                    x += step;
                }
                left = x;
            }
            if (y == top || (right < v->xres &&
                memcmp(old + right * 4, now + right * 4, (v->xres - right) * 4))) {
                unsigned x = v->xres;
                unsigned limit = y == top ? left : right;
                while (x > limit + step &&
                       !memcmp(old + (x - step) * 4, now + (x - step) * 4, step * 4)) {
                    x -= step;
                }
                right = x;
            }
        }
    }
    LARGE_INTEGER a, b, f;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    ScreenMove m = {};
    bool move = fb_find_move(v, base, left, top, right, bottom, m);
    D3D11_BOX boxes[4];
    unsigned count = 0;
    auto capture = [&](unsigned x, unsigned y, unsigned x2, unsigned y2) {
        if (x >= x2 || y >= y2) return;
        boxes[count++] = {x, y, 0, x2, y2, 1};
        if (row == v->pitch && !x && x2 == v->xres) {
            memcpy(fb.shadow + y * row, base + y * row, (y2 - y) * row);
        } else {
            for (; y < y2; ++y) {
                memcpy(fb.shadow + y * row + x * 4,
                       base + (size_t)y * v->pitch + x * 4, (x2 - x) * 4);
            }
        }
    };
    if (move) {
        capture(left, top, right, m.y);
        capture(left, m.y, m.x, m.y + m.h);
        capture(m.x + m.w, m.y, right, m.y + m.h);
        capture(left, m.y + m.h, right, bottom);
    } else {
        capture(left, top, right, bottom);
    }
    QueryPerformanceCounter(&b);
    fb_copy_us += (uint64_t)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
    pending = riscos_blitter_take_damage() != 0;
    if (pending) {
        fb_seen_damage = true;
        if (gate && held < 2) {
            /* The old texture is still good. Refill the entire shadow. */
            fb.shadow_valid = false;
            fb_dropped++;
            return false;
        }
    }

    if (move) {
        D3D11_BOX src = {m.sx, m.sy, 0, m.sx + m.w, m.sy + m.h, 1};
        D3D11_BOX tmp = {0, 0, 0, m.w, m.h, 1};
        dx11.context->CopySubresourceRegion(fb.move_temp, 0, 0, 0, 0, fb.decoded, 0, &src);
        dx11.context->CopySubresourceRegion(fb.decoded, 0, m.x, m.y, 0, fb.move_temp, 0, &tmp);
        gpu_moves++;
        gpu_moved_bytes += (uint64_t)m.w * m.h * 4;
    }
    for (unsigned i = 0; i < count; ++i) {
        const auto &box = boxes[i];
        dx11.context->UpdateSubresource(fb.decoded, 0, &box,
                fb.shadow + box.top * row + box.left * 4, (UINT)row, 0);
        host_upload_bytes += (uint64_t)(box.right - box.left) * (box.bottom - box.top) * 4;
    }
    fb.shadow_valid = true;
    fb.have_good = true;
    fb.mips_ready = false;
    held = 0;
    fb_uploads++;
    return true;
}

/*
 * Copy the guest's screen, but only when it is worth copying.
 *
 * The blitter sets a word on the vCPU thread every time a blit lands,
 * so one atomic read answers both of the questions that matter: has the
 * guest drawn anything since we last looked, and is it drawing right
 * now.  Copy when it has drawn and then stopped; skip entirely when it
 * has not drawn at all, which at rest is most frames; and when it
 * painted while we were reading, drop that copy rather than show a
 * splice of two guest states.  This replaces fingerprinting the
 * framebuffer to guess the same thing: the device already knows.
 */
/* True only when a new raw buffer is ready for the decode pass. */
static bool fb_upload(const Dx11FbView *v)
{
    static bool pending;             /* drawn since we last showed a frame */
    static unsigned held;            /* frames since we last showed one */
    unsigned next = fb.raw_cur ^ 1u;
    bool packed = fb.shadow && backdrop.mode == DX11_BACKDROP_OFF &&
                  v->xoffset <= v->pitch / 4 &&
                  v->xres <= v->pitch / 4 - v->xoffset &&
                  v->yoffset <= v->rows && v->yres <= v->rows - v->yoffset;
    if (packed != fb.packed) {
        fb.packed = packed;
        fb.have_good = fb.shadow_valid = fb.mips_ready = false;
        held = 0;
        pending = false;
    }
    bool drew = riscos_blitter_take_damage() != 0;
    bool settled;
    D3D11_MAPPED_SUBRESOURCE map;
    HRESULT hr;

    if (drew) {
        fb_seen_damage = true;
        pending = true;
    }

    /*
     * Deliberately not the Metal twin here.  Only the blitter raises
     * that flag, so a guest running without GVFill raises it never, and
     * gating on it regardless would drop the whole display to the
     * settle cadence for a guest that is drawing perfectly normally.
     * Until the blitter has been seen at least once, copy every frame
     * as before and cost nothing.
     */
    settled = pending && !drew;
    /* Poll ordinary CPU writes more often while typing, dragging and
     * scrolling. Keep the race check in both upload paths. Throttle
     * input-driven wakeups so pointer messages cannot flood the bus. */
    bool gate = fb_damage_gate() && fb_seen_damage && fb.have_good;
    uint64_t now = display_us();
    bool interactive = now < input_until;
    static uint64_t last_poll;

    if (gate && interactive && now - last_poll < 4000 && !pending) {
        fb_skipped++;
        return false;
    }
    if (gate && held < FB_SETTLE_MAX) {
        held++;
    }
    /* A packed desktop can compare the result before uploading it.
     * Don't spend a second pass waiting for a known drawing operation
     * to settle. The post-copy damage check still guards against races. */
    if (gate && !interactive && !settled && !(fb.packed && drew) &&
        held < (drew ? 2u : FB_SETTLE_MAX)) {
        fb_skipped++;
        return false;
    }

    last_poll = now;
    if (fb.packed) {
        return fb_upload_packed(v, gate, pending, held);
    }
    hr = dx11.context->Map(fb.raw[next], 0, D3D11_MAP_WRITE_DISCARD, 0, &map);
    if (FAILED(hr)) {
        if (frame_count % 300 == 0) {
            dx11_log("raw Map failed: %#x", (unsigned)hr);
        }
        return false;
    }
    {
        LARGE_INTEGER a, b, f;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        memcpy(map.pData, v->fb, (size_t)v->pitch * v->rows);
        QueryPerformanceCounter(&b);
        fb_copy_us += (uint64_t)((b.QuadPart - a.QuadPart) * 1000000
                                 / f.QuadPart);
    }
    dx11.context->Unmap(fb.raw[next], 0);

    /* Painted while we were reading?  Then the bytes we took splice two
     * guest states; keep the last whole frame and take it again. */
    pending = riscos_blitter_take_damage() != 0;
    if (pending) {
        fb_seen_damage = true;
        if (gate && held < 2) {
            fb_dropped++;
            return false;
        }
    }

    if (memcmp(fb.pal_cache, v->palette, sizeof(fb.pal_cache)) != 0) {
        hr = dx11.context->Map(fb.palette, 0, D3D11_MAP_WRITE_DISCARD, 0,
                               &map);
        if (SUCCEEDED(hr)) {
            memcpy(fb.pal_cache, v->palette, sizeof(fb.pal_cache));
            memcpy(map.pData, fb.pal_cache, sizeof(fb.pal_cache));
            dx11.context->Unmap(fb.palette, 0);
        } else {
            dx11_log("palette Map failed: %#x", (unsigned)hr);
        }
    }

    held = 0;
    fb.raw_cur = next;
    fb.have_good = true;
    fb_uploads++;
    return true;
}

/*
 * Display space to guest pixels: RISC OS puts its screen on the display
 * the way the GPU would -- one scale for both axes, the image centred,
 * whatever is left over as a margin.  The pointer's destination rect
 * arrives in display pixels (the space the ROM's own scale arithmetic
 * produced it in), so it crosses the same transform to land on the
 * framebuffer's pixels.
 */
static void dx11_disp_transform(double disp_w, double disp_h,
                                double fb_w, double fb_h,
                                double *scale, double *mx, double *my)
{
    double k = disp_w / fb_w < disp_h / fb_h ? disp_w / fb_w : disp_h / fb_h;

    if (!(k > 0)) {
        k = 1.0;
    }
    *scale = k;
    *mx = (disp_w - fb_w * k) / 2.0;
    *my = (disp_h - fb_h * k) / 2.0;
}

/*
 * The host cursor is hidden whenever the guest is drawing the pointer
 * under it -- which is any time it is over the guest's screen in the
 * foreground window, not just while grabbed.  The tablet keeps the two
 * arrows in the same place, so showing both is showing the same
 * pointer twice.  ShowCursor is counted, so it is called only on a
 * change.
 */
static struct {
    bool hidden;
} cursor;

static void dx11_cursor_sync(bool sprite_visible)
{
    bool inside = false;

    if (sprite_visible && dx11.hwnd) {
        POINT p;
        if (GetCursorPos(&p) && WindowFromPoint(p) == dx11.hwnd) {
            POINT lc = p;
            ScreenToClient(dx11.hwnd, &lc);
            inside = mouse_view(dx11.hwnd).contains(lc.x, lc.y)
                     && GetForegroundWindow() == dx11.hwnd;
        }
    }
    bool hide = sprite_visible && inside;
    if (hide == cursor.hidden) {
        return;
    }
    /*
     * ShowCursor keeps a counter, and the cursor is drawn while it is
     * >= 0: FALSE decrements (hides), TRUE increments (shows).  So the
     * call to hide is ShowCursor(FALSE), not ShowCursor(TRUE) -- the
     * other way round showed a second arrow inside the window and took
     * the host's cursor away everywhere else.  Drive the counter all
     * the way to the wanted side, because anything else in the process
     * may have moved it.
     */
    if (hide) {
        while (ShowCursor(FALSE) >= 0) {
            /* down to -1 */
        }
    } else {
        while (ShowCursor(TRUE) < 0) {
            /* up to 0 */
        }
    }
    cursor.hidden = hide;
}

/* The guest's pointer sprite, composited on top of the scaled frame.
 * The peer commits whole transactions at UpdateSubmit, so a generation
 * move is always a complete new sprite and position; a read that raced
 * one is reported stale and the previous frame's is kept. */
static void dx11_draw_pointer(const Dx11FbView *v)
{
    Dx11CursorView cv;
    bool torn = false;

    if (!ptr.up && !ptr_build()) {
        dx11_cursor_sync(false);
        return;
    }
    if (dx11_glue_cursor_view(&cv) && !cv.stale
        && cv.generation != ptr.generation) {
        /* The peer packs the sprite tightly at its own width: argb is
         * img_w * img_h words, which is exactly how the Metal twin
         * indexes it (t.y * dim.x + t.x).  So the upload must carry the
         * source's own row pitch, into a destination box of the
         * sprite's own size.  Handing the whole 64x64 texture a fixed
         * DX11_CURSOR_TEXELS pitch instead takes each row from the
         * wrong offset -- the sprite comes out sheared -- and reads
         * 16 KB out of a buffer that is usually 4. */
        UINT bw = 0, bh = 0;
        bool changed = false;
        size_t bytes = 0;

        if (cv.argb && cv.img_w > 0 && cv.img_w <= DX11_CURSOR_TEXELS &&
            cv.img_h > 0 && cv.img_h <= DX11_CURSOR_TEXELS) {
            bw = cv.img_w;
            bh = cv.img_h;
            bytes = (size_t)bw * bh * sizeof(uint32_t);
            changed = ptr.img_w != cv.img_w || ptr.img_h != cv.img_h ||
                      memcmp(ptr.shadow, cv.argb, bytes) != 0;
            if (changed) {
                memcpy(ptr.staging, cv.argb, bytes);
            }
        }

        /* The same commit counter also advances for movement. Validate
         * the snapshot before changing the GPU texture, and move a
         * familiar sprite without uploading it again. */
        Dx11CursorView again;

        torn = !dx11_glue_cursor_view(&again) || again.stale ||
               again.generation != cv.generation;
        if (changed && !torn) {
            D3D11_BOX box = { 0, 0, 0, bw, bh, 1 };

            memcpy(ptr.shadow, ptr.staging, bytes);
            dx11.context->UpdateSubresource(ptr.image, 0, &box,
                                            ptr.shadow, bw * 4, 0);
            ptr.uploads++;
        }
        /* Watch the peer's numbers: the sprite is drawn stretched to the
         * rect it names, from a 64x64 texture it also sizes, so a bad
         * img_w/img_h shows neighbouring guest memory and a bad rect
         * smears it across the screen.  Log anything out of range, and
         * the first few either way for reference. */
        {
            static unsigned seen, bad;
            bool odd = cv.img_w <= 0 || cv.img_h <= 0
                       || cv.img_w > DX11_CURSOR_TEXELS
                       || cv.img_h > DX11_CURSOR_TEXELS
                       || cv.w <= 0 || cv.h <= 0
                       || cv.w > 8 * DX11_CURSOR_TEXELS
                       || cv.h > 8 * DX11_CURSOR_TEXELS
                       || cv.disp_w <= 0 || cv.disp_h <= 0;
            if (odd || seen < 8) {
                if (!odd || bad < 40) {
                    dx11_log("ptr%s gen %u vis %d img %dx%d rect %d,%d %dx%d "
                             "disp %dx%d", odd ? " ODD" : "",
                             cv.generation, cv.visible, cv.img_w, cv.img_h,
                             cv.x, cv.y, cv.w, cv.h, cv.disp_w, cv.disp_h);
                }
                if (odd) {
                    bad++;
                }
                seen++;
            }
        }
        if (!torn) {
            ptr.generation = cv.generation;
            ptr.visible = cv.visible != 0;
            ptr.x = cv.x;
            ptr.y = cv.y;
            ptr.w = cv.w;
            ptr.h = cv.h;
            /* dim drives the shader's Load, so it must name what
             * actually reached the texture, never more than it holds */
            ptr.img_w = (int32_t)bw;
            ptr.img_h = (int32_t)bh;
            ptr.disp_w = cv.disp_w;
            ptr.disp_h = cv.disp_h;
        }
    }
    dx11_cursor_sync(ptr.visible);

    if (torn || !ptr.visible || ptr.w <= 0 || ptr.h <= 0
        || ptr.img_w <= 0 || ptr.img_h <= 0) {
        return;
    }

    /* dest rect: display pixels -> guest pixels -> NDC over the same
     * viewport the scale pass drew, so the sprite follows
     * the frame whatever the window's aspect is */
    double dw = ptr.disp_w > 0 ? ptr.disp_w : (double)v->xres;
    double dh = ptr.disp_h > 0 ? ptr.disp_h : (double)v->yres;
    double k, mx, my, sx, sy, sw, sh;

    dx11_disp_transform(dw, dh, v->xres, v->yres, &k, &mx, &my);
    sx = ((double)ptr.x - mx) / k;
    sy = ((double)ptr.y - my) / k;
    sw = (double)ptr.w / k;
    sh = (double)ptr.h / k;

    struct { float rect[4]; } rc = {
        { (float)(2.0 * sx / (double)v->xres - 1.0),
          (float)(1.0 - 2.0 * sy / (double)v->yres),
          0.0f, 0.0f },
    };
    rc.rect[2] = (float)(rc.rect[0] + 2.0 * sw / (double)v->xres);
    rc.rect[3] = (float)(rc.rect[1] - 2.0 * sh / (double)v->yres);
    struct { uint32_t dim[2]; uint32_t pad[2]; } dm = {
        { (uint32_t)ptr.img_w, (uint32_t)ptr.img_h }, { 0, 0 },
    };

    if (!ptr.rect_valid || memcmp(ptr.rect, rc.rect, sizeof(ptr.rect))) {
        dx11.context->UpdateSubresource(ptr.rect_cbuf, 0, nullptr, &rc, 0, 0);
        memcpy(ptr.rect, rc.rect, sizeof(ptr.rect));
        ptr.rect_valid = true;
    }
    if (memcmp(ptr.dim, dm.dim, sizeof(ptr.dim))) {
        dx11.context->UpdateSubresource(ptr.dim_cbuf, 0, nullptr, &dm, 0, 0);
        memcpy(ptr.dim, dm.dim, sizeof(ptr.dim));
    }
    dx11.context->VSSetShader(ptr.vs, nullptr, 0);
    dx11.context->VSSetConstantBuffers(1, 1, &ptr.rect_cbuf);
    dx11.context->PSSetShader(ptr.ps, nullptr, 0);
    dx11.context->PSSetConstantBuffers(1, 1, &ptr.dim_cbuf);
    dx11.context->PSSetShaderResources(0, 1, &ptr.image_srv);
    dx11.context->OMSetBlendState(ptr.blend, nullptr, 0xffffffff);
    dx11.context->Draw(3, 0);
    dx11.context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ID3D11ShaderResourceView *none[2] = { nullptr, nullptr };
    dx11.context->PSSetShaderResources(0, 2, none);
    ID3D11Buffer *nobuf = nullptr;
    dx11.context->VSSetConstantBuffers(1, 1, &nobuf);
    dx11.context->PSSetConstantBuffers(1, 1, &nobuf);
}

/* A slightly reduced desktop needs only the first half-size level.
 * Generate the mip levels that trilinear filtering can actually sample.
 * Use the same restricted view for drawing, including a held resize. */
static ID3D11ShaderResourceView *fb_fit_view(const GuestView &view)
{
    if (!fb.auto_mips ||
        (view.w >= (int)fb.xres && view.h >= (int)fb.yres)) {
        return fb.dec_srv;
    }
    unsigned levels = 1;
    unsigned side = fb.xres > fb.yres ? fb.xres : fb.yres;
    uint64_t w = view.w, h = view.h;
    while (side > 1 && (w < fb.xres || h < fb.yres)) {
        ++levels;
        side >>= 1;
        w *= 2;
        h *= 2;
    }
    if (levels != fb.fit_levels) {
        if (fb.fit_mips) fb.fit_mips->Release();
        fb.fit_mips = nullptr;
        D3D11_SHADER_RESOURCE_VIEW_DESC d = {};
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        d.Texture2D.MipLevels = levels;
        if (FAILED(dx11.device->CreateShaderResourceView(fb.decoded, &d, &fb.fit_mips))) {
            fb.fit_mips = nullptr;
        }
        fb.fit_levels = levels;
        fb.mips_ready = false;
    }
    ID3D11ShaderResourceView *srv = fb.fit_mips ? fb.fit_mips : fb.dec_srv;
    if (!fb.mips_ready) {
        dx11.context->GenerateMips(srv);
        fb.mips_ready = true;
    }
    return srv;
}

static bool dx11_render_frame(bool *reuse = nullptr)
{
    Dx11FbView v;

    if (++frame_count % 300 == 0) {
        dx11_log("frame %u: pipeline %s, fb gen %u, %ux%u bpp %u, "
                 "copied %u, skipped %u, dropped %u, copy %llu ms, "
                 "blitter %s, mouse moves %u, buttons %u, tracked %u, clean %u, "
                 "GPU moves %u (%llu KiB), uploads %llu KiB",
                 frame_count, fb.up ? "up" : "down",
                 fb.generation, fb.xres, fb.yres, fb.bpp,
                 fb_uploads, fb_skipped, fb_dropped,
                 (unsigned long long)(fb_copy_us / 1000),
                 fb_seen_damage ? "seen" : "absent",
                 dx11.mouse_moves, dx11.mouse_buttons,
                 watch_fb.polls, watch_fb.unchanged, gpu_moves,
                 (unsigned long long)(gpu_moved_bytes / 1024),
                 (unsigned long long)(host_upload_bytes / 1024));
    }
    /* The status line: window title carries the guest's mode and the
     * presented frame rate, once a second.  (The sprint's instruction
     * rate needs TCG counters plumbed to the UI; still open.) */
    {
        static uint32_t last_second_frame;
        static uint32_t last_upload, last_drop, last_moves;
        static uint64_t last_tick;
        uint64_t now = display_us();
        if (!last_tick) {
            last_tick = now;
        } else if (now - last_tick >= 1000000) {
            uint64_t elapsed = now - last_tick;
            unsigned fps = (unsigned)(((presented - last_second_frame)
                                      * 1000000ULL + elapsed / 2) / elapsed);
            if (now < input_until || dx11.mouse_moves != last_moves) {
                dx11_log("motion %ux%u in %llu ms: %u presents, %u screen "
                         "updates, %u retries, %u moves", fb.xres, fb.yres,
                         (unsigned long long)(elapsed / 1000),
                         presented - last_second_frame, fb_uploads - last_upload,
                         fb_dropped - last_drop, dx11.mouse_moves - last_moves);
            }
            wchar_t title[128];
            _snwprintf(title, ARRAYSIZE(title),
                       L"RISC OS 5 — %ux%u, %u bpp · %u redraws/s — Raspberry Pi 4 (QEMU)",
                       fb.xres, fb.yres, fb.bpp, fps);
            SetWindowTextW(dx11.hwnd, title);
            last_tick = now;
            last_second_frame = presented;
            last_upload = fb_uploads;
            last_drop = fb_dropped;
            last_moves = dx11.mouse_moves;
        }
    }

    if (!dx11_glue_fb_view(&v)) {
        if (frame_count % 300 == 0) {
            dx11_log("frame %u: no fb view yet", frame_count);
        }
        return false;
    }
    mouse.gxres = v.xres;            /* the mouse maps onto this screen */
    mouse.gyres = v.yres;

    static uint32_t last_w, last_h;
    if (last_w != v.xres || last_h != v.yres) {
        last_w = v.xres;
        last_h = v.yres;
        if (!manual_size) {
            native_size(dx11.hwnd, v.xres, v.yres);
        }
    }
    if (!fb.up || v.generation != fb.generation) {
        if (fb_failed && v.generation == fb_failed_generation) {
            return false;               /* same mode, same failure */
        }
        if (!fb_build_pipeline(&v)) {
            fb_failed = true;
            fb_failed_generation = v.generation;
            return false;
        }
        fb_failed = false;
    }

    /*
     * Take the guest's screen when it is worth taking: fb_upload asks
     * the blitter what the guest has drawn rather than guessing.
     *
     * Pacing this to the guest's vsync was tried first and made things
     * worse, because the Wimp does not paint on vsync -- it paints when
     * a task next polls -- so there is no quiet phase to aim at, and
     * holding each frame for two host frames left every tear up twice
     * as long.  The blitter's damage word answers the question that
     * actually matters, exactly and for free.
     */
    dx11.context->VSSetShader(fb.vs, nullptr, 0);
    dx11.context->PSSetConstantBuffers(0, 1, &fb.cbuf);
    bool fresh = fb_upload(&v);
    if (!fresh && !fb.have_good) {
        return false;
    }
    RECT client;
    GetClientRect(dx11.hwnd, &client);
    GuestView view = guest_view(client, v.xres, v.yres);
    static int log_w, log_h, log_vw, log_vh;
    if (client.right != log_w || client.bottom != log_h ||
        view.w != log_vw || view.h != log_vh) {
        log_w = client.right;
        log_h = client.bottom;
        log_vw = view.w;
        log_vh = view.h;
        dx11_log("guest %ux%u, client %dx%d, display %dx%d at %d,%d (%s)",
                 v.xres, v.yres, log_w, log_h, view.w, view.h, view.x, view.y,
                 view.w == (int)v.xres && view.h == (int)v.yres ? "1:1" : "fit");
    }
    /*
     * DWM retains the presented image. Leave it there when neither
     * pixels nor pointer changed, with a periodic refresh for recovery.
     * Never hold a redraw, capture, animated backdrop or mode change.
     */
    static uint64_t last_draw;
    uint64_t now = GetTickCount64();
    if (reuse && !fresh && !repaint && fb.packed && !comp_requested() &&
        now - last_draw < 250) {
        Dx11CursorView cv;
        if (ptr.up && dx11_glue_cursor_view(&cv) && !cv.stale &&
            cv.generation == ptr.generation) {
            dx11_cursor_sync(ptr.visible);
            *reuse = true;
            return true;
        }
    }
    /* Native sizing can synchronously replace the back buffer. */
    if (!dx11_acquire_target()) {
        return false;
    }
    repaint = false;
    last_draw = now;
    dx11.context->VSSetShader(fb.vs, nullptr, 0);
    dx11.context->PSSetConstantBuffers(0, 1, &fb.cbuf);
    if (view.w != client.right || view.h != client.bottom) {
        const float black[] = { 0, 0, 0, 1 };
        dx11.context->ClearRenderTargetView(dx11.rtv, black);
    }
    if (view.w <= 0 || view.h <= 0) {
        return false;
    }
    /* Native presentation has no filtering or backdrop work. Read the
     * current raw surface directly into the swap chain. On a held frame
     * the raw buffers remain valid, including their palette and pan. */
    bool direct = !fb.packed && view.w == (int)v.xres &&
                  view.h == (int)v.yres &&
                  backdrop.mode == DX11_BACKDROP_OFF;
    if (fb.cbuf) {
        /* SV_Position includes the viewport offset, when the image is centred. */
        Dx11Params cb = {
            { v.xres, v.yres, v.pitch, v.bpp },
            { v.xoffset, v.yoffset, v.pixo, (uint32_t)fb.packed },
            { (uint32_t)view.w, (uint32_t)view.h,
              (uint32_t)video_opts.scaling, video_opts.scanlines ? 1u : 0u },
            { 0, 0, 0, 0 },
            { 0, (uint32_t)direct, (uint32_t)view.x, (uint32_t)view.y },
        };
        backdrop_params(&cb);
        dx11.context->UpdateSubresource(fb.cbuf, 0, nullptr, &cb, 0, 0);
    }
    /* Resizing a held frame back down must decode the newest raw
     * image even when no new damage was reported by the guest. */
    static bool last_direct;
    bool decode = !direct && !fb.packed && (fresh || last_direct);
    last_direct = direct;
    if (direct || decode) {
        /* decode pass: raw bytes -> linear RGB */
        ID3D11ShaderResourceView *srvs[2] = { fb.raw_srv[fb.raw_cur],
                                              fb.pal_srv };
        dx11.context->PSSetShaderResources(0, 2, srvs);
        dx11.context->PSSetShader(fb.ps, nullptr, 0);
    }
    if (decode) {
        dx11.context->OMSetRenderTargets(1, &fb.dec_rtv, nullptr);
        D3D11_VIEWPORT vp = { 0, 0, (float)v.xres, (float)v.yres, 0, 1 };
        dx11.context->RSSetViewports(1, &vp);
        dx11.context->Draw(3, 0);

        /* the mip chain over the fresh decode: each level is the 2x2
         * average of the one above, so whatever the window size, the
         * trilinear sample in the scale pass averages every source pixel
         * an output pixel covers (a plain bilinear at half scale touches
         * 4 texels of the ~4.1 covered and text dissolves into shimmer).
         * The texture must first be unbound as a render target or the
         * generation reads it while it is still the draw target, which
         * the driver answers with stripes */
        dx11.context->OMSetRenderTargets(0, nullptr, nullptr);
        fb.mips_ready = false;
    }
    if (direct) {
        dx11.context->OMSetRenderTargets(1, &dx11.rtv, nullptr);
    } else {
        /* scale pass: decoded surface in the fitted viewport */
        ID3D11ShaderResourceView *dec = fb_fit_view(view);
        dx11.context->OMSetRenderTargets(1, &dx11.rtv, nullptr);
        /* t0 the decoded guest screen, t1 the backdrop image if there is one;
         * the shader only reads t1 when the mode says to, but an unbound slot
         * would still be a warning under the debug layer. */
        ID3D11ShaderResourceView *ssrv[2] = { dec, backdrop.image_srv };
        dx11.context->PSSetShaderResources(0, 2, ssrv);
        dx11.context->PSSetShader(fb.scale_ps, nullptr, 0);
        ID3D11SamplerState *samp[2] = { fb.linear, fb.wrap };
        dx11.context->PSSetSamplers(0, 2, samp);
    }
    D3D11_VIEWPORT vp2 = { (float)view.x, (float)view.y,
                           (float)view.w, (float)view.h, 0, 1 };
    dx11.context->RSSetViewports(1, &vp2);
    dx11.context->Draw(3, 0);

    dx11_draw_pointer(&v);

    /* unbind the decoded SRV before a later frame makes it a render target
     * again; leaving it bound is a resource hazard the runtime only warns
     * about under the debug layer */
    ID3D11ShaderResourceView *none = nullptr;
    dx11.context->PSSetShaderResources(0, 1, &none);
    return true;
}

/* ------------------------------------------------------------------ */
/* Screenshot: the decoded surface to a PNG file                       */

static void png_write_chunk(FILE *f, const char tag[4], const void *data,
                            uint32_t len)
{
    uint8_t hdr[8] = { (uint8_t)(len >> 24), (uint8_t)(len >> 16),
                       (uint8_t)(len >> 8), (uint8_t)len,
                       (uint8_t)tag[0], (uint8_t)tag[1],
                       (uint8_t)tag[2], (uint8_t)tag[3] };
    uint32_t crc = (uint32_t)crc32(0, &hdr[4], 4);
    if (len) {
        crc = (uint32_t)crc32(crc, (const Bytef *)data, len);
    }
    uint8_t tail[4] = { (uint8_t)(crc >> 24), (uint8_t)(crc >> 16),
                        (uint8_t)(crc >> 8), (uint8_t)crc };
    fwrite(hdr, 1, 8, f);
    if (len) {
        fwrite(data, 1, len, f);
    }
    fwrite(tail, 1, 4, f);
}

/* ------------------------------------------------------------------ */
/* The composited frame                                                 */

/*
 * What is actually on the screen: the guest's desktop scaled into the
 * client area, the backdrop showing through underneath it and the
 * pointer over the top.  That picture only exists in the swap chain's
 * back buffer, and the flip model leaves it undefined after Present, so
 * the copy has to be taken inside the frame -- after the last draw and
 * before the flip.
 *
 * Two callers want one.  PrintScreen writes it straight out as a PNG.
 * QMP's screendump wants the pixels, and asks from the QEMU thread; both
 * set `want` and wait for the frame loop to answer.  Before this the two
 * captured the decoded guest buffer, which is what the guest drew rather
 * than what the display shows -- no backdrop, no pointer, and always the
 * mode's own size rather than the window's.
 */
static struct {
    CRITICAL_SECTION lock;      /* over the buffer; held while a reader has it */
    CRITICAL_SECTION turn;      /* one reader at a time */
    HANDLE ready;               /* set when a copy has landed */
    ID3D11Texture2D *staging;
    uint8_t *pixels;            /* BGRA, w * h * 4 */
    uint32_t w, h;
    size_t cap;
    std::atomic<bool> want;    /* set from either the UI or the QEMU thread */
    bool png;                   /* ... and PrintScreen wants a file of it */
    bool up;
} comp;

static bool comp_requested(void)
{
    return comp.up && comp.want.load();
}

static void comp_init(void)
{
    if (comp.up) {
        return;
    }
    InitializeCriticalSection(&comp.lock);
    InitializeCriticalSection(&comp.turn);
    comp.ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);  /* manual reset */
    comp.up = true;
}

/* The PNG the window writes for PrintScreen, from the mapped back buffer
 * (B,G,R,A in memory, so the channels come out reversed). */
static void comp_write_png(const uint8_t *src, uint32_t pitch,
                           uint32_t w, uint32_t h)
{
    static int shot;
    char name[64];
    FILE *f;

    snprintf(name, sizeof(name), "dx11-screenshot-%03d.png", ++shot);
    f = fopen(name, "wb");
    if (!f) {
        return;
    }
    uint8_t ihdr[13] = {
        (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
        (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h,
        8, 2, 0, 0, 0,                 /* 8-bit truecolour RGB */
    };
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    png_write_chunk(f, "IHDR", ihdr, 13);

    /* filter byte 0 (none) + RGB rows, deflated into one IDAT */
    uint32_t row = w * 3 + 1;
    uint8_t *raw_rows = (uint8_t *)malloc((size_t)row * h);
    if (raw_rows) {
        for (uint32_t y = 0; y < h; y++) {
            const uint8_t *s = src + (size_t)y * pitch;
            uint8_t *dst = raw_rows + (size_t)y * row;

            dst[0] = 0;
            for (uint32_t x = 0; x < w; x++) {
                dst[1 + x * 3 + 0] = s[x * 4 + 2];
                dst[1 + x * 3 + 1] = s[x * 4 + 1];
                dst[1 + x * 3 + 2] = s[x * 4 + 0];
            }
        }
        uLongf zlen = compressBound((uLong)row * h);
        uint8_t *zbuf = (uint8_t *)malloc(zlen);
        if (zbuf && compress2(zbuf, &zlen, raw_rows, (uLong)row * h, 6) == Z_OK) {
            png_write_chunk(f, "IDAT", zbuf, (uint32_t)zlen);
        }
        free(zbuf);
        free(raw_rows);
    }
    png_write_chunk(f, "IEND", nullptr, 0);
    fclose(f);
    dx11_log("screenshot: %s (%ux%u, composited)", name, w, h);
}

/*
 * Take the copy, if anyone asked for one.  On the UI thread, between the
 * frame's last draw and Present.
 */
static void comp_capture(void)
{
    ID3D11Texture2D *back = nullptr;
    D3D11_TEXTURE2D_DESC bd;
    D3D11_MAPPED_SUBRESOURCE map;
    bool png;

    if (!comp.up || !comp.want || !dx11.swap) {
        return;
    }
    if (FAILED(dx11.swap->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                    (void **)&back))) {
        return;
    }
    back->GetDesc(&bd);

    /* One staging texture, rebuilt only when the window changes size. */
    if (comp.staging) {
        D3D11_TEXTURE2D_DESC sd;

        comp.staging->GetDesc(&sd);
        if (sd.Width != bd.Width || sd.Height != bd.Height
            || sd.Format != bd.Format) {
            comp.staging->Release();
            comp.staging = nullptr;
        }
    }
    if (!comp.staging) {
        D3D11_TEXTURE2D_DESC sd = bd;

        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.MiscFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dx11.device->CreateTexture2D(&sd, nullptr, &comp.staging))) {
            back->Release();
            return;
        }
    }
    dx11.context->CopyResource(comp.staging, back);
    back->Release();

    if (FAILED(dx11.context->Map(comp.staging, 0, D3D11_MAP_READ, 0, &map))) {
        return;
    }
    EnterCriticalSection(&comp.lock);
    png = comp.png;
    comp.png = false;
    comp.want = false;
    if (comp.cap < (size_t)bd.Width * bd.Height * 4) {
        free(comp.pixels);
        comp.cap = (size_t)bd.Width * bd.Height * 4;
        comp.pixels = (uint8_t *)malloc(comp.cap);
    }
    if (comp.pixels) {
        for (uint32_t y = 0; y < bd.Height; y++) {
            memcpy(comp.pixels + (size_t)y * bd.Width * 4,
                   (const uint8_t *)map.pData + (size_t)y * map.RowPitch,
                   (size_t)bd.Width * 4);
        }
        comp.w = bd.Width;
        comp.h = bd.Height;
    }
    LeaveCriticalSection(&comp.lock);
    SetEvent(comp.ready);

    if (png) {
        comp_write_png((const uint8_t *)map.pData, map.RowPitch,
                       bd.Width, bd.Height);
    }
    dx11.context->Unmap(comp.staging, 0);
}

/* PrintScreen: ask the frame loop for the next composited frame. */
void dx11_screenshot(void)
{
    if (!comp.up) {
        return;
    }
    EnterCriticalSection(&comp.lock);
    comp.png = true;
    comp.want = true;
    LeaveCriticalSection(&comp.lock);
}

/*
 * screendump's half of it: wait for a fresh composited frame and hand the
 * pixels over.  The lock is held until dx11_glue_composite_done, so the
 * frame loop cannot overwrite them while they are being read.
 */
extern "C" int dx11_glue_composite_get(uint32_t *w, uint32_t *h,
                                       const void **pixels, int wait_ms)
{
    if (!comp.up) {
        return 0;
    }
    EnterCriticalSection(&comp.turn);
    EnterCriticalSection(&comp.lock);
    ResetEvent(comp.ready);
    comp.want = true;
    LeaveCriticalSection(&comp.lock);

    if (WaitForSingleObject(comp.ready, wait_ms < 0 ? 0 : (DWORD)wait_ms)
        != WAIT_OBJECT_0) {
        /* Nothing arrived in the window.  Say so, rather than hand back
         * whatever an earlier capture left in comp.pixels: QMP screendump
         * would present that stale frame as the screen's present state,
         * and a window that draws nothing -- minimised, or waiting on a
         * swap-chain slot -- is exactly when this fires.  The caller
         * falls back to the guest framebuffer (ROS_PRIVATE#38). */
        LeaveCriticalSection(&comp.turn);
        return 0;
    }

    EnterCriticalSection(&comp.lock);
    if (!comp.pixels || !comp.w || !comp.h) {
        LeaveCriticalSection(&comp.lock);
        LeaveCriticalSection(&comp.turn);
        return 0;                   /* no frame yet: the caller falls back */
    }
    *w = comp.w;
    *h = comp.h;
    *pixels = comp.pixels;
    return 1;
}

extern "C" void dx11_glue_composite_done(void)
{
    if (!comp.up) {
        return;
    }
    LeaveCriticalSection(&comp.lock);
    LeaveCriticalSection(&comp.turn);
}

/* ------------------------------------------------------------------ */
/* The boundary, called from ui/dx11.c                                 */

extern "C" int dx11_backend_init(void)
{
    /* Per-monitor DPI awareness, so the window is not bitmapscaled on
     * displays with scaling: the emulator scales the guest itself. */
    {
        typedef BOOL (WINAPI *SetCtx)(HANDLE);
        HMODULE u = GetModuleHandleW(L"user32.dll");
        SetCtx set_ctx = u ? (SetCtx)GetProcAddress(
            u, "SetProcessDpiAwarenessContext") : nullptr;
        if (set_ctx) {
            set_ctx((HANDLE)-4);      /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
        } else {
            HMODULE sc = LoadLibraryW(L"shcore.dll");
            if (sc) {
                typedef HRESULT (WINAPI *SetDpi)(int);
                SetDpi set_dpi = (SetDpi)GetProcAddress(
                    sc, "SetProcessDpiAwareness");
                if (set_dpi) {
                    set_dpi(2);       /* PROCESS_PER_MONITOR_DPI_AWARE */
                }
                FreeLibrary(sc);
            }
        }
    }

    comp_init();
    if (!dx11_create_window()) {
        return -1;
    }
    if (!dx11_create_device()) {
        return -1;
    }
    dx11.ready = true;
    return 0;
}

extern "C" int dx11_backend_main(void)
{
    if (!dx11.ready) {
        return 1;
    }
    /* The low-level keyboard hook must be installed from the thread that
     * pumps messages, which is this one; it only acts while grabbed. */
    dx11_glue_kbd_hook_window(dx11.hwnd);

    /* A frame: pull the guest's screen, upload, decode, scale, present
     * at vsync.  Nothing here holds a QEMU lock. */
    const float clear[] = { 0.05f, 0.05f, 0.08f, 1.0f };

    /* Only arm this while waiting for the guest after input. The DWM
     * waitable swap chain still paces real frames. Idle windows keep the
     * coarse, low-power wait. Older Windows versions use the timeout. */
    HANDLE motion_timer = CreateWaitableTimerExW(nullptr, nullptr,
        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
    bool slot_ready = false;
    while (!dx11.lost) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                dx11.lost = true;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (dx11.lost) {
            break;
        }
        fullscreen_keys();
        /* Minimized: DWM flips nothing, so present nothing. */
        if (IsIconic(dx11.hwnd)) {
            Sleep(50);
            continue;
        }
        /* Wait for a free frame-latency slot with the message queue
         * armed, so input keeps flowing while the display is stalled
         * (occlusion, DWM hiccup) instead of ghosting the window.
         * Present is only called once a slot is free, which is what
         * keeps it from blocking: presenting after a mere timeout is
         * how the window wedged inside Present when DWM stopped
         * compositing it.  A blt-model fallback chain paces on a
         * plain sleep instead (its Present copies, it cannot wedge). */
        if (dx11.swap_wait && !slot_ready) {
            DWORD w9 = MsgWaitForMultipleObjectsEx(
                1, &dx11.swap_wait, 100, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (w9 != WAIT_OBJECT_0) {
                continue;           /* message or timeout: no free slot */
            }
            slot_ready = true;
        } else if (!dx11.swap_wait) {
            Sleep(1);
        }
        if (dx11_acquire_target()) {
            bool reuse = false;
            if (!dx11_render_frame(&reuse)) {
                if (!dx11.rtv) {
                    Sleep(1);
                    continue;
                }
                dx11.context->ClearRenderTargetView(dx11.rtv, clear);
            }
            if (reuse) {
                /* Keep the acquired latency slot until a real Present.
                 * Input wakes this wait immediately. */
                bool active = display_us() < input_until;
                LARGE_INTEGER due;
                due.QuadPart = -40000;   /* relative 4 ms, in 100 ns units */
                if (active && motion_timer &&
                    SetWaitableTimer(motion_timer, &due, 0, nullptr, nullptr, FALSE)) {
                    MsgWaitForMultipleObjectsEx(1, &motion_timer, 12,
                                                QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                } else {
                    MsgWaitForMultipleObjectsEx(0, nullptr, active ? 4 : 12,
                                                QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                }
                continue;
            }
            /* The screen as it will appear, while the back buffer still
             * holds it: the flip leaves its contents undefined. */
            comp_capture();
            slot_ready = false;
            HRESULT hr = dx11.swap->Present(1 /* vsync */, 0);
            if (hr == S_OK) {
                presented++;
            } else {
                repaint = true;
            }
            if (FAILED(hr)) {
                dx11_log("present failed hr=%08lx", (unsigned long)hr);
                Sleep(10);
            }
        } else {
            Sleep(1);
        }
    }

    if (motion_timer) CloseHandle(motion_timer);
    dx11_backend_request_shutdown();
    dx11_glue_fb_done();

    dx11_cursor_sync(false);         /* show the host cursor again */
    ptr_release();
    if (fb.cbuf) fb.cbuf->Release();
    if (fb.linear) fb.linear->Release();
    if (fb.wrap) fb.wrap->Release();
    if (fb.vs) fb.vs->Release();
    if (fb.scale_ps) fb.scale_ps->Release();
    for (size_t i = 0; i < sizeof(fb_ps_all) / sizeof(fb_ps_all[0]); i++) {
        if (fb_ps_all[i]) fb_ps_all[i]->Release();
    }
    fb_release_pipeline();
    if (dx11.rtv) dx11.rtv->Release();
    if (dx11.swap_wait) CloseHandle(dx11.swap_wait);
    if (dx11.swap) dx11.swap->Release();
    if (dx11.context) dx11.context->Release();
    if (dx11.device) dx11.device->Release();
    dx11.ready = false;

    /* Returning from here means returning from qemu_main's stand-in, which
     * unwinds main() while the main-loop thread is inside qemu_cleanup() --
     * the process dies under it. The main loop calls exit(); outlive it. */
    for (;;) {
        Sleep(INFINITE);
    }
    return 0;                           /* not reached */
}
