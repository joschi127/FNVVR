#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "vr_paint.h"
#include "vr_types.h"

namespace dxvk {

  /**
   * \brief The compass along the top of the view, see VrCompass
   *
   * The game's direction strip around the heading the head faces, tinted
   * and fading out towards its ends as on the HUD, and below it the game's
   * markers for the active quest's target and the player's own map marker,
   * and friends. Markers outside the strip's span stay at its nearer end.
   * Below them, the player's health in the look of the game's HP meter.
   */
  /**
   * \brief How the ammunition counter shows the clip
   */
  enum class VrAmmoStyle : uint32_t {
    /// A row of standing cartridges, the spent ones as outlines
    Rounds,
    /// A frame with an area per round between dividers
    Frame,
    /// The numbers only
    Numbers,
  };

  enum class VrHealthAlign : uint32_t {
    /// Under the middle of the strip
    Centre,
    /// Under the strip's right end
    Right,
  };

  struct VrCompassConfig {
    /// The strip and its markers (the health bar has its own switch)
    bool  enabled   = true;
    /// Degrees of heading across the strip; the game's own compass shows
    /// about 120 (345 of the 1024 pixels of its strip)
    float span      = 120.0f;
    /// Width of the strip as an angle of the view, in degrees; 0: a share
    /// of the field of view the headset reports (widthShare)
    float angle     = 0.0f;
    /// How far above the middle of the view the strip's top edge is, in
    /// degrees; 0: a share of the upper half of the field of view (topShare)
    float top       = 0.0f;
    /// Width as a share of the horizontal field of view, when angle is 0
    float widthShare = 0.56f;
    /// Top edge as a share of the upper half of the field of view, when top is 0
    float topShare   = 0.8f;
    /// Distance from the head, in metres
    float distance  = 1.5f;
    /// A dark band behind the strip, which keeps it readable against a
    /// bright sky, and its opacity
    bool  backdrop        = false;
    float backdropOpacity = 0.25f;
    /// Markers moved down (positive) or up towards the strip (negative), in
    /// pixels of the strip's image, with the band and without it (nearer:
    /// without the band the markers look apart from the strip)
    float markerGap  = 0.0f;
    float markerGapNoBackdrop = -18.0f;
    /// Size of the quest objective's marker against the others
    float questScale = 1.0f;
    /// Height of the strip against its picture's shape (0.5 to 1: flatter,
    /// the markers and health bar move up with it), and size of the markers
    float stripHeight = 0.7f;
    float markerSize  = 0.65f;
    /// The game's picture of the strip; off: drawn in the look of the HP
    /// meter, a thin line with tick marks, lighter than the picture
    bool  gameStrip   = false;
    /// The distance to the quest's target and the own map marker, small
    /// beside the marker ("237m", "1.2km" from a kilometre)
    bool  markerDistance = true;
    /// The distance to friends too, after their initial
    bool  friendDistance = true;
    /// A target of the quest or the own marker this much higher or lower
    /// than the player, in metres, gets a small triangle pointing up or
    /// down beside its distance (a floor up or down); 0: never
    float levelMetres  = 3.0f;
    /// Small dots for the living actors within actorRange metres: red when
    /// fighting the player, grey otherwise (not companions and friends)
    bool  actors       = true;
    float actorRange   = 100.0f;
    float actorDotSize = 1.0f;
    uint32_t hostileColour = 0xE0705A;
    uint32_t neutralColour = 0xA8A8A0;
    /// Colour of friends' markers, 0xRRGGBB: a phosphor green, as their name
    /// plates (VrWorldTileConfig::personColour); the others take the HUD's colour
    uint32_t friendColour = 0xA6E585;

    /// The player's health below the markers, in the look of the game's HP
    /// meter: green while well, yellow below healthLow, red and beating
    /// below healthCritical (shares of the full health)
    bool     health          = true;
    VrHealthAlign healthAlign = VrHealthAlign::Right;
    /// Width of the label and meter together, as a share of the strip's
    float    healthWidth     = 0.274f;
    float    healthLow       = 0.5f;
    float    healthCritical  = 0.25f;
    uint32_t healthColour    = 0xA6E585;
    uint32_t healthLowColour = 0xE8D848;
    uint32_t healthCriticalColour = 0xE0705A;
    /// While critical the bar beats like a heart: red most of the time and,
    /// once every healthPulsePeriod seconds, two quick beats that blend
    /// smoothly to healthPulseColour and back (healthPulseBeat seconds each,
    /// healthPulseGap apart). The bar stays opaque, so the dark beat stands
    /// out against a bright sky.
    bool     healthPulse     = true;
    uint32_t healthPulseColour = 0x3A3E42;
    float    healthPulsePeriod = 1.0f;
    float    healthPulseBeat   = 0.16f;
    float    healthPulseGap    = 0.08f;
    /// The game's HP meter picture; off: drawn as the own strip, a thin line
    /// with tick marks
    bool     healthPicture   = false;
    /// Instead of the tick marks an ECG trace in the bar's full part, one
    /// heartbeat every healthEcgBeat of the bar's width; with healthEcgScroll
    /// it runs to the left, one beat per healthEcgPeriod seconds (shorter
    /// when low, the pulse's period when critical). On by default; off
    /// shows the tick marks
    bool     healthEcg       = true;
    bool     healthEcgScroll = true;
    float    healthEcgBeat   = 0.25f;
    float    healthEcgPeriod = 1.4f;

    /// The player's action points on the left half of a smaller row below
    /// the health bar, of the same look, in a pale blue like an old
    /// display's (not a neon one)
    bool     actionPoints       = true;
    uint32_t actionPointsColour = 0x8CB4D2;
    /// The rads taken (0 to 1000) on the right half of that row, ticks at the
    /// stages of radiation sickness (200, 400, 600, 800), in the HUD's red;
    /// hidden without rads (the action points keep their place). While the rads rise and for
    /// radiationFlash seconds after, it flashes.
    /// The active quest's title and its current objective, small, in the
    /// left column a little below the ammo counter, both lines in one font,
    /// size and colour; questTextSize is a factor of its size. Off: neither
    /// read from the game nor drawn
    bool     questText          = true;
    float    questTextSize      = 1.0f;
    bool     radiation          = true;
    uint32_t radiationColour    = 0xE0705A;
    float    radiationFlash     = 1.5f;

    /// The rounds of the drawn weapon, in the same row as the health bar at
    /// the strip's left end, in the HUD's colour: loaded of the clip's size,
    /// a row of standing cartridges, the spent ones as outlines (or a frame
    /// with an area per round, the loaded ones filled faintly, or numbers
    /// only: ammoStyle), and the rounds left in the inventory; ammoWidth is its width as a share of the strip's. The clip turns yellow at ammoLow of its size and red when
    /// empty, the rest yellow below ammoReserveLow clips and red at none
    /// (the health bar's colours).
    /// Size of the distance beside the quest and own markers, as a factor
    /// of its first size (17 image pixels at the marker size)
    float    markerDistanceSize = 1.2f;

    bool     ammo            = true;
    VrAmmoStyle ammoStyle    = VrAmmoStyle::Rounds;
    float    ammoLow         = 0.25f;
    float    ammoReserveLow  = 1.0f;
    float    ammoWidth       = 0.189f;
    float    ammoFill        = 0.4f;
  };

  /**
   * \brief The player's health as the compass shows it
   */
  /**
   * \brief Reads an ammunition style's name: rounds, frame (or bars, its
   *    earlier name) or numbers
   *
   * \returns \c false for an unknown name, \c style unchanged
   */
  bool vrParseAmmoStyle(const std::string& name, VrAmmoStyle& style);

  const char* vrAmmoStyleName(VrAmmoStyle style);

  /**
   * \brief A meter below the health bar, such as the action points
   */
  struct VrMeterState {
    /// Whether it is shown: its value could be read (and, for the
    /// radiation, is above 0)
    bool  known    = false;
    /// Its value as a share of the full meter, 0 to 1
    float fraction = 0.0f;
    /// Brightness, 1 normally; lower in the dark phase of a flash
    float glow     = 1.0f;

    bool operator == (const VrMeterState& other) const {
      return known == other.known && glow == other.glow && std::fabs(fraction - other.fraction) < 0.005f;
    }
  };

  /**
   * \brief More of what the compass's panel shows besides health and ammunition
   */
  struct VrCompassExtras {
    /// The player's action points, current of their full value
    VrMeterState actionPoints;
    /// The player's rads of 1000, known only above 0
    VrMeterState radiation;
    /// The active quest's title and the objective shown for it, empty when none
    std::string  questTitle;
    std::string  questObjective;
  };

  struct VrHealthState {
    /// Whether the health could be read
    bool  known    = false;
    /// Current health as a share of the full health, 0 to 1
    float fraction = 1.0f;
    /// Of the critical pulse: 1 the bar's colour, 0 the dark one, between blended
    float pulse    = 1.0f;
    /// How far the ECG trace has run, in beats, 0 to 1
    float ecg      = 0.0f;
  };

  /**
   * \brief The rounds of the drawn weapon as the compass shows them
   */
  struct VrAmmoState {
    /// Whether a weapon that takes ammunition is drawn and could be read
    bool    known    = false;
    /// Rounds in the clip
    int32_t clip     = 0;
    /// Size of the clip
    int32_t capacity = 0;
    /// Rounds of the same ammunition in the inventory besides the clip
    int32_t reserve  = 0;

    bool operator == (const VrAmmoState& other) const {
      return known == other.known && clip == other.clip && capacity == other.capacity && reserve == other.reserve;
    }
  };

  /**
   * \brief How low the clip is: 0 well, 1 low (reload soon), 2 empty, or
   *    low with no rounds left to reload
   */
  uint32_t vrAmmoClipBand(const VrCompassConfig& config, const VrAmmoState& ammo);

  /**
   * \brief How low the rounds left in the inventory are: 0 well, 1 fewer
   *    than ammoReserveLow clips, 2 none
   */
  uint32_t vrAmmoReserveBand(const VrCompassConfig& config, const VrAmmoState& ammo);

  /**
   * \brief Brightness of the radiation meter while it flashes
   *
   * Four times a second dim and bright, for radiationFlash seconds after the
   * rads last rose; 1 otherwise.
   *
   * \param [in] sinceRise Seconds since the rads last rose, negative: never
   */
  float vrRadiationGlow(const VrCompassConfig& config, double sinceRise);

  /**
   * \brief Shortens a text to a width, ending it with "..."
   *
   * \param [in] measure Width of a piece of text
   * \returns The text, or as much of it as fits with "..." after it (cut
   *    after a whole word when one ends in its last third)
   */
  std::string vrCompassEllipsize(const std::string& text, float width,
    const std::function<float (const std::string&)>& measure);

  /// Rads of the full radiation meter, the deadly dose
  constexpr float VrRadiationFull = 1000.0f;

  /**
   * \brief Colour of the health bar for a share of the full health
   */
  VrColour vrHealthColour(const VrCompassConfig& config, float fraction);

  /**
   * \brief Phase of the health bar's heartbeat pulse
   *
   * Below the critical share, and with the pulse on, two quick beats at the
   * start of each period, each smoothly from 1 down to 0 and back, in
   * eighths; 1 between them and otherwise.
   *
   * \param [in] seconds A steadily running time, in seconds
   */
  float vrHealthPulse(const VrCompassConfig& config, float fraction, double seconds);

  /**
   * \brief How far the health bar's ECG trace has run
   *
   * In beats from 0 to 1, in steps of a 32nd, so that the image is drawn
   * again at most 32 times a beat; 0 without the trace or its running.
   *
   * \param [in] seconds A steadily running time, in seconds
   */
  float vrHealthEcg(const VrCompassConfig& config, float fraction, double seconds);

  /**
   * \brief Height of the ECG trace over one heartbeat
   *
   * Flat, a small P wave, the QRS spike (up to 1) and the T wave; negative
   * values dip below the line.
   *
   * \param [in] u Position in the beat, 0 to 1
   */
  float vrEcgWave(float u);

  /**
   * \brief The game's compass pictures, any of them may be missing
   *
   * Without a picture its part is drawn in shapes of the same look.
   */
  struct VrCompassPictures {
    /// The direction strip: 1024 pixels for the whole circle, N at both ends
    const VrImage* strip  = nullptr;
    /// The quest objective's marker, a filled arrow
    const VrImage* quest  = nullptr;
    /// The player's own marker, the same arrow hollow
    const VrImage* custom = nullptr;
    /// The HP meter: a line with tick marks
    const VrImage* healthBar = nullptr;
  };

  /**
   * \brief Image size of the compass strip, in pixels
   */
  struct VrCompassImage {
    /// Wider than ReferenceWidth, to which the sizes of the texts, markers
    /// and rows refer: the strip spans the full width, the rest keeps its size.
    /// The panel's width is fixed (widthShare), so a narrower image draws
    /// everything on it larger
    constexpr static uint32_t Width  = 896;
    constexpr static uint32_t ReferenceWidth = 768;
    /// The strip and markers at the top, the health bar and the meters
    /// just below them (lower when the markers are moved down); the ammo
    /// counter and the active quest's text in the left column
    constexpr static uint32_t Height = 246;
  };

  enum class VrCompassMarkerKind : uint32_t {
    /// Target of the active quest's objective: the game's filled arrow
    Quest,
    /// The marker the player placed on the map: the game's hollow arrow
    Custom,
    /// A friend in co-op: a green ring with their initial inside
    Friend,
    /// Another living actor near by: a small dot, red when hostile to the player
    Hostile,
    Neutral,
  };

  struct VrCompassMarker {
    VrCompassMarkerKind kind    = VrCompassMarkerKind::Quest;
    /// Heading towards it, radians, 0 north, clockwise, as the heading
    float               bearing = 0.0f;
    /// Initial written beside a friend's mark
    char                initial = 0;
    /// Distance to it in metres, written beside the marker (after a
    /// friend's initial); negative: none
    int32_t             metres  = -1;
    /// Above the player (1), below (-1), or on the same level (0), see levelMetres
    int32_t             level   = 0;
  };

  /**
   * \brief The image of the quest's marker standing in the world, see VrQuestMarker
   */
  struct VrQuestMarkerImage {
    constexpr static uint32_t Width  = 256;
    constexpr static uint32_t Height = 256;
  };

  /**
   * \brief Draws the quest's marker standing in the world
   *
   * The compass's arrow, pointing down, its tip at the image's bottom; the
   * distance above it, with a triangle pointing up or down beside it when
   * the target is on another level.
   *
   * \param [out] list Paint list of the image's size
   * \param [in] arrow The game's picture of the quest's arrow, or \c nullptr for a drawn one
   * \param [in] font Font of the distance, or \c nullptr to write none
   * \param [in] colour The HUD's colour
   * \param [in] metres Distance to the target; negative: none
   * \param [in] level Above (1), below (-1) or on the same level (0)
   */
  void vrPaintQuestMarker(VrPaintList& list, const VrImage* arrow, const VrPaintFont* font,
    const VrColour& colour, int32_t metres, int32_t level);

  /**
   * \brief Metres between two points of the game world, on the ground
   *
   * Horizontal only, as on the map; the game's units are about 70 to the
   * metre (an inch of 1.43 cm).
   */
  int32_t vrCompassMetres(const VrVector3& from, const VrVector3& to);

  /**
   * \brief The distance as the compass writes it
   *
   * Whole metres below a kilometre ("237m"), then kilometres with one
   * decimal ("1.2km"); empty for a negative distance.
   */
  std::string vrCompassDistanceText(int32_t metres);

  /**
   * \brief Width of a friend's mark as a share of its height, on the name
   *    plates over friends and, slimmer, on the compass
   */
  constexpr float VrFriendFigureAspect        = 0.9f;
  constexpr float VrCompassFriendFigureAspect = 0.62f;

  /**
   * \brief A friend's mark: a small person, a round head over shoulders,
   *    with the initial small and dark inside the upper body
   *
   * The compass and the name plates over friends draw the same mark, the
   * compass a slimmer one (\c aspect).
   * \param [in] cx Horizontal centre, in pixels
   * \param [in] top Top of the head, in pixels
   * \param [in] height Height of the whole mark; it is vrFriendFigureWidth wide
   * \param [in] initial The initial, or 0 for none
   * \param [in] aspect Its width as a share of its height
   */
  void vrPaintFriendFigure(VrPaintList& list, float cx, float top, float height, const VrColour& colour,
    const VrPaintFont* font, char initial, float aspect = VrFriendFigureAspect);

  /**
   * \brief Width of a friend's mark of the given height
   */
  float vrFriendFigureWidth(float height, float aspect = VrFriendFigureAspect);

  /**
   * \brief The distance as the compass redraws it: whole metres below 100,
   *    then in steps that change its text (10 m to 1 km, 100 m above)
   */
  int32_t vrCompassDistanceStep(int32_t metres);

  /**
   * \brief Heading from one point to another in the game's convention
   *
   * \param [in] from Point in the game world (X east, Y north)
   * \param [in] to Point in the game world
   * \returns Radians, 0 north, clockwise
   */
  float vrCompassBearing(const VrVector3& from, const VrVector3& to);

  /**
   * \brief Angle from a heading to a bearing, between -pi and pi
   *
   * Positive is to the right (clockwise).
   */
  float vrCompassOffset(float bearing, float heading);

  /**
   * \brief Horizontal place in the strip of an angle from the heading
   *
   * \param [in] config Compass settings
   * \param [in] offset Angle from the heading, radians, positive to the right
   * \param [in] width Width of the strip, in pixels
   * \param [out] clamped Whether the angle is outside the span, so placed at its end
   * \returns Pixels from the strip's left edge
   */
  float vrCompassX(const VrCompassConfig& config, float offset, float width, bool& clamped);

  /**
   * \brief Draws the strip for a heading
   *
   * \param [out] list Paint list of the strip's size
   * \param [in] config Compass settings
   * \param [in] heading Heading the head faces, radians, 0 north, clockwise
   * \param [in] markers Markers to show
   * \param [in] colour The HUD's colour
   * \param [in] font Font of labels and initials, or \c nullptr to write none
   * \param [in] pictures The game's compass pictures
   * \param [in] health The player's health, drawn when known and on
   * \param [in] ammo The drawn weapon's rounds, drawn when known and on
   * \param [in] extras The meters below the health bar and more
   */
  void vrPaintCompass(VrPaintList& list, const VrCompassConfig& config, float heading,
    const std::vector<VrCompassMarker>& markers, const VrColour& colour, const VrPaintFont* font,
    const VrCompassPictures& pictures, const VrHealthState& health = VrHealthState(),
    const VrAmmoState& ammo = VrAmmoState(), const VrCompassExtras& extras = VrCompassExtras());

  /**
   * \brief Changes one setting by name, for tuning it live (VR test channel)
   *
   * Names: width, top (shares of the field of view), angle, topdeg (degrees
   * or "auto"), distance, span, backdrop (on|off), opacity, gap (with the
   * band), gapnoband, quest, stripheight, markersize, gamestrip (on|off),
   * markerdistance (on|off), distancesize,
   * compass (on|off: the strip and markers),
   * ammo (on|off), ammostyle (rounds|frame|numbers), ammolow, ammoreservelow,
   * ammowidth, ammofill,
   * health (on|off), healthpicture (on|off), healthecg (on|off), healthecgscroll (on|off),
   * healthecgbeat, healthecgperiod, healthalign (centre|right), healthwidth, healthlow,
   * healthcritical, pulse (on|off), pulseperiod, pulsebeat, pulsegap (seconds),
   * frienddistance (on|off), actors (on|off), actorrange (metres), actordot, ap (on|off), rad (on|off), radflash (seconds), questtext (on|off), questtextsize, level (metres).
   *
   * \returns \c false, the settings unchanged, for an unknown name or value
   */
  bool vrSetCompassValue(VrCompassConfig& config, const std::string& name, const std::string& value);

  /**
   * \brief The settings vrSetCompassValue changes, as "name=value" words
   */
  std::string vrDescribeCompass(const VrCompassConfig& config);

  /**
   * \brief Size and place of the strip in the view
   */
  struct VrCompassPlacement {
    /// Width as an angle, in degrees
    float angle     = 40.0f;
    /// Elevation of its centre above the view's middle, in degrees
    float elevation = 24.0f;
  };

  /**
   * \brief Size and place of the strip for a field of view
   *
   * \param [in] config Compass settings: fixed angles, or shares of the view
   * \param [in] fov The field of view of both eyes together, in radians
   *    (left and down negative); all zero when not known, which gives a
   *    40 degree strip with its top 30 degrees up
   */
  VrCompassPlacement vrCompassPlace(const VrCompassConfig& config, const VrFov& fov);

  /**
   * \brief Pose of the strip relative to the head
   *
   * Centred above the view's middle by the elevation, tilted to face the eye.
   */
  VrPose vrCompassPose(const VrCompassConfig& config, const VrCompassPlacement& place);

  /**
   * \brief Width of the strip, in metres
   */
  float vrCompassWidth(const VrCompassConfig& config, const VrCompassPlacement& place);

}
