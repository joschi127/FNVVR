#pragma once

#include <string>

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
   * All images are device local and never mapped. They are made on the first
   * frame whose settings ask for them (the bloom's image and the colour table
   * have settings of their own) and let go when the settings no longer do, so
   * that switched off it costs nothing. Only the pipelines stay for the next
   * time, once they were needed. Only used on the game's main thread, the
   * commands run on DXVK's CS thread.
   */
  class VrPostProcess {

  public:

    /// Creates nothing on the GPU yet, see apply
    VrPostProcess(IDirect3DDevice9* device, const VrPostProcessConfig& config);

    ~VrPostProcess();

    VrPostProcess             (const VrPostProcess&) = delete;
    VrPostProcess& operator = (const VrPostProcess&) = delete;

    /**
     * \brief Changes the settings from the next apply on
     *
     * Lets go of the images the new settings do not need; the GPU's last use
     * of them keeps them until it is done. After a failure this is a new try.
     */
    void setConfig(const VrPostProcessConfig& config);

    /// The settings in use, each in its range
    const VrPostProcessConfig& config() const { return m_config; }

    /// Whether apply changes the eyes
    bool active() const { return !m_failed && vrPostProcessActive(m_config); }

    VrPostProcessStatus status() const;

    /**
     * \brief Records the pass for both eyes, if it is active
     *
     * Creates what is missing, and the images again when the eyes' size or
     * format changes. After a failure, which is logged, it does nothing until
     * the settings change.
     */
    void apply(IDirect3DTexture9* const eyes[VrEyeCount]);

  private:

    void preparePipelines();

    void prepareLut();

    void prepareImages(const DxvkImageCreateInfo& eye);

    void createOutput(const DxvkImageCreateInfo& eye);

    void createBloom(const DxvkImageCreateInfo& eye);

    void initImage(const Rc<DxvkImage>& image);

    void releaseImages();

    void releaseLut();

    void fail(const std::string& reason);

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
    uint32_t              m_lutSize  = 0;
    /// The table's file was read, or refused, since the settings asked for it
    bool                  m_lutTried = false;
    bool                  m_failed   = false;
    bool                  m_logged   = false;

  };

}
