#include <algorithm>

#include "test.h"
#include "paint_probe.h"

#include "../vr_compass_layout.h"
#include "../vr_math.h"

using namespace dxvk;

namespace {

  constexpr float Pi = 3.14159265f;

  float degrees(float d) {
    return d * Pi / 180.0f;
  }

}


TEST_CASE(compass_bearing_counts_clockwise_from_north) {
  VrVector3 from = { 100.0f, 100.0f, 0.0f };
  CHECK_NEAR(vrCompassBearing(from, { 100.0f, 200.0f, 0.0f }), 0.0, 1.0e-5);          // north
  CHECK_NEAR(vrCompassBearing(from, { 200.0f, 100.0f, 0.0f }), degrees(90.0f), 1.0e-5);  // east
  CHECK_NEAR(vrCompassBearing(from, { 100.0f, 0.0f, 0.0f }), degrees(180.0f), 1.0e-5);   // south
  CHECK_NEAR(vrCompassBearing(from, { 0.0f, 100.0f, 0.0f }), degrees(270.0f), 1.0e-5);   // west
}


TEST_CASE(compass_offset_wraps_to_the_shorter_side) {
  CHECK_NEAR(vrCompassOffset(degrees(10.0f), degrees(350.0f)), degrees(20.0f), 1.0e-5);
  CHECK_NEAR(vrCompassOffset(degrees(350.0f), degrees(10.0f)), degrees(-20.0f), 1.0e-5);
  CHECK_NEAR(std::fabs(vrCompassOffset(degrees(180.0f), 0.0f)), degrees(180.0f), 1.0e-4);
}


TEST_CASE(compass_places_the_heading_in_the_middle_and_holds_markers_at_the_ends) {
  VrCompassConfig config;
  config.span = 120.0f;
  bool clamped = false;

  CHECK_NEAR(vrCompassX(config, 0.0f, 600.0f, clamped), 300.0, 1.0e-3);
  CHECK(!clamped);
  CHECK_NEAR(vrCompassX(config, degrees(60.0f), 600.0f, clamped), 600.0, 1.0e-3);
  CHECK(!clamped);
  CHECK_NEAR(vrCompassX(config, degrees(30.0f), 600.0f, clamped), 450.0, 1.0e-3);
  CHECK_NEAR(vrCompassX(config, degrees(-90.0f), 600.0f, clamped), 0.0, 1.0e-3);
  CHECK(clamped);
}


TEST_CASE(compass_draws_markers_where_their_bearing_is) {
  VrCompassConfig config;
  config.stripHeight = 1.0f;   // the full size
  config.markerSize  = 1.0f;
  config.backdrop = false;
  config.markerGapNoBackdrop = 0.0f;
  VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
  VrColour amber = { 1.0f, 0.7f, 0.2f, 1.0f };

  // Without pictures and font: shapes. A quest target 30 degrees right of
  // the heading, 60 degrees across half the strip
  std::vector<VrCompassMarker> markers = { { VrCompassMarkerKind::Quest, degrees(120.0f), 0 } };
  vrPaintCompass(list, config, degrees(90.0f), markers, amber, nullptr, VrCompassPictures());

  float x = 0.75f * float(VrCompassImage::Width);
  float y = 0.5f * (98.0f + 146.0f) + 8.0f;
  CHECK(test::probePaint(list, x + 0.3f, y).a > 0.9f);
  CHECK(test::probePaint(list, x - 0.25f * float(VrCompassImage::Width), y).a < 0.01f);
}


TEST_CASE(compass_friend_marker_is_in_the_friend_colour) {
  VrCompassConfig config;
  config.stripHeight = 1.0f;   // the full size
  config.markerSize  = 1.0f;
  config.backdrop = false;
  config.markerGapNoBackdrop = 0.0f;
  config.friendColour = 0x00FF00;
  VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);

  std::vector<VrCompassMarker> markers = { { VrCompassMarkerKind::Friend, 0.0f, 'F' } };
  vrPaintCompass(list, config, 0.0f, markers, { 1.0f, 0.7f, 0.2f, 1.0f }, nullptr, VrCompassPictures());

  // A small person in the markers' row (98 to 146): the head at the top,
  // the body below, a gap between them
  float x = 0.5f * float(VrCompassImage::Width);
  test::PaintProbe body = test::probePaint(list, x + 12.3f, 135.0f);
  CHECK(body.a > 0.9f);
  CHECK(body.g > 0.9f && body.r < 0.1f);
  CHECK(test::probePaint(list, x + 0.3f, 108.0f).a > 0.9f);
  CHECK(test::probePaint(list, x + 0.3f, 118.0f).a < 0.1f);
  // The head is narrower than the shoulders
  CHECK(test::probePaint(list, x + 12.3f, 108.0f).a < 0.1f);
}


TEST_CASE(friend_figure_cuts_the_initial_out_of_its_body) {
  VrPaintList list(64, 64);
  VrColour green = { 0.0f, 1.0f, 0.0f, 1.0f };
  vrPaintFriendFigure(list, 32.0f, 4.0f, 50.0f, green, nullptr, 'F');
  CHECK(std::abs(vrFriendFigureWidth(50.0f) - 45.0f) < 0.01f);
  // Without a font no initial: the body stays whole, square at the bottom
  CHECK(test::probePaint(list, 32.3f, 40.0f).g > 0.9f);
  CHECK(test::probePaint(list, 10.3f, 52.0f).a > 0.9f);
  CHECK(test::probePaint(list, 32.3f, 57.0f).a < 0.1f);
}


TEST_CASE(compass_size_and_place_follow_the_field_of_view) {
  VrCompassConfig config;
  config.widthShare = 0.45f;
  VrFov fov;
  fov.angleLeft  = degrees(-50.0f);
  fov.angleRight = degrees(50.0f);
  fov.angleUp    = degrees(45.0f);
  fov.angleDown  = degrees(-50.0f);

  // Shares of the view: 45 % of 100 degrees wide, top edge at 80 % of 45 degrees
  VrCompassPlacement place = vrCompassPlace(config, fov);
  // The top edge is the strip's
  float height = 45.0f * float(VrCompassImage::Height) / float(VrCompassImage::Width);
  CHECK_NEAR(place.angle, 45.0, 1.0e-3);
  CHECK_NEAR(place.elevation, 36.0 - 0.5 * height, 1.0e-3);

  // A narrower view (Virtual Desktop's reduced field of view): smaller and lower
  fov.angleLeft = degrees(-35.0f);
  fov.angleRight = degrees(35.0f);
  fov.angleUp = degrees(30.0f);
  VrCompassPlacement narrow = vrCompassPlace(config, fov);
  CHECK(narrow.angle < place.angle && narrow.elevation < place.elevation);

  // Fixed angles override the view
  config.angle = 50.0f;
  config.top   = 20.0f;
  VrCompassPlacement fixed = vrCompassPlace(config, fov);
  CHECK_NEAR(fixed.angle, 50.0, 1.0e-4);
  CHECK_NEAR(fixed.elevation, 20.0
    - 25.0 * float(VrCompassImage::Height) / float(VrCompassImage::Width), 1.0e-3);

  // An unknown view
  VrCompassConfig unset;
  CHECK_NEAR(vrCompassPlace(unset, VrFov()).angle, 40.0, 1.0e-4);
}


TEST_CASE(compass_strip_is_above_the_eyes_and_faces_them) {
  VrCompassConfig config;
  config.distance  = 2.0f;
  VrCompassPlacement place;
  place.elevation = 30.0f;
  VrPose pose = vrCompassPose(config, place);

  CHECK_NEAR(pose.position.y, 1.0, 1.0e-4);
  CHECK(pose.position.z < 0.0f);

  // The panel's +Z points back at the eye
  VrVector3 normal = vrRotate(pose.orientation, { 0.0f, 0.0f, 1.0f });
  float length = vrLength(pose.position);
  CHECK_NEAR(normal.x, 0.0, 1.0e-4);
  CHECK_NEAR(normal.y, -pose.position.y / length, 1.0e-4);
  CHECK_NEAR(normal.z, -pose.position.z / length, 1.0e-4);
}


TEST_CASE(paint_fills_and_strokes_convex_polygons) {
  VrPaintList list(64, 64);
  const float square[] = { 10.0f, 10.0f,  30.0f, 10.0f,  30.0f, 30.0f,  10.0f, 30.0f };
  list.fillPolygon(square, 4, { 1.0f, 1.0f, 1.0f, 1.0f });
  CHECK(test::probePaint(list, 20.3f, 20.2f).a > 0.99f);
  CHECK(test::probePaint(list, 40.3f, 20.2f).a < 0.01f);

  // The same in the other winding
  VrPaintList other(64, 64);
  const float reversed[] = { 10.0f, 10.0f,  10.0f, 30.0f,  30.0f, 30.0f,  30.0f, 10.0f };
  other.fillPolygon(reversed, 4, { 1.0f, 1.0f, 1.0f, 1.0f });
  CHECK(test::probePaint(other, 20.3f, 20.2f).a > 0.99f);

  VrPaintList outline(64, 64);
  outline.strokePolygon(square, 4, 4.0f, { 1.0f, 1.0f, 1.0f, 1.0f });
  CHECK(test::probePaint(outline, 10.2f, 20.3f).a > 0.99f);   // on the edge
  CHECK(test::probePaint(outline, 20.3f, 20.2f).a < 0.01f);   // hollow inside
}


TEST_CASE(compass_settings_change_by_name_for_live_tuning) {
  VrCompassConfig config;
  CHECK(vrSetCompassValue(config, "width", "0.5") && config.widthShare == 0.5f);
  CHECK(vrSetCompassValue(config, "angle", "55") && config.angle == 55.0f);
  CHECK(vrSetCompassValue(config, "angle", "auto") && config.angle == 0.0f);
  CHECK(vrSetCompassValue(config, "backdrop", "off") && !config.backdrop);
  CHECK(vrSetCompassValue(config, "gap", "-12") && config.markerGap == -12.0f);
  CHECK(vrSetCompassValue(config, "gapnoband", "-20") && config.markerGapNoBackdrop == -20.0f);

  // Unknown names and values leave the settings as they are
  VrCompassConfig before = config;
  CHECK(!vrSetCompassValue(config, "width", "7"));
  CHECK(!vrSetCompassValue(config, "colour", "1"));
  CHECK(!vrSetCompassValue(config, "backdrop", "maybe"));
  CHECK(config.widthShare == before.widthShare && config.backdrop == before.backdrop);

  std::string text = vrDescribeCompass(config);
  CHECK(text.find("width=0.5") != std::string::npos);
  CHECK(text.find("angle=auto") != std::string::npos);
  CHECK(text.find("backdrop=off") != std::string::npos);
}


TEST_CASE(compass_large_quest_marker_stays_inside_the_image) {
  VrCompassConfig config;
  config.backdrop   = false;
  config.markerGapNoBackdrop = 14.0f;
  config.questScale = 2.0f;
  VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
  std::vector<VrCompassMarker> markers = { { VrCompassMarkerKind::Quest, 0.0f, 0 } };
  vrPaintCompass(list, config, 0.0f, markers, { 1.0f, 0.7f, 0.2f, 1.0f }, nullptr, VrCompassPictures());

  for (const VrPaintVertex& v : list.vertices())
    CHECK(v.y <= 166.0f);   // above the health bar's row
}

TEST_CASE(compass_health_colour_turns_yellow_then_red) {
  VrCompassConfig config;
  VrColour well = vrHealthColour(config, 0.8f);
  VrColour low  = vrHealthColour(config, 0.4f);
  VrColour critical = vrHealthColour(config, 0.1f);
  CHECK_NEAR(well.g, float(0xE5) / 255.0f, 1.0e-4);       // A6E585, green
  CHECK_NEAR(low.g, float(0xD8) / 255.0f, 1.0e-4);        // E8D848, yellow
  CHECK_NEAR(critical.r, float(0xE0) / 255.0f, 1.0e-4);   // E0705A, red
  CHECK_NEAR(critical.g, float(0x70) / 255.0f, 1.0e-4);
  // The shares are the bounds: at them the better colour still shows
  CHECK_NEAR(vrHealthColour(config, 0.5f).g, well.g, 1.0e-6);
  CHECK_NEAR(vrHealthColour(config, 0.25f).g, low.g, 1.0e-6);
}


TEST_CASE(compass_health_pulses_only_when_critical) {
  VrCompassConfig config;
  CHECK(vrHealthPulse(config, 0.6f, 0.37) == 1.0f);
  CHECK(vrHealthPulse(config, 0.3f, 0.37) == 1.0f);

  // Two beats of 0.16 s, 0.08 s apart, at the start of every second: dark
  // in their middle, blended on their way, red between and after them
  CHECK(vrHealthPulse(config, 0.1f, 5.08) == 0.0f);
  CHECK(vrHealthPulse(config, 0.1f, 5.20) == 1.0f);
  CHECK(vrHealthPulse(config, 0.1f, 5.32) == 0.0f);
  CHECK(vrHealthPulse(config, 0.1f, 5.60) == 1.0f);
  float edge = vrHealthPulse(config, 0.1f, 5.03);
  CHECK(edge > 0.0f && edge < 1.0f);

  int dark = 0;
  int blended = 0;
  for (int i = 0; i < 1000; i++) {
    float p = vrHealthPulse(config, 0.1f, 7.0 + 0.001 * i);
    dark    += p < 0.5f;
    blended += p > 0.0f && p < 1.0f;
  }
  CHECK(dark >= 130 && dark <= 190);   // red most of the time
  CHECK(blended > 50);                 // and no hard switch

  // Odd values stay inside the period and between 0 and 1
  config.healthPulseBeat = 3.0f;
  config.healthPulseGap  = 3.0f;
  for (int i = 0; i < 100; i++) {
    float p = vrHealthPulse(config, 0.1f, 5.0 + 0.01 * i);
    CHECK(p >= 0.0f && p <= 1.0f);
  }
  config = VrCompassConfig();

  config.healthPulse = false;
  CHECK(vrHealthPulse(config, 0.1f, 5.5) == 1.0f);
}


TEST_CASE(compass_health_bar_draws_in_its_row_and_follows_the_alignment) {
  VrCompassConfig config;
  VrHealthState health;
  health.known    = true;
  health.fraction = 0.5f;

  auto extent = [&] (VrHealthAlign align, float& left, float& right) {
    config.healthAlign = align;
    VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
    config.enabled = false;   // only the health bar
    vrPaintCompass(list, config, 0.0f, { }, { 1.0f, 0.7f, 0.2f, 1.0f }, nullptr, VrCompassPictures(), health);
    left = 1.0e9f;
    right = -1.0e9f;

    for (const VrPaintVertex& v : list.vertices()) {
      CHECK(v.y >= 85.0f && v.y <= float(VrCompassImage::Height));
      left  = std::min(left, v.x);
      right = std::max(right, v.x);
    }

    return !list.vertices().empty();
  };

  float l = 0.0f, r = 0.0f;
  CHECK(extent(VrHealthAlign::Centre, l, r));
  CHECK_NEAR(0.5f * (l + r), 0.5 * VrCompassImage::Width, 2.0);
  CHECK(extent(VrHealthAlign::Right, l, r));
  CHECK(r > 0.9f * VrCompassImage::Width && r <= float(VrCompassImage::Width));

  // Not known, or switched off: nothing
  VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
  health.known = false;
  vrPaintCompass(list, config, 0.0f, { }, { 1.0f, 0.7f, 0.2f, 1.0f }, nullptr, VrCompassPictures(), health);
  CHECK(list.vertices().empty());
}


TEST_CASE(compass_flatter_strip_and_smaller_markers_move_the_health_bar_up) {
  VrCompassConfig config;
  config.stripHeight = 1.0f;   // the full size
  config.markerSize  = 1.0f;
  config.enabled = false;   // only the health bar
  VrHealthState health;
  health.known = true;

  auto barTop = [&] () {
    VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
    vrPaintCompass(list, config, 0.0f, { }, { 1.0f, 0.7f, 0.2f, 1.0f }, nullptr, VrCompassPictures(), health);
    float top = 1.0e9f;
    for (const VrPaintVertex& v : list.vertices())
      top = std::min(top, v.y);
    return top;
  };

  float full = barTop();
  CHECK(vrSetCompassValue(config, "stripheight", "0.8"));
  float flatter = barTop();
  CHECK(vrSetCompassValue(config, "markersize", "0.75"));
  float smaller = barTop();
  CHECK(flatter < full - 10.0f);
  CHECK(smaller < flatter - 10.0f);
  CHECK(!vrSetCompassValue(config, "stripheight", "1.2"));
  CHECK(vrDescribeCompass(config).find("stripheight=0.8 markersize=0.75") != std::string::npos);
  CHECK(vrSetCompassValue(config, "gamestrip", "on") && config.gameStrip);
  CHECK(!vrSetCompassValue(config, "gamestrip", "yes"));
  CHECK(vrSetCompassValue(config, "healthpicture", "on") && config.healthPicture);
}


TEST_CASE(compass_health_ecg_trace_draws_and_runs) {
  VrCompassConfig config;
  config.enabled = false;
  config.ammo    = false;
  VrHealthState health;
  health.known    = true;
  health.fraction = 0.8f;
  VrColour amber = { 1.0f, 0.7f, 0.2f, 1.0f };

  CHECK(config.healthEcg);   // the default
  config.healthEcg = false;
  VrPaintList ticks(VrCompassImage::Width, VrCompassImage::Height);
  vrPaintCompass(ticks, config, 0.0f, { }, amber, nullptr, VrCompassPictures(), health);

  config.healthEcg = true;
  VrPaintList ecg(VrCompassImage::Width, VrCompassImage::Height);
  vrPaintCompass(ecg, config, 0.0f, { }, amber, nullptr, VrCompassPictures(), health);
  CHECK(ecg.vertices().size() > ticks.vertices().size());

  // The spike rises above the ticks' top, all of it stays in the image
  float topTicks = 1.0e9f, topEcg = 1.0e9f;
  for (const VrPaintVertex& v : ticks.vertices()) topTicks = std::min(topTicks, v.y);
  for (const VrPaintVertex& v : ecg.vertices()) {
    topEcg = std::min(topEcg, v.y);
    CHECK(v.y >= 0.0f && v.y <= float(VrCompassImage::Height));
  }
  CHECK(topEcg < topTicks);

  // The wave: flat at the start, the spike at 0.4, a dip right after it
  CHECK(std::fabs(vrEcgWave(0.02f)) < 0.01f);
  CHECK(vrEcgWave(0.40f) > 0.95f);
  CHECK(vrEcgWave(0.44f) < -0.2f);

  // Running: in 32nds of a beat, faster when low, the pulse's period when critical
  CHECK(vrHealthEcg(config, 0.8f, 0.7) == 0.5f);     // 0.7 s of 1.4 s
  float run = vrHealthEcg(config, 0.8f, 0.71);
  CHECK(run * 32.0f == std::floor(run * 32.0f));
  CHECK(vrHealthEcg(config, 0.4f, 0.56) == 0.5f);    // 0.8 * 1.4 s
  CHECK(vrHealthEcg(config, 0.1f, 0.5) == 0.5f);     // the pulse's 1 s
  config.healthEcgScroll = false;
  CHECK(vrHealthEcg(config, 0.8f, 0.7) == 0.0f);
  config.healthEcg = false;
  config.healthEcgScroll = true;
  CHECK(vrHealthEcg(config, 0.8f, 0.7) == 0.0f);

  CHECK(vrSetCompassValue(config, "healthecg", "on") && config.healthEcg);
  CHECK(vrSetCompassValue(config, "healthecgscroll", "off") && !config.healthEcgScroll);
  CHECK(vrSetCompassValue(config, "healthecgbeat", "0.5") && config.healthEcgBeat == 0.5f);
  CHECK(vrSetCompassValue(config, "healthecgperiod", "2") && config.healthEcgPeriod == 2.0f);
  CHECK(!vrSetCompassValue(config, "healthecgbeat", "2"));
  CHECK(vrDescribeCompass(config).find("healthecg=on healthecgscroll=off healthecgbeat=0.5 healthecgperiod=2")
    != std::string::npos);
}


TEST_CASE(compass_stays_inside_its_image_for_extreme_settings) {
  struct Case { const char* strip; const char* markers; const char* gap; bool band; const char* quest; };
  const Case cases[] = {
    { "1", "1.5", "14", true, "2" }, { "1", "1.5", "14", false, "1" },
    { "0.5", "0.5", "-40", false, "2" }, { "0.7", "0.65", "0", true, "2" } };
  std::vector<VrCompassMarker> markers = {
    { VrCompassMarkerKind::Quest, degrees(10.0f), 0 }, { VrCompassMarkerKind::Custom, degrees(-20.0f), 0 },
    { VrCompassMarkerKind::Friend, degrees(30.0f), 'F' } };
  VrHealthState health;
  health.known = true;
  health.fraction = 0.5f;

  for (const Case& c : cases) {
    VrCompassConfig config;
    CHECK(vrSetCompassValue(config, "stripheight", c.strip));
    CHECK(vrSetCompassValue(config, "markersize", c.markers));
    CHECK(vrSetCompassValue(config, c.band ? "gap" : "gapnoband", c.gap));
    CHECK(vrSetCompassValue(config, "backdrop", c.band ? "on" : "off"));
    CHECK(vrSetCompassValue(config, "quest", c.quest));
    VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
    vrPaintCompass(list, config, 0.0f, markers, { 1.0f, 0.7f, 0.2f, 1.0f }, nullptr, VrCompassPictures(), health);
    for (const VrPaintVertex& v : list.vertices()) {
      // a hollow arrow's stroke may reach a pixel past its shape
      CHECK(v.y >= -2.0f && v.y <= float(VrCompassImage::Height) + 0.5f);
    }
    // The health bar is still drawn
    VrPaintList without(VrCompassImage::Width, VrCompassImage::Height);
    config.health = false;
    vrPaintCompass(without, config, 0.0f, markers, { 1.0f, 0.7f, 0.2f, 1.0f }, nullptr, VrCompassPictures(), health);
    CHECK(list.vertices().size() > without.vertices().size());
  }
}


TEST_CASE(compass_ammo_bands_warn_for_a_low_clip_and_few_rounds_left) {
  VrCompassConfig config;
  VrAmmoState a;
  a.known = true;
  a.capacity = 6;
  a.reserve  = 40;

  a.clip = 6; CHECK(vrAmmoClipBand(config, a) == 0);
  a.clip = 3; CHECK(vrAmmoClipBand(config, a) == 0);
  a.clip = 2; CHECK(vrAmmoClipBand(config, a) == 1);   // a quarter of 6, rounded
  a.clip = 0; CHECK(vrAmmoClipBand(config, a) == 2);

  // A small clip warns at its last round, a single round only when empty
  a.capacity = 2; a.clip = 1; CHECK(vrAmmoClipBand(config, a) == 1);
  a.capacity = 1; a.clip = 1; CHECK(vrAmmoClipBand(config, a) == 0);

  // Low with nothing left to reload turns red like empty; a clip that is not low stays as it is
  a.capacity = 6; a.reserve = 0;
  a.clip = 2; CHECK(vrAmmoClipBand(config, a) == 2);
  a.clip = 3; CHECK(vrAmmoClipBand(config, a) == 0);
  a.reserve = 40;

  a.capacity = 6;
  a.reserve = 6; CHECK(vrAmmoReserveBand(config, a) == 0);
  a.reserve = 5; CHECK(vrAmmoReserveBand(config, a) == 1);   // fewer than one clip
  a.reserve = 0; CHECK(vrAmmoReserveBand(config, a) == 2);
  config.ammoReserveLow = 2.0f;
  a.reserve = 11; CHECK(vrAmmoReserveBand(config, a) == 1);
}


TEST_CASE(compass_ammo_counter_draws_at_the_left_end_in_the_health_row) {
  VrCompassConfig config;
  config.enabled = false;   // only the counter
  config.health  = false;
  VrAmmoState ammo;
  ammo.known = true;
  ammo.clip = 2;
  ammo.capacity = 6;
  ammo.reserve = 48;
  VrColour amber = { 1.0f, 0.7f, 0.2f, 1.0f };

  VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
  vrPaintCompass(list, config, 0.0f, { }, amber, nullptr, VrCompassPictures(), VrHealthState(), ammo);
  CHECK(!list.vertices().empty());

  float left = 1.0e9f, right = -1.0e9f;
  for (const VrPaintVertex& v : list.vertices()) {
    CHECK(v.y >= 85.0f && v.y <= float(VrCompassImage::Height));
    left  = std::min(left, v.x);
    right = std::max(right, v.x);
  }
  CHECK(left < 0.1f * VrCompassImage::Width && right < 0.5f * VrCompassImage::Width);

  // With the health bar: both in the same row, apart
  VrHealthState health;
  health.known = true;
  config.health = true;
  VrPaintList both(VrCompassImage::Width, VrCompassImage::Height);
  vrPaintCompass(both, config, 0.0f, { }, amber, nullptr, VrCompassPictures(), health, ammo);
  CHECK(both.vertices().size() > list.vertices().size());

  // A centred health bar: the counter ends before it
  {
    VrCompassConfig c = config;
    c.healthAlign = VrHealthAlign::Centre;
    VrPaintList healthOnly(VrCompassImage::Width, VrCompassImage::Height);
    vrPaintCompass(healthOnly, c, 0.0f, { }, amber, nullptr, VrCompassPictures(), health);
    VrPaintList ammoOnly(VrCompassImage::Width, VrCompassImage::Height);
    VrHealthState unknown;
    vrPaintCompass(ammoOnly, c, 0.0f, { }, amber, nullptr, VrCompassPictures(), unknown, ammo);
    float healthLeft = 1.0e9f, ammoRight = -1.0e9f;
    for (const VrPaintVertex& v : healthOnly.vertices())
      healthLeft = std::min(healthLeft, v.x);
    for (const VrPaintVertex& v : ammoOnly.vertices())
      ammoRight = std::max(ammoRight, v.x);
    CHECK(!ammoOnly.vertices().empty());
    CHECK(ammoRight < healthLeft - 8.0f);
  }

  // Not known, switched off, or numbers without a font: nothing of it
  for (int k = 0; k < 3; k++) {
    VrCompassConfig c = config;
    c.health = false;
    VrAmmoState a = ammo;
    if (k == 0) a.known = false;
    if (k == 1) c.ammo = false;
    if (k == 2) c.ammoStyle = VrAmmoStyle::Numbers;
    VrPaintList none(VrCompassImage::Width, VrCompassImage::Height);
    vrPaintCompass(none, c, 0.0f, { }, amber, nullptr, VrCompassPictures(), VrHealthState(), a);
    CHECK(none.vertices().empty());
  }

  // A large clip in the frame: a filled line with ticks, no tick per round
  ammo.capacity = 240;
  ammo.clip = 100;
  VrCompassConfig frame = config;
  frame.ammoStyle = VrAmmoStyle::Frame;
  VrPaintList large(VrCompassImage::Width, VrCompassImage::Height);
  vrPaintCompass(large, frame, 0.0f, { }, amber, nullptr, VrCompassPictures(), VrHealthState(), ammo);
  CHECK(!large.vertices().empty() && large.vertices().size() < 200);
}


TEST_CASE(compass_ammo_rounds_are_the_default_and_show_spent_ones_as_outlines) {
  VrCompassConfig config;
  CHECK(config.ammoStyle == VrAmmoStyle::Rounds);
  config.enabled = false;
  config.health  = false;
  VrAmmoState ammo;
  ammo.known = true;
  ammo.capacity = 6;
  ammo.reserve = 48;
  VrColour amber = { 1.0f, 0.7f, 0.2f, 1.0f };

  auto vertices = [&] (int32_t clip, int32_t capacity) {
    VrAmmoState a = ammo;
    a.clip = clip;
    a.capacity = capacity;
    VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
    vrPaintCompass(list, config, 0.0f, { }, amber, nullptr, VrCompassPictures(), VrHealthState(), a);
    for (const VrPaintVertex& v : list.vertices())
      CHECK(v.x >= 0.0f && v.x < 0.5f * VrCompassImage::Width && v.y >= 85.0f && v.y <= float(VrCompassImage::Height));
    return list.vertices().size();
  };

  // An outline takes more rectangles than a filled cartridge: fewer loaded, more drawn
  size_t full = vertices(6, 6), half = vertices(3, 6), empty = vertices(0, 6);
  CHECK(full > 0 && full < half && half < empty);

  // A large clip shows ten cartridges, the rounds left filling one
  size_t large = vertices(1, 240), largeFull = vertices(240, 240);
  CHECK(largeFull > 0 && largeFull < large && large < 3000);
  CHECK(vertices(1, 240) != vertices(0, 240));
}


TEST_CASE(compass_columns_leave_room_between_them) {
  // The ammo counter on the left and the health bar on the right, with the
  // image's 16 pixels at each end, and the size the maintainer chose
  VrCompassConfig config;
  float width = float(VrCompassImage::Width);
  CHECK_NEAR(config.widthShare, 0.56, 1.0e-6);
  CHECK(width >= float(VrCompassImage::ReferenceWidth));
  CHECK(width * (1.0f - config.healthWidth - config.ammoWidth) - 32.0f > 0.4f * width);
  // About 245 and 169 pixels, as on the wider image before
  CHECK_NEAR(width * config.healthWidth, 245.0, 1.5);
  CHECK_NEAR(width * config.ammoWidth, 169.0, 1.5);
}


TEST_CASE(compass_ammo_settings_change_by_name) {
  VrCompassConfig config;
  CHECK(vrSetCompassValue(config, "ammostyle", "numbers") && config.ammoStyle == VrAmmoStyle::Numbers);
  CHECK(vrSetCompassValue(config, "ammostyle", "bars") && config.ammoStyle == VrAmmoStyle::Frame);
  CHECK(vrSetCompassValue(config, "ammostyle", "frame") && config.ammoStyle == VrAmmoStyle::Frame);
  CHECK(vrSetCompassValue(config, "ammostyle", "rounds") && config.ammoStyle == VrAmmoStyle::Rounds);
  CHECK(vrSetCompassValue(config, "ammo", "off") && !config.ammo);
  CHECK(vrSetCompassValue(config, "ammolow", "0.5") && config.ammoLow == 0.5f);
  CHECK(vrSetCompassValue(config, "ammoreservelow", "2") && config.ammoReserveLow == 2.0f);
  CHECK(!vrSetCompassValue(config, "ammostyle", "dots"));
  CHECK(!vrSetCompassValue(config, "ammolow", "2"));
  std::string text = vrDescribeCompass(config);
  CHECK(text.find("ammo=off ammostyle=rounds ammolow=0.5 ammoreservelow=2") != std::string::npos);
}


TEST_CASE(compass_health_settings_change_by_name) {
  VrCompassConfig config;
  CHECK(vrSetCompassValue(config, "healthalign", "right") && config.healthAlign == VrHealthAlign::Right);
  CHECK(vrSetCompassValue(config, "healthalign", "center") && config.healthAlign == VrHealthAlign::Centre);
  CHECK(vrSetCompassValue(config, "health", "off") && !config.health);
  CHECK(vrSetCompassValue(config, "compass", "off") && !config.enabled);
  CHECK(vrSetCompassValue(config, "pulse", "off") && !config.healthPulse);
  CHECK(vrSetCompassValue(config, "healthlow", "0.6") && config.healthLow == 0.6f);
  CHECK(!vrSetCompassValue(config, "healthalign", "left"));
  CHECK(!vrSetCompassValue(config, "healthwidth", "3"));

  std::string text = vrDescribeCompass(config);
  CHECK(text.find("health=off") != std::string::npos);
  CHECK(text.find("healthalign=centre") != std::string::npos);
  CHECK(text.find("healthlow=0.6") != std::string::npos);
}


TEST_CASE(compass_marker_distance_in_metres_and_kilometres) {
  // About 70 game units to the metre, on the ground only
  CHECK(vrCompassMetres({ 0.0f, 0.0f, 0.0f }, { 0.0f, 7000.0f, 500.0f }) == 100);
  CHECK(vrCompassMetres({ 100.0f, 100.0f, 0.0f }, { 100.0f + 4200.0f, 100.0f + 5600.0f, 0.0f }) == 100);
  CHECK(vrCompassMetres({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }) == 0);

  CHECK(vrCompassDistanceText(-1).empty());
  CHECK(vrCompassDistanceText(0) == "0m");
  CHECK(vrCompassDistanceText(237) == "237m");
  CHECK(vrCompassDistanceText(999) == "999m");
  CHECK(vrCompassDistanceText(1000) == "1.0km");
  CHECK(vrCompassDistanceText(1249) == "1.2km");
  CHECK(vrCompassDistanceText(1250) == "1.3km");
  CHECK(vrCompassDistanceText(12960) == "13.0km");

  // Redrawn only when the text changes
  CHECK(vrCompassDistanceStep(87) == 87);
  CHECK(vrCompassDistanceStep(237) == 240);
  CHECK(vrCompassDistanceStep(234) == 230);
  CHECK(vrCompassDistanceStep(1249) == vrCompassDistanceStep(1201));
  CHECK(vrCompassDistanceText(vrCompassDistanceStep(1249)) == vrCompassDistanceText(1249));
  CHECK(vrCompassDistanceText(vrCompassDistanceStep(1250)) == vrCompassDistanceText(1250));

  VrCompassConfig config;
  CHECK(config.markerDistance);
  CHECK(vrSetCompassValue(config, "markerdistance", "off") && !config.markerDistance);
  CHECK(!vrSetCompassValue(config, "markerdistance", "maybe"));
  CHECK(vrDescribeCompass(config).find("markerdistance=off") != std::string::npos);
}


TEST_CASE(compass_action_points_draw_below_the_health_bar_in_blue) {
  VrCompassConfig config;
  config.enabled = false;
  config.ammo    = false;
  config.healthEcg = false;
  VrHealthState health;
  health.known    = true;
  health.fraction = 1.0f;
  VrCompassExtras extras;
  VrColour amber = { 1.0f, 0.7f, 0.2f, 1.0f };

  auto extent = [&] (float& top, float& bottom) {
    VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
    vrPaintCompass(list, config, 0.0f, { }, amber, nullptr, VrCompassPictures(), health, VrAmmoState(), extras);
    top = 1.0e9f;
    bottom = -1.0e9f;
    for (const VrPaintVertex& v : list.vertices()) {
      CHECK(v.y >= 0.0f && v.y <= float(VrCompassImage::Height));
      top    = std::min(top, v.y);
      bottom = std::max(bottom, v.y);
    }
    return list;
  };

  float hpTop = 0.0f, hpBottom = 0.0f;
  extent(hpTop, hpBottom);

  extras.actionPoints.known    = true;
  extras.actionPoints.fraction = 0.5f;
  float top = 0.0f, bottom = 0.0f;
  VrPaintList both = extent(top, bottom);
  CHECK(bottom > hpBottom + 10.0f);
  CHECK_NEAR(top, hpTop, 0.5);

  // On the left half of the row below: its full half in the pale blue, the rest faint
  float x    = float(VrCompassImage::Width) - 16.0f - 0.9f * config.healthWidth * float(VrCompassImage::Width) + 0.3f;
  bool  blue = false;
  for (float y = hpBottom + 0.25f; y < bottom && !blue; y += 0.5f) {
    test::PaintProbe p = test::probePaint(both, x, y);
    blue = p.a > 0.8f && p.b > p.r + 0.1f;
  }
  CHECK(blue);

  // Off: only the health bar
  CHECK(vrSetCompassValue(config, "ap", "off") && !config.actionPoints);
  extent(top, bottom);
  CHECK_NEAR(bottom, hpBottom, 0.5);
  CHECK(vrDescribeCompass(config).find("ap=off") != std::string::npos);
}


TEST_CASE(compass_radiation_draws_beside_the_action_points_in_red_and_flashes_while_rising) {
  VrCompassConfig config;
  config.enabled = false;
  config.ammo    = false;
  config.healthEcg = false;
  VrHealthState health;
  health.known = true;
  VrCompassExtras extras;
  extras.actionPoints.known    = true;
  extras.actionPoints.fraction = 1.0f;
  VrColour amber = { 1.0f, 0.7f, 0.2f, 1.0f };

  float right = float(VrCompassImage::Width) - 16.0f;
  float group = config.healthWidth * float(VrCompassImage::Width);
  auto paint = [&] (float& bottom, float& rightHalf) {
    VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
    vrPaintCompass(list, config, 0.0f, { }, amber, nullptr, VrCompassPictures(), health, VrAmmoState(), extras);
    bottom = -1.0e9f;
    rightHalf = 0.0f;
    for (const VrPaintVertex& v : list.vertices()) {
      CHECK(v.y <= float(VrCompassImage::Height));
      bottom = std::max(bottom, v.y);
    }
    // Red on the right half of the row below the health bar
    for (float y = 0.0f; y < float(VrCompassImage::Height); y += 0.5f) {
      test::PaintProbe p = test::probePaint(list, right - 0.45f * group + 0.3f, y);
      if (p.a > 0.8f && p.r > p.g + 0.2f && p.r > p.b + 0.2f)
        rightHalf = std::max(rightHalf, y);
    }
    return list;
  };

  // Without rads not shown; with them in the same row as the action points, red
  float withoutRads = 0.0f, none = 0.0f;
  paint(withoutRads, none);
  CHECK(none == 0.0f);
  extras.radiation.known    = true;
  extras.radiation.fraction = 0.3f;
  float withRads = 0.0f, red = 0.0f;
  paint(withRads, red);
  CHECK_NEAR(withRads, withoutRads, 0.5);
  CHECK(red > 0.0f && red <= withRads);
  CHECK(vrSetCompassValue(config, "rad", "off") && !config.radiation);
  paint(withRads, red);
  CHECK(red == 0.0f);

  // The flash: dim at once after a rise, then bright and dim four times a second, then steady
  CHECK(vrRadiationGlow(config, -1.0) == 1.0f);
  CHECK(vrRadiationGlow(config, 0.0) < 0.5f);
  CHECK(vrRadiationGlow(config, 0.13) == 1.0f);
  CHECK(vrRadiationGlow(config, 0.26) < 0.5f);
  CHECK(vrRadiationGlow(config, 1.6) == 1.0f);
  CHECK(vrSetCompassValue(config, "radflash", "0") && vrRadiationGlow(config, 0.0) == 1.0f);
  CHECK(vrDescribeCompass(config).find("rad=off radflash=0") != std::string::npos);
}



TEST_CASE(compass_quest_text_is_shortened_with_dots) {
  // A character is 10 wide
  auto measure = [] (const std::string& t) { return 10.0f * float(t.size()); };

  CHECK(vrCompassEllipsize("Ain't That a Kick", 200.0f, measure) == "Ain't That a Kick");
  std::string cut = vrCompassEllipsize("Find the man in the checkered coat somewhere", 200.0f, measure);
  CHECK(measure(cut) <= 200.0f);
  CHECK(cut.size() > 3 && cut.substr(cut.size() - 3) == "...");
  // Cut after a whole word
  CHECK(cut == "Find the man in...");
  CHECK(vrCompassEllipsize("Supercalifragilistic", 100.0f, measure) == "Superca...");
  CHECK(vrCompassEllipsize("", 10.0f, measure).empty());

  VrCompassConfig config;
  CHECK(config.questText);
  CHECK(vrSetCompassValue(config, "questtext", "off") && !config.questText);
  CHECK(vrSetCompassValue(config, "questtextsize", "1.2") && config.questTextSize == 1.2f);
  CHECK(vrDescribeCompass(config).find("questtext=off questtextsize=1.2") != std::string::npos);
}


TEST_CASE(compass_actor_dots_are_red_when_hostile_and_left_out_beyond_the_span) {
  VrCompassConfig config;
  config.health = false;
  config.ammo   = false;
  config.markerSize = 1.0f;
  config.stripHeight = 1.0f;
  config.markerGapNoBackdrop = 0.0f;
  VrColour amber = { 1.0f, 0.7f, 0.2f, 1.0f };
  float y = 0.5f * (98.0f + 146.0f) + 0.3f;

  VrCompassMarker hostile;
  hostile.kind    = VrCompassMarkerKind::Hostile;
  hostile.bearing = degrees(30.0f);
  VrCompassMarker neutral;
  neutral.kind    = VrCompassMarkerKind::Neutral;
  neutral.bearing = degrees(-30.0f);
  VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);
  vrPaintCompass(list, config, 0.0f, { hostile, neutral }, amber, nullptr, VrCompassPictures());

  test::PaintProbe red  = test::probePaint(list, 0.75f * float(VrCompassImage::Width) + 0.3f, y);
  test::PaintProbe grey = test::probePaint(list, 0.25f * float(VrCompassImage::Width) + 0.3f, y);
  CHECK(red.a > 0.9f && red.r > red.g + 0.2f);
  CHECK(grey.a > 0.9f && std::fabs(grey.r - grey.b) < 0.1f);

  // Beyond the span: not held at the end like the others
  VrPaintList strip(VrCompassImage::Width, VrCompassImage::Height);
  vrPaintCompass(strip, config, 0.0f, { }, amber, nullptr, VrCompassPictures());
  hostile.bearing = degrees(100.0f);
  vrPaintCompass(list, config, 0.0f, { hostile }, amber, nullptr, VrCompassPictures());
  CHECK(list.vertices().size() == strip.vertices().size());

  CHECK(config.actors && config.actorRange == 100.0f);
  CHECK(vrSetCompassValue(config, "actorrange", "60") && config.actorRange == 60.0f);
  CHECK(vrSetCompassValue(config, "actors", "off") && !config.actors);
  CHECK(vrDescribeCompass(config).find("actors=off actorrange=60") != std::string::npos);
}


TEST_CASE(quest_marker_image_points_down_and_shows_the_level) {
  VrPaintList list(VrQuestMarkerImage::Width, VrQuestMarkerImage::Height);
  VrColour amber = { 1.0f, 0.7f, 0.2f, 1.0f };
  constexpr float W = float(VrQuestMarkerImage::Width);
  constexpr float H = float(VrQuestMarkerImage::Height);

  // Without the game's picture and font: the drawn arrow, its point at the bottom middle
  vrPaintQuestMarker(list, nullptr, nullptr, amber, 120, 0);
  CHECK(test::probePaint(list, 0.5f * W + 0.5f, H - 12.0f).a > 0.5f);
  CHECK(test::probePaint(list, 0.5f * W - 24.0f, H - 12.0f).a < 0.1f);   // narrow at the point
  CHECK(test::probePaint(list, 0.5f * W - 24.0f, H - 78.0f).a > 0.5f);   // wide at the top
  CHECK(test::probePaint(list, 0.5f * W - 24.0f, H - 92.0f).a < 0.1f);   // no higher than that
  // Nothing above the arrow without a level
  CHECK(test::probePaint(list, 0.5f * W + 0.5f, 40.0f).a < 0.1f);

  // Above: a triangle above the arrow, wide at its bottom, pointed at its top
  vrPaintQuestMarker(list, nullptr, nullptr, amber, 120, 1);
  float cy = H - 3.0f - 84.0f - 18.0f - 20.0f;
  CHECK(test::probePaint(list, 0.5f * W + 0.5f, cy + 12.0f).a > 0.5f);
  CHECK(test::probePaint(list, 0.5f * W + 12.0f, cy + 12.0f).a > 0.5f);
  CHECK(test::probePaint(list, 0.5f * W + 12.0f, cy - 12.0f).a < 0.1f);

  // Below: the other way round
  vrPaintQuestMarker(list, nullptr, nullptr, amber, 120, -1);
  CHECK(test::probePaint(list, 0.5f * W + 12.0f, cy - 12.0f).a > 0.5f);
  CHECK(test::probePaint(list, 0.5f * W + 12.0f, cy + 12.0f).a < 0.1f);
}


TEST_CASE(compass_friend_shows_their_health_as_a_thin_bar) {
  VrCompassConfig config;
  config.health = false;
  config.ammo   = false;
  config.markerSize = 1.0f;
  config.stripHeight = 1.0f;
  config.markerGapNoBackdrop = 0.0f;
  VrColour amber = { 1.0f, 0.7f, 0.2f, 1.0f };
  float x = 0.5f * float(VrCompassImage::Width);
  float y = 146.0f + 2.5f;

  VrCompassMarker friendMarker;
  friendMarker.kind    = VrCompassMarkerKind::Friend;
  friendMarker.bearing = 0.0f;
  VrPaintList list(VrCompassImage::Width, VrCompassImage::Height);

  // Not known: no bar
  vrPaintCompass(list, config, 0.0f, { friendMarker }, amber, nullptr, VrCompassPictures());
  CHECK(test::probePaint(list, x + 10.3f, y).a < 0.1f);

  // Well: green up to its share, the rest faint
  friendMarker.health = 0.8f;
  vrPaintCompass(list, config, 0.0f, { friendMarker }, amber, nullptr, VrCompassPictures());
  test::PaintProbe full  = test::probePaint(list, x + 10.3f, y);
  test::PaintProbe faint = test::probePaint(list, x + 17.3f, y);
  CHECK(full.a > 0.9f && full.g > full.r);
  CHECK(faint.a > 0.1f && faint.a < 0.5f);

  // Low: yellow; critical: red
  friendMarker.health = 0.4f;
  vrPaintCompass(list, config, 0.0f, { friendMarker }, amber, nullptr, VrCompassPictures());
  test::PaintProbe yellow = test::probePaint(list, x - 18.3f, y);
  CHECK(yellow.a > 0.9f && yellow.r > 0.8f && yellow.g > 0.7f && yellow.b < 0.4f);
  friendMarker.health = 0.1f;
  vrPaintCompass(list, config, 0.0f, { friendMarker }, amber, nullptr, VrCompassPictures());
  test::PaintProbe red = test::probePaint(list, x - 18.3f, y);
  CHECK(red.a > 0.9f && red.r > red.g + 0.2f);
}
