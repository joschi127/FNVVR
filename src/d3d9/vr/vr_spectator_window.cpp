#include <algorithm>
#include <vector>

#include <windows.h>

#include "../../util/log/log.h"
#include "../../util/util_string.h"

#include "vr_overlay_draw.h"
#include "vr_own_present.h"
#include "vr_preview_panels.h"
#include "vr_preview_projection.h"
#include "vr_spectator_window.h"
#include "vr_status_window.h"

namespace dxvk {

  namespace {

    constexpr const wchar_t* WindowClassName = L"DxvkVrSpectatorWindow";
    constexpr const wchar_t* WindowTitle     = L"Fallout: New Vegas VR (spectator view)";

    VrSpectatorConfig g_config;

    // Panels shown in perspective where the 2D HUD has no place for them:
    // in the world, or at a hand while it is being used
    const VrPanelId WorldPanels[] = {
      VrPanelId::WorldTile0, VrPanelId::WorldTile1, VrPanelId::WorldTile2, VrPanelId::WorldTile3,
      VrPanelId::WorldTile4, VrPanelId::WorldTile5, VrPanelId::WorldTile6, VrPanelId::WorldTile7,
      VrPanelId::WorldTile8, VrPanelId::QuestMarker,
    };

    const VrPanelId UsedPanels[] = {
      VrPanelId::Terminal, VrPanelId::CaravanValues, VrPanelId::PipBoyLampBar, VrPanelId::PipBoyHint,
      VrPanelId::QuickWheel,
    };

    LRESULT CALLBACK spectatorWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
      switch (message) {
        // Opened from the small window on the desktop, it goes and that one
        // comes back. It is only hidden here: its swapchain is released with
        // the window by the renderer, between two frames. Otherwise closing
        // asks whether to quit the game; the window stays open either way,
        // the game ends it when it quits. Minimise it to hide it
        case WM_CLOSE:
          if (VrStatusWindow::closeSpectator())
            ShowWindow(window, SW_HIDE);
          else
            VrStatusWindow::askToQuit();
          return 0;

        // Nobody points at it: no cursor in front of the picture
        case WM_SETCURSOR:
          if (LOWORD(lParam) == HTCLIENT) {
            SetCursor(nullptr);
            return TRUE;
          }
          break;

        // Never active, so that the game keeps the focus
        case WM_MOUSEACTIVATE:
          return MA_NOACTIVATE;
      }

      return DefWindowProcW(window, message, wParam, lParam);
    }

    bool registerWindowClass() {
      WNDCLASSW windowClass = { };
      windowClass.lpfnWndProc   = spectatorWindowProc;
      windowClass.hInstance     = GetModuleHandleW(nullptr);
      windowClass.hbrBackground = HBRUSH(GetStockObject(BLACK_BRUSH));
      windowClass.lpszClassName = WindowClassName;

      return RegisterClassW(&windowClass) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }

    struct MonitorSearch {
      uint32_t wanted = 0;
      uint32_t index  = 0;
      RECT     rect   = { };
      bool     found  = false;
    };

    BOOL CALLBACK monitorCallback(HMONITOR, HDC, LPRECT rect, LPARAM data) {
      auto* search = reinterpret_cast<MonitorSearch*>(data);

      // Numbered from 1 in the order Windows lists them
      if (++search->index == search->wanted) {
        search->rect  = *rect;
        search->found = true;
        return FALSE;
      }

      return TRUE;
    }

    /// The monitor's area: d3d9.vrSpectatorMonitor, 0 or an unknown number for the primary one
    RECT monitorRect(uint32_t monitor) {
      if (monitor) {
        MonitorSearch search;
        search.wanted = monitor;
        EnumDisplayMonitors(nullptr, nullptr, monitorCallback, LPARAM(&search));

        if (search.found)
          return search.rect;

        Logger::warn(str::format("VR: d3d9.vrSpectatorMonitor: there is no monitor ", monitor, ", the primary one is used"));
      }

      MONITORINFO info = { };
      info.cbSize = sizeof(info);
      HMONITOR primary = MonitorFromPoint(POINT { 0, 0 }, MONITOR_DEFAULTTOPRIMARY);

      if (primary && GetMonitorInfoW(primary, &info))
        return info.rcMonitor;

      return RECT { 0, 0, std::max(GetSystemMetrics(SM_CXSCREEN), 1), std::max(GetSystemMetrics(SM_CYSCREEN), 1) };
    }

    float textureAspect(const VrPreviewPanel& panel) {
      D3DSURFACE_DESC desc;

      if (!panel.texture.ptr() || FAILED(panel.texture->GetLevelDesc(0, &desc)) || !desc.Height)
        return 0.0f;

      return float(desc.Width) / float(desc.Height);
    }

  }


  VrSpectatorWindow::VrSpectatorWindow(IDirect3DDevice9* device, HWND window, uint32_t width, uint32_t height)
  : m_device(device), m_window(window), m_width(width), m_height(height), m_config(g_config) { }


  VrSpectatorWindow::~VrSpectatorWindow() {
    m_overlay = nullptr;
    m_swapChain = nullptr;
    DestroyWindow(m_window);
  }


  void VrSpectatorWindow::configure(const VrSpectatorConfig& config) {
    g_config = config;
  }


  const VrSpectatorConfig& VrSpectatorWindow::config() {
    return g_config;
  }


  std::unique_ptr<VrSpectatorWindow> VrSpectatorWindow::create(IDirect3DDevice9* device, bool onDemand) {
    if (!(g_config.enabled || onDemand) || !registerWindowClass())
      return nullptr;

    RECT monitor = monitorRect(g_config.monitor);
    LONG left, top, windowWidth, windowHeight;
    DWORD style;
    uint32_t width, height;

    if (g_config.fullscreen) {
      // A borderless window over the whole monitor, which Windows treats as
      // fullscreen without the game's device losing anything
      style        = WS_POPUP;
      left         = monitor.left;
      top          = monitor.top;
      windowWidth  = monitor.right - monitor.left;
      windowHeight = monitor.bottom - monitor.top;
      width        = uint32_t(std::max(windowWidth, 1l));
      height       = uint32_t(std::max(windowHeight, 1l));
    } else {
      LONG monitorWidth = std::max(monitor.right - monitor.left, 1l);
      style  = WS_OVERLAPPEDWINDOW;
      width  = std::max(320u, std::min(g_config.windowWidth, uint32_t(monitorWidth)));
      height = std::max(1u, width * 9u / 16u);

      RECT rect = { 0, 0, LONG(width), LONG(height) };
      AdjustWindowRect(&rect, style, FALSE);
      windowWidth  = rect.right - rect.left;
      windowHeight = rect.bottom - rect.top;
      left = monitor.left + 40;
      top  = monitor.top + 40;
    }

    // The game pauses when it loses the focus, so the window must never take it
    DWORD exStyle = WS_EX_NOACTIVATE;

    // On the taskbar, whose menu closes it: fullscreen it has no title bar
    if (onDemand) {
      exStyle |= WS_EX_APPWINDOW;
      style   |= WS_SYSMENU;
    }

    HWND window = CreateWindowExW(exStyle, WindowClassName, WindowTitle,
      style, left, top, windowWidth, windowHeight, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);

    if (!window) {
      Logger::err("VR: Failed to create the spectator window");
      return nullptr;
    }

    ShowWindow(window, SW_SHOWNA);

    std::unique_ptr<VrSpectatorWindow> spectator(new VrSpectatorWindow(device, window, width, height));

    D3DPRESENT_PARAMETERS params = { };
    params.BackBufferWidth        = width;
    params.BackBufferHeight       = height;
    params.BackBufferFormat       = D3DFMT_X8R8G8B8;
    params.BackBufferCount        = 1;
    params.SwapEffect             = D3DSWAPEFFECT_DISCARD;
    params.hDeviceWindow          = window;
    params.Windowed               = TRUE;
    // Never waits for the monitor: the headset paces the frames
    params.PresentationInterval   = D3DPRESENT_INTERVAL_IMMEDIATE;

    if (FAILED(device->CreateAdditionalSwapChain(&params, &spectator->m_swapChain))) {
      Logger::err("VR: Failed to create the spectator window's swapchain");
      return nullptr;
    }

    static const char* HudNames[] = { "off", "2d", "vr" };
    Logger::info(str::format("VR: Spectator window ", width, "x", height,
      g_config.fullscreen ? " fullscreen" : " in a window",
      ", ", g_config.eye == VrEye::Left ? "left" : "right", " eye, field of view ", g_config.fov,
      ", HUD ", HudNames[std::min(uint32_t(g_config.hud), 2u)]));
    return spectator;
  }


  void VrSpectatorWindow::presentEyes(IDirect3DTexture9* const eyes[VrEyeCount],
      const std::array<VrEyeView, VrEyeCount>& views) {
    if (!ready())
      return;

    uint32_t eye = std::min(uint32_t(m_config.eye), VrEyeCount - 1);
    Com<IDirect3DSurface9> backBuffer;
    Com<IDirect3DSurface9> source;
    D3DSURFACE_DESC desc;

    if (!eyes[eye] || FAILED(eyes[eye]->GetSurfaceLevel(0, &source)) || FAILED(source->GetDesc(&desc))
     || FAILED(m_swapChain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)))
      return;

    VrSpectatorCrop crop = vrSpectatorCrop(views[eye].fov, float(m_width) / float(m_height), m_config.fov);
    RECT part = {
      LONG(crop.u0 * float(desc.Width) + 0.5f), LONG(crop.v0 * float(desc.Height) + 0.5f),
      LONG(crop.u1 * float(desc.Width) + 0.5f), LONG(crop.v1 * float(desc.Height) + 0.5f),
    };

    if (part.right <= part.left || part.bottom <= part.top)
      part = RECT { 0, 0, LONG(desc.Width), LONG(desc.Height) };

    m_device->StretchRect(source.ptr(), &part, backBuffer.ptr(), nullptr, D3DTEXF_LINEAR);

    if (VrPreviewPanels::enabled()) {
      if (!m_overlay)
        m_overlay = std::make_unique<VrOverlayDraw>(m_device);

      if (m_overlay->begin(backBuffer.ptr(), m_width, m_height)) {
        drawEyeOverlays(views, crop);
        m_overlay->end();
      }
    }

    present();
  }


  void VrSpectatorWindow::presentScreen(IDirect3DTexture9* image) {
    if (!ready())
      return;

    Com<IDirect3DSurface9> backBuffer;
    Com<IDirect3DSurface9> source;
    D3DSURFACE_DESC desc;

    if (!image || FAILED(image->GetSurfaceLevel(0, &source)) || FAILED(source->GetDesc(&desc)) || !desc.Height
     || FAILED(m_swapChain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)))
      return;

    // Black bars where the screen's aspect is not the window's
    m_device->ColorFill(backBuffer.ptr(), nullptr, D3DCOLOR_XRGB(0, 0, 0));

    VrSpectatorRect area = { 0.0f, 0.0f, float(m_width), float(m_height) };
    VrSpectatorRect fit  = vrSpectatorFit(float(desc.Width), float(desc.Height), area);
    RECT target = { LONG(fit.left + 0.5f), LONG(fit.top + 0.5f), LONG(fit.right + 0.5f), LONG(fit.bottom + 0.5f) };

    if (target.right > target.left && target.bottom > target.top)
      m_device->StretchRect(source.ptr(), nullptr, backBuffer.ptr(), &target, D3DTEXF_LINEAR);

    present();
  }


  bool VrSpectatorWindow::ready() {
    // Closed or minimised: no copy, no drawing, no present. Hidden panels'
    // textures go back to their owners on the way
    VrPreviewPanels::releaseHidden();
    return IsWindowVisible(m_window) && !IsIconic(m_window);
  }


  void VrSpectatorWindow::present() {
    VrOwnPresent own;
    HRESULT result = m_swapChain->Present(nullptr, nullptr, nullptr, nullptr, 0);

    if (FAILED(result) && !m_loggedFailure) {
      Logger::warn(str::format("VR: The spectator window could not be presented: ", result));
      m_loggedFailure = true;
    }
  }


  void VrSpectatorWindow::drawEyeOverlays(const std::array<VrEyeView, VrEyeCount>& views, const VrSpectatorCrop& crop) {
    const VrEyeView& eye = views[std::min(uint32_t(m_config.eye), VrEyeCount - 1)];
    VrPose head = vrHeadFromEyes(views[0], views[1]);
    float width = float(m_width), height = float(m_height);
    VrEyeToWindow toWindow = [crop, width, height] (float u, float v, float& x, float& y) {
      vrSpectatorMapPoint(crop, u, v, width, height, x, y);
    };

    auto project = [&] (VrPanelId id) {
      VrPreviewPanel panel;
      VrOverlayVertex corners[4];

      if (VrPreviewPanels::panel(id, panel) && vrProjectPanel(panel, head, eye, toWindow, corners))
        m_overlay->quad(panel.texture.ptr(), panel.premultiplied, corners);
    };

    if (m_config.hud == VrSpectatorHud::Vr) {
      // As in the headset: every panel and the lasers in perspective
      for (VrPanelId id : vrHeadsetPanelOrder())
        project(id);

      for (uint32_t hand = 0; hand < VrHandCount; hand++) {
        VrPointerSubmission pointer;
        VrOverlayVertex ends[2];

        if (VrPreviewPanels::pointer(VrHand(hand), pointer) && vrProjectPointer(pointer, eye, toWindow, ends))
          m_overlay->line(ends, vrPointerColor(pointer));
      }

      return;
    }

    // The tiles in the world belong to the world, also without a HUD
    for (VrPanelId id : WorldPanels)
      project(id);

    if (m_config.hud == VrSpectatorHud::Flat) {
      for (VrPanelId id : UsedPanels)
        project(id);

      drawFlatHud();
    }

    drawMenu();
  }


  void VrSpectatorWindow::drawMenu() {
    // A menu fills the monitor as in a flat game, over the dimmed world:
    // where the headset shows it on a panel in the room, the window would
    // show it small or cut off
    VrPreviewPanel menu;

    if (!VrPreviewPanels::panel(VrPanelId::Menu, menu))
      return;

    D3DSURFACE_DESC desc;

    if (FAILED(menu.texture->GetLevelDesc(0, &desc)) || !desc.Height)
      return;

    VrSpectatorRect area = { 0.0f, 0.0f, float(m_width), float(m_height) };
    uint32_t dim = uint32_t(std::clamp(m_config.menuDim, 0.0f, 1.0f) * 255.0f + 0.5f);

    if (dim)
      m_overlay->fill(area, D3DCOLOR_ARGB(dim, 0, 0, 0));

    m_overlay->image(menu.texture.ptr(), menu.premultiplied, vrSpectatorFit(float(desc.Width), float(desc.Height), area));
  }


  void VrSpectatorWindow::drawFlatHud() {
    VrPreviewPanel compass, head, stand, wrist;
    VrSpectatorHudImages images;

    if (VrPreviewPanels::panel(VrPanelId::Compass, compass))
      images.compass = textureAspect(compass);

    if (VrPreviewPanels::panel(VrPanelId::HudHead, head))
      images.head = textureAspect(head);

    if (VrPreviewPanels::panel(VrPanelId::HudStand, stand))
      images.stand = textureAspect(stand);

    if (VrPreviewPanels::panel(VrPanelId::HudWrist, wrist))
      images.wrist = textureAspect(wrist);

    VrSpectatorHudLayout layout = vrSpectatorHudLayout(float(m_width), float(m_height), images, m_config.compassWidth);

    if (images.head > 0.0f)
      m_overlay->image(head.texture.ptr(), head.premultiplied, layout.head);

    if (images.compass > 0.0f)
      m_overlay->image(compass.texture.ptr(), compass.premultiplied, layout.compass);

    if (images.stand > 0.0f)
      m_overlay->image(stand.texture.ptr(), stand.premultiplied, layout.stand);

    if (layout.wrist.width() > 0.0f)
      m_overlay->image(wrist.texture.ptr(), wrist.premultiplied, layout.wrist);
  }

}
