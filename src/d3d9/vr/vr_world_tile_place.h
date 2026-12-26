#pragma once

#include <functional>
#include <string>
#include <vector>

#include "vr_paint.h"
#include "vr_types.h"

namespace dxvk {

  /**
   * \brief How HUD tiles anchored in the world are placed, see VrWorldTiles
   *
   * A tile has a fixed size in the world, so that it grows and shrinks with
   * the person it stands over, at every distance. Beyond \c hideDistance it
   * is not shown (the compass shows a friend there). It stands at its anchor
   * up to \c maxDistance from the head (by default as far as it is shown);
   * farther away it would stand at that distance on the line to the anchor,
   * made as much smaller as it is nearer. Standing at the anchor, it moves
   * with the person when the head moves (a nearer stand-in seemed to jump in
   * the headset, session h06).
   */
  struct VrWorldTileConfig {
    /// Show tiles anchored in the world at all
    bool  enabled      = true;
    /// Farthest a tile stands from the head, in metres
    float maxDistance  = 50.0f;
    /// Beyond this distance of its anchor a tile is not shown, in metres
    float hideDistance = 50.0f;
    /// Width of a tile's image in the world, in metres
    float width        = 3.4f;
    /// Nearest a tile is shown, in metres: closer, it would fill the view
    float minDistance  = 0.3f;
    /// Colour of a person's tile (trait user6 = 1) drawn in the HUD's
    /// colour, and of its mark, 0xRRGGBB: the green of an old phosphor
    /// screen, the counterpart of the Pip-Boy's amber, as the compass's
    /// friends; a person's tile in a colour of its own (such as a downed
    /// friend's red) is drawn in alertColour, a red like the Pip-Boy's lamps
    uint32_t personColour = 0xA6E585;
    uint32_t alertColour  = 0xE0705A;
    /// A person's health, when the mod gives it (trait user7, a share from
    /// 0 to 1): a thin bar under the name, in the colours of the player's
    /// health bar (the same options): green, yellow below healthLow, red
    /// below healthCritical
    bool     health          = true;
    float    healthLow       = 0.5f;
    float    healthCritical  = 0.25f;
    uint32_t healthColour    = 0xA6E585;
    uint32_t healthLowColour = 0xE8D848;
    uint32_t healthCriticalColour = 0xE0705A;
  };

  /**
   * \brief The colour of a health share, 0xRRGGBB: good, low below \c low,
   *    critical below \c critical
   */
  uint32_t vrHealthBandColour(float fraction, float low, float critical,
    uint32_t good, uint32_t lowColour, uint32_t criticalColour);

  /**
   * \brief A person's health as a tile gives it (trait user7): a share from
   *    0 to 1, or -1 when not known (not set, negative or not a number)
   */
  float vrTileHealth(float value);

  /**
   * \brief Where a tile anchored in the world is shown
   */
  struct VrWorldTilePlace {
    bool   visible  = false;
    /// Pose in tracking space, facing the head
    VrPose pose     = { };
    /// Width in metres
    float  width    = 0.0f;
    /// Distance from the head to the anchor, in metres
    float  distance = 0.0f;
  };

  /**
   * \brief Places a tile anchored in the world
   *
   * \param [in] config Placement rules
   * \param [in] head Head pose in tracking space
   * \param [in] anchor The tile's anchor in tracking space, in metres
   */
  VrWorldTilePlace vrPlaceWorldTile(const VrWorldTileConfig& config, const VrPose& head, const VrVector3& anchor);

  /**
   * \brief How the marker of the active quest's target stands in the world,
   *    see VrQuestMarker
   *
   * The compass's arrow, pointing down, above the target (or the door that
   * leads there), with the distance to it and whether it is above or below
   * the player: a target a floor up or down is seen through the floor at
   * its place. Unlike a friend's tile it is shown at every distance: far
   * away it keeps a smallest size in the view.
   */
  struct VrQuestMarkerConfig {
    /// Show the marker at all
    bool  enabled      = true;
    /// Height of the arrow's tip above the target, in metres
    float height       = 2.2f;
    /// Width of the marker's image in the world, in metres
    float width        = 0.6f;
    /// Smallest width of the image in the view, in degrees
    float minAngle     = 4.0f;
    /// Nearer than this to the marker it is not shown, in metres
    float minDistance  = 3.0f;
    /// Farthest the marker stands from the head, in metres: farther away it
    /// stands at this distance on the line to the target, as much smaller
    float maxDistance  = 50.0f;
    /// Beyond this distance it is not shown, in metres; 0: always shown
    float hideDistance = 0.0f;
    /// A target this much higher or lower than the player, in metres, is
    /// marked as above or below (here and on the compass); 0: never
    float levelMetres  = 3.0f;
  };

  /**
   * \brief Places the quest's marker, see VrQuestMarkerConfig
   *
   * \param [in] config Placement rules
   * \param [in] head Head pose in tracking space
   * \param [in] anchor The arrow's tip in tracking space, in metres
   */
  VrWorldTilePlace vrPlaceQuestMarker(const VrQuestMarkerConfig& config, const VrPose& head, const VrVector3& anchor);

  /**
   * \brief Whether a target is above (1) or below (-1) the player, or on
   *    the same level (0)
   *
   * \param [in] rise Height of the target over the player, in metres
   * \param [in] threshold Height that counts as another level, in metres; 0: never
   */
  int32_t vrQuestTargetLevel(float rise, float threshold);

  /**
   * \brief Checks whether a HUD tile's name starts with one of the prefixes
   */
  bool vrTileNameMatches(const char* name, const std::vector<std::string>& prefixes);

  /**
   * \brief Splits a comma-separated list, dropping spaces and empty entries
   */
  std::vector<std::string> vrSplitNameList(const std::string& list);

  /**
   * \brief Lines of a tile's text: the game breaks lines at CR or LF
   */
  std::vector<std::string> vrTileTextLines(const std::string& text);

  /**
   * \brief Drops a last line that is only a "v", the flat screen's pointer
   *    under a person's name, which a person's mark replaces
   *
   * \returns Whether there was such a line
   */
  bool vrDropPointerLine(std::vector<std::string>& lines);

  /**
   * \brief A colour 0xRRGGBB, opaque
   */
  VrColour vrColourFromRgb(uint32_t rgb);

  /**
   * \brief How screen-fixed HUD tiles of other mods are shown standing in
   *    the room, see VrWorldTiles (d3d9.vrHudStandTiles)
   *
   * Such as a co-op mod's lines of what other players said in conversations
   * and its chat: small in a corner of the flat screen and fixed to the
   * head in VR, they are hard to read. FNVVR draws their lines on a panel
   * that appears in the middle of the view, a little below it, when the
   * first line appears, and then stands still in the room: the head can
   * turn to read it. It appears in the middle of the view again once all
   * lines were gone.
   */
  struct VrStandTileConfig {
    /// Distance from the head, in metres
    float distance  = 1.5f;
    /// How far below the middle of the view, in degrees
    float below     = 10.0f;
    /// Width of the panel's image in the world, in metres
    float width     = 1.5f;
    /// Opacity of the dark area behind the lines, 0 to 1
    float opacity   = 0.55f;
    /// Size of the text, 1 being the first size (capitals 44 of the image's 600 pixels high)
    float textSize  = 0.75f;
    /// Room between lines of different speakers, in lines
    float speakerGap = 0.5f;
  };

  /**
   * \brief Where a standing panel appears: in the middle of the view, a
   *    little below it, facing the head and level
   */
  VrPose vrStandTilePose(const VrStandTileConfig& config, const VrPose& head);

  /**
   * \brief Angle between the head's forward axis and the way to a point,
   *    in radians
   */
  float vrAngleFromView(const VrPose& head, const VrVector3& point);

  /**
   * \brief Keeps a standing panel where it appeared, see VrStandTileConfig:
   *    it comes back to the middle of the view only once all lines were gone
   */
  class VrStandTilePlacer {

  public:

    /**
     * \brief Updates the panel's place for a frame
     *
     * \param [in] shown Whether there are lines to show
     * \param [in] head Head pose in tracking space
     * \returns Whether the panel was placed anew
     */
    bool update(const VrStandTileConfig& config, bool shown, const VrPose& head);

    const VrPose& pose() const {
      return m_pose;
    }

    bool shown() const {
      return m_shown;
    }

  private:

    bool   m_shown = false;
    VrPose m_pose  = { };

  };

  /**
   * \brief Checks whether a HUD tile is one of the line tiles in a list
   *
   * A tile is when its name is a list entry, or an entry followed by a
   * number ("NVCoopTalk2" for "NVCoopTalk"). Other tiles whose names only
   * start with an entry ("NVCoopTalkEdge2x1") are decoration of the lines:
   * hidden as well, but their text is not shown.
   */
  bool vrTileIsNumberedLine(const char* name, const std::vector<std::string>& entries);

  /**
   * \brief Breaks a text into lines no wider than a width, at spaces
   *
   * The game's own line breaks are kept. A word wider than the width stands
   * on a line of its own.
   *
   * \param [in] measure Width of a piece of text
   */
  std::vector<std::string> vrWrapText(const std::string& text, float width,
    const std::function<float (const std::string&)>& measure);

  /**
   * \brief Who says a line of a conversation: the name before ": " at its
   *    start ("JOSH: Who are you?", also "> JOSH: ..." for a chosen answer),
   *    or nothing when the line does not start with a short name
   */
  std::string vrTalkSpeaker(const std::string& line);

}
