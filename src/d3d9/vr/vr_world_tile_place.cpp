#include <algorithm>
#include <cmath>
#include <cstring>

#include "vr_math.h"
#include "vr_world_tile_place.h"

namespace dxvk {

  namespace {

    // Steepest a tile's line from the head may be: a friend right above or
    // below still gets a tile facing the head
    constexpr float MaxPitch = 1.45f;


  }


  VrWorldTilePlace vrPlaceWorldTile(const VrWorldTileConfig& config, const VrPose& head, const VrVector3& anchor) {
    VrWorldTilePlace place;

    VrVector3 offset = {
      anchor.x - head.position.x,
      anchor.y - head.position.y,
      anchor.z - head.position.z };

    float distance = vrLength(offset);
    place.distance = distance;

    if (!std::isfinite(distance) || distance < config.minDistance || distance > config.hideDistance)
      return place;

    float shown = std::min(distance, std::max(config.maxDistance, config.minDistance));

    // Its width at the anchor; nearer than the anchor, as much smaller as it
    // is nearer, so that it looks as large as at the anchor
    place.pose    = vrComputePanelPoseTowards(head, anchor, shown, MaxPitch);
    place.width   = config.width * shown / distance;
    place.visible = place.width > 0.0f;
    return place;
  }


  VrWorldTilePlace vrPlaceQuestMarker(const VrQuestMarkerConfig& config, const VrPose& head, const VrVector3& anchor) {
    VrWorldTilePlace place;

    VrVector3 offset = {
      anchor.x - head.position.x,
      anchor.y - head.position.y,
      anchor.z - head.position.z };

    float distance = vrLength(offset);
    place.distance = distance;

    if (!std::isfinite(distance) || distance < std::max(config.minDistance, 0.3f)
     || (config.hideDistance > 0.0f && distance > config.hideDistance))
      return place;

    float shown = std::min(distance, std::max(config.maxDistance, 1.0f));
    // At the anchor its own width, or wider when it would look smaller than
    // the smallest angle; nearer than the anchor as much smaller
    float angle = std::clamp(config.minAngle, 0.0f, 30.0f) * 3.14159265f / 180.0f;
    float width = std::max(std::max(config.width, 0.01f), 2.0f * distance * std::tan(0.5f * angle));

    place.pose    = vrComputePanelPoseTowards(head, anchor, shown, MaxPitch);
    place.width   = width * shown / distance;
    place.visible = place.width > 0.0f;
    return place;
  }


  uint32_t vrHealthBandColour(float fraction, float low, float critical,
      uint32_t good, uint32_t lowColour, uint32_t criticalColour) {
    return fraction < critical ? criticalColour : fraction < low ? lowColour : good;
  }


  float vrTileHealth(float value) {
    if (!std::isfinite(value) || value < 0.0f)
      return -1.0f;

    return std::min(value, 1.0f);
  }


  int32_t vrQuestTargetLevel(float rise, float threshold) {
    if (!(threshold > 0.0f) || !std::isfinite(rise))
      return 0;

    return rise > threshold ? 1 : rise < -threshold ? -1 : 0;
  }


  bool vrDropPointerLine(std::vector<std::string>& lines) {
    if (lines.size() < 2)
      return false;

    std::string last = lines.back();
    last.erase(0, last.find_first_not_of(' '));
    last.erase(last.find_last_not_of(' ') + 1);

    if (last != "v" && last != "V")
      return false;

    lines.pop_back();
    return true;
  }


  VrColour vrColourFromRgb(uint32_t rgb) {
    return { float((rgb >> 16) & 0xFF) / 255.0f, float((rgb >> 8) & 0xFF) / 255.0f, float(rgb & 0xFF) / 255.0f, 1.0f };
  }


  VrPose vrStandTilePose(const VrStandTileConfig& config, const VrPose& head) {
    VrVector3 forward = vrRotate(head.orientation, { 0.0f, 0.0f, -1.0f });
    float level = std::sqrt(forward.x * forward.x + forward.z * forward.z);
    float pitch = std::atan2(forward.y, level);
    float below = std::clamp(config.below, -60.0f, 60.0f) * 3.14159265f / 180.0f;
    float slope = std::clamp(pitch - below, -1.2f, 1.2f);

    // Straight up or down: the heading of the head's up axis instead
    VrVector3 flat = level > 1.0e-4f
      ? VrVector3 { forward.x / level, 0.0f, forward.z / level }
      : vrRotate(vrHeading(head.orientation), { 0.0f, 0.0f, -1.0f });

    VrVector3 dir = { flat.x * std::cos(slope), std::sin(slope), flat.z * std::cos(slope) };
    float distance = std::clamp(config.distance, 0.3f, 10.0f);
    return vrComputePanelPoseTowards(head, head.position + dir, distance, 1.25f);
  }


  float vrAngleFromView(const VrPose& head, const VrVector3& point) {
    VrVector3 forward = vrRotate(head.orientation, { 0.0f, 0.0f, -1.0f });
    VrVector3 to = point - head.position;
    float length = vrLength(to);

    if (length < 1.0e-5f)
      return 0.0f;

    return std::acos(std::clamp(vrDot(forward, to) / length, -1.0f, 1.0f));
  }


  bool VrStandTilePlacer::update(const VrStandTileConfig& config, bool shown, const VrPose& head) {
    if (!shown) {
      m_shown = false;
      return false;
    }

    if (!m_shown) {
      m_pose  = vrStandTilePose(config, head);
      m_shown = true;
      return true;
    }

    return false;
  }


  bool vrTileIsNumberedLine(const char* name, const std::vector<std::string>& entries) {
    if (!name)
      return false;

    for (const std::string& entry : entries) {
      if (entry.empty() || std::strncmp(name, entry.c_str(), entry.size()) != 0)
        continue;

      const char* rest = name + entry.size();

      while (*rest >= '0' && *rest <= '9')
        rest++;

      if (!*rest)
        return true;
    }

    return false;
  }


  std::string vrTalkSpeaker(const std::string& line) {
    constexpr size_t MostNameLength = 40;

    size_t start = line.compare(0, 2, "> ") == 0 ? 2 : 0;
    size_t colon = line.find(": ", start);

    if (colon == std::string::npos || colon == start || colon - start > MostNameLength)
      return std::string();

    return line.substr(start, colon - start);
  }


  std::vector<std::string> vrWrapText(const std::string& text, float width,
      const std::function<float (const std::string&)>& measure) {
    std::vector<std::string> out;

    for (const std::string& paragraph : vrTileTextLines(text)) {
      std::string line;
      size_t at = 0;

      while (at < paragraph.size()) {
        size_t space = paragraph.find(' ', at);
        size_t end = space == std::string::npos ? paragraph.size() : space;
        std::string word = paragraph.substr(at, end - at);
        at = end + 1;

        if (word.empty())
          continue;

        std::string tried = line.empty() ? word : line + " " + word;

        if (line.empty() || measure(tried) <= width) {
          line = tried;
        } else {
          out.push_back(line);
          line = word;
        }
      }

      if (!line.empty())
        out.push_back(line);
    }

    return out;
  }


  bool vrTileNameMatches(const char* name, const std::vector<std::string>& prefixes) {
    if (!name)
      return false;

    for (const std::string& prefix : prefixes) {
      if (!prefix.empty() && std::strncmp(name, prefix.c_str(), prefix.size()) == 0)
        return true;
    }

    return false;
  }


  std::vector<std::string> vrSplitNameList(const std::string& list) {
    std::vector<std::string> names;
    std::string current;

    for (size_t i = 0; i <= list.size(); i++) {
      char c = i < list.size() ? list[i] : ',';

      if (c == ',' || c == ';') {
        if (!current.empty())
          names.push_back(current);
        current.clear();
      } else if (c != ' ' && c != '\t') {
        current += c;
      }
    }

    return names;
  }


  std::vector<std::string> vrTileTextLines(const std::string& text) {
    std::vector<std::string> lines;
    std::string current;

    for (size_t i = 0; i < text.size(); i++) {
      char c = text[i];

      if (c == '\r' || c == '\n') {
        lines.push_back(current);
        current.clear();

        if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
          i++;
      } else {
        current += c;
      }
    }

    lines.push_back(current);

    // Spaces only, as the co-op mod's empty text " ", is no line
    while (!lines.empty() && lines.back().find_first_not_of(' ') == std::string::npos)
      lines.pop_back();

    return lines;
  }

}
