#pragma once

#include <cstddef>
#include <cstdint>
#include <istream>
#include <string>
#include <vector>

namespace dxvk {

  /**
   * \brief Settings of the eyes' post-processing (d3d9.vrPost*)
   *
   * The defaults are what a player gets who only turns on the main switch:
   * slightly sharper, a little more depth, colours close to the game's.
   */
  struct VrPostProcessConfig {
    /// Main switch: off, nothing is created and no command is recorded
    bool        enabled        = false;
    /// Contrast adaptive sharpening, 0 (off) to 1
    float       sharpen        = 0.65f;
    /// Factor on the linear light, 1 is neutral
    float       exposure       = 1.05f;
    /// S-curve around middle grey that keeps black and white, 1 is neutral
    float       contrast       = 1.16f;
    /// 0 is grey, 1 is neutral
    float       saturation     = 1.06f;
    /// Saturation of the pale colours only, 0 is neutral
    float       vibrance       = 0.24f;
    /// Share of the filmic curve, 0 (off) to 1
    float       tonemap        = 0.40f;
    /// Glow around bright areas, 0 (off) to 1
    float       bloom          = 0.22f;
    /// Brightness (as displayed, 0 to 1) from which an area glows
    float       bloomThreshold = 0.65f;
    /// Colour table file, relative to the fnvvr folder or absolute, empty for none
    std::string lut;
    /// Share of the colour table, 0 (off) to 1
    float       lutStrength    = 1.0f;
  };

  /**
   * \brief Brings every value into its range
   *
   * A value that is not a number becomes the setting's default.
   */
  VrPostProcessConfig vrClampPostProcess(const VrPostProcessConfig& config);

  /// Whether the clamped settings change the image at all
  bool vrPostProcessActive(const VrPostProcessConfig& config);

  /// Whether the clamped settings need the bloom's images
  bool vrPostProcessNeedsBloom(const VrPostProcessConfig& config);

  /// Whether the clamped settings need the colour table
  bool vrPostProcessNeedsLut(const VrPostProcessConfig& config);

  /**
   * \brief Changes one setting by its name, for live tuning (VR test channel)
   *
   * Names: enabled (0, 1, true, false), sharpen, exposure, contrast,
   * saturation, vibrance, tonemap, bloom, bloom_threshold, lut (a path, or
   * none, "" or nothing for no table) and lut_strength.
   *
   * \returns \c false, with \p config as it was, for an unknown name or a
   *    value outside of the setting's range
   */
  bool vrSetPostProcessValue(VrPostProcessConfig& config, const std::string& name, const std::string& value);

  /**
   * \brief What the pass currently does and holds on the GPU
   */
  struct VrPostProcessStatus {
    /// The settings change the image and nothing failed
    bool     active  = false;
    /// It gave up, the log says why; changed settings are a new try
    bool     failed  = false;
    /// The image the result goes to exists
    bool     output  = false;
    bool     bloom   = false;
    /// Entries per axis of the loaded colour table, 0 for none
    uint32_t lutSize = 0;

    bool operator == (const VrPostProcessStatus& other) const {
      return active == other.active && failed == other.failed && output == other.output
          && bloom == other.bloom && lutSize == other.lutSize;
    }
  };

  /**
   * \brief Settings and status as "name=value" words
   *
   * The colour table's path comes last, as it may hold spaces.
   */
  std::string vrDescribePostProcess(const VrPostProcessConfig& config, const VrPostProcessStatus& status);

  /// Whether a path is used as it is and not relative to the fnvvr folder
  bool vrIsAbsolutePath(const std::string& path);

  /// Bits of VrPostConstants::flags, as in d3d9_vr_post.comp
  constexpr uint32_t VrPostFlagLinear = 1u << 0;
  constexpr uint32_t VrPostFlagBloom  = 1u << 1;
  constexpr uint32_t VrPostFlagLut    = 1u << 2;
  constexpr uint32_t VrPostFlagSwapRb = 1u << 3;
  constexpr uint32_t VrPostFlagDither = 1u << 4;

  /**
   * \brief Push constants of d3d9_vr_post.comp
   */
  struct VrPostConstants {
    uint32_t width        = 0;
    uint32_t height       = 0;
    uint32_t sampler      = 0;
    uint32_t flags        = 0;
    float    casPeak      = 0.0f;
    float    exposure     = 1.0f;
    float    contrast     = 0.0f;
    float    saturation   = 1.0f;
    float    vibrance     = 0.0f;
    float    tonemap      = 0.0f;
    float    bloom        = 0.0f;
    float    lutStrength  = 0.0f;
    float    lutScale     = 1.0f;
    float    lutOffset    = 0.0f;
  };

  /**
   * \brief The shader's constants for clamped settings
   *
   * \param [in] lutSize Entries per axis of the loaded table, 0 for none
   * \param [in] swapRb The image is written through a view with red and blue swapped
   * \param [in] dither The image has 8 bits per channel
   */
  VrPostConstants vrPostConstants(const VrPostProcessConfig& config, uint32_t width, uint32_t height,
    uint32_t lutSize, bool swapRb, bool dither);

  /// Bloom image levels: half, a quarter and an eighth of the eye
  constexpr uint32_t VrPostBloomLevels = 3;

  /// Smallest side of an eye the bloom's levels fit in
  constexpr uint32_t VrPostBloomMinSize = 2u << VrPostBloomLevels;

  /// Compute groups that cover a side of an image, with the shaders' 8 pixels per group
  constexpr uint32_t vrPostGroups(uint32_t pixels) { return (pixels + 7u) / 8u; }

  /**
   * \brief A colour table, ready for a 3D image
   *
   * Ten bits per channel (VK_FORMAT_A2B10G10R10_UNORM_PACK32), red changes
   * fastest, then green, then blue.
   */
  struct VrPostLut {
    uint32_t              size = 0;
    std::vector<uint32_t> texels;
  };

  constexpr uint32_t VrPostLutMinSize = 2;
  /// 65 entries per axis are the largest in common use and take 1.1 MB
  constexpr uint32_t VrPostLutMaxSize = 65;
  /// Largest PNG file read, before anything is allocated for it
  constexpr size_t   VrPostLutMaxFile = 4u << 20;

  /// Packs a colour for VrPostLut, values outside of 0 to 1 are clamped
  uint32_t vrPackLutTexel(float r, float g, float b);

  /**
   * \brief Reads a 3D table in the .cube format, line by line
   *
   * \param [out] error What is wrong with the file, for the log
   * \returns \c false if it is not a table of 2 to 65 entries per axis over
   *    the range 0 to 1
   */
  bool vrParseCubeLut(std::istream& file, VrPostLut& lut, std::string& error);

  /**
   * \brief Reads a table from a PNG strip as ReShade uses them
   *
   * The image is N tiles of N by N pixels side by side: red grows to the
   * right in a tile, green downwards, blue from tile to tile. 8 bits per
   * channel, RGB or RGBA, not interlaced.
   */
  bool vrParsePngLut(const uint8_t* data, size_t size, VrPostLut& lut, std::string& error);

  /**
   * \brief Unpacks zlib data (RFC 1950 and 1951) of a known size
   * \returns \c false if the data is damaged or does not have exactly \c size bytes
   */
  bool vrInflateZlib(const uint8_t* data, size_t dataSize, std::vector<uint8_t>& out, size_t size);

}
