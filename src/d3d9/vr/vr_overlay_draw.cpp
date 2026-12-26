#include "vr_overlay_draw.h"

#include "vr_math.h"
#include "vr_preview_projection.h"

namespace dxvk {

  namespace {

    struct TexturedVertex { float x, y, z, rhw, u, v; };
    struct ColoredVertex  { float x, y, z, rhw; D3DCOLOR color; };

  }


  const std::vector<VrPanelId>& vrHeadsetPanelOrder() {
    static const std::vector<VrPanelId> order = {
      VrPanelId::Menu, VrPanelId::WorldTile0, VrPanelId::WorldTile1, VrPanelId::WorldTile2, VrPanelId::WorldTile3,
      VrPanelId::WorldTile4, VrPanelId::WorldTile5, VrPanelId::WorldTile6, VrPanelId::WorldTile7,
      VrPanelId::WorldTile8, VrPanelId::QuestMarker, VrPanelId::Compass, VrPanelId::HudStand, VrPanelId::Terminal, VrPanelId::CaravanValues,
      VrPanelId::PipBoyLampBar, VrPanelId::PipBoyHint, VrPanelId::HudHead, VrPanelId::HudWrist, VrPanelId::HudPrompt,
      VrPanelId::HudCharge, VrPanelId::HudAmmo, VrPanelId::QuickWheel, VrPanelId::ButtonLegend,
    };
    return order;
  }


  D3DCOLOR vrPointerColor(const VrPointerSubmission& pointer) {
    return pointer.active ? D3DCOLOR_ARGB(255, 255, 210, 80) : D3DCOLOR_ARGB(180, 255, 170, 40);
  }


  bool vrProjectPanel(const VrPreviewPanel& panel, const VrPose& head, const VrEyeView& eye,
      const VrEyeToWindow& toWindow, VrOverlayVertex corners[4]) {
    D3DSURFACE_DESC desc;

    if (!panel.texture.ptr() || FAILED(panel.texture->GetLevelDesc(0, &desc)) || !desc.Width)
      return false;

    VrPose pose = panel.anchor == VrPanelAnchor::Head ? vrCompose(head, panel.pose) : panel.pose;
    float w = panel.width * 0.5f;
    float h = panel.width * float(desc.Height) / float(desc.Width) * 0.5f;
    const VrVector3 local[4] = { { -w, h, 0.0f }, { w, h, 0.0f }, { w, -h, 0.0f }, { -w, -h, 0.0f } };
    const float uv[4][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };

    for (uint32_t c = 0; c < 4; c++) {
      VrEyePoint point;

      if (!vrProjectToEye(eye, vrTransformPoint(pose, local[c]), point))
        return false;

      toWindow(point.u, point.v, corners[c].x, corners[c].y);
      corners[c].rhw = point.rhw;
      corners[c].u   = uv[c][0];
      corners[c].v   = uv[c][1];
    }

    return true;
  }


  bool vrProjectPointer(const VrPointerSubmission& pointer, const VrEyeView& eye,
      const VrEyeToWindow& toWindow, VrOverlayVertex ends[2]) {
    if (pointer.length <= 0.0f)
      return false;

    VrVector3 start = pointer.origin.position;
    VrVector3 end   = start + vrRotate(pointer.origin.orientation, { 0.0f, 0.0f, -pointer.length });
    VrEyePoint a, b;

    if (!vrProjectToEye(eye, start, a) || !vrProjectToEye(eye, end, b))
      return false;

    toWindow(a.u, a.v, ends[0].x, ends[0].y);
    toWindow(b.u, b.v, ends[1].x, ends[1].y);
    ends[0].rhw = a.rhw;
    ends[1].rhw = b.rhw;
    return true;
  }


  VrOverlayDraw::VrOverlayDraw(IDirect3DDevice9* device)
  : m_device(device) { }


  bool VrOverlayDraw::begin(IDirect3DSurface9* target, uint32_t width, uint32_t height) {
    // Made once: a state block of all state is large
    if (m_state == nullptr && FAILED(m_device->CreateStateBlock(D3DSBT_ALL, &m_state))) {
      m_state = nullptr;
      return false;
    }

    m_state->Capture();

    m_oldTarget = nullptr;
    m_oldDepth  = nullptr;
    m_device->GetRenderTarget(0, &m_oldTarget);
    m_device->GetDepthStencilSurface(&m_oldDepth);
    m_device->SetRenderTarget(0, target);
    m_device->SetDepthStencilSurface(nullptr);

    D3DVIEWPORT9 viewport = { 0, 0, DWORD(width), DWORD(height), 0.0f, 1.0f };
    m_device->SetViewport(&viewport);
    m_device->SetVertexShader(nullptr);
    m_device->SetPixelShader(nullptr);
    m_device->SetRenderState(D3DRS_ZENABLE, FALSE);
    m_device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    m_device->SetRenderState(D3DRS_LIGHTING, FALSE);
    m_device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    m_device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    m_device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    m_device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    m_device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    m_device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    m_device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    m_device->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    m_device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    m_device->SetRenderState(D3DRS_MULTISAMPLEMASK, 0xFFFFFFFF);
    m_device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    m_device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    m_device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    m_device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    m_device->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    m_device->SetTextureStageState(0, D3DTSS_RESULTARG, D3DTA_CURRENT);
    m_device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    m_device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    m_device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    m_device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    m_device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    m_device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    m_device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    m_device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    m_device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);

    m_began   = SUCCEEDED(m_device->BeginScene());
    m_drawing = true;
    m_mode    = Mode::None;
    return true;
  }


  void VrOverlayDraw::end() {
    if (!m_drawing)
      return;

    if (m_began)
      m_device->EndScene();

    m_device->SetTexture(0, nullptr);
    m_device->SetRenderTarget(0, m_oldTarget.ptr());
    m_device->SetDepthStencilSurface(m_oldDepth.ptr());
    m_oldTarget = nullptr;
    m_oldDepth  = nullptr;
    m_state->Apply();
    m_drawing = false;
    m_began   = false;
  }


  void VrOverlayDraw::setMode(Mode mode) {
    if (mode == m_mode)
      return;

    if (mode == Mode::Textured) {
      m_device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
      m_device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
      m_device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
      m_device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
      m_device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    } else {
      m_device->SetTexture(0, nullptr);
      m_device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
      m_device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
      m_device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
      m_device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
      m_device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
      m_device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    }

    m_mode = mode;
  }


  void VrOverlayDraw::quad(IDirect3DTexture9* texture, bool premultiplied, const VrOverlayVertex corners[4]) {
    if (!m_drawing || !texture)
      return;

    setMode(Mode::Textured);
    m_device->SetRenderState(D3DRS_SRCBLEND, premultiplied ? D3DBLEND_ONE : D3DBLEND_SRCALPHA);
    m_device->SetTexture(0, texture);

    TexturedVertex vertices[4];

    for (uint32_t c = 0; c < 4; c++)
      vertices[c] = { corners[c].x, corners[c].y, 0.5f, corners[c].rhw, corners[c].u, corners[c].v };

    m_device->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, vertices, sizeof(TexturedVertex));
  }


  void VrOverlayDraw::image(IDirect3DTexture9* texture, bool premultiplied, const VrSpectatorRect& rect) {
    if (rect.width() <= 0.0f || rect.height() <= 0.0f)
      return;

    // Half a pixel to the left and up: D3D9 samples texels at their corners
    float l = rect.left - 0.5f, t = rect.top - 0.5f, r = rect.right - 0.5f, b = rect.bottom - 0.5f;
    const VrOverlayVertex corners[4] = {
      { l, t, 1.0f, 0.0f, 0.0f }, { r, t, 1.0f, 1.0f, 0.0f },
      { r, b, 1.0f, 1.0f, 1.0f }, { l, b, 1.0f, 0.0f, 1.0f },
    };
    quad(texture, premultiplied, corners);
  }


  void VrOverlayDraw::fill(const VrSpectatorRect& rect, D3DCOLOR color) {
    if (!m_drawing || rect.width() <= 0.0f || rect.height() <= 0.0f)
      return;

    setMode(Mode::Colored);
    ColoredVertex vertices[4] = {
      { rect.left,  rect.top,    0.5f, 1.0f, color },
      { rect.right, rect.top,    0.5f, 1.0f, color },
      { rect.right, rect.bottom, 0.5f, 1.0f, color },
      { rect.left,  rect.bottom, 0.5f, 1.0f, color },
    };
    m_device->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, vertices, sizeof(ColoredVertex));
  }


  void VrOverlayDraw::line(const VrOverlayVertex ends[2], D3DCOLOR color) {
    if (!m_drawing)
      return;

    setMode(Mode::Colored);
    ColoredVertex vertices[2] = {
      { ends[0].x, ends[0].y, 0.5f, ends[0].rhw, color },
      { ends[1].x, ends[1].y, 0.5f, ends[1].rhw, color },
    };
    m_device->DrawPrimitiveUP(D3DPT_LINELIST, 1, vertices, sizeof(ColoredVertex));
  }

}
