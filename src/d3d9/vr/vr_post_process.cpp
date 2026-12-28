#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

#include "../d3d9_device.h"
#include "../d3d9_texture.h"

#include "../../util/log/log.h"
#include "../../util/util_string.h"

#include "vr_module_path.h"
#include "vr_post_process.h"

#include <d3d9_vr_post.h>
#include <d3d9_vr_post_bloom.h>

namespace dxvk {

  namespace {

    /// Push constants of d3d9_vr_post_bloom.comp
    struct BloomConstants {
      uint32_t width;
      uint32_t height;
      uint32_t sampler;
      uint32_t mode;
      float    threshold;
    };

    constexpr uint32_t BloomBright = 0;
    constexpr uint32_t BloomDown   = 1;
    constexpr uint32_t BloomUp     = 2;

    constexpr VkFormat LutFormat = VK_FORMAT_A2B10G10R10_UNORM_PACK32;

    Rc<DxvkImageView> createView(const Rc<DxvkImage>& image, VkImageUsageFlagBits usage, uint32_t mip) {
      bool storage = usage == VK_IMAGE_USAGE_STORAGE_BIT;

      DxvkImageViewKey key;
      key.viewType   = image->info().type == VK_IMAGE_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
      key.usage      = usage;
      key.format     = image->info().format;
      key.layout     = storage ? VK_IMAGE_LAYOUT_GENERAL : image->info().layout;
      key.aspects    = VK_IMAGE_ASPECT_COLOR_BIT;
      key.mipIndex   = uint8_t(mip);
      key.mipCount   = 1;
      key.layerIndex = 0;
      key.layerCount = 1;
      return image->createView(key);
    }

    void computeBarrier(const Rc<DxvkCommandList>& cmd, VkPipelineStageFlags2 dstStages, VkAccessFlags2 dstAccess) {
      VkMemoryBarrier2 barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
      barrier.srcStageMask  = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
      barrier.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
      barrier.dstStageMask  = dstStages;
      barrier.dstAccessMask = dstAccess;

      VkDependencyInfo info = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
      info.memoryBarrierCount = 1;
      info.pMemoryBarriers    = &barrier;

      cmd->cmdPipelineBarrier(DxvkCmdBuffer::ExecBuffer, &info);
    }

    /// Full path of the colour table
    std::filesystem::path lutPath(const std::string& name) {
      std::wstring path = str::tows(name.c_str());
      return vrIsAbsolutePath(name) ? path : vrModuleDirectory() + L"fnvvr\\" + path;
    }

    bool readLut(const std::string& name, VrPostLut& lut, std::string& error) {
      std::ifstream file(lutPath(name), std::ios::binary);

      if (!file) {
        error = "the file cannot be opened";
        return false;
      }

      // Told apart by the content, not by the name
      if (file.peek() != 0x89)
        return vrParseCubeLut(file, lut, error);

      file.seekg(0, std::ios::end);
      std::streamoff size = file.tellg();
      file.seekg(0, std::ios::beg);

      if (size <= 0 || size > std::streamoff(VrPostLutMaxFile)) {
        error = "the PNG file is too large";
        return false;
      }

      std::vector<uint8_t> data(static_cast<size_t>(size));

      if (!file.read(reinterpret_cast<char*>(data.data()), size)) {
        error = "the file cannot be read";
        return false;
      }

      return vrParsePngLut(data.data(), data.size(), lut, error);
    }

  }


  /**
   * \brief The pass's pipelines and what one eye's commands need
   *
   * Referenced by the recorded commands and by every command list that uses
   * the pipelines, so they are destroyed after the GPU is done with them.
   */
  class VrPostPipelines : public RcObject {

  public:

    /// The images and constants of one eye
    struct Eye {
      Rc<DxvkImage>   image;
      Rc<DxvkImage>   output;
      Rc<DxvkImage>   bloom;
      Rc<DxvkImage>   lut;
      VrPostConstants constants;
      float           bloomThreshold = 1.0f;
    };

    VrPostPipelines(DxvkDevice* device)
    : m_device(device) {
      static const std::array<DxvkDescriptorSetLayoutBinding, 4> postBindings = {{
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },
      }};

      DxvkSamplerKey samplerKey = { };
      samplerKey.setFilter(VK_FILTER_LINEAR, VK_FILTER_LINEAR, VK_SAMPLER_MIPMAP_MODE_NEAREST);
      samplerKey.setAddressModes(VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
      samplerKey.setUsePixelCoordinates(false);
      m_sampler = m_device->createSampler(samplerKey);

      m_postLayout = m_device->createBuiltInPipelineLayout(DxvkPipelineLayoutFlag::UsesSamplerHeap,
        VK_SHADER_STAGE_COMPUTE_BIT, sizeof(VrPostConstants), postBindings.size(), postBindings.data());
      m_post = m_device->createBuiltInComputePipeline(m_postLayout,
        util::DxvkBuiltInShaderStage(d3d9_vr_post, nullptr));
    }


    ~VrPostPipelines() {
      auto vk = m_device->vkd();
      vk->vkDestroyPipeline(vk->device(), m_post, nullptr);
      vk->vkDestroyPipeline(vk->device(), m_bloom, nullptr);
    }


    /**
     * \brief Creates the bloom's pipeline if it does not exist yet
     *
     * On the main thread, before the first eye with bloom is handed to the CS
     * thread: commands without bloom, which may still wait there, do not look
     * at it.
     */
    void prepareBloom() {
      if (m_bloom != VK_NULL_HANDLE)
        return;

      static const std::array<DxvkDescriptorSetLayoutBinding, 2> bindings = {{
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },
      }};

      m_bloomLayout = m_device->createBuiltInPipelineLayout(DxvkPipelineLayoutFlag::UsesSamplerHeap,
        VK_SHADER_STAGE_COMPUTE_BIT, sizeof(BloomConstants), bindings.size(), bindings.data());
      m_bloom = m_device->createBuiltInComputePipeline(m_bloomLayout,
        util::DxvkBuiltInShaderStage(d3d9_vr_post_bloom, nullptr));
    }


    /// Records one eye, on the CS thread
    void record(DxvkContext* ctx, const Eye& eye) {
      // DXVK may have left the eye in the layout of a render target or a copy
      ctx->releaseExternalResource(eye.image, eye.image->info().layout);

      Rc<DxvkCommandList> cmd = ctx->beginExternalRendering();

      Rc<DxvkImageView> eyeView = createView(eye.image, VK_IMAGE_USAGE_SAMPLED_BIT, 0);
      Rc<DxvkImageView> bloomView;
      Rc<DxvkImageView> lutView;

      if (eye.constants.flags & VrPostFlagBloom) {
        recordBloom(cmd, eyeView, eye);
        bloomView = createView(eye.bloom, VK_IMAGE_USAGE_SAMPLED_BIT, 0);
      }

      if (eye.constants.flags & VrPostFlagLut)
        lutView = createView(eye.lut, VK_IMAGE_USAGE_SAMPLED_BIT, 0);

      // What the shader's flags leave out stays a null descriptor
      std::array<DxvkDescriptorWrite, 4> descriptors = { };
      descriptors[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
      descriptors[0].descriptor     = eyeView->getDescriptor();
      descriptors[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
      descriptors[2].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
      descriptors[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
      descriptors[3].descriptor     = createView(eye.output, VK_IMAGE_USAGE_STORAGE_BIT, 0)->getDescriptor();

      if (bloomView != nullptr)
        descriptors[1].descriptor = bloomView->getDescriptor();

      if (lutView != nullptr)
        descriptors[2].descriptor = lutView->getDescriptor();

      VrPostConstants constants = eye.constants;
      constants.sampler = m_sampler->getDescriptor().samplerIndex;

      cmd->cmdBindPipeline(DxvkCmdBuffer::ExecBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_post);
      cmd->bindResources(DxvkCmdBuffer::ExecBuffer, m_postLayout,
        descriptors.size(), descriptors.data(), sizeof(constants), &constants);
      cmd->cmdDispatch(DxvkCmdBuffer::ExecBuffer,
        vrPostGroups(constants.width), vrPostGroups(constants.height), 1);

      computeBarrier(cmd,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT);

      cmd->track(eye.image, DxvkAccess::Read);
      cmd->track(eye.output, DxvkAccess::Write);

      if (eye.constants.flags & VrPostFlagBloom)
        cmd->track(eye.bloom, DxvkAccess::Write);

      if (eye.constants.flags & VrPostFlagLut)
        cmd->track(eye.lut, DxvkAccess::Read);

      cmd->track(m_sampler);
      cmd->track(Rc<VrPostPipelines>(this));

      // Through the context, which keeps track of the eye's layout from here on
      VkImageSubresourceLayers layers = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
      ctx->copyImage(eye.image, layers, VkOffset3D(), eye.output, layers, VkOffset3D(), eye.image->info().extent);

      // The backend is told the eye's default layout and reads it outside of
      // DXVK. A flush brings only shared images back to theirs.
      ctx->releaseExternalResource(eye.image, eye.image->info().layout);
    }

  private:

    DxvkDevice*               m_device;
    Rc<DxvkSampler>           m_sampler;
    const DxvkPipelineLayout* m_postLayout  = nullptr;
    const DxvkPipelineLayout* m_bloomLayout = nullptr;
    VkPipeline                m_post        = VK_NULL_HANDLE;
    VkPipeline                m_bloom       = VK_NULL_HANDLE;


    /// Leaves the glow in the bloom image's largest level
    void recordBloom(const Rc<DxvkCommandList>& cmd, const Rc<DxvkImageView>& eyeView, const Eye& eye) {
      cmd->cmdBindPipeline(DxvkCmdBuffer::ExecBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_bloom);

      dispatchBloom(cmd, eyeView, eye, 0, BloomBright);

      for (uint32_t mip = 1; mip < VrPostBloomLevels; mip++)
        dispatchBloom(cmd, createView(eye.bloom, VK_IMAGE_USAGE_SAMPLED_BIT, mip - 1), eye, mip, BloomDown);

      for (uint32_t mip = VrPostBloomLevels - 1; mip > 0; mip--)
        dispatchBloom(cmd, createView(eye.bloom, VK_IMAGE_USAGE_SAMPLED_BIT, mip), eye, mip - 1, BloomUp);
    }


    void dispatchBloom(const Rc<DxvkCommandList>& cmd, const Rc<DxvkImageView>& input, const Eye& eye,
      uint32_t mip, uint32_t mode) {
      VkExtent3D extent = eye.bloom->mipLevelExtent(mip);

      std::array<DxvkDescriptorWrite, 2> descriptors = { };
      descriptors[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
      descriptors[0].descriptor     = input->getDescriptor();
      descriptors[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
      descriptors[1].descriptor     = createView(eye.bloom, VK_IMAGE_USAGE_STORAGE_BIT, mip)->getDescriptor();

      BloomConstants constants = { };
      constants.width     = extent.width;
      constants.height    = extent.height;
      constants.sampler   = m_sampler->getDescriptor().samplerIndex;
      constants.mode      = mode;
      constants.threshold = eye.bloomThreshold;

      cmd->bindResources(DxvkCmdBuffer::ExecBuffer, m_bloomLayout,
        descriptors.size(), descriptors.data(), sizeof(constants), &constants);
      cmd->cmdDispatch(DxvkCmdBuffer::ExecBuffer, vrPostGroups(extent.width), vrPostGroups(extent.height), 1);

      computeBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT);
    }

  };


  VrPostProcess::VrPostProcess(IDirect3DDevice9* device, const VrPostProcessConfig& config)
  : m_device(static_cast<D3D9DeviceEx*>(device)), m_config(vrClampPostProcess(config)) { }


  VrPostProcess::~VrPostProcess() { }


  void VrPostProcess::setConfig(const VrPostProcessConfig& config) {
    bool wasActive = active();
    std::string lut = std::exchange(m_config, vrClampPostProcess(config)).lut;

    m_failed = false;
    m_logged = false;

    if (m_config.lut != lut || !vrPostProcessNeedsLut(m_config))
      releaseLut();

    if (!vrPostProcessNeedsBloom(m_config))
      m_bloom = nullptr;

    if (!active()) {
      releaseImages();

      if (wasActive)
        Logger::info("VR: Post-processing of the eyes: off");
    }
  }


  VrPostProcessStatus VrPostProcess::status() const {
    VrPostProcessStatus result;
    result.active  = active();
    result.failed  = m_failed;
    result.output  = m_output != nullptr;
    result.bloom   = m_bloom != nullptr;
    result.lutSize = m_lutSize;
    return result;
  }


  void VrPostProcess::preparePipelines() {
    if (m_pipelines == nullptr)
      m_pipelines = new VrPostPipelines(m_device->GetDXVKDevice().ptr());

    if (vrPostProcessNeedsBloom(m_config))
      m_pipelines->prepareBloom();
  }


  void VrPostProcess::prepareLut() {
    if (m_lutTried || !vrPostProcessNeedsLut(m_config))
      return;

    m_lutTried = true;

    VrPostLut lut;
    std::string error;

    if (!readLut(m_config.lut, lut, error)) {
      Logger::err(str::format("VR: d3d9.vrPostLut: '", m_config.lut, "' is not used: ", error));
      return;
    }

    const auto& device = m_device->GetDXVKDevice();
    size_t size = lut.texels.size() * sizeof(uint32_t);

    // Freed with the last reference, once the GPU has copied it
    DxvkBufferCreateInfo bufferInfo;
    bufferInfo.size   = size;
    bufferInfo.usage  = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bufferInfo.stages = VK_PIPELINE_STAGE_TRANSFER_BIT;
    bufferInfo.access = VK_ACCESS_TRANSFER_READ_BIT;
    bufferInfo.debugName = "VR colour table upload";

    Rc<DxvkBuffer> staging = device->createBuffer(bufferInfo,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    std::memcpy(staging->mapPtr(0), lut.texels.data(), size);

    DxvkImageCreateInfo imageInfo;
    imageInfo.type        = VK_IMAGE_TYPE_3D;
    imageInfo.format      = LutFormat;
    imageInfo.sampleCount = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.extent      = { lut.size, lut.size, lut.size };
    imageInfo.numLayers   = 1;
    imageInfo.mipLevels   = 1;
    imageInfo.usage       = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imageInfo.stages      = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    imageInfo.access      = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    imageInfo.layout      = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfo.shared      = VK_TRUE;
    imageInfo.debugName   = "VR colour table";

    m_lut     = device->createImage(imageInfo, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    m_lutSize = lut.size;

    m_device->EmitVrCommand([
      cImage   = m_lut,
      cStaging = std::move(staging)
    ] (DxvkContext* ctx) {
      ctx->uploadImage(cImage, cStaging, 0, sizeof(uint32_t), LutFormat);
    });
  }


  void VrPostProcess::releaseImages() {
    m_output = nullptr;
    m_bloom  = nullptr;
    m_extent = { };
    m_format = VK_FORMAT_UNDEFINED;
  }


  void VrPostProcess::releaseLut() {
    m_lut      = nullptr;
    m_lutSize  = 0;
    m_lutTried = false;
  }


  void VrPostProcess::prepareImages(const DxvkImageCreateInfo& eye) {
    if (m_extent != eye.extent || m_format != eye.format) {
      // The old ones go first, the new ones may need their memory
      releaseImages();
      m_extent = eye.extent;
      m_format = eye.format;
    }

    if (m_output == nullptr)
      createOutput(eye);

    if (m_bloom == nullptr && vrPostProcessNeedsBloom(m_config)
     && std::min(eye.extent.width, eye.extent.height) >= VrPostBloomMinSize)
      createBloom(eye);
  }


  void VrPostProcess::createOutput(const DxvkImageCreateInfo& eye) {
    VkFormat outputFormat = VK_FORMAT_UNDEFINED;

    m_swapRb = false;
    m_dither = false;

    switch (eye.format) {
      case VK_FORMAT_B8G8R8A8_UNORM:
        // Not every GPU writes this format from a shader. RGBA is always
        // possible, with red and blue swapped the bytes are the same.
        outputFormat = VK_FORMAT_R8G8B8A8_UNORM;
        m_swapRb = true;
        m_dither = true;
        break;

      case VK_FORMAT_R8G8B8A8_UNORM:
        outputFormat = eye.format;
        m_dither = true;
        break;

      case VK_FORMAT_R16G16B16A16_SFLOAT:
        outputFormat = eye.format;
        break;

      default:
        throw DxvkError(str::format("it does not support eyes in the format ", eye.format));
    }

    DxvkImageCreateInfo info;
    info.type        = VK_IMAGE_TYPE_2D;
    info.format      = outputFormat;
    info.sampleCount = VK_SAMPLE_COUNT_1_BIT;
    info.extent      = eye.extent;
    info.numLayers   = 1;
    info.mipLevels   = 1;
    info.usage       = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.stages      = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    info.access      = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    info.layout      = VK_IMAGE_LAYOUT_GENERAL;
    // Back in its layout whenever commands are recorded outside of the context
    info.shared      = VK_TRUE;
    info.debugName   = "VR post-processing";

    m_output = m_device->GetDXVKDevice()->createImage(info, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    initImage(m_output);
  }


  void VrPostProcess::createBloom(const DxvkImageCreateInfo& eye) {
    const auto& device = m_device->GetDXVKDevice();

    // Half the memory of 16-bit floats where the GPU can write it
    constexpr VkFormatFeatureFlags2 needed = VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT
      | VK_FORMAT_FEATURE_2_STORAGE_WRITE_WITHOUT_FORMAT_BIT
      | VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_FILTER_LINEAR_BIT;

    auto features = device->getFormatFeatures(VK_FORMAT_B10G11R11_UFLOAT_PACK32).optimal;

    DxvkImageCreateInfo info;
    info.type        = VK_IMAGE_TYPE_2D;
    info.format      = (features & needed) == needed
      ? VK_FORMAT_B10G11R11_UFLOAT_PACK32
      : VK_FORMAT_R16G16B16A16_SFLOAT;
    info.sampleCount = VK_SAMPLE_COUNT_1_BIT;
    info.extent      = { eye.extent.width / 2, eye.extent.height / 2, 1u };
    info.numLayers   = 1;
    info.mipLevels   = VrPostBloomLevels;
    info.usage       = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.stages      = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    info.access      = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    info.layout      = VK_IMAGE_LAYOUT_GENERAL;
    info.shared      = VK_TRUE;
    info.debugName   = "VR bloom";

    m_bloom = device->createImage(info, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    initImage(m_bloom);
  }


  void VrPostProcess::initImage(const Rc<DxvkImage>& image) {
    m_device->EmitVrCommand([cImage = image] (DxvkContext* ctx) {
      ctx->initImage(cImage, VK_IMAGE_LAYOUT_UNDEFINED);
    });
  }


  void VrPostProcess::fail(const std::string& reason) {
    Logger::err(str::format("VR: Post-processing is off: ", reason));
    m_failed = true;
    releaseImages();
    releaseLut();
  }


  void VrPostProcess::apply(IDirect3DTexture9* const eyes[VrEyeCount]) {
    if (!active())
      return;

    for (uint32_t i = 0; i < VrEyeCount; i++) {
      VrPostPipelines::Eye eye;
      eye.image = GetCommonTexture(eyes[i])->GetImage();

      if (eye.image == nullptr)
        return fail("an eye has no image");

      try {
        preparePipelines();
        prepareLut();
        prepareImages(eye.image->info());
      } catch (const DxvkError& e) {
        return fail(e.message());
      } catch (const std::exception& e) {
        // Out of address space while the colour table is read
        return fail(e.what());
      }

      eye.output         = m_output;
      eye.bloom          = m_bloom;
      eye.lut            = m_lut;
      eye.bloomThreshold = m_config.bloomThreshold;
      eye.constants      = vrPostConstants(m_config, m_extent.width, m_extent.height, m_lutSize, m_swapRb, m_dither);

      if (m_bloom == nullptr)
        eye.constants.flags &= ~VrPostFlagBloom;

      m_device->EmitVrCommand([
        cPipelines = m_pipelines,
        cEye       = std::move(eye)
      ] (DxvkContext* ctx) {
        cPipelines->record(ctx, cEye);
      });
    }

    if (!m_logged) {
      Logger::info(str::format("VR: Post-processing of the eyes: ", vrDescribePostProcess(m_config, status())));
      m_logged = true;
    }
  }

}
