#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "vr_post_process_rules.h"

namespace dxvk {

  namespace {

    /// A setting that is a number, and its range
    struct Setting {
      const char* name;
      float VrPostProcessConfig::* value;
      float low;
      float high;
    };

    constexpr std::array<Setting, 9> Settings = {{
      { "sharpen",         &VrPostProcessConfig::sharpen,         0.0f,  1.0f },
      { "exposure",        &VrPostProcessConfig::exposure,        0.25f, 4.0f },
      { "contrast",        &VrPostProcessConfig::contrast,        0.0f,  2.0f },
      { "saturation",      &VrPostProcessConfig::saturation,      0.0f,  2.0f },
      { "vibrance",        &VrPostProcessConfig::vibrance,       -1.0f,  1.0f },
      { "tonemap",         &VrPostProcessConfig::tonemap,         0.0f,  1.0f },
      { "bloom",           &VrPostProcessConfig::bloom,           0.0f,  1.0f },
      { "bloom_threshold", &VrPostProcessConfig::bloomThreshold,  0.0f,  1.0f },
      { "lut_strength",    &VrPostProcessConfig::lutStrength,     0.0f,  1.0f },
    }};

  }


  VrPostProcessConfig vrClampPostProcess(const VrPostProcessConfig& config) {
    const VrPostProcessConfig defaults;

    VrPostProcessConfig result = config;

    for (const Setting& setting : Settings) {
      float value = config.*setting.value;
      result.*setting.value = std::isfinite(value)
        ? std::clamp(value, setting.low, setting.high)
        : defaults.*setting.value;
    }

    return result;
  }


  bool vrSetPostProcessValue(VrPostProcessConfig& config, const std::string& name, const std::string& value) {
    if (name == "enabled") {
      bool on = value == "1" || value == "true";

      if (!on && value != "0" && value != "false")
        return false;

      config.enabled = on;
      return true;
    }

    if (name == "lut") {
      std::string path = value;

      if (path.size() >= 2 && path.front() == '"' && path.back() == '"')
        path = path.substr(1, path.size() - 2);

      config.lut = path == "none" ? std::string() : path;
      return true;
    }

    for (const Setting& setting : Settings) {
      if (name != setting.name)
        continue;

      float number = 0.0f;
      const char* end = value.data() + value.size();
      auto result = std::from_chars(value.data(), end, number);

      // Written so that a value that is not a number is refused
      if (result.ec != std::errc() || result.ptr != end || !(number >= setting.low && number <= setting.high))
        return false;

      config.*setting.value = number;
      return true;
    }

    return false;
  }


  std::string vrDescribePostProcess(const VrPostProcessConfig& config, const VrPostProcessStatus& status) {
    std::string text = config.enabled ? "enabled=1" : "enabled=0";

    for (const Setting& setting : Settings) {
      char number[32];
      std::snprintf(number, sizeof(number), "%g", config.*setting.value);
      text += std::string(" ") + setting.name + "=" + number;
    }

    text += std::string(" state=") + (status.failed ? "failed" : status.active ? "on" : "off");
    text += std::string(" images=") + (status.output ? (status.bloom ? "output+bloom" : "output") : "none");
    text += " lut_size=" + std::to_string(status.lutSize);
    text += " lut=" + (config.lut.empty() ? std::string("none") : config.lut);
    return text;
  }


  bool vrPostProcessNeedsBloom(const VrPostProcessConfig& config) {
    return config.enabled && config.bloom > 0.0f;
  }


  bool vrPostProcessNeedsLut(const VrPostProcessConfig& config) {
    return config.enabled && !config.lut.empty() && config.lutStrength > 0.0f;
  }


  bool vrPostProcessActive(const VrPostProcessConfig& config) {
    return config.enabled
        && (config.sharpen > 0.0f || config.exposure != 1.0f || config.contrast != 1.0f
         || config.saturation != 1.0f || config.vibrance != 0.0f || config.tonemap > 0.0f
         || vrPostProcessNeedsBloom(config) || vrPostProcessNeedsLut(config));
  }


  bool vrIsAbsolutePath(const std::string& path) {
    auto isSlash = [] (char c) { return c == '\\' || c == '/'; };
    return (!path.empty() && isSlash(path[0])) || (path.size() > 2 && path[1] == ':' && isSlash(path[2]));
  }


  VrPostConstants vrPostConstants(const VrPostProcessConfig& config, uint32_t width, uint32_t height,
    uint32_t lutSize, bool swapRb, bool dither) {
    VrPostConstants result;
    result.width      = width;
    result.height     = height;
    // CAS's own range is -1/8 to -1/5. Its weakest setting is already clearly
    // visible, so the setting starts at nothing instead.
    result.casPeak    = -0.2f * config.sharpen;
    result.exposure   = config.exposure;
    result.contrast   = config.contrast - 1.0f;
    result.saturation = config.saturation;
    result.vibrance   = config.vibrance;
    result.tonemap    = config.tonemap;

    if (vrPostProcessNeedsBloom(config)) {
      result.bloom  = config.bloom;
      result.flags |= VrPostFlagBloom;
    }

    if (vrPostProcessNeedsLut(config) && lutSize) {
      // The first and last entries lie at the centres of the outer texels
      result.lutStrength = config.lutStrength;
      result.lutScale    = float(lutSize - 1) / float(lutSize);
      result.lutOffset   = 0.5f / float(lutSize);
      result.flags |= VrPostFlagLut;
    }

    if (config.exposure != 1.0f || config.tonemap > 0.0f || (result.flags & VrPostFlagBloom))
      result.flags |= VrPostFlagLinear;

    if (swapRb)
      result.flags |= VrPostFlagSwapRb;

    if (dither)
      result.flags |= VrPostFlagDither;

    return result;
  }


  uint32_t vrPackLutTexel(float r, float g, float b) {
    auto pack = [] (float value) {
      // Written so that a value that is not a number becomes 0
      float clamped = value > 0.0f ? std::min(value, 1.0f) : 0.0f;
      return uint32_t(clamped * 1023.0f + 0.5f);
    };

    return pack(r) | (pack(g) << 10) | (pack(b) << 20) | (3u << 30);
  }


  namespace {

    /// Splits a line at blanks
    class Words {

    public:

      explicit Words(const std::string& line)
      : m_pos(line.data()), m_end(line.data() + line.size()) { }

      bool next(const char*& begin, const char*& end) {
        while (m_pos < m_end && isBlank(*m_pos))
          m_pos++;

        begin = m_pos;

        while (m_pos < m_end && !isBlank(*m_pos))
          m_pos++;

        end = m_pos;
        return begin != end;
      }

      /// Independent of the locale, which the game or a plugin may set
      bool number(float& value) {
        const char* begin;
        const char* end;

        if (!next(begin, end))
          return false;

        auto result = std::from_chars(begin, end, value);
        return result.ec == std::errc() && result.ptr == end && std::isfinite(value);
      }

    private:

      static bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

      const char* m_pos;
      const char* m_end;

    };

    bool isNumberStart(char c) {
      return (c >= '0' && c <= '9') || c == '-' || c == '.';
    }

  }


  bool vrParseCubeLut(std::istream& file, VrPostLut& lut, std::string& error) {
    lut = VrPostLut();

    size_t count = 0;
    // A real line is short, a file of another kind may have no lines at all
    std::array<char, 1024> buffer;

    auto fail = [&] (const std::string& text) {
      lut = VrPostLut();
      error = text;
      return false;
    };

    while (file.getline(buffer.data(), buffer.size())) {
      std::string line = buffer.data();

      // A byte order mark, as Windows editors write it
      if (line.compare(0, 3, "\xEF\xBB\xBF") == 0)
        line.erase(0, 3);

      Words words(line);
      const char* begin;
      const char* end;

      if (!words.next(begin, end) || *begin == '#')
        continue;

      if (isNumberStart(*begin)) {
        if (!lut.size)
          return fail("it has values before LUT_3D_SIZE");

        Words values(line);
        float r, g, b;

        if (!values.number(r) || !values.number(g) || !values.number(b))
          return fail("a line does not hold three numbers");

        if (lut.texels.size() == count)
          return fail("it has more values than its size says");

        lut.texels.push_back(vrPackLutTexel(r, g, b));
        continue;
      }

      std::string keyword(begin, end);

      if (keyword == "LUT_1D_SIZE")
        return fail("it is a 1D table, only 3D tables are supported");

      if (keyword == "LUT_3D_SIZE") {
        float size = 0.0f;

        if (lut.size || !words.number(size) || size != std::floor(size)
         || size < float(VrPostLutMinSize) || size > float(VrPostLutMaxSize))
          return fail("its LUT_3D_SIZE is not a number from 2 to 65");

        lut.size = uint32_t(size);
        count = size_t(lut.size) * lut.size * lut.size;
        lut.texels.reserve(count);
      } else if (keyword == "DOMAIN_MIN" || keyword == "DOMAIN_MAX") {
        float wanted = keyword == "DOMAIN_MAX" ? 1.0f : 0.0f;
        float r, g, b;

        if (!words.number(r) || !words.number(g) || !words.number(b)
         || r != wanted || g != wanted || b != wanted)
          return fail("its range is not 0 to 1");
      } else if (keyword == "LUT_3D_INPUT_RANGE") {
        float low, high;

        if (!words.number(low) || !words.number(high) || low != 0.0f || high != 1.0f)
          return fail("its range is not 0 to 1");
      }

      // TITLE and what other programs add do not matter
    }

    if (!file.eof())
      return fail("it is not a .cube file");

    if (!lut.size)
      return fail("it has no LUT_3D_SIZE");

    if (lut.texels.size() != count)
      return fail("it has fewer values than its size says");

    return true;
  }


  namespace {

    /// Reads deflate data bit by bit; past the end it delivers zeros and remembers it
    class BitReader {

    public:

      BitReader(const uint8_t* data, size_t size)
      : m_data(data), m_size(size) { }

      uint32_t bits(uint32_t count) {
        uint32_t value = 0;

        for (uint32_t i = 0; i < count; i++)
          value |= bit() << i;

        return value;
      }

      uint32_t bit() {
        if (m_pos >= m_size) {
          m_failed = true;
          return 0;
        }

        uint32_t value = (m_data[m_pos] >> m_bit) & 1u;

        if (++m_bit == 8) {
          m_bit = 0;
          m_pos += 1;
        }

        return value;
      }

      void alignToByte() {
        if (m_bit) {
          m_bit = 0;
          m_pos += 1;
        }
      }

      bool failed() const { return m_failed; }

    private:

      const uint8_t* m_data;
      size_t         m_size;
      size_t         m_pos    = 0;
      uint32_t       m_bit    = 0;
      bool           m_failed = false;

    };

    /// A canonical Huffman code
    class HuffmanCode {

    public:

      static constexpr uint32_t MaxBits = 15;

      /// \returns \c false if the lengths describe more codes than there are
      bool build(const uint8_t* lengths, uint32_t count) {
        m_counts = { };

        for (uint32_t i = 0; i < count; i++)
          m_counts[lengths[i]] += 1;

        m_counts[0] = 0;

        int32_t left = 1;
        std::array<uint16_t, MaxBits + 2> offsets = { };

        for (uint32_t length = 1; length <= MaxBits; length++) {
          left = left * 2 - int32_t(m_counts[length]);

          if (left < 0)
            return false;

          offsets[length + 1] = uint16_t(offsets[length] + m_counts[length]);
        }

        for (uint32_t i = 0; i < count; i++) {
          if (lengths[i])
            m_symbols[offsets[lengths[i]]++] = uint16_t(i);
        }

        return true;
      }

      /// \returns The symbol, or -1 if the bits are no code
      int32_t read(BitReader& reader) const {
        int32_t code  = 0;
        int32_t first = 0;
        int32_t index = 0;

        for (uint32_t length = 1; length <= MaxBits; length++) {
          code |= int32_t(reader.bit());

          int32_t count = m_counts[length];

          if (code - first < count)
            return m_symbols[index + code - first];

          index += count;
          first  = (first + count) << 1;
          code <<= 1;
        }

        return -1;
      }

    private:

      std::array<uint16_t, MaxBits + 1> m_counts  = { };
      std::array<uint16_t, 288>         m_symbols = { };

    };

    bool readCodeTables(BitReader& reader, HuffmanCode& literals, HuffmanCode& distances) {
      static constexpr uint8_t Order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

      uint32_t literalCount  = reader.bits(5) + 257;
      uint32_t distanceCount = reader.bits(5) + 1;
      uint32_t lengthCount   = reader.bits(4) + 4;

      if (literalCount > 286 || distanceCount > 30)
        return false;

      std::array<uint8_t, 286 + 30> lengths = { };

      for (uint32_t i = 0; i < lengthCount; i++)
        lengths[Order[i]] = uint8_t(reader.bits(3));

      HuffmanCode lengthCode;

      if (!lengthCode.build(lengths.data(), 19))
        return false;

      lengths = { };

      for (uint32_t i = 0; i < literalCount + distanceCount; ) {
        int32_t symbol = lengthCode.read(reader);

        if (symbol < 0 || reader.failed())
          return false;

        if (symbol < 16) {
          lengths[i++] = uint8_t(symbol);
          continue;
        }

        if (symbol == 16 && !i)
          return false;

        uint8_t  value  = symbol == 16 ? lengths[i - 1] : uint8_t(0);
        uint32_t repeat = symbol == 16 ? 3 + reader.bits(2)
                        : symbol == 17 ? 3 + reader.bits(3)
                        : 11 + reader.bits(7);

        if (i + repeat > literalCount + distanceCount)
          return false;

        while (repeat--)
          lengths[i++] = value;
      }

      return literals.build(lengths.data(), literalCount)
          && distances.build(lengths.data() + literalCount, distanceCount);
    }

    void fixedCodeTables(HuffmanCode& literals, HuffmanCode& distances) {
      std::array<uint8_t, 288> lengths;
      std::fill(lengths.begin(),       lengths.begin() + 144, uint8_t(8));
      std::fill(lengths.begin() + 144, lengths.begin() + 256, uint8_t(9));
      std::fill(lengths.begin() + 256, lengths.begin() + 280, uint8_t(7));
      std::fill(lengths.begin() + 280, lengths.end(),         uint8_t(8));
      literals.build(lengths.data(), 288);

      std::fill(lengths.begin(), lengths.begin() + 30, uint8_t(5));
      distances.build(lengths.data(), 30);
    }

    bool inflateCodes(BitReader& reader, const HuffmanCode& literals, const HuffmanCode& distances,
      std::vector<uint8_t>& out, size_t size) {
      static constexpr uint16_t LengthBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
      static constexpr uint8_t LengthBits[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
      static constexpr uint16_t DistanceBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
        4097, 6145, 8193, 12289, 16385, 24577 };
      static constexpr uint8_t DistanceBits[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

      while (!reader.failed()) {
        int32_t symbol = literals.read(reader);

        if (symbol < 0)
          return false;

        if (symbol == 256)
          return !reader.failed();

        if (symbol < 256) {
          if (out.size() == size)
            return false;

          out.push_back(uint8_t(symbol));
          continue;
        }

        if (symbol > 285)
          return false;

        size_t length = LengthBase[symbol - 257] + reader.bits(LengthBits[symbol - 257]);
        int32_t code = distances.read(reader);

        if (code < 0 || code > 29)
          return false;

        size_t distance = DistanceBase[code] + reader.bits(DistanceBits[code]);

        if (distance > out.size() || length > size - out.size())
          return false;

        for (size_t i = 0; i < length; i++)
          out.push_back(out[out.size() - distance]);
      }

      return false;
    }

    uint32_t readU32(const uint8_t* data) {
      return (uint32_t(data[0]) << 24) | (uint32_t(data[1]) << 16) | (uint32_t(data[2]) << 8) | uint32_t(data[3]);
    }

    /// Undoes a PNG row's filter in place
    bool unfilterRow(uint8_t filter, uint8_t* row, const uint8_t* above, size_t size, size_t pixelSize) {
      for (size_t i = 0; i < size; i++) {
        int32_t left      = i >= pixelSize ? row[i - pixelSize] : 0;
        int32_t up        = above ? above[i] : 0;
        int32_t upperLeft = above && i >= pixelSize ? above[i - pixelSize] : 0;
        int32_t predicted = 0;

        switch (filter) {
          case 0: break;
          case 1: predicted = left; break;
          case 2: predicted = up; break;
          case 3: predicted = (left + up) / 2; break;
          case 4: {
            int32_t estimate = left + up - upperLeft;
            int32_t distLeft = std::abs(estimate - left);
            int32_t distUp   = std::abs(estimate - up);
            int32_t distDiag = std::abs(estimate - upperLeft);
            predicted = distLeft <= distUp && distLeft <= distDiag ? left
                      : distUp <= distDiag ? up : upperLeft;
          } break;
          default: return false;
        }

        row[i] = uint8_t(row[i] + predicted);
      }

      return true;
    }

  }


  bool vrInflateZlib(const uint8_t* data, size_t dataSize, std::vector<uint8_t>& out, size_t size) {
    out.clear();

    // Deflate without a preset dictionary
    if (dataSize < 6 || (data[0] & 0x0f) != 8 || ((uint32_t(data[0]) << 8) | data[1]) % 31 || (data[1] & 0x20))
      return false;

    out.reserve(size);

    BitReader reader(data + 2, dataSize - 2);
    bool last = false;

    while (!last) {
      last = reader.bit() != 0;
      uint32_t type = reader.bits(2);

      if (reader.failed() || type == 3)
        return false;

      if (type == 0) {
        reader.alignToByte();
        uint32_t length  = reader.bits(16);
        uint32_t inverse = reader.bits(16);

        if (reader.failed() || (length ^ inverse) != 0xffffu || length > size - out.size())
          return false;

        for (uint32_t i = 0; i < length; i++)
          out.push_back(uint8_t(reader.bits(8)));

        if (reader.failed())
          return false;

        continue;
      }

      HuffmanCode literals;
      HuffmanCode distances;

      if (type == 1)
        fixedCodeTables(literals, distances);
      else if (!readCodeTables(reader, literals, distances))
        return false;

      if (!inflateCodes(reader, literals, distances, out, size))
        return false;
    }

    if (out.size() != size)
      return false;

    // The checksum tells a damaged table from a good one
    uint32_t a = 1, b = 0;

    for (uint8_t value : out) {
      a = (a + value) % 65521;
      b = (b + a) % 65521;
    }

    reader.alignToByte();
    uint32_t checksum = 0;

    for (uint32_t i = 0; i < 4; i++)
      checksum = (checksum << 8) | reader.bits(8);

    return !reader.failed() && checksum == ((b << 16) | a);
  }


  bool vrParsePngLut(const uint8_t* data, size_t size, VrPostLut& lut, std::string& error) {
    static constexpr uint8_t Signature[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };

    lut = VrPostLut();

    auto fail = [&] (const std::string& text) {
      lut = VrPostLut();
      error = text;
      return false;
    };

    // Signature and the header chunk: length, type, 13 bytes, checksum
    if (size < 33 || std::memcmp(data, Signature, sizeof(Signature)) || std::memcmp(data + 12, "IHDR", 4)
     || readU32(data + 8) != 13)
      return fail("it is not a PNG file");

    uint32_t width     = readU32(data + 16);
    uint32_t height    = readU32(data + 20);
    uint8_t  depth     = data[24];
    uint8_t  colorType = data[25];
    uint8_t  interlace = data[28];

    if (depth != 8 || (colorType != 2 && colorType != 6) || interlace)
      return fail("only PNG files with 8 bits per channel, RGB or RGBA, not interlaced are supported");

    if (height < VrPostLutMinSize || height > VrPostLutMaxSize || width != height * height)
      return fail("it is not a strip of N tiles of N by N pixels (such as 1024 by 32), N from 2 to 65");

    std::vector<uint8_t> packed;
    size_t pos = 33;

    while (size - pos >= 12) {
      size_t length = readU32(data + pos);

      if (length > size - pos - 12)
        return fail("the PNG file is cut off");

      const uint8_t* type = data + pos + 4;

      if (!std::memcmp(type, "IDAT", 4))
        packed.insert(packed.end(), type + 4, type + 4 + length);
      else if (!std::memcmp(type, "IEND", 4))
        break;

      pos += length + 12;
    }

    size_t pixelSize = colorType == 6 ? 4 : 3;
    size_t rowSize   = size_t(width) * pixelSize;

    std::vector<uint8_t> rows;

    if (!vrInflateZlib(packed.data(), packed.size(), rows, (rowSize + 1) * height))
      return fail("the PNG file is damaged");

    lut.size = height;
    lut.texels.resize(size_t(width) * height);

    const uint8_t* above = nullptr;

    for (uint32_t y = 0; y < height; y++) {
      uint8_t* row = rows.data() + y * (rowSize + 1);

      if (!unfilterRow(row[0], row + 1, above, rowSize, pixelSize))
        return fail("the PNG file is damaged");

      above = row + 1;

      for (uint32_t x = 0; x < width; x++) {
        const uint8_t* pixel = above + x * pixelSize;
        uint32_t red  = x % height;
        uint32_t blue = x / height;

        lut.texels[red + height * (y + size_t(height) * blue)] =
          vrPackLutTexel(float(pixel[0]) / 255.0f, float(pixel[1]) / 255.0f, float(pixel[2]) / 255.0f);
      }
    }

    return true;
  }

}
