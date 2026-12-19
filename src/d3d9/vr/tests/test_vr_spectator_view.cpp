#include "test.h"

#include <cmath>

#include "../vr_spectator_view.h"

using namespace dxvk;

namespace {

  constexpr float Pi = 3.14159265358979f;

  float degrees(float d) {
    return d * Pi / 180.0f;
  }

  // A headset eye: wider to the outside and further down than up
  VrFov rightEye() {
    return { degrees(-45.0f), degrees(52.0f), degrees(48.0f), degrees(-53.0f) };
  }

}


TEST_CASE(spectator_hud_modes_are_read) {
  VrSpectatorHud hud = VrSpectatorHud::Vr;
  CHECK(vrParseSpectatorHud("off", hud));
  CHECK(hud == VrSpectatorHud::Off);
  CHECK(vrParseSpectatorHud(" 2D ", hud));
  CHECK(hud == VrSpectatorHud::Flat);
  CHECK(vrParseSpectatorHud("2", hud));
  CHECK(hud == VrSpectatorHud::Vr);
  CHECK(vrParseSpectatorHud("1", hud));
  CHECK(hud == VrSpectatorHud::Flat);
  CHECK(!vrParseSpectatorHud("big", hud));
  CHECK(hud == VrSpectatorHud::Flat);
}


TEST_CASE(spectator_crop_shows_the_asked_field_of_view_centred) {
  VrFov fov = rightEye();
  VrSpectatorCrop crop = vrSpectatorCrop(fov, 16.0f / 9.0f, 90.0f);

  float left  = std::tan(degrees(45.0f));
  float right = std::tan(degrees(52.0f));
  float up    = std::tan(degrees(48.0f));
  float down  = std::tan(degrees(53.0f));

  // 90 degrees: one to each side of the forward axis
  CHECK_NEAR((crop.u1 - crop.u0) * (left + right), 2.0f, 1e-4f);
  // The forward axis is in the middle of the crop
  float axisU = left / (left + right);
  float axisV = up / (up + down);
  CHECK_NEAR((crop.u0 + crop.u1) * 0.5f, axisU, 1e-5f);
  CHECK_NEAR((crop.v0 + crop.v1) * 0.5f, axisV, 1e-5f);
  // Not stretched: the crop has the window's aspect in tangent units
  float width  = (crop.u1 - crop.u0) * (left + right);
  float height = (crop.v1 - crop.v0) * (up + down);
  CHECK_NEAR(width / height, 16.0f / 9.0f, 1e-4f);
}


TEST_CASE(spectator_crop_never_leaves_the_eye_image) {
  VrFov fov = rightEye();

  // Wider than the eye allows towards the nose: clamped to the narrower side
  VrSpectatorCrop wide = vrSpectatorCrop(fov, 16.0f / 9.0f, 120.0f);
  CHECK(wide.u0 >= -1e-6f);
  CHECK(wide.u1 <= 1.0f + 1e-6f);
  CHECK(wide.v0 >= -1e-6f);
  CHECK(wide.v1 <= 1.0f + 1e-6f);
  CHECK_NEAR(wide.u0, 0.0f, 1e-5f);

  // 0: the widest, the same as asking for too much
  VrSpectatorCrop widest = vrSpectatorCrop(fov, 16.0f / 9.0f, 0.0f);
  CHECK_NEAR(widest.u0, wide.u0, 1e-6f);
  CHECK_NEAR(widest.u1, wide.u1, 1e-6f);

  // A tall window is limited by the height instead
  VrSpectatorCrop tall = vrSpectatorCrop(fov, 0.5f, 0.0f);
  CHECK_NEAR(tall.v0, 0.0f, 1e-5f);
  CHECK(tall.v1 <= 1.0f + 1e-6f);
  CHECK(tall.u0 > 0.0f);
}


TEST_CASE(spectator_crop_falls_back_to_the_whole_image) {
  VrFov flat = { 0.0f, 0.0f, 0.0f, 0.0f };
  VrSpectatorCrop crop = vrSpectatorCrop(flat, 16.0f / 9.0f, 90.0f);
  CHECK(crop.u0 == 0.0f && crop.v0 == 0.0f && crop.u1 == 1.0f && crop.v1 == 1.0f);

  crop = vrSpectatorCrop(rightEye(), 0.0f, 90.0f);
  CHECK(crop.u0 == 0.0f && crop.u1 == 1.0f);

  crop = vrSpectatorCrop(rightEye(), NAN, 90.0f);
  CHECK(crop.u0 == 0.0f && crop.u1 == 1.0f);
}


TEST_CASE(spectator_maps_eye_points_into_the_window) {
  VrSpectatorCrop crop = { 0.25f, 0.2f, 0.75f, 0.6f };
  float x, y;

  vrSpectatorMapPoint(crop, 0.25f, 0.2f, 1920.0f, 1080.0f, x, y);
  CHECK_NEAR(x, 0.0f, 1e-3f);
  CHECK_NEAR(y, 0.0f, 1e-3f);

  vrSpectatorMapPoint(crop, 0.5f, 0.4f, 1920.0f, 1080.0f, x, y);
  CHECK_NEAR(x, 960.0f, 1e-3f);
  CHECK_NEAR(y, 540.0f, 1e-3f);

  // Outside the crop lands outside the window
  vrSpectatorMapPoint(crop, 0.0f, 1.0f, 1920.0f, 1080.0f, x, y);
  CHECK(x < 0.0f);
  CHECK(y > 1080.0f);
}


TEST_CASE(spectator_fits_images_without_stretching) {
  VrSpectatorRect window = { 0.0f, 0.0f, 1920.0f, 1080.0f };

  // A 4:3 menu: full height, bars at the sides
  VrSpectatorRect menu = vrSpectatorFit(1280.0f, 960.0f, window);
  CHECK_NEAR(menu.height(), 1080.0f, 1e-3f);
  CHECK_NEAR(menu.width(), 1440.0f, 1e-3f);
  CHECK_NEAR(menu.left, 240.0f, 1e-3f);

  // A wide image: full width, bars above and below
  VrSpectatorRect wide = vrSpectatorFit(4000.0f, 1000.0f, window, 0.5f);
  CHECK_NEAR(wide.width(), 960.0f, 1e-3f);
  CHECK_NEAR(wide.height(), 240.0f, 1e-3f);
  CHECK_NEAR(wide.left, 480.0f, 1e-3f);
  CHECK_NEAR(wide.top, 420.0f, 1e-3f);

  // Nothing to fit
  VrSpectatorRect none = vrSpectatorFit(0.0f, 960.0f, window);
  CHECK(none.width() == 0.0f);
}


TEST_CASE(spectator_lays_the_hud_out_like_a_flat_game) {
  VrSpectatorHudImages images;
  images.compass = 4.0f;
  images.head    = 4.0f / 3.0f;
  images.stand   = 2.0f;
  images.wrist   = 2.0f;

  VrSpectatorHudLayout layout = vrSpectatorHudLayout(1920.0f, 1080.0f, images, 0.5f);

  // Compass at the top in the middle, half the width
  CHECK_NEAR(layout.compass.width(), 960.0f, 1e-3f);
  CHECK_NEAR(layout.compass.height(), 240.0f, 1e-3f);
  CHECK_NEAR(layout.compass.left + layout.compass.right, 1920.0f, 1e-3f);
  CHECK(layout.compass.top > 0.0f && layout.compass.top < 30.0f);

  // No wrist HUD while the compass bar shows the health
  CHECK(layout.wrist.width() == 0.0f);

  // The game's HUD texts where the game puts them, below the compass bar
  CHECK_NEAR(layout.head.top, layout.compass.bottom, 1e-3f);
  CHECK_NEAR(layout.head.bottom, 1080.0f, 1e-3f);
  CHECK_NEAR(layout.head.left + layout.head.right, 1920.0f, 1e-3f);

  // Conversation at the bottom in the middle, not past the window
  CHECK_NEAR(layout.stand.left + layout.stand.right, 1920.0f, 1e-3f);
  CHECK(layout.stand.bottom < 1080.0f);
  CHECK(layout.stand.height() <= 1080.0f * 0.3f + 1e-3f);
}


TEST_CASE(spectator_shows_the_wrist_hud_without_the_compass_bar) {
  VrSpectatorHudImages images;
  images.wrist = 2.0f;

  VrSpectatorHudLayout layout = vrSpectatorHudLayout(1920.0f, 1080.0f, images, 0.5f);
  CHECK(layout.compass.width() == 0.0f);
  CHECK(layout.wrist.width() > 0.0f);
  CHECK(layout.wrist.left < 100.0f);
  CHECK(layout.wrist.bottom > 1000.0f && layout.wrist.bottom <= 1080.0f);
  CHECK(layout.head.width() == 0.0f);
  CHECK(layout.stand.width() == 0.0f);

  // No window, no layout
  VrSpectatorHudLayout empty = vrSpectatorHudLayout(0.0f, 1080.0f, images, 0.5f);
  CHECK(empty.wrist.width() == 0.0f);
}
