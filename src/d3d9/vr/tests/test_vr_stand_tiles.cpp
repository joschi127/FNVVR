#include <cmath>

#include "test.h"

#include "../vr_math.h"
#include "../vr_world_tile_place.h"

using namespace dxvk;

namespace {

  VrPose headLookingYaw(float yawDegrees) {
    VrPose head;
    head.position = { 0.0f, 1.7f, 0.0f };
    head.orientation = vrQuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, yawDegrees * 3.14159265f / 180.0f);
    return head;
  }

}


TEST_CASE(stand_tile_appears_below_the_middle_of_the_view) {
  VrStandTileConfig config;
  VrPose head = headLookingYaw(0.0f);
  VrPose pose = vrStandTilePose(config, head);

  VrVector3 to = pose.position - head.position;
  CHECK_NEAR(vrLength(to), config.distance, 1.0e-3);
  CHECK(to.z < -1.0f);                    // ahead (-Z)
  CHECK_NEAR(std::fabs(to.x), 0.0, 1.0e-3);
  // 10 degrees below the middle
  CHECK_NEAR(std::atan2(-to.y, -to.z) * 180.0f / 3.14159265f, 10.0, 0.1);

  // It faces the head: its +Z axis points back at the viewer, level
  VrVector3 back = vrRotate(pose.orientation, { 0.0f, 0.0f, 1.0f });
  CHECK(vrDot(back, head.position - pose.position) > 0.0f);
  VrVector3 side = vrRotate(pose.orientation, { 1.0f, 0.0f, 0.0f });
  CHECK_NEAR(side.y, 0.0, 1.0e-3);
}


TEST_CASE(stand_tile_stays_where_it_appeared) {
  VrStandTileConfig config;
  VrStandTilePlacer placer;

  CHECK(!placer.update(config, false, headLookingYaw(0.0f)));
  CHECK(placer.update(config, true, headLookingYaw(0.0f)));
  VrVector3 first = placer.pose().position;

  // Turning the head leaves it where it is, also far away (new lines do not bring it back)
  CHECK(!placer.update(config, true, headLookingYaw(40.0f)));
  CHECK(!placer.update(config, true, headLookingYaw(90.0f)));
  CHECK_NEAR(vrLength(placer.pose().position - first), 0.0, 1.0e-5);

  // Once all lines were gone it appears in the middle of the view again
  CHECK(!placer.update(config, false, headLookingYaw(90.0f)));
  CHECK(placer.update(config, true, headLookingYaw(90.0f)));
  CHECK(vrLength(placer.pose().position - first) > 1.0f);
  CHECK(vrAngleFromView(headLookingYaw(90.0f), placer.pose().position) < 0.2f);
}


TEST_CASE(stand_tile_lines_are_numbered_tiles_of_an_entry) {
  std::vector<std::string> entries = { "NVCoopTalk", "NVCoopChat" };
  CHECK(vrTileIsNumberedLine("NVCoopTalk0", entries));
  CHECK(vrTileIsNumberedLine("NVCoopTalk12", entries));
  CHECK(vrTileIsNumberedLine("NVCoopChat", entries));
  CHECK(!vrTileIsNumberedLine("NVCoopTalkEdge0x1", entries));
  CHECK(!vrTileIsNumberedLine("NVCoopTalkBar2", entries));
  CHECK(!vrTileIsNumberedLine("NVCoopChatText", entries));
  CHECK(!vrTileIsNumberedLine("HitPoints", entries));
  CHECK(!vrTileIsNumberedLine(nullptr, entries));
  // The decoration is hidden all the same: its name starts with an entry
  CHECK(vrTileNameMatches("NVCoopTalkEdge0x1", entries));
}


TEST_CASE(stand_tile_text_wraps_at_spaces) {
  auto chars = [] (const std::string& s) { return float(s.size()); };

  std::vector<std::string> lines = vrWrapText("Joe: I want to buy some water please", 12.0f, chars);
  CHECK(lines.size() == 3);
  if (lines.size() == 3) {
    CHECK(lines[0] == "Joe: I want");
    CHECK(lines[1] == "to buy some");
    CHECK(lines[2] == "water please");
  }

  for (const std::string& line : lines)
    CHECK(line.size() <= 12);

  // The game's own breaks are kept, a long word stands alone
  lines = vrWrapText("short\nanextremelylongword x", 8.0f, chars);
  CHECK(lines.size() == 3);
  if (lines.size() == 3) {
    CHECK(lines[0] == "short");
    CHECK(lines[1] == "anextremelylongword");
    CHECK(lines[2] == "x");
  }

  CHECK(vrWrapText(" ", 10.0f, chars).empty());
}


TEST_CASE(talk_speaker_is_the_short_name_before_the_colon) {
  CHECK(vrTalkSpeaker("JOSH: Who are you?") == "JOSH");
  CHECK(vrTalkSpeaker("> JOSH: Who are you?") == "JOSH");
  CHECK(vrTalkSpeaker("JOHNSON NASH: Name's Nash: trader.") == "JOHNSON NASH");
  CHECK(vrTalkSpeaker("no speaker here").empty());
  CHECK(vrTalkSpeaker(": nothing before").empty());
  CHECK(vrTalkSpeaker("a very long sentence that happens to have a colon much later on: here").empty());
}
