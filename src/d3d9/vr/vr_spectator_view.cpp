#include "vr_spectator_view.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace dxvk {

  namespace {

    constexpr float Pi = 3.14159265358979f;

    // Margins and sizes of the 2D HUD, shares of the window
    constexpr float CompassTop     = 0.015f;
    constexpr float StandWidth     = 0.5f;
    constexpr float StandMaxHeight = 0.3f;
    constexpr float StandBottom    = 0.06f;
    constexpr float WristWidth     = 0.22f;
    constexpr float WristMargin    = 0.02f;

    bool usable(float value) {
      return std::isfinite(value) && value > 0.0f;
    }

  }


  bool vrParseSpectatorHud(const std::string& text, VrSpectatorHud& result) {
    std::string value;

    for (char c : text) {
      if (c != ' ' && c != '\t')
        value += char(std::tolower(static_cast<unsigned char>(c)));
    }

    if (value == "off" || value == "0" || value == "none") {
      result = VrSpectatorHud::Off;
      return true;
    }

    if (value == "2d" || value == "1" || value == "flat") {
      result = VrSpectatorHud::Flat;
      return true;
    }

    if (value == "vr" || value == "2") {
      result = VrSpectatorHud::Vr;
      return true;
    }

    return false;
  }


  VrSpectatorCrop vrSpectatorCrop(const VrFov& fov, float windowAspect, float fovDegrees) {
    VrSpectatorCrop crop;

    float left  = std::tan(-fov.angleLeft);
    float right = std::tan(fov.angleRight);
    float up    = std::tan(fov.angleUp);
    float down  = std::tan(-fov.angleDown);

    // Each side must reach past the forward axis: the crop is centred on it
    if (!usable(left) || !usable(right) || !usable(up) || !usable(down) || !usable(windowAspect))
      return crop;

    float half = std::min(left, right);

    if (std::isfinite(fovDegrees) && fovDegrees > 0.0f && fovDegrees < 179.0f)
      half = std::min(half, std::tan(fovDegrees * Pi / 360.0f));

    // The height follows the window's aspect and must fit as well
    half = std::min(half, std::min(up, down) * windowAspect);
    float halfHeight = half / windowAspect;

    crop.u0 = (left - half) / (left + right);
    crop.u1 = (left + half) / (left + right);
    crop.v0 = (up - halfHeight) / (up + down);
    crop.v1 = (up + halfHeight) / (up + down);
    return crop;
  }


  void vrSpectatorMapPoint(const VrSpectatorCrop& crop, float u, float v,
      float windowWidth, float windowHeight, float& x, float& y) {
    float width  = crop.u1 - crop.u0;
    float height = crop.v1 - crop.v0;
    x = width  > 0.0f ? (u - crop.u0) / width  * windowWidth  : 0.0f;
    y = height > 0.0f ? (v - crop.v0) / height * windowHeight : 0.0f;
  }


  VrSpectatorRect vrSpectatorFit(float imageWidth, float imageHeight,
      const VrSpectatorRect& area, float scale) {
    VrSpectatorRect result;

    if (!usable(imageWidth) || !usable(imageHeight) || area.width() <= 0.0f || area.height() <= 0.0f)
      return result;

    scale = std::clamp(std::isfinite(scale) ? scale : 1.0f, 0.0f, 1.0f);

    float width  = area.width() * scale;
    float height = width * imageHeight / imageWidth;

    if (height > area.height() * scale) {
      height = area.height() * scale;
      width  = height * imageWidth / imageHeight;
    }

    result.left   = area.left + (area.width()  - width)  * 0.5f;
    result.top    = area.top  + (area.height() - height) * 0.5f;
    result.right  = result.left + width;
    result.bottom = result.top  + height;
    return result;
  }


  VrSpectatorHudLayout vrSpectatorHudLayout(float windowWidth, float windowHeight,
      const VrSpectatorHudImages& images, float compassWidth) {
    VrSpectatorHudLayout layout;

    if (!usable(windowWidth) || !usable(windowHeight))
      return layout;

    VrSpectatorRect window = { 0.0f, 0.0f, windowWidth, windowHeight };

    if (usable(images.compass)) {
      float width  = windowWidth * std::clamp(std::isfinite(compassWidth) ? compassWidth : 0.5f, 0.1f, 1.0f);
      float height = width / images.compass;
      float top    = windowHeight * CompassTop;
      layout.compass = { (windowWidth - width) * 0.5f, top, (windowWidth + width) * 0.5f, top + height };
    } else if (usable(images.wrist)) {
      float margin = windowHeight * WristMargin;
      float width  = windowWidth * WristWidth;
      float height = width / images.wrist;
      layout.wrist = { margin, windowHeight - margin - height, margin + width, windowHeight - margin };
    }

    // Below the compass bar: the game puts its messages at the top left,
    // where they would cover the bar's left end and the ammunition
    if (usable(images.head)) {
      VrSpectatorRect area = window;
      area.top = std::min(std::max(layout.compass.bottom, 0.0f), windowHeight * 0.5f);
      layout.head = vrSpectatorFit(images.head, 1.0f, area);
    }

    if (usable(images.stand)) {
      float width  = windowWidth * StandWidth;
      float height = width / images.stand;

      if (height > windowHeight * StandMaxHeight) {
        height = windowHeight * StandMaxHeight;
        width  = height * images.stand;
      }

      float bottom = windowHeight * (1.0f - StandBottom);
      layout.stand = { (windowWidth - width) * 0.5f, bottom - height, (windowWidth + width) * 0.5f, bottom };
    }

    return layout;
  }

}
