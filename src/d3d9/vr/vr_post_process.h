#pragma once

#include <memory>

#include "../d3d9_include.h"

#include "../../dxvk/dxvk_image.h"

#include "vr_post_process_rules.h"
#include "vr_types.h"

namespace dxvk {

  class D3D9DeviceEx;
  class VrPostPipelines;

  /**
   * \brief Sharpens and grades the finished eyes (d3d9.vrPostProcess)
   *
   * Runs compute shaders over each eye after everything is drawn into it and
   * before the frame is flushed for the backend, so the headset, the
   * spectator and preview windows and captures all show the result. The
   * panels are images of their own and stay as they are.
   *
   * An eye is read while its result goes to a second image of the same
   * size, which is then copied back: the eye's image itself needs no other
   * usage and stays where the runtime knows it. Both eyes share that image.
   *
   * All images are device local and never mapped. The bloom's image and the
   * colour table only exist if their settings ask for them. Only used on
   * the game's main thread, the commands run on DXVK's CS thread.
   */
  class VrPostProcess {

  public:

    /**
     * \brief Creates the pass
     * \returns \c nullptr if the settings change nothing, or on failure
     */
    static std::unique_ptr<VrPostProcess> create(IDirect3DDevice9* device, const VrPostProcessConfig& config);

    ~VrPostProcess();

    VrPostProcess             (const VrPostProcess&) = delete;
    VrPostProcess& operator = (const VrPostProcess&) = delete;

    /**
     * \brief Records the pass for both eyes
     *
     * Creates the images on the first call and again when the eyes' size or
     * format changes. After a failure, which is logged once, it does nothing.
     */
    void apply(IDirect3DTexture9* const eyes[VrEyeCount]);

  private:

    VrPostProcess(D3D9DeviceEx* device, const VrPostProcessConfig& config);

    void createPipelines();

    void loadLut();

    bool prepareImages(const DxvkImageCreateInfo& eye);

    void releaseImages();

    D3D9DeviceEx*         m_device;
    VrPostProcessConfig   m_config;
    Rc<VrPostPipelines>   m_pipelines;

    /// Eye the images were made for
    VkExtent3D            m_extent = { };
    VkFormat              m_format = VK_FORMAT_UNDEFINED;
    bool                  m_swapRb = false;
    bool                  m_dither = false;

    Rc<DxvkImage>         m_output;
    Rc<DxvkImage>         m_bloom;
    Rc<DxvkImage>         m_lut;
    uint32_t              m_lutSize = 0;
    bool                  m_failed  = false;

  };

}
