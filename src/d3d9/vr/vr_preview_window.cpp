#include <algorithm>

#include <windows.h>

#include "../../util/log/log.h"
#include "../../util/util_string.h"

#include "vr_overlay_draw.h"
#include "vr_own_present.h"
#include "vr_preview_panels.h"
#include "vr_preview_projection.h"
#include "vr_preview_window.h"

namespace dxvk {

  namespace {

    constexpr const wchar_t* WindowClassName = L"DxvkVrPreviewWindow";
    constexpr const wchar_t* WindowTitle     = L"VR preview (left eye | right eye)";

    // Width of the window's client area, the height follows the eye aspect
    // ratio: d3d9.vrPreviewWidth, at most the screen's width
    uint32_t g_previewWidth = VrPreviewWindow::DefaultWidth;
    bool     g_previewPanels = false;

    LRESULT CALLBACK previewWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
      // The swapchain needs the window, so closing it only hides it
      if (message == WM_CLOSE) {
        ShowWindow(window, SW_HIDE);
        return 0;
      }

      return DefWindowProcW(window, message, wParam, lParam);
    }

    bool registerWindowClass() {
      WNDCLASSW windowClass = { };
      windowClass.lpfnWndProc   = previewWindowProc;
      windowClass.hInstance     = GetModuleHandleW(nullptr);
      windowClass.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));  // IDC_ARROW
      windowClass.lpszClassName = WindowClassName;

      return RegisterClassW(&windowClass) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }

  }


  VrPreviewWindow::VrPreviewWindow(IDirect3DDevice9* device, HWND window)
  : m_device(device), m_window(window) { }


  VrPreviewWindow::~VrPreviewWindow() {
    m_swapChain = nullptr;
    DestroyWindow(m_window);
  }


  void VrPreviewWindow::setWidth(uint32_t width) {
    g_previewWidth = width;
  }


  void VrPreviewWindow::setPanels(bool panels) {
    g_previewPanels = panels;
  }


  bool VrPreviewWindow::panels() {
    return g_previewPanels && VrPreviewPanels::enabled();
  }


  std::unique_ptr<VrPreviewWindow> VrPreviewWindow::create(
          IDirect3DDevice9*     device,
    const VrExtent&             eyeExtent) {
    if (!eyeExtent.width || !eyeExtent.height || !registerWindowClass())
      return nullptr;

    uint32_t width  = std::max(VrPreviewWindow::MinWidth,
      std::min(g_previewWidth, uint32_t(std::max(GetSystemMetrics(SM_CXSCREEN), 1))));
    uint32_t height = std::max(1u, uint32_t(uint64_t(width) * eyeExtent.height / (2u * eyeExtent.width)));

    RECT rect = { 0, 0, LONG(width), LONG(height) };
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);

    LONG windowWidth  = rect.right - rect.left;
    LONG windowHeight = rect.bottom - rect.top;

    // Right edge of the screen, so that the game window keeps its menus visible
    LONG left = std::max(0l, LONG(GetSystemMetrics(SM_CXSCREEN)) - windowWidth);

    // The game pauses when it loses the focus, so the preview must never take it
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE, WindowClassName, WindowTitle,
      WS_OVERLAPPEDWINDOW, left, 0, windowWidth, windowHeight,
      nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);

    if (!window)
      return nullptr;

    ShowWindow(window, SW_SHOWNA);

    std::unique_ptr<VrPreviewWindow> preview(new VrPreviewWindow(device, window));
    preview->m_width  = width;
    preview->m_height = height;

    D3DPRESENT_PARAMETERS params = { };
    params.BackBufferWidth        = width;
    params.BackBufferHeight       = height;
    params.BackBufferFormat       = D3DFMT_X8R8G8B8;
    params.BackBufferCount        = 1;
    params.SwapEffect             = D3DSWAPEFFECT_DISCARD;
    params.hDeviceWindow          = window;
    params.Windowed               = TRUE;
    params.PresentationInterval   = D3DPRESENT_INTERVAL_IMMEDIATE;

    if (FAILED(device->CreateAdditionalSwapChain(&params, &preview->m_swapChain))) {
      Logger::err("VR: Failed to create the preview swapchain");
      return nullptr;
    }

    Logger::info(str::format("VR: Preview window ", width, "x", height));
    return preview;
  }


  void VrPreviewWindow::present(IDirect3DTexture9* eyes[VrEyeCount], const std::array<VrEyeView, VrEyeCount>& views) {
    Com<IDirect3DSurface9> backBuffer;

    if (FAILED(m_swapChain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)))
      return;

    const LONG half = LONG(m_width / 2);

    for (uint32_t i = 0; i < VrEyeCount; i++) {
      Com<IDirect3DSurface9> source;

      if (FAILED(eyes[i]->GetSurfaceLevel(0, &source)))
        return;

      RECT target = { LONG(i) * half, 0, LONG(i + 1) * half, LONG(m_height) };
      m_device->StretchRect(source.ptr(), nullptr, backBuffer.ptr(), &target, D3DTEXF_LINEAR);
    }

    if (panels())
      drawOverlays(backBuffer.ptr(), views);

    VrOwnPresent own;
    m_swapChain->Present(nullptr, nullptr, nullptr, nullptr, 0);
  }


  void VrPreviewWindow::drawOverlays(IDirect3DSurface9* target, const std::array<VrEyeView, VrEyeCount>& views) {
    if (!m_overlay)
      m_overlay = std::make_unique<VrOverlayDraw>(m_device);

    if (!m_overlay->begin(target, m_width, m_height))
      return;

    float half = float(m_width / 2);
    float height = float(m_height);
    VrPose head = vrHeadFromEyes(views[0], views[1]);

    for (uint32_t e = 0; e < VrEyeCount; e++) {
      float left = float(e) * half;
      VrEyeToWindow toWindow = [left, half, height] (float u, float v, float& x, float& y) {
        x = left + u * half;
        y = v * height;
      };

      for (VrPanelId id : vrHeadsetPanelOrder()) {
        VrPreviewPanel panel;
        VrOverlayVertex corners[4];

        if (VrPreviewPanels::panel(id, panel) && vrProjectPanel(panel, head, views[e], toWindow, corners))
          m_overlay->quad(panel.texture.ptr(), panel.premultiplied, corners);
      }

      for (uint32_t hand = 0; hand < VrHandCount; hand++) {
        VrPointerSubmission pointer;
        VrOverlayVertex ends[2];

        if (VrPreviewPanels::pointer(VrHand(hand), pointer) && vrProjectPointer(pointer, views[e], toWindow, ends))
          m_overlay->line(ends, vrPointerColor(pointer));
      }
    }

    m_overlay->end();
  }

}
