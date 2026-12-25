#include <windows.h>

#include <algorithm>
#include <cmath>

#include "../../util/log/log.h"

#include "vr_game_addresses.h"
#include "vr_game_memory.h"
#include "vr_math.h"
#include "vr_world_tiles.h"

namespace dxvk {

  namespace {

    using TileGetValueFn    = uintptr_t (__thiscall*)(uintptr_t tile, uint32_t trait);
    using TileTextToTraitFn = uint32_t (__cdecl*)(const char* name);

    // Image of one tile: room for three lines, such as a name, "DOWNED 12s"
    // and a person's mark
    constexpr uint32_t ImageWidth  = 512;
    constexpr uint32_t ImageHeight = 160;

    // A person's mark: the compass's mark of a friend, the game's mark of a
    // person (32 x 32, the mark covers x 3 to 13, y 3 to 28)
    constexpr char     PersonPicture[] = "interface\\hud\\glow_hud_tick_mark.dds";
    constexpr float    MarkCentreX = 8.0f;
    constexpr float    MarkTop     = 3.0f;
    constexpr float    MarkBottom  = 28.0f;
    constexpr float    MarkSize    = 32.0f;
    // Height of the capitals, in pixels of the image
    constexpr float    Capitals    = 30.0f;

    // A shown tile is placed anew whenever it moved by more than this share
    // of its distance (a few hundredths of a degree) or turned at all: moving
    // costs no image, and steps were seen as jumps in the headset
    constexpr float    MoveToShow = 0.0005f;
    constexpr float    TurnToShow = 0.9999999f;

    // Frames a slot stays unused before it lets go of its texture (about 10 s)
    constexpr uint32_t ReleaseAfterFrames = 900;

    // Bounds of the walk through the HUD's top-level tiles, far above what it holds
    constexpr uint32_t MaxHudChildren = 1024;

    // The standing panel of other mods' lines (conversation, chat): its
    // image, the capitals' height and the room around the text, in pixels
    constexpr uint32_t StandWidth    = 1280;
    constexpr uint32_t StandHeight   = 600;
    constexpr float    StandCapitals = 44.0f;
    constexpr float    StandPad      = 28.0f;
    // At most this many lines, the newest kept
    constexpr size_t   StandMaxLines = 12;
    // A line tile below this alpha (of 255) counts as hidden
    constexpr float    StandMinAlpha = 12.0f;
    // A line tile's own children searched for its text (a rect holding a text)
    constexpr uint32_t MaxLineChildren = 8;

    template<typename T>
    T readField(uintptr_t base, uintptr_t offset) {
      return *reinterpret_cast<const T*>(base + offset);
    }

    uintptr_t hudTile() {
      uintptr_t tiles = readField<uintptr_t>(VrGame::MenuTiles, 0);
      return tiles ? readField<uintptr_t>(tiles, (VrGame::HudMenuId - VrGame::FirstMenuId) * sizeof(uintptr_t)) : 0;
    }

    uintptr_t value(uintptr_t tile, uint32_t trait) {
      return trait != VrGame::TileTraitUnknown
        ? reinterpret_cast<TileGetValueFn>(VrGame::TileGetValue)(tile, trait) : 0;
    }

    float number(uintptr_t tile, uint32_t trait, float fallback) {
      uintptr_t v = value(tile, trait);
      return v ? readField<float>(v, 8) : fallback;
    }

    uint32_t colourKey(const VrColour& c) {
      return vrPremultiplied(c);
    }

    int32_t healthStep(float health) {
      return health < 0.0f ? -1 : int32_t(std::lround(health * 50.0f));
    }

  }


  VrWorldTiles::VrWorldTiles(VrPainter& painter, IVRBackend& backend, VrGameImages& images)
  : m_painter(painter), m_backend(backend), m_images(images), m_list(ImageWidth, ImageHeight),
    m_standList(StandWidth, StandHeight) { }


  VrWorldTiles::~VrWorldTiles() {
    hide();
  }


  bool VrWorldTiles::initialize() {
    m_available = VrGameMemory::matches(VrGame::TileGetValue,
        VrGame::TileGetValuePrologue, sizeof(VrGame::TileGetValuePrologue))
      && VrGameMemory::matches(VrGame::TileTextToTrait,
        VrGame::TileTextToTraitPrologue, sizeof(VrGame::TileTextToTraitPrologue))
      && VrGameMemory::readable(VrGame::MenuTiles, sizeof(uintptr_t))
      && VrGameMemory::readable(VrGame::TileUpdateLock, sizeof(CRITICAL_SECTION));

    if (!m_available) {
      Logger::warn("VR: The HUD's tiles cannot be read, tiles anchored in the world are shown flat");
      return false;
    }

    // The traits are looked up by name once the game built its interface,
    // see resolveTraits: at this point it does not know their names yet
    return m_available;
  }


  void VrWorldTiles::resolveTraits() {
    auto toTrait = reinterpret_cast<TileTextToTraitFn>(VrGame::TileTextToTrait);
    auto byName = [&] (const char* name, uint32_t fallback) {
      uint32_t trait = toTrait(name);
      return trait != VrGame::TileTraitUnknown ? trait : fallback;
    };

    m_traitFlag  = byName(VrGame::WorldTileFlagTrait, VrGame::TileTraitUser5);
    m_traitX     = byName(VrGame::WorldTileXTrait, VrGame::TileTraitUser2);
    m_traitY     = byName(VrGame::WorldTileYTrait, VrGame::TileTraitUser3);
    m_traitZ     = byName(VrGame::WorldTileZTrait, VrGame::TileTraitUser4);
    m_traitKind  = byName(VrGame::WorldTileKindTrait, VrGame::TileTraitUser6);
    m_traitHealth = byName(VrGame::WorldTileHealthTrait, VrGame::TileTraitUser7);
    // Without these the tile's colour is the HUD's
    m_traitSystemColour = byName(VrGame::TileSystemColourTrait, VrGame::TileTraitUnknown);
    m_traitRed   = byName(VrGame::TileRedTrait, VrGame::TileTraitUnknown);
    m_traitGreen = byName(VrGame::TileGreenTrait, VrGame::TileTraitUnknown);
    m_traitBlue  = byName(VrGame::TileBlueTrait, VrGame::TileTraitUnknown);
    m_traitsResolved = true;

    Logger::info(str::format("VR: HUD tiles anchored in the world: traits ", m_traitFlag, " ", m_traitX,
      " ", m_traitY, " ", m_traitZ, " ", m_traitKind, ", colour ", m_traitSystemColour, " ", m_traitRed));
  }


  void VrWorldTiles::setConfig(const VrWorldTileConfig& config, const std::vector<std::string>& headOnlyTiles,
      const std::vector<std::string>& standTiles, const VrStandTileConfig& standConfig) {
    m_config = config;
    m_headOnlyNames = headOnlyTiles;
    m_standNames = standTiles;
    m_standSingles.clear();

    for (const std::string& name : standTiles)
      m_standSingles.push_back({ name });
    m_standConfig = standConfig;
  }


  VrColour VrWorldTiles::tileColour(uintptr_t tile) const {
    if (number(tile, m_traitSystemColour, 1.0f) != 0.0f)
      return VrGameImages::hudColour();

    return {
      std::clamp(number(tile, m_traitRed, 255.0f) / 255.0f, 0.0f, 1.0f),
      std::clamp(number(tile, m_traitGreen, 255.0f) / 255.0f, 0.0f, 1.0f),
      std::clamp(number(tile, m_traitBlue, 255.0f) / 255.0f, 0.0f, 1.0f), 1.0f };
  }


  void VrWorldTiles::update() {
    m_tiles.clear();

    std::vector<uintptr_t> world;
    std::vector<uintptr_t> headOnly;
    std::vector<uintptr_t> stand;
    m_standLines.clear();

    uintptr_t hud = m_available ? hudTile() : 0;

    if (hud && !m_traitsResolved)
      resolveTraits();

    // Read before the game's tile lock is taken: the first call reads the
    // font from the game's archives
    const VrPaintFont* font = hud ? m_images.font() : nullptr;

    if (hud) {
      auto lock = reinterpret_cast<CRITICAL_SECTION*>(VrGame::TileUpdateLock);
      EnterCriticalSection(lock);

      uint32_t visited = 0;

      for (uintptr_t entry = readField<uintptr_t>(hud, VrGame::TileChildren);
           entry && ++visited <= MaxHudChildren; entry = readField<uintptr_t>(entry, 0)) {
        uintptr_t tile = readField<uintptr_t>(entry, 8);

        if (!tile)
          continue;

        const char* name = readField<const char*>(tile, VrGame::TileName);

        // Lines shown standing in the room: hidden flat with their decoration
        // (only with the game's font, else they stay flat)
        if (font && !m_standNames.empty() && vrTileNameMatches(name, m_standNames)) {
          stand.push_back(tile);

          if (vrTileIsNumberedLine(name, m_standNames)
           && number(tile, VrGame::TileTraitVisible, 1.0f) != 0.0f
           && number(tile, VrGame::TileTraitAlpha, 255.0f) >= StandMinAlpha) {
            // The text is the tile's, or that of a child (a rect holding a text)
            const char* chars = nullptr;
            uintptr_t   from  = tile;
            uintptr_t   text  = value(tile, VrGame::TileTraitString);
            chars = text ? readField<const char*>(text, 0x0C) : nullptr;

            uint32_t children = 0;

            for (uintptr_t child = readField<uintptr_t>(tile, VrGame::TileChildren);
                 (!chars || !*chars) && child && ++children <= MaxLineChildren; child = readField<uintptr_t>(child, 0)) {
              uintptr_t childTile = readField<uintptr_t>(child, 8);
              uintptr_t childText = childTile ? value(childTile, VrGame::TileTraitString) : 0;
              chars = childText ? readField<const char*>(childText, 0x0C) : nullptr;
              from  = childTile;
            }

            if (chars && *chars && !vrTileTextLines(chars).empty()) {
              StandLine line;
              line.text   = chars;
              line.colour = tileColour(from);
              line.y      = number(tile, VrGame::TileTraitY, 0.0f);

              for (uint32_t e = 0; e < m_standNames.size(); e++) {
                if (vrTileIsNumberedLine(name, m_standSingles[e])) {
                  line.entry = e;
                  break;
                }
              }

              m_standLines.push_back(std::move(line));
            }
          }

          continue;
        }

        if (!m_headOnlyNames.empty() && vrTileNameMatches(name, m_headOnlyNames))
          headOnly.push_back(tile);

        if (!m_config.enabled || number(tile, m_traitFlag, 0.0f) == 0.0f)
          continue;

        // Without the game's font the tiles cannot be drawn in the world: they
        // stay flat. Asked for only now, in game, as the font is read once.
        if (!font) {
          if (!m_loggedNoFont) {
            Logger::warn("VR: No game font for HUD tiles anchored in the world, they are shown flat");
            m_loggedNoFont = true;
          }

          continue;
        }

        // Anchored: never drawn flat, even while it has nothing to show
        world.push_back(tile);

        uintptr_t text = value(tile, VrGame::TileTraitString);
        const char* chars = text ? readField<const char*>(text, 0x0C) : nullptr;

        if (!chars || !*chars || m_tiles.size() >= VrWorldTileCount)
          continue;

        VrWorldTileInfo info;
        info.tile   = tile;
        info.text   = chars;
        info.anchor = { number(tile, m_traitX, 0.0f), number(tile, m_traitY, 0.0f), number(tile, m_traitZ, 0.0f) };
        info.person = number(tile, m_traitKind, 0.0f) == 1.0f;
        info.health = info.person && m_config.health ? vrTileHealth(number(tile, m_traitHealth, -1.0f)) : -1.0f;

        // A person's tile in the friends' colour, one in a colour of its own
        // (a downed friend's red) in the alert colour, phosphor green and lamp red
        bool ownColour = number(tile, m_traitSystemColour, 1.0f) == 0.0f;

        if (info.person) {
          info.colour = vrColourFromRgb(ownColour ? m_config.alertColour : m_config.personColour);
        } else if (!ownColour) {
          info.colour = VrGameImages::hudColour();
        } else {
          info.colour = {
            std::clamp(number(tile, m_traitRed, 255.0f) / 255.0f, 0.0f, 1.0f),
            std::clamp(number(tile, m_traitGreen, 255.0f) / 255.0f, 0.0f, 1.0f),
            std::clamp(number(tile, m_traitBlue, 255.0f) / 255.0f, 0.0f, 1.0f), 1.0f };
        }

        if (std::isfinite(info.anchor.x) && std::isfinite(info.anchor.y) && std::isfinite(info.anchor.z)
         && !vrTileTextLines(info.text).empty())
          m_tiles.push_back(std::move(info));
      }

      LeaveCriticalSection(lock);
    }

    if (!m_loggedFound && !world.empty()) {
      Logger::info(str::format("VR: A mod anchors ", world.size(), " HUD tile(s) in the world, shown at their place"));
      m_loggedFound = true;
    }

    // In the order of the list, then from the top of the screen down
    std::stable_sort(m_standLines.begin(), m_standLines.end(), [] (const StandLine& a, const StandLine& b) {
      return a.entry != b.entry ? a.entry < b.entry : a.y < b.y;
    });

    if (!m_loggedStand && !m_standLines.empty()) {
      Logger::info(str::format("VR: HUD lines of another mod shown standing in the room (", m_standLines.size(), " now)"));
      m_loggedStand = true;
    }

    std::lock_guard<std::mutex> guard(m_cullMutex);
    m_cullWorld    = std::move(world);
    m_cullHeadOnly = std::move(headOnly);
    m_cullStand    = std::move(stand);
  }


  void VrWorldTiles::tilesToCull(bool headPass, std::vector<uintptr_t>& tiles) const {
    std::lock_guard<std::mutex> guard(m_cullMutex);
    tiles.insert(tiles.end(), m_cullWorld.begin(), m_cullWorld.end());
    tiles.insert(tiles.end(), m_cullStand.begin(), m_cullStand.end());

    if (!headPass)
      tiles.insert(tiles.end(), m_cullHeadOnly.begin(), m_cullHeadOnly.end());
  }


  bool VrWorldTiles::paintSlot(Slot& slot, const VrWorldTileInfo& info) {
    const VrPaintFont* font = m_images.font();

    if (!font)
      return false;

    if (!slot.panel) {
      slot.panel = std::make_unique<VrPaintPanel>(m_painter, m_backend, VrPanelId(uint32_t(VrPanelId::WorldTile0) + uint32_t(&slot - m_slots.data())));
      slot.panel->setSubmitter(m_submitter);
    }

    std::vector<std::string> lines = vrTileTextLines(info.text);
    // A person's pointer line becomes their mark, as on the compass
    bool mark = info.person && vrDropPointerLine(lines);
    float capitals = std::max(font->metrics.glyph('A').ascent, 1.0f);
    float scale    = Capitals / capitals;
    float lineStep = std::max(font->metrics.lineHeight() * scale, 1.0f);

    // Lines too wide for the image are made smaller
    for (const std::string& line : lines) {
      float width = VrPaintList::measureText(*font, line, scale);

      if (width > float(ImageWidth) - 8.0f) {
        float shrink = (float(ImageWidth) - 8.0f) / width;
        scale *= shrink;
        lineStep *= shrink;
      }
    }

    // A person's health: a thin bar under the name, in a row of its own
    bool  bar     = info.person && info.health >= 0.0f;
    float barRoom = bar ? 0.4f * lineStep : 0.0f;
    float room    = float(ImageHeight) - (mark ? lineStep : 0.0f) - barRoom;
    lines.resize(std::min<size_t>(lines.size(), size_t(std::max(room / lineStep, 1.0f))));

    // The lines centred, the last one's baseline near the image's bottom (or
    // the mark's row): the text stands above the anchor, as on the flat screen
    m_list.clear();

    float bottom   = float(ImageHeight) - (mark ? lineStep : 0.0f);
    float baseline = bottom - barRoom - 0.35f * lineStep - lineStep * float(lines.size() - 1);
    float nameWidth = 0.0f;

    for (const std::string& line : lines)
      nameWidth = std::max(nameWidth, VrPaintList::measureText(*font, line, scale));

    for (const std::string& line : lines) {
      float width = VrPaintList::measureText(*font, line, scale);
      m_list.drawText(*font, line, 0.5f * (float(ImageWidth) - width), baseline, scale, info.colour);
      baseline += lineStep;
    }

    if (bar) {
      VrColour c = vrColourFromRgb(vrHealthBandColour(info.health, m_config.healthLow, m_config.healthCritical,
        m_config.healthColour, m_config.healthLowColour, m_config.healthCriticalColour));
      float width = std::clamp(nameWidth, 0.25f * float(ImageWidth), 0.5f * float(ImageWidth));
      float thick = std::max(0.14f * lineStep, 3.0f);
      float left  = 0.5f * (float(ImageWidth) - width);
      float top   = bottom - 0.5f * barRoom - 0.5f * thick;
      // The track faint, the health in its colour from the left
      m_list.fillRect(left, top, left + width, top + thick, c.faded(0.3f));
      m_list.fillRect(left, top, left + width * info.health, top + thick, c);
    }

    if (mark) {
      const VrImage* picture = m_images.picture(PersonPicture);
      float height = 0.8f * lineStep;
      float top    = bottom + 0.1f * lineStep;
      float x      = 0.5f * float(ImageWidth);

      if (picture) {
        float s = height / (MarkBottom - MarkTop);
        m_list.drawImage(*picture, VrPaintImageUse::Shape, x - MarkCentreX * s, top - MarkTop * s,
          x + (MarkSize - MarkCentreX) * s, top + (MarkSize - MarkTop) * s, 0.0f, 0.0f, 1.0f, 1.0f, info.colour);
      } else {
        m_list.fillRect(x - 0.06f * height, top, x + 0.06f * height, top + height, info.colour);
      }
    }

    if (!slot.panel->paint(m_list)) {
      if (!m_loggedFailure) {
        Logger::err("VR: Failed to draw a HUD tile anchored in the world");
        m_loggedFailure = true;
      }

      return false;
    }

    slot.tile   = info.tile;
    slot.text   = info.text;
    slot.colour = colourKey(info.colour);
    slot.healthStep = healthStep(info.health);
    slot.drawn  = true;
    slot.placed = false;
    return true;
  }


  void VrWorldTiles::show(bool shown, const VrPose& reference, const VrGameCameraPose& camera, const VrPose& head) {
    showStand(shown, head);

    if (!shown || !m_config.enabled) {
      for (Slot& slot : m_slots) {
        if (slot.panel)
          slot.panel->hide();
        slot.placed = false;
      }

      return;
    }

    for (uint32_t i = 0; i < VrWorldTileCount; i++) {
      Slot& slot = m_slots[i];

      if (i >= m_tiles.size()) {
        if (slot.panel)
          slot.panel->hide();
        slot.placed = false;

        // A slot unused for a while lets go of its texture
        if (slot.panel && slot.drawn && ++slot.idleFrames > ReleaseAfterFrames) {
          slot.panel->release();
          slot.drawn = false;
          slot.idleFrames = 0;
        }

        continue;
      }

      slot.idleFrames = 0;

      const VrWorldTileInfo& info = m_tiles[i];

      if (!slot.drawn || slot.tile != info.tile || slot.text != info.text || slot.colour != colourKey(info.colour)
       || slot.healthStep != healthStep(info.health)) {
        if (!paintSlot(slot, info)) {
          if (slot.panel)
            slot.panel->hide();
          slot.placed = false;
          continue;
        }
      }

      VrVector3 anchor = vrTransformPoint(reference,
        vrComputeGamePointInReference(camera, info.anchor, VrGameUnitsPerMetre));
      VrWorldTilePlace place = vrPlaceWorldTile(m_config, head, anchor);

      // The image stands on the anchor, its text and mark above it, as the
      // flat screen puts the text above the anchor: up by half its height
      if (place.visible) {
        VrVector3 up = vrRotate(place.pose.orientation, { 0.0f, 1.0f, 0.0f });
        float lift = 0.5f * place.width * float(ImageHeight) / float(ImageWidth);
        place.pose.position.x += up.x * lift;
        place.pose.position.y += up.y * lift;
        place.pose.position.z += up.z * lift;
      }

      if (!place.visible) {
        slot.panel->hide();
        slot.placed = false;
        continue;
      }

      VrVector3 moved = {
        place.pose.position.x - slot.shownPose.position.x,
        place.pose.position.y - slot.shownPose.position.y,
        place.pose.position.z - slot.shownPose.position.z };
      const VrQuaternion& a = place.pose.orientation;
      const VrQuaternion& b = slot.shownPose.orientation;
      float turned = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);

      // A new image is given whole; a moved one only placed anew
      if (!slot.placed || !slot.panel->shown()) {
        slot.panel->show(place.pose, place.width);
        slot.placed     = true;
        slot.shownPose  = place.pose;
        slot.shownWidth = place.width;
      } else if (vrLength(moved) > MoveToShow * std::min(place.distance, m_config.maxDistance) || turned < TurnToShow
       || std::fabs(place.width - slot.shownWidth) > 0.01f * place.width) {
        slot.panel->move(place.pose, place.width);
        slot.placed     = true;
        slot.shownPose  = place.pose;
        slot.shownWidth = place.width;
      }
    }
  }


  void VrWorldTiles::setSubmitter(VrFrameSubmitter* submitter) {
    m_submitter = submitter;

    for (Slot& slot : m_slots) {
      if (slot.panel)
        slot.panel->setSubmitter(submitter);
    }

    if (m_standPanel)
      m_standPanel->setSubmitter(submitter);
  }


  void VrWorldTiles::hide() {
    for (Slot& slot : m_slots) {
      if (slot.panel)
        slot.panel->hide();
      slot.placed = false;
    }

    if (m_standPanel)
      m_standPanel->hide();
    m_standPlaced = false;
    m_standPlacer.update(m_standConfig, false, VrPose());
  }


  bool VrWorldTiles::paintStand() {
    const VrPaintFont* font = m_images.font();

    if (!font)
      return false;

    if (!m_standPanel) {
      m_standPanel = std::make_unique<VrPaintPanel>(m_painter, m_backend, VrPanelId::HudStand);
      m_standPanel->setSubmitter(m_submitter);
    }

    float capitals = std::max(font->metrics.glyph('A').ascent, 1.0f);
    float textSize = std::clamp(m_standConfig.textSize, 0.3f, 1.5f);
    float capitalsHeight = StandCapitals * textSize;
    float scale    = capitalsHeight / capitals;
    float lineStep = std::max(font->metrics.lineHeight() * scale, 1.0f);
    float maxWidth = float(StandWidth) - 2.0f * StandPad;
    float gapStep  = std::clamp(m_standConfig.speakerGap, 0.0f, 2.0f) * lineStep;

    // A line of another speaker than the one before starts after a gap
    struct Row { std::string text; VrColour colour; bool gapBefore; };
    std::vector<Row> rows;
    std::string lastSpeaker;

    for (const StandLine& line : m_standLines) {
      auto measure = [&] (const std::string& s) { return VrPaintList::measureText(*font, s, scale); };
      std::string speaker = vrTalkSpeaker(line.text);
      for (char& c : speaker)
        c = (c >= 'a' && c <= 'z') ? char(c - 'a' + 'A') : c;

      bool gap = !rows.empty() && !speaker.empty() && speaker != lastSpeaker;

      if (!speaker.empty())
        lastSpeaker = speaker;

      for (std::string& wrapped : vrWrapText(line.text, maxWidth, measure)) {
        rows.push_back({ std::move(wrapped), line.colour, gap });
        gap = false;
      }
    }

    // The newest lines, as many as fit
    float room = float(StandHeight) - 2.0f * StandPad;
    float used = 0.0f;
    size_t keep = 0;

    while (keep < rows.size() && keep < StandMaxLines && used + lineStep <= room) {
      const Row& row = rows[rows.size() - 1 - keep];
      used += lineStep + (row.gapBefore ? gapStep : 0.0f);
      keep++;
    }

    if (rows.size() > keep)
      rows.erase(rows.begin(), rows.begin() + (rows.size() - keep));

    if (!rows.empty())
      rows.front().gapBefore = false;

    float textWidth = 0.0f;
    float blockHeight = 0.0f;

    for (const Row& row : rows) {
      textWidth = std::max(textWidth, VrPaintList::measureText(*font, row.text, scale));
      blockHeight += lineStep + (row.gapBefore ? gapStep : 0.0f);
    }

    // The block in the middle of the image, the dark area behind it
    float left   = 0.5f * (float(StandWidth) - textWidth);
    float top    = 0.5f * (float(StandHeight) - blockHeight);

    m_standList.clear();

    if (m_standConfig.opacity > 0.0f && !rows.empty()) {
      m_standList.fillRoundedRect(left - StandPad, top - 0.6f * StandPad, left + textWidth + StandPad,
        top + blockHeight + 0.6f * StandPad, 0.8f * StandPad, { 0.0f, 0.0f, 0.0f, std::clamp(m_standConfig.opacity, 0.0f, 1.0f) });
    }

    float baseline = top + 0.5f * lineStep + 0.5f * capitalsHeight;

    for (const Row& row : rows) {
      if (row.gapBefore)
        baseline += gapStep;

      m_standList.drawText(*font, row.text, left, baseline, scale, row.colour);
      baseline += lineStep;
    }

    if (!m_standPanel->paint(m_standList)) {
      if (!m_loggedFailure) {
        Logger::err("VR: Failed to draw the HUD lines standing in the room");
        m_loggedFailure = true;
      }

      return false;
    }

    return true;
  }


  void VrWorldTiles::showStand(bool shown, const VrPose& head) {
    bool any = shown && !m_standLines.empty();

    // What the panel shows: the lines and their colours
    std::string key;

    for (const StandLine& line : m_standLines) {
      key += line.text;
      key += '\x1F';
      key += std::to_string(colourKey(line.colour));
      key += '\x1E';
    }

    bool changed = any && (!m_standDrawn || key != m_standDrawnKey);
    bool placed  = m_standPlacer.update(m_standConfig, any, head);

    if (!any) {
      if (m_standPanel)
        m_standPanel->hide();
      m_standPlaced = false;

      // Let go of the texture once there is nothing to show; the next lines make it again
      if (m_standPanel && m_standDrawn && !shown) {
        // Only hidden: the HUD comes back with the same lines after a menu
      } else if (m_standPanel && m_standDrawn && m_standLines.empty()) {
        m_standPanel->release();
        m_standDrawn = false;
        m_standDrawnKey.clear();
      }

      return;
    }

    if (changed) {
      if (!paintStand()) {
        if (m_standPanel)
          m_standPanel->hide();
        m_standPlaced = false;
        m_standDrawn  = false;
        return;
      }

      m_standDrawn    = true;
      m_standDrawnKey = key;
      m_standPlaced   = false;
    }

    float width = std::clamp(m_standConfig.width, 0.2f, 5.0f);

    if (!m_standPlaced || !m_standPanel->shown()) {
      m_standPanel->show(m_standPlacer.pose(), width);
      m_standPlaced = true;
    } else if (placed) {
      m_standPanel->move(m_standPlacer.pose(), width);
    }
  }

}
