#include "test.h"

#include <cmath>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "../vr_post_process_rules.h"
#include "../vr_test_png.h"

using namespace dxvk;

namespace {

  VrPostProcessConfig neutral() {
    VrPostProcessConfig config;
    config.enabled    = true;
    config.sharpen    = 0.0f;
    config.exposure   = 1.0f;
    config.contrast   = 1.0f;
    config.saturation = 1.0f;
    config.vibrance   = 0.0f;
    config.tonemap    = 0.0f;
    config.bloom      = 0.0f;
    return config;
  }

  uint32_t red(uint32_t texel)   { return texel & 1023u; }
  uint32_t green(uint32_t texel) { return (texel >> 10) & 1023u; }
  uint32_t blue(uint32_t texel)  { return (texel >> 20) & 1023u; }

  std::string cube(uint32_t size, const std::string& header = "") {
    std::ostringstream text;
    text << "# comment\r\nTITLE \"Test 1 2 3\"\r\n" << header << "LUT_3D_SIZE " << size << "\r\n\r\n";

    for (uint32_t b = 0; b < size; b++) {
      for (uint32_t g = 0; g < size; g++) {
        for (uint32_t r = 0; r < size; r++)
          text << float(r) / float(size - 1) << " " << float(g) / float(size - 1) << "\t" << float(b) / float(size - 1) << "\r\n";
      }
    }

    return text.str();
  }

  bool parseCube(const std::string& text, VrPostLut& lut, std::string& error) {
    std::istringstream stream(text);
    return vrParseCubeLut(stream, lut, error);
  }

  bool isRejectedCube(const std::string& text) {
    VrPostLut lut;
    std::string error;
    return !parseCube(text, lut, error) && !error.empty() && !lut.size && lut.texels.empty();
  }

  bool isRejectedPng(const std::vector<uint8_t>& data) {
    VrPostLut lut;
    std::string error;
    return !vrParsePngLut(data.data(), data.size(), lut, error) && !error.empty() && !lut.size && lut.texels.empty();
  }

  // Made with Python's zlib: a 16x4 RGB strip (red up, green down, blue
  // falling from tile to tile) with the row filters 1 to 4 and two IDAT
  // chunks, and 600 bytes in a dynamic Huffman block
  constexpr uint8_t StripPng[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x04, 0x08, 0x02, 0x00, 0x00, 0x00, 0x08, 0xd6, 0x28,
    0xbb, 0x00, 0x00, 0x00, 0x14, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x64, 0x60, 0xf8, 0x1f,
    0xca, 0xc0, 0x00, 0x41, 0x8c, 0x0c, 0xab, 0x09, 0xb2, 0x99, 0x18, 0xe0, 0x4c, 0xe1, 0x9c, 0x7d,
    0x65, 0x00, 0x00, 0x00, 0x1a, 0x49, 0x44, 0x41, 0x54, 0xe2, 0x10, 0x33, 0x43, 0x43, 0x83, 0xb6,
    0x36, 0x03, 0x04, 0x35, 0x6a, 0x5f, 0x23, 0xc8, 0x66, 0x01, 0xe9, 0x23, 0x05, 0x00, 0x00, 0x26,
    0x43, 0x16, 0x3d, 0x7c, 0xdd, 0xee, 0x09, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae,
    0x42, 0x60, 0x82,
  };

  constexpr uint8_t DynamicZlib[] = {
    0x78, 0xda, 0x95, 0xd0, 0xc1, 0x0a, 0xc4, 0x20, 0x0c, 0x45, 0xd1, 0x6f, 0x7d, 0x1a, 0x1b, 0x93,
    0x20, 0xb6, 0x88, 0x82, 0x50, 0xf0, 0xd7, 0xeb, 0x6c, 0xc7, 0x85, 0xb8, 0x3f, 0x8b, 0xcb, 0x45,
    0x64, 0x25, 0xb8, 0x60, 0x6a, 0x04, 0x73, 0x31, 0x04, 0x21, 0x47, 0x91, 0xe8, 0x32, 0x11, 0xc4,
    0x8b, 0xf1, 0x0f, 0xe4, 0x61, 0xcf, 0x99, 0xd9, 0xea, 0xf3, 0x20, 0x5b, 0x42, 0x4e, 0x85, 0xe1,
    0xa5, 0x96, 0xca, 0xa8, 0x3e, 0xcb, 0x02, 0x5a, 0x79, 0x15, 0x94, 0xc6, 0x3b, 0x14, 0x83, 0x5a,
    0x4a, 0x5d, 0x49, 0x9b, 0xea, 0x3d, 0x7a, 0x47, 0xbb, 0xcb, 0x0a, 0x76, 0x0d, 0x6b, 0xe4, 0xae,
    0x61, 0x8d, 0xdc, 0x35, 0xac, 0x91, 0x87, 0xa3, 0x26, 0x38, 0x1c, 0x35, 0xc1, 0xe1, 0xa8, 0x09,
    0x0e, 0x47, 0xfd, 0xc0, 0xd9, 0xa8, 0x09, 0x0e, 0x47, 0x4d, 0xf0, 0x01, 0xde, 0x89, 0xfa, 0xb6,
  };

  uint8_t dynamicByte(uint32_t i) {
    return uint8_t((i * i * 7 + i / 3) % 11 * ((i / 50) % 3 + 1) + 97);
  }

}


TEST_CASE(post_process_is_off_by_default) {
  VrPostProcessConfig config;
  CHECK(!config.enabled);
  CHECK(!vrPostProcessActive(config));

  config.bloom = 1.0f;
  config.lut   = "a.cube";
  CHECK(!vrPostProcessNeedsBloom(config));
  CHECK(!vrPostProcessNeedsLut(config));
  CHECK(!vrPostProcessActive(config));

  // The switch alone gives the modern preset (with bloom), no colour table
  config = VrPostProcessConfig();
  config.enabled = true;
  CHECK(vrPostProcessActive(config));
  CHECK(vrPostProcessNeedsBloom(config));
  CHECK(!vrPostProcessNeedsLut(config));
  config.bloom = 0.0f;
  CHECK(!vrPostProcessNeedsBloom(config));
}


TEST_CASE(post_process_neutral_settings_do_nothing) {
  CHECK(!vrPostProcessActive(neutral()));

  // The threshold and the strength of a table that is not there do not count
  VrPostProcessConfig config = neutral();
  config.bloomThreshold = 0.1f;
  config.lutStrength    = 0.5f;
  CHECK(!vrPostProcessActive(config));

  config = neutral();
  config.lut = "a.cube";
  CHECK(vrPostProcessActive(config));
  config.lutStrength = 0.0f;
  CHECK(!vrPostProcessActive(config));

  float VrPostProcessConfig::* settings[] = {
    &VrPostProcessConfig::sharpen, &VrPostProcessConfig::exposure, &VrPostProcessConfig::contrast,
    &VrPostProcessConfig::saturation, &VrPostProcessConfig::vibrance, &VrPostProcessConfig::tonemap,
    &VrPostProcessConfig::bloom,
  };

  for (auto setting : settings) {
    config = neutral();
    config.*setting = 0.5f;
    CHECK(vrPostProcessActive(config));
  }
}


TEST_CASE(post_process_clamps_settings) {
  VrPostProcessConfig config;
  config.sharpen        = 7.0f;
  config.exposure       = 0.0f;
  config.contrast       = -1.0f;
  config.saturation     = 9.0f;
  config.vibrance       = -3.0f;
  config.tonemap        = 2.0f;
  config.bloom          = -0.5f;
  config.bloomThreshold = 1.5f;
  config.lutStrength    = std::numeric_limits<float>::quiet_NaN();

  VrPostProcessConfig clamped = vrClampPostProcess(config);
  CHECK(clamped.sharpen == 1.0f);
  CHECK(clamped.exposure == 0.25f);
  CHECK(clamped.contrast == 0.0f);
  CHECK(clamped.saturation == 2.0f);
  CHECK(clamped.vibrance == -1.0f);
  CHECK(clamped.tonemap == 1.0f);
  CHECK(clamped.bloom == 0.0f);
  CHECK(clamped.bloomThreshold == 1.0f);
  CHECK(clamped.lutStrength == VrPostProcessConfig().lutStrength);

  // The defaults are inside their ranges
  VrPostProcessConfig defaults;
  clamped = vrClampPostProcess(defaults);
  CHECK(clamped.sharpen == defaults.sharpen);
  CHECK(clamped.exposure == defaults.exposure);
  CHECK(clamped.contrast == defaults.contrast);
  CHECK(clamped.vibrance == defaults.vibrance);
  CHECK(clamped.tonemap == defaults.tonemap);
  CHECK(clamped.bloomThreshold == defaults.bloomThreshold);
}


TEST_CASE(post_process_constants) {
  VrPostConstants constants = vrPostConstants(neutral(), 2000, 2100, 0, false, false);
  CHECK(constants.width == 2000 && constants.height == 2100);
  CHECK(constants.flags == 0);
  CHECK(constants.casPeak == 0.0f);
  CHECK(constants.contrast == 0.0f);

  VrPostProcessConfig config = neutral();
  config.sharpen = 1.0f;
  constants = vrPostConstants(config, 100, 100, 0, true, true);
  CHECK_NEAR(constants.casPeak, -0.2f, 1e-6f);
  // Four neighbours at the strongest weight leave the filter's sum positive
  CHECK(1.0f + 4.0f * constants.casPeak > 0.0f);
  CHECK(constants.flags == (VrPostFlagSwapRb | VrPostFlagDither));

  config = neutral();
  config.bloom = 0.3f;
  constants = vrPostConstants(config, 100, 100, 0, false, false);
  CHECK(constants.flags == (VrPostFlagBloom | VrPostFlagLinear));
  CHECK_NEAR(constants.bloom, 0.3f, 1e-6f);

  config = neutral();
  config.tonemap = 0.5f;
  CHECK(vrPostConstants(config, 100, 100, 0, false, false).flags == VrPostFlagLinear);

  // A table that could not be read is left out
  config = neutral();
  config.lut = "a.cube";
  CHECK(vrPostConstants(config, 100, 100, 0, false, false).flags == 0);

  constants = vrPostConstants(config, 100, 100, 32, false, false);
  CHECK(constants.flags == VrPostFlagLut);
  CHECK_NEAR(constants.lutOffset * 32.0f, 0.5f, 1e-5f);
  CHECK_NEAR((constants.lutScale + constants.lutOffset) * 32.0f, 31.5f, 1e-5f);
}


TEST_CASE(post_process_groups_cover_the_image) {
  CHECK(vrPostGroups(1) == 1);
  CHECK(vrPostGroups(8) == 1);
  CHECK(vrPostGroups(9) == 2);
  CHECK((VrPostBloomMinSize >> VrPostBloomLevels) >= 1);
}


TEST_CASE(post_process_paths) {
  CHECK(vrIsAbsolutePath("C:\\luts\\a.cube"));
  CHECK(vrIsAbsolutePath("d:/luts/a.png"));
  CHECK(vrIsAbsolutePath("\\\\server\\share\\a.png"));
  CHECK(!vrIsAbsolutePath("a.cube"));
  CHECK(!vrIsAbsolutePath("luts\\a.cube"));
  CHECK(!vrIsAbsolutePath(""));
}


TEST_CASE(post_process_reads_cube) {
  VrPostLut lut;
  std::string error;

  CHECK(parseCube(cube(3, "DOMAIN_MIN 0 0 0\r\nDOMAIN_MAX 1.0 1.0 1.0\r\nLUT_3D_INPUT_RANGE 0.0 1.0\r\n"), lut, error));
  CHECK(lut.size == 3);
  CHECK(lut.texels.size() == 27);

  // Red changes fastest, then green, then blue
  CHECK(red(lut.texels[2]) == 1023 && green(lut.texels[2]) == 0 && blue(lut.texels[2]) == 0);
  CHECK(red(lut.texels[6]) == 0 && green(lut.texels[6]) == 1023);
  CHECK(blue(lut.texels[18]) == 1023 && red(lut.texels[18]) == 0);
  CHECK(red(lut.texels[1]) == 512);

  // Without a line break at the end, with exponents, values out of range and a byte order mark
  std::string text = "\xEF\xBB\xBFLUT_3D_SIZE 2\n-0.5 1e-3 2\n";

  for (uint32_t i = 0; i < 6; i++)
    text += "0 0 0\n";

  CHECK(parseCube(text + ".5 .5 .5", lut, error));
  CHECK(red(lut.texels[0]) == 0 && green(lut.texels[0]) == 1 && blue(lut.texels[0]) == 1023);
  CHECK(red(lut.texels[7]) == 512);

  CHECK(parseCube(cube(VrPostLutMaxSize), lut, error));
}


TEST_CASE(post_process_rejects_bad_cube) {
  CHECK(isRejectedCube(""));
  CHECK(isRejectedCube("hello\nworld\n"));
  CHECK(isRejectedCube("LUT_1D_SIZE 16\n"));
  CHECK(isRejectedCube("LUT_3D_SIZE 1\n0 0 0\n"));
  CHECK(isRejectedCube("LUT_3D_SIZE 66\n"));
  CHECK(isRejectedCube("LUT_3D_SIZE 4000000000\n"));
  CHECK(isRejectedCube("LUT_3D_SIZE 2.5\n"));
  CHECK(isRejectedCube("LUT_3D_SIZE\n"));
  CHECK(isRejectedCube("0 0 0\nLUT_3D_SIZE 2\n"));
  CHECK(isRejectedCube("DOMAIN_MAX 2 2 2\n" + cube(2)));
  CHECK(isRejectedCube("LUT_3D_INPUT_RANGE 0 2\n" + cube(2)));
  CHECK(isRejectedCube(cube(2) + std::string(5000, '#')));
  CHECK(isRejectedCube(cube(2) + "0 0 0\n"));
  CHECK(isRejectedCube(cube(2) + "0 0\n"));
  CHECK(isRejectedCube(cube(2) + "0 0 nan\n"));
  CHECK(isRejectedCube(cube(2) + "LUT_3D_SIZE 2\n"));
  CHECK(isRejectedCube("LUT_3D_SIZE 2\n0 0 0\n"));
  CHECK(isRejectedCube(std::string(5000, 'x')));
}


TEST_CASE(post_process_inflates) {
  std::vector<uint8_t> out;
  CHECK(vrInflateZlib(DynamicZlib, sizeof(DynamicZlib), out, 600));

  bool same = out.size() == 600;

  for (uint32_t i = 0; i < out.size() && same; i++)
    same = out[i] == dynamicByte(i);

  CHECK(same);

  // "hello hello hello" in a fixed Huffman block
  const uint8_t fixed[] = { 0x78, 0xda, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0x40, 0x90, 0x00, 0x3a, 0x2e, 0x06, 0x7d };
  CHECK(vrInflateZlib(fixed, sizeof(fixed), out, 17));
  CHECK(std::string(out.begin(), out.end()) == "hello hello hello");

  // The size must fit exactly
  CHECK(!vrInflateZlib(fixed, sizeof(fixed), out, 16));
  CHECK(!vrInflateZlib(fixed, sizeof(fixed), out, 18));

  // Cut off anywhere, and with any single byte changed, it neither crashes nor passes
  for (size_t size = 0; size < sizeof(DynamicZlib); size++)
    CHECK(!vrInflateZlib(DynamicZlib, size, out, 600));

  for (size_t i = 2; i < sizeof(DynamicZlib); i++) {
    std::vector<uint8_t> damaged(std::begin(DynamicZlib), std::end(DynamicZlib));
    damaged[i] ^= 0x55;
    CHECK(!vrInflateZlib(damaged.data(), damaged.size(), out, 600));
  }
}


TEST_CASE(post_process_reads_png_strip) {
  VrPostLut lut;
  std::string error;
  CHECK(vrParsePngLut(StripPng, sizeof(StripPng), lut, error));
  CHECK(lut.size == 4);
  CHECK(lut.texels.size() == 64);

  bool same = lut.texels.size() == 64;

  for (uint32_t i = 0; i < 64 && same; i++) {
    same = lut.texels[i] == vrPackLutTexel(float(i % 4) / 3.0f, float(i / 4 % 4) / 3.0f, 1.0f - float(i / 16) / 3.0f);
  }

  CHECK(same);

  // RGBA, stored without compression, the size ReShade uses most
  const uint32_t n = 32;
  std::vector<uint8_t> pixels(n * n * n * 4);

  for (uint32_t y = 0; y < n; y++) {
    for (uint32_t x = 0; x < n * n; x++) {
      uint8_t* pixel = &pixels[(y * n * n + x) * 4];
      pixel[0] = uint8_t(x % n * 8);
      pixel[1] = uint8_t(y * 8);
      pixel[2] = uint8_t(x / n * 8);
      pixel[3] = 255;
    }
  }

  std::vector<uint8_t> png = vrEncodePng(pixels.data(), n * n, n);
  CHECK(vrParsePngLut(png.data(), png.size(), lut, error));
  CHECK(lut.size == n);
  CHECK(lut.texels[5 + n * (6 + n * 7)] == vrPackLutTexel(40.0f / 255.0f, 48.0f / 255.0f, 56.0f / 255.0f));
}


TEST_CASE(post_process_rejects_bad_png) {
  std::vector<uint8_t> good(std::begin(StripPng), std::end(StripPng));

  CHECK(isRejectedPng({ }));
  CHECK(isRejectedPng(std::vector<uint8_t>(100, 0)));

  // Width, bit depth, colour type and interlacing
  for (size_t offset : { 19, 24, 25, 28 }) {
    std::vector<uint8_t> bad = good;
    bad[offset] = 1;
    CHECK(isRejectedPng(bad));
  }

  // A huge size in the header allocates nothing
  std::vector<uint8_t> huge = good;
  huge[16] = huge[20] = 0xff;
  CHECK(isRejectedPng(huge));

  // Cut off before the end of the image data (IEND may be missing)
  for (size_t size = 0; size + 12 < good.size(); size++)
    CHECK(isRejectedPng(std::vector<uint8_t>(good.begin(), good.begin() + size)));

  // An ordinary picture
  std::vector<uint8_t> pixels(8 * 8 * 4, 128);
  CHECK(isRejectedPng(vrEncodePng(pixels.data(), 8, 8)));
}


TEST_CASE(post_process_values_are_set_by_name) {
  VrPostProcessConfig config;

  for (const char* on : { "1", "true" }) {
    config.enabled = false;
    CHECK(vrSetPostProcessValue(config, "enabled", on) && config.enabled);
  }

  for (const char* off : { "0", "false" }) {
    config.enabled = true;
    CHECK(vrSetPostProcessValue(config, "enabled", off) && !config.enabled);
  }

  CHECK(vrSetPostProcessValue(config, "sharpen", "0.6") && config.sharpen == 0.6f);
  CHECK(vrSetPostProcessValue(config, "exposure", "1.5") && config.exposure == 1.5f);
  CHECK(vrSetPostProcessValue(config, "contrast", "0.9") && config.contrast == 0.9f);
  CHECK(vrSetPostProcessValue(config, "saturation", "2") && config.saturation == 2.0f);
  CHECK(vrSetPostProcessValue(config, "vibrance", "-0.5") && config.vibrance == -0.5f);
  CHECK(vrSetPostProcessValue(config, "tonemap", "0") && config.tonemap == 0.0f);
  CHECK(vrSetPostProcessValue(config, "bloom", "0.25") && config.bloom == 0.25f);
  CHECK(vrSetPostProcessValue(config, "bloom_threshold", "0.8") && config.bloomThreshold == 0.8f);
  CHECK(vrSetPostProcessValue(config, "lut_strength", "0.5") && config.lutStrength == 0.5f);
}


TEST_CASE(post_process_refuses_bad_values) {
  VrPostProcessConfig config;

  CHECK(!vrSetPostProcessValue(config, "enabled", "maybe"));
  CHECK(!vrSetPostProcessValue(config, "enabled", ""));
  CHECK(!vrSetPostProcessValue(config, "colour", "1"));
  CHECK(!vrSetPostProcessValue(config, "", "1"));

  for (const char* bad : { "", "x", "0.5x", "1.01", "-0.1", "nan", "inf" })
    CHECK(!vrSetPostProcessValue(config, "sharpen", bad));

  CHECK(!vrSetPostProcessValue(config, "exposure", "0.2"));
  CHECK(!vrSetPostProcessValue(config, "vibrance", "-1.5"));

  // Nothing changed
  CHECK(!config.enabled && config.sharpen == VrPostProcessConfig().sharpen);
  CHECK(config.exposure == VrPostProcessConfig().exposure && config.vibrance == VrPostProcessConfig().vibrance);
}


TEST_CASE(post_process_colour_table_is_set_by_path) {
  VrPostProcessConfig config;
  config.enabled = true;

  CHECK(vrSetPostProcessValue(config, "lut", "C:/My Tables/Warm.cube") && config.lut == "C:/My Tables/Warm.cube");
  CHECK(vrPostProcessNeedsLut(config));
  CHECK(vrSetPostProcessValue(config, "lut", "\"Cold look.png\"") && config.lut == "Cold look.png");

  for (const char* none : { "none", "\"\"", "" }) {
    config.lut = "a.png";
    CHECK(vrSetPostProcessValue(config, "lut", none) && config.lut.empty());
    CHECK(!vrPostProcessNeedsLut(config));
  }
}


TEST_CASE(post_process_describes_settings_and_status) {
  VrPostProcessConfig config;
  CHECK(vrDescribePostProcess(config, { }) ==
    "enabled=0 sharpen=0.65 exposure=1.05 contrast=1.16 saturation=1.06 vibrance=0.24 tonemap=0.4 bloom=0.22"
    " bloom_threshold=0.65 lut_strength=1 state=off images=none lut_size=0 lut=none");

  config.enabled = true;
  config.lut     = "my table.cube";
  VrPostProcessStatus status;
  status.active  = true;
  status.output  = true;
  status.bloom   = true;
  status.lutSize = 33;
  std::string text = vrDescribePostProcess(config, status);
  CHECK(text.find("enabled=1 ") == 0);
  CHECK(text.find(" state=on images=output+bloom lut_size=33 lut=my table.cube") != std::string::npos);

  status = { };
  status.failed = true;
  CHECK(vrDescribePostProcess(config, status).find(" state=failed images=none ") != std::string::npos);
}
