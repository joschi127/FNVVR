#pragma once

#include <array>
#include <memory>

#include "../d3d9_include.h"

#include "../../util/com/com_pointer.h"

#include "vr_spectator_view.h"
#include "vr_types.h"

namespace dxvk {

  class VrOverlayDraw;

  /**
   * \brief Window on the monitor that shows what the player sees
   *
   * One eye, undistorted and cropped to a flat field of view, with the
   * interface as d3d9.vrSpectatorHud says. For people watching and for
   * recording. It has its own swapchain on the game's device, so the game's
   * window stays hidden as in VR. It never takes the focus: the game pauses
   * without it.
   *
   * The window belongs to the thread that creates it, which has to be the
   * thread that pumps the game's messages.
   */
  class VrSpectatorWindow {

  public:

    ~VrSpectatorWindow();

    /// Settings of the windows made from now on, see d3d9.vrSpectator*
    static void configure(const VrSpectatorConfig& config);

    static const VrSpectatorConfig& config();

    /**
     * \brief Creates the window and its swapchain
     *
     * \param [in] device The game's device
     * \param [in] onDemand Whether the player asked for it on the desktop
     *    (VrStatusWindow), also when d3d9.vrSpectator is off. It is on the
     *    taskbar then, where a fullscreen window can be closed too
     * \returns \c nullptr if it is off, or the window or swapchain could not be created
     */
    static std::unique_ptr<VrSpectatorWindow> create(IDirect3DDevice9* device, bool onDemand);

    /**
     * \brief Shows a frame of the world
     *
     * \param [in] eyes Eye textures, indexed by VrEye
     * \param [in] views Eye poses and fields of view the eyes were rendered with
     */
    void presentEyes(IDirect3DTexture9* const eyes[VrEyeCount], const std::array<VrEyeView, VrEyeCount>& views);

    /**
     * \brief Shows a screen without the world, such as the main menu
     * \param [in] image The screen, fitted into the window
     */
    void presentScreen(IDirect3DTexture9* image);

  private:

    VrSpectatorWindow(IDirect3DDevice9* device, HWND window, uint32_t width, uint32_t height);

    void drawEyeOverlays(const std::array<VrEyeView, VrEyeCount>& views, const VrSpectatorCrop& crop);

    void drawMenu();

    void drawFlatHud();

    /// Whether the window is to be drawn: not when closed or minimised
    bool ready();

    void present();

    IDirect3DDevice9*              m_device;
    HWND                           m_window;
    uint32_t                       m_width;
    uint32_t                       m_height;
    VrSpectatorConfig              m_config;
    Com<IDirect3DSwapChain9>       m_swapChain;
    std::unique_ptr<VrOverlayDraw> m_overlay;
    bool                           m_loggedFailure = false;

  };

}
