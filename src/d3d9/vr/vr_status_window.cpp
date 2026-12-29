#include <atomic>
#include <cstdint>

#include <windows.h>

#include "../../util/log/log.h"

#include "vr_game_addresses.h"
#include "vr_game_memory.h"
#include "vr_status_window.h"

namespace dxvk {

  namespace {

    constexpr const wchar_t* WindowClassName = L"DxvkVrStatusWindow";
    constexpr const wchar_t* WindowTitle     = L"Fallout: New Vegas - playing in VR";
    constexpr const wchar_t* WindowText      = L"Playing in VR.";

    constexpr const wchar_t* SpectatorButtonText = L"Start spectator view";
    constexpr const wchar_t* QuitButtonText      = L"Quit game";

    constexpr const wchar_t* QuitTitle = L"Fallout: New Vegas";
    constexpr const wchar_t* QuitText  = L"Quit Fallout: New Vegas?\n\nProgress that is not saved will be lost.";

    /// Client area at 96 DPI, scaled to the monitor's DPI
    constexpr int ClientWidth  = 360;
    constexpr int ClientHeight = 96;
    constexpr int Margin       = 12;
    constexpr int ButtonHeight = 32;
    constexpr int QuitWidth    = 124;

    constexpr WORD SpectatorButtonId = 101;
    constexpr WORD QuitButtonId      = 102;

    /// Posted to the window: shown if wParam is not zero, else hidden
    constexpr UINT MessageShow = WM_APP + 1;

    /// The threads only show a window or a message box: a small stack is
    /// enough, and the game's 32-bit address space is scarce
    constexpr SIZE_T ThreadStack = 256 * 1024;

    bool              g_enabled = false;
    std::atomic<bool> g_started = { false };
    std::atomic<HWND> g_window  = { nullptr };
    VrDesktopWindows  g_windows;
    VrQuitRequest     g_quit;
    HFONT             g_font = nullptr;

    int screenDpi() {
      HDC screen = GetDC(nullptr);
      int dpi = screen ? GetDeviceCaps(screen, LOGPIXELSY) : 96;

      if (screen)
        ReleaseDC(nullptr, screen);

      return dpi > 0 ? dpi : 96;
    }

    DWORD WINAPI askThread(void*) {
      // No owner: the window that was closed may belong to another thread,
      // whose input this box must not tie to its own
      int choice = MessageBoxW(nullptr, QuitText, QuitTitle,
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND | MB_TOPMOST);

      bool quit = choice == IDYES;
      Logger::info(quit
        ? "VR: Quit the game? Yes, it quits"
        : "VR: Quit the game? No, it goes on");
      g_quit.answer(quit);
      return 0;
    }

    void paint(HWND window) {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(window, &ps);

      if (!dc)
        return;

      // The text is above the buttons
      RECT client;
      GetClientRect(window, &client);
      FillRect(dc, &client, GetSysColorBrush(COLOR_WINDOW));
      client.bottom = MulDiv(ClientHeight - Margin - ButtonHeight, screenDpi(), 96);

      HGDIOBJ oldFont = SelectObject(dc, g_font ? HGDIOBJ(g_font) : GetStockObject(DEFAULT_GUI_FONT));
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));

      // Centred in both directions: measured first, as DT_VCENTER only
      // centres a single line
      RECT text = client;
      DrawTextW(dc, WindowText, -1, &text, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
      LONG height = text.bottom - text.top;
      text = client;
      text.top = client.top + (client.bottom - client.top - height) / 2;
      DrawTextW(dc, WindowText, -1, &text, DT_CENTER | DT_WORDBREAK);

      SelectObject(dc, oldFont);
      EndPaint(window, &ps);
    }

    /// Tells the window's thread, if the window exists: never waits for it
    void postShow(bool show) {
      if (HWND window = g_window.load())
        PostMessageW(window, MessageShow, show, 0);
    }

    void showWindow(HWND window, bool show) {
      // Pressed until the spectator window took this one's place
      EnableWindow(GetDlgItem(window, SpectatorButtonId), TRUE);
      ShowWindow(window, show ? SW_SHOWNA : SW_HIDE);
    }

    void createButton(HWND window, const wchar_t* text, WORD id, int left, int width, int dpi) {
      HWND button = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        MulDiv(left, dpi, 96), MulDiv(ClientHeight - Margin - ButtonHeight, dpi, 96),
        MulDiv(width, dpi, 96), MulDiv(ButtonHeight, dpi, 96),
        window, HMENU(UINT_PTR(id)), GetModuleHandleW(nullptr), nullptr);

      if (!button)
        Logger::err("VR: Failed to create a button of the window on the desktop");
      else if (g_font)
        SendMessageW(button, WM_SETFONT, WPARAM(g_font), TRUE);
    }

    LRESULT CALLBACK statusWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
      switch (message) {
        // Stays open: the game decides, after the question
        case WM_CLOSE:
          VrStatusWindow::askToQuit();
          return 0;

        case WM_COMMAND:
          if (HIWORD(wParam) != BN_CLICKED)
            break;

          if (LOWORD(wParam) == SpectatorButtonId && g_windows.requestSpectator()) {
            // The game's main thread opens it at its next frame, which can
            // take a while when the game still loads
            EnableWindow(HWND(lParam), FALSE);
            Logger::info("VR: The spectator window was asked for on the desktop");
          } else if (LOWORD(wParam) == QuitButtonId) {
            VrStatusWindow::askToQuit();
          }
          return 0;

        case MessageShow:
          showWindow(window, wParam != 0);
          return 0;

        case WM_PAINT:
          paint(window);
          return 0;

        // Never active by a click, so that the game keeps the focus
        case WM_MOUSEACTIVATE:
          return MA_NOACTIVATE;
      }

      return DefWindowProcW(window, message, wParam, lParam);
    }

    BOOL CALLBACK firstIconGroup(HMODULE, LPCWSTR, LPWSTR name, LONG_PTR data) {
      *reinterpret_cast<LPWSTR*>(data) = name;
      return FALSE;
    }

    /// The game's own icon, for the title bar and the taskbar
    HICON gameIcon(HINSTANCE instance) {
      LPWSTR name = nullptr;
      EnumResourceNamesW(instance, MAKEINTRESOURCEW(14), firstIconGroup, LONG_PTR(&name)); // RT_GROUP_ICON

      // Names that are strings are only valid during the enumeration: the
      // game's icons have numbers
      return name && IS_INTRESOURCE(name) ? LoadIconW(instance, name) : nullptr;
    }

    DWORD WINAPI windowThread(void*) {
      HINSTANCE instance = GetModuleHandleW(nullptr);

      WNDCLASSW windowClass = { };
      windowClass.lpfnWndProc   = statusWindowProc;
      windowClass.hInstance     = instance;
      windowClass.hIcon         = gameIcon(instance);
      windowClass.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
      windowClass.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
      windowClass.lpszClassName = WindowClassName;

      if (!RegisterClassW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        Logger::err("VR: Failed to register the class of the window on the desktop");
        return 0;
      }

      // The process is DPI aware: sizes in pixels of the monitor
      int dpi = screenDpi();
      g_font = CreateFontW(-MulDiv(11, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

      DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
      // On the taskbar, but never activated by being shown or clicked
      DWORD exStyle = WS_EX_NOACTIVATE | WS_EX_APPWINDOW;
      RECT rect = { 0, 0, MulDiv(ClientWidth, dpi, 96), MulDiv(ClientHeight, dpi, 96) };
      AdjustWindowRectEx(&rect, style, FALSE, exStyle);

      // At the bottom right of the primary monitor's work area (which already
      // excludes the taskbar), clear of the edge and with extra room above the
      // taskbar
      RECT work = { 0, 0, 0, 0 };
      SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
      int width        = rect.right - rect.left;
      int height       = rect.bottom - rect.top;
      int marginRight  = MulDiv(40, dpi, 96);
      int marginBottom = MulDiv(64, dpi, 96);
      int x = work.right - width - marginRight;
      int y = work.bottom - height - marginBottom;

      if (x < work.left)
        x = work.left;
      if (y < work.top)
        y = work.top;

      HWND window = CreateWindowExW(exStyle, WindowClassName, WindowTitle, style,
        x, y, width, height,
        nullptr, nullptr, instance, nullptr);

      if (!window) {
        Logger::err("VR: Failed to create the window on the desktop");
        return 0;
      }

      int spectatorWidth = ClientWidth - 3 * Margin - QuitWidth;
      createButton(window, SpectatorButtonText, SpectatorButtonId, Margin, spectatorWidth, dpi);
      createButton(window, QuitButtonText, QuitButtonId, 2 * Margin + spectatorWidth, QuitWidth, dpi);

      // Known to the other threads before the state is read: a stop is
      // either seen here or posted
      g_window.store(window);

      if (g_windows.statusShown()) {
        showWindow(window, true);
        Logger::info("VR: A small window on the desktop shows that the game plays in VR, closing it asks whether to quit (d3d9.vrStatusWindow)");
      }

      // Until the process ends, which ends this thread with it
      MSG msg;

      while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
      }

      return 0;
    }

    bool startThread(LPTHREAD_START_ROUTINE proc) {
      HANDLE thread = CreateThread(nullptr, ThreadStack, proc, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);

      if (!thread)
        return false;

      CloseHandle(thread);
      return true;
    }

  }


  void VrStatusWindow::configure(bool enabled) {
    g_enabled = enabled;
  }


  bool VrStatusWindow::enabled() {
    return g_enabled;
  }


  void VrStatusWindow::start() {
    if (!g_enabled || !g_windows.start())
      return;

    // The thread and its window stay for the next time once they were made
    if (g_started.exchange(true))
      postShow(true);
    else if (!startThread(windowThread))
      Logger::err("VR: Failed to start the thread of the window on the desktop");
  }


  void VrStatusWindow::stop() {
    g_windows.stop();
    postShow(false);
  }


  VrDesktopWindows::Step VrStatusWindow::spectatorStep(bool spectatorOpen) {
    return g_windows.step(spectatorOpen);
  }


  void VrStatusWindow::spectatorOpened(bool success) {
    if (!success)
      g_windows.spectatorFailed();

    postShow(!success);
  }


  void VrStatusWindow::spectatorClosed() {
    postShow(true);
    Logger::info("VR: The spectator window was closed, the game plays on");
  }


  bool VrStatusWindow::closeSpectator() {
    return g_windows.closeSpectator();
  }


  void VrStatusWindow::askToQuit() {
    if (!g_quit.begin())
      return;

    if (!startThread(askThread)) {
      Logger::err("VR: Failed to ask whether to quit the game");
      g_quit.answer(false);
    }
  }


  void VrStatusWindow::applyQuit() {
    if (!g_quit.pending())
      return;

    uintptr_t main = VrGameMemory::readable(VrGame::MainSingleton, sizeof(uintptr_t))
      ? *reinterpret_cast<const uintptr_t*>(VrGame::MainSingleton) : 0;

    // Still starting: asked again at the next frame
    if (!main || !g_quit.take())
      return;

    if (!VrGameMemory::readable(main + VrGame::MainQuitGame, 1)) {
      Logger::warn("VR: The game could not be told to quit");
      g_quit.failed();
      return;
    }

    // As the console's qqq: the main loop ends after this frame
    *reinterpret_cast<volatile uint8_t*>(main + VrGame::MainQuitGame) = 1;
    Logger::info("VR: The game quits, as asked on the desktop");
  }

}
