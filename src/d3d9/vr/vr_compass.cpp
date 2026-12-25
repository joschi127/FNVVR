#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "../../util/log/log.h"

#include "vr_compass.h"
#include "vr_game_ammo.h"
#include "vr_game_addresses.h"
#include "vr_game_memory.h"

namespace dxvk {

  namespace {

    // The game's compass pictures, see VrCompassPictures
    constexpr char StripPicture[]  = "interface\\hud\\glow_hud_comp_direction_strip.dds";
    constexpr char QuestPicture[]  = "interface\\hud\\glow_hud_compass_objective_marker.dds";
    constexpr char CustomPicture[] = "interface\\hud\\glow_hud_compass_pc_marker.dds";
    constexpr char PersonPicture[] = "interface\\hud\\glow_hud_tick_mark.dds";
    constexpr char HealthPicture[] = "interface\\main\\glow_hp_bar.dds";

    // ActorValueOwner::GetActorFloatValue and GetBaseActorFloatValue
    using GetAvFloatFn = float (__fastcall*)(uintptr_t owner, void* unused, uint32_t index);
    // TESObjectREFR::IsActor, Actor::IsDead(bool), Actor::IsInCombat and IsPlayerTeammate
    using IsActorFn    = uint32_t (__fastcall*)(uintptr_t reference, void* unused);
    using IsDeadFn     = uint32_t (__fastcall*)(uintptr_t actor, void* unused, uint32_t unknown);
    using ActorTestFn  = bool (__fastcall*)(uintptr_t actor, void* unused);

    // Frames between reads of the actors near by, a few times a second
    constexpr uint32_t ActorReadInterval = 30;
    // Most actors looked at and shown
    constexpr uint32_t MaxProcessActors = 4096;
    constexpr uint32_t MaxActorDots     = 40;
    constexpr uint32_t MaxCombatTargets = 64;
    // An actor this near a friend's tile, on the ground, is the friend's stand-in
    constexpr float    FriendStandInRange = 128.0f;
    constexpr float    UnitsPerMetre    = 70.0f;

    template<typename Fn>
    Fn virtualFunction(uintptr_t object, uintptr_t slot) {
      auto vtable = *reinterpret_cast<const uintptr_t* const*>(object);
      return reinterpret_cast<Fn>(vtable[slot / sizeof(uintptr_t)]);
    }

    // Seconds of a steady clock, for the health bar's pulse
    double steadySeconds() {
      using namespace std::chrono;
      return duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    // Frames between reads of the targets
    constexpr uint32_t TargetReadInterval = 10;
    // Most objective targets and teleport links looked at
    constexpr uint32_t MaxTargets = 8;
    constexpr uint32_t MaxLinks   = 64;
    // Most objectives of the active quest looked at
    constexpr uint32_t MaxObjectives = 32;
    // Most extra data entries walked on a cell
    constexpr uint32_t MaxExtraData = 256;

    template<typename T>
    T readField(uintptr_t base, uintptr_t offset) {
      return *reinterpret_cast<const T*>(base + offset);
    }

    bool readPosition(uintptr_t ref, VrVector3& position) {
      if (!ref || !VrGameMemory::readable(ref + VrGame::RefLocation, sizeof(VrVector3)))
        return false;

      position = readField<VrVector3>(ref, VrGame::RefLocation);
      return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
    }

    // Where an objective target's marker points: the first door of its way,
    // when it is somewhere else, or the target itself
    uintptr_t targetRef(uintptr_t target) {
      if (!VrGameMemory::readable(target, VrGame::TargetTeleportLinks + VrGame::SimpleArrayCount + sizeof(uint32_t)))
        return 0;

      uintptr_t links = target + VrGame::TargetTeleportLinks;
      uintptr_t items = readField<uintptr_t>(links, VrGame::SimpleArrayItems);
      uint32_t  count = readField<uint32_t>(links, VrGame::SimpleArrayCount);

      if (items && count && count <= MaxLinks && VrGameMemory::readable(items, sizeof(uintptr_t))) {
        uintptr_t door = readField<uintptr_t>(items, 0);

        if (door)
          return door;
      }

      return readField<uintptr_t>(target, VrGame::TargetRef);
    }

    // A line about an objective target for the log: its reference, its
    // teleport links and the reference shown
    void describeTarget(std::string& out, uintptr_t target, uintptr_t shown, const VrVector3& at) {
      // The target itself may be gone while its doors are shown: only read what can be read
      auto formId = [] (uintptr_t form) {
        return form && VrGameMemory::readable(form + VrGame::FormId, sizeof(uint32_t))
          ? readField<uint32_t>(form, VrGame::FormId) : 0u;
      };

      uintptr_t ref = readField<uintptr_t>(target, VrGame::TargetRef);
      uint32_t links = readField<uint32_t>(target + VrGame::TargetTeleportLinks, VrGame::SimpleArrayCount);
      char line[160];
      // Without the place, which changes while a target walks
      (void)at;
      std::snprintf(line, sizeof(line), " [target %08X, %u door(s), shown %08X]",
        formId(ref), links, formId(shown));
      out += line;
    }

    // Copies a game String (BSStringT: characters, 16 bit length) into a
    // text, only when it changed; empty when it cannot be read
    constexpr size_t MaxGameText = 200;

    void readGameString(uintptr_t string, std::string& out) {
      uintptr_t chars  = VrGameMemory::readable(string, VrGame::GameStringLength + sizeof(uint16_t))
        ? readField<uintptr_t>(string, 0) : 0;
      size_t    length = chars ? std::min<size_t>(readField<uint16_t>(string, VrGame::GameStringLength), MaxGameText) : 0;

      if (!length || !VrGameMemory::readable(chars, length)) {
        out.clear();
        return;
      }

      const char* text = reinterpret_cast<const char*>(chars);
      length = std::find(text, text + length, '\0') - text;

      if (out.size() != length || out.compare(0, length, text, length) != 0)
        out.assign(text, length);
    }

    // The interior's north, from its ExtraNorthRotation; 0 outside
    float cellNorth(uintptr_t player) {
      uintptr_t cell = readField<uintptr_t>(player, VrGame::RefParentCell);

      if (!cell || !VrGameMemory::readable(cell, VrGame::CellExtraList + VrGame::ExtraListFirst + sizeof(uintptr_t))
       || !(readField<uint8_t>(cell, VrGame::CellFlags) & VrGame::CellFlagInterior))
        return 0.0f;

      uintptr_t extra = readField<uintptr_t>(cell + VrGame::CellExtraList, VrGame::ExtraListFirst);

      for (uint32_t i = 0; extra && i < MaxExtraData; i++) {
        if (!VrGameMemory::readable(extra, VrGame::ExtraNorthRotationAngle + sizeof(float)))
          return 0.0f;

        if (readField<uint8_t>(extra, VrGame::ExtraDataType) == VrGame::ExtraTypeNorthRotation) {
          float angle = readField<float>(extra, VrGame::ExtraNorthRotationAngle);
          return std::isfinite(angle) ? angle : 0.0f;
        }

        extra = readField<uintptr_t>(extra, VrGame::ExtraDataNext);
      }

      return 0.0f;
    }

  }


  VrCompass::VrCompass(VrPainter& painter, IVRBackend& backend, VrGameImages& images)
  : m_panel(painter, backend, VrPanelId::Compass),
    m_list(VrCompassImage::Width, VrCompassImage::Height),
    m_images(images) { }


  VrCompass::~VrCompass() {
    hide();
  }


  bool VrCompass::initialize() {
    m_available = VrGameMemory::readable(VrGame::Player, sizeof(uintptr_t));

    if (!m_available)
      Logger::warn("VR: The player cannot be read, the compass is not shown");

    // The actors near by, from the game's process lists
    m_actorsAvailable = VrGameMemory::readable(VrGame::ProcessActors, sizeof(uintptr_t))
      && VrGameMemory::readable(VrGame::ProcessMidHighEnd, sizeof(uint32_t))
      && VrGameMemory::callsTo(VrGame::ActorIsInCombatCallSite, VrGame::ActorIsInCombat)
      && VrGameMemory::callsTo(VrGame::ActorIsPlayerTeammateCallSite, VrGame::ActorIsPlayerTeammate);

    if (m_available && !m_actorsAvailable)
      Logger::warn("VR: The actors near by cannot be read, the compass shows no dots for them");

    m_actors.reserve(MaxActorDots);
    m_markers.reserve(MaxActorDots + 16);
    m_shownMarkers.reserve(MaxActorDots + 16);
    return m_available;
  }


  void VrCompass::setConfig(const VrCompassConfig& config) {
    m_config = config;
    m_health = VrHealthState();
    m_extras = VrCompassExtras();
    m_drawn  = false;
    m_placed = false;
  }


  bool VrCompass::nearestQuestTarget(VrVector3& target, VrVector3& player) const {
    if (!m_hasPlayer)
      return false;

    float best = -1.0f;

    for (const Target& t : m_targets) {
      if (t.kind != VrCompassMarkerKind::Quest)
        continue;

      float dx = t.position.x - m_player.x;
      float dy = t.position.y - m_player.y;
      float dz = t.position.z - m_player.z;
      float d  = dx * dx + dy * dy + dz * dz;

      if (best < 0.0f || d < best) {
        best   = d;
        target = t.position;
      }
    }

    player = m_player;
    return best >= 0.0f;
  }


  void VrCompass::readTargets() {
    m_targets.clear();
    m_north = 0.0f;

    uintptr_t player = readField<uintptr_t>(VrGame::Player, 0);

    if (!player || !VrGameMemory::readable(player, VrGame::PlayerPlacedMarker + VrGame::TargetTeleportLinks + 0x0C))
      return;

    m_north = cellNorth(player);
    std::string described;

    // The active quest objective's targets: a list whose nodes hold a
    // target and the next node, the first node inside the player
    uintptr_t node = player + VrGame::PlayerQuestTargets;

    for (uint32_t i = 0; node && i < MaxTargets; i++) {
      if (!VrGameMemory::readable(node, 2 * sizeof(uintptr_t)))
        break;

      uintptr_t target = readField<uintptr_t>(node, 0);
      Target found;
      found.kind = VrCompassMarkerKind::Quest;

      uintptr_t shown = target ? targetRef(target) : 0;

      if (shown && readPosition(shown, found.position)) {
        m_targets.push_back(found);
        describeTarget(described, target, shown, found.position);
      }

      node = readField<uintptr_t>(node, sizeof(uintptr_t));
    }

    // The player's own marker, an objective target of the same layout
    uintptr_t placed = player + VrGame::PlayerPlacedMarker;
    Target custom;
    custom.kind = VrCompassMarkerKind::Custom;

    uintptr_t placedShown = readField<uintptr_t>(placed, VrGame::TargetRef) ? targetRef(placed) : 0;

    if (placedShown && readPosition(placedShown, custom.position)) {
      m_targets.push_back(custom);
      described += " placed marker";
      describeTarget(described, placed, placedShown, custom.position);
    }

    // Logged when what the compass points at changes, for comparing with the game's compass
    char north[48];
    std::snprintf(north, sizeof(north), ", north %.3f", m_north);
    described += north;

    if (described != m_loggedTargets) {
      Logger::info(str::format("VR: Compass:", described.empty() ? std::string(" no target") : described));
      m_loggedTargets = described;
    }
  }


  void VrCompass::readHealth(uintptr_t player) {
    m_health = VrHealthState();

    if (!player || !VrGameMemory::readable(player + VrGame::ActorValueOwnerBase, sizeof(uintptr_t)))
      return;

    uintptr_t values = player + VrGame::ActorValueOwnerBase;
    uintptr_t vtable = readField<uintptr_t>(values, 0);

    if (!vtable || !VrGameMemory::readable(vtable, VrGame::AvOwnerFloatSlot + sizeof(uintptr_t)))
      return;

    float current = virtualFunction<GetAvFloatFn>(values, VrGame::AvOwnerFloatSlot)(values, nullptr, VrGame::AvHealth);
    float full    = virtualFunction<GetAvFloatFn>(values, VrGame::AvOwnerBaseFloatSlot)(values, nullptr, VrGame::AvHealth);

    if (!std::isfinite(current) || !std::isfinite(full) || full <= 0.0f) {
      m_health.fraction = 1.0f;
      return;
    }

    m_health.known    = true;
    m_health.fraction = std::clamp(current / full, 0.0f, 1.0f);
  }


  void VrCompass::readMeters(uintptr_t player) {
    m_extras.actionPoints = VrMeterState();
    m_extras.radiation    = VrMeterState();

    if (!player || !VrGameMemory::readable(player + VrGame::ActorValueOwnerBase, sizeof(uintptr_t)))
      return;

    uintptr_t values = player + VrGame::ActorValueOwnerBase;
    uintptr_t vtable = readField<uintptr_t>(values, 0);

    if (!vtable || !VrGameMemory::readable(vtable, VrGame::AvOwnerPermanentFloatSlot + sizeof(uintptr_t)))
      return;

    auto current = virtualFunction<GetAvFloatFn>(values, VrGame::AvOwnerFloatSlot);

    // Action points of their full value: the permanent one, with perks and
    // worn items, as the game's AP meter
    if (m_config.actionPoints) {
      float ap   = current(values, nullptr, VrGame::AvActionPoints);
      float full = virtualFunction<GetAvFloatFn>(values, VrGame::AvOwnerPermanentFloatSlot)(values, nullptr, VrGame::AvActionPoints);

      if (std::isfinite(ap) && std::isfinite(full) && full > 0.0f) {
        m_extras.actionPoints.known    = true;
        m_extras.actionPoints.fraction = std::clamp(ap / full, 0.0f, 1.0f);
      }
    }

    // Rads of the deadly 1000; a rise starts the meter's flash
    if (m_config.radiation) {
      float rads = current(values, nullptr, VrGame::AvRadiationRads);

      if (std::isfinite(rads)) {
        if (m_lastRads >= 0.0f && rads > m_lastRads + 0.01f)
          m_radsRose = steadySeconds();

        m_lastRads = rads;
        m_extras.radiation.known    = rads >= 0.5f;
        m_extras.radiation.fraction = std::clamp(rads / VrRadiationFull, 0.0f, 1.0f);
      }
    }
  }


  void VrCompass::readQuest(uintptr_t player) {
    if (!player || !VrGameMemory::readable(player + VrGame::PlayerQuestObjectives, 2 * sizeof(uintptr_t))) {
      m_extras.questTitle.clear();
      m_extras.questObjective.clear();
      return;
    }

    uintptr_t quest = readField<uintptr_t>(player, VrGame::PlayerActiveQuest);

    if (!quest) {
      m_extras.questTitle.clear();
      m_extras.questObjective.clear();
      return;
    }

    readGameString(quest + VrGame::QuestTitle, m_extras.questTitle);

    // Of the objectives the game shows for it, the newest one not completed
    uintptr_t shown = 0;
    uint32_t  index = 0;
    uintptr_t node  = player + VrGame::PlayerQuestObjectives;

    for (uint32_t i = 0; node && i < MaxObjectives; i++) {
      if (!VrGameMemory::readable(node, 2 * sizeof(uintptr_t)))
        break;

      uintptr_t objective = readField<uintptr_t>(node, 0);

      if (objective && VrGameMemory::readable(objective, VrGame::QuestObjectiveStatus + sizeof(uint32_t))
       && readField<uintptr_t>(objective, 0) == VrGame::QuestObjectiveVtable
       && readField<uintptr_t>(objective, VrGame::QuestObjectiveQuest) == quest) {
        uint32_t status = readField<uint32_t>(objective, VrGame::QuestObjectiveStatus);
        uint32_t id     = readField<uint32_t>(objective, VrGame::QuestObjectiveIndex);

        if ((status & (VrGame::QuestObjectiveShown | VrGame::QuestObjectiveCompleted)) == VrGame::QuestObjectiveShown
         && (!shown || id >= index)) {
          shown = objective;
          index = id;
        }
      }

      node = readField<uintptr_t>(node, sizeof(uintptr_t));
    }

    if (shown)
      readGameString(shown + VrGame::QuestObjectiveText, m_extras.questObjective);
    else
      m_extras.questObjective.clear();

    if (m_extras.questTitle != m_loggedQuest || m_extras.questObjective != m_loggedObjective) {
      Logger::info(str::format("VR: Compass: active quest '", m_extras.questTitle, "', objective '",
        m_extras.questObjective, "'"));
      m_loggedQuest     = m_extras.questTitle;
      m_loggedObjective = m_extras.questObjective;
    }
  }


  void VrCompass::readActors(uintptr_t player, const VrVector3& from, const std::vector<VrWorldTileInfo>& tiles) {
    m_actors.clear();

    if (!m_actorsAvailable || !player)
      return;

    auto actors = *reinterpret_cast<const uintptr_t* const*>(VrGame::ProcessActors);
    uint32_t end = *reinterpret_cast<const uint32_t*>(VrGame::ProcessMidHighEnd);

    if (!actors || end > MaxProcessActors || !VrGameMemory::readable(reinterpret_cast<uintptr_t>(actors), end * sizeof(uintptr_t)))
      return;

    float range = std::max(m_config.actorRange, 1.0f) * UnitsPerMetre;

    for (uint32_t i = 0; i < end && m_actors.size() < MaxActorDots; i++) {
      uintptr_t actor = actors[i];

      if (!actor || actor == player || !VrGameMemory::readable(actor, VrGame::ActorCombatTargets + sizeof(uintptr_t)))
        continue;

      uintptr_t vtable = readField<uintptr_t>(actor, 0);

      if (!vtable || !VrGameMemory::readable(vtable, VrGame::ActorIsDeadSlot + sizeof(uintptr_t)))
        continue;

      ActorDot dot;

      if (!readPosition(actor, dot.position))
        continue;

      float dx = dot.position.x - from.x;
      float dy = dot.position.y - from.y;

      if (dx * dx + dy * dy > range * range)
        continue;

      if (!(reinterpret_cast<IsActorFn>(readField<uintptr_t>(vtable, VrGame::RefIsActorSlot))(actor, nullptr) & 0xFF)
       || (reinterpret_cast<IsDeadFn>(readField<uintptr_t>(vtable, VrGame::ActorIsDeadSlot))(actor, nullptr, 0) & 0xFF)
       || reinterpret_cast<ActorTestFn>(VrGame::ActorIsPlayerTeammate)(actor, nullptr))
        continue;

      // A friend's stand-in has a mark of its own
      bool friend_ = false;

      for (const VrWorldTileInfo& tile : tiles) {
        float fx = tile.anchor.x - dot.position.x;
        float fy = tile.anchor.y - dot.position.y;

        if (tile.person && fx * fx + fy * fy < FriendStandInRange * FriendStandInRange) {
          friend_ = true;
          break;
        }
      }

      if (friend_)
        continue;

      // Hostile: in combat with the player
      if (reinterpret_cast<ActorTestFn>(VrGame::ActorIsInCombat)(actor, nullptr)) {
        dot.hostile = readField<uintptr_t>(actor, VrGame::ActorCombatTarget) == player;
        uintptr_t targets = readField<uintptr_t>(actor, VrGame::ActorCombatTargets);

        if (!dot.hostile && targets && VrGameMemory::readable(targets, VrGame::SimpleArrayCount + sizeof(uint32_t))) {
          uintptr_t items = readField<uintptr_t>(targets, VrGame::SimpleArrayItems);
          uint32_t  count = std::min(readField<uint32_t>(targets, VrGame::SimpleArrayCount), MaxCombatTargets);

          if (items && VrGameMemory::readable(items, count * sizeof(uintptr_t))) {
            for (uint32_t t = 0; t < count && !dot.hostile; t++)
              dot.hostile = readField<uintptr_t>(items, t * sizeof(uintptr_t)) == player;
          }
        }
      }

      m_actors.push_back(dot);
    }
  }


  void VrCompass::show(bool shown, float heading, const std::vector<VrWorldTileInfo>& tiles, const VrFov& fov) {
    if (!shown || !m_available || m_failed || !(m_config.enabled || m_config.health || m_config.ammo
     || m_config.actionPoints || m_config.radiation || m_config.questText || m_targetsWanted)) {
      hide();
      m_hasPlayer = false;
      return;
    }

    uintptr_t player = readField<uintptr_t>(VrGame::Player, 0);

    if (m_frame++ % TargetReadInterval == 0) {
      if (m_config.enabled || m_targetsWanted)
        readTargets();

      if (m_config.health)
        readHealth(player);

      readMeters(player);

      if (m_config.questText)
        readQuest(player);

      m_ammo = VrAmmoState();

      if (m_config.ammo)
        m_ammo.known = VrGameAmmo::rounds(m_ammo.clip, m_ammo.capacity, m_ammo.reserve);
    }

    VrVector3 from;

    if (!readPosition(player, from)) {
      hide();
      m_hasPlayer = false;
      return;
    }

    m_player    = from;
    m_hasPlayer = true;

    bool healthShown = m_config.health && m_health.known;
    double now = steadySeconds();
    m_health.pulse = healthShown ? vrHealthPulse(m_config, m_health.fraction, now) : 1.0f;
    m_health.ecg   = healthShown ? vrHealthEcg(m_config, m_health.fraction, now) : 0.0f;

    // Nothing to show: no layer of the runtime's few spent on an empty image
    // The numbers style draws nothing without the game's font
    bool ammoShown = m_config.ammo && m_ammo.known && (m_config.ammoStyle != VrAmmoStyle::Numbers || m_images.font());

    m_extras.radiation.glow = vrRadiationGlow(m_config, now - m_radsRose);
    bool metersShown = (m_config.actionPoints && m_extras.actionPoints.known)
      || (m_config.radiation && m_extras.radiation.known)
      || (m_config.questText && !m_extras.questTitle.empty() && m_images.font());

    if (!m_config.enabled && !healthShown && !ammoShown && !metersShown) {
      hide();
      return;
    }

    // In an interior, headings count from the cell's north
    float compassHeading = heading - m_north;

    std::vector<VrCompassMarker>& markers = m_markers;
    markers.clear();

    // The actors near by, read a few times a second; their bearings each frame
    if (m_config.enabled && m_config.actors) {
      if (m_frame % ActorReadInterval == 1)
        readActors(player, from, tiles);

      for (const ActorDot& dot : m_actors) {
        VrCompassMarker marker;
        marker.kind    = dot.hostile ? VrCompassMarkerKind::Hostile : VrCompassMarkerKind::Neutral;
        marker.bearing = vrCompassBearing(from, dot.position) - m_north;
        markers.push_back(marker);
      }
    } else {
      m_actors.clear();
    }

    for (const Target& target : m_targets) {
      if (!m_config.enabled)
        break;

      VrCompassMarker marker;
      marker.kind    = target.kind;
      marker.bearing = vrCompassBearing(from, target.position) - m_north;
      // In steps that change the text, so that walking does not draw every frame
      marker.metres  = m_config.markerDistance ? vrCompassDistanceStep(vrCompassMetres(from, target.position)) : -1;
      marker.level   = vrQuestTargetLevel((target.position.z - from.z) / VrGameUnitsPerMetre, m_config.levelMetres);
      markers.push_back(marker);
    }

    for (const VrWorldTileInfo& tile : tiles) {
      if (!m_config.enabled)
        break;

      if (!tile.person)
        continue;

      VrCompassMarker marker;
      marker.kind    = VrCompassMarkerKind::Friend;
      marker.bearing = vrCompassBearing(from, tile.anchor) - m_north;
      marker.initial = 0;
      marker.metres  = m_config.friendDistance ? vrCompassDistanceStep(vrCompassMetres(from, tile.anchor)) : -1;
      // In steps of 2 %, so that a changing health does not draw every frame
      marker.health  = tile.health >= 0.0f ? std::round(tile.health * 50.0f) / 50.0f : -1.0f;

      for (char c : tile.text) {
        if (c != ' ' && c != '\r' && c != '\n') {
          marker.initial = c;
          break;
        }
      }
      markers.push_back(marker);
    }

    // Drawn again when the heading or a marker moved by a pixel of the strip
    float redraw = std::max(m_config.span, 1.0f) * 3.14159265f / 180.0f / float(VrCompassImage::Width);
    // The health in steps of half a percent, so that regeneration does not draw every frame
    auto band = [&] (float fraction) {
      return fraction < m_config.healthCritical ? 2 : fraction < m_config.healthLow ? 1 : 0;
    };
    bool sameHealth = m_health.known == m_shownHealth.known && m_health.pulse == m_shownHealth.pulse
      && m_health.ecg == m_shownHealth.ecg
      && std::fabs(m_health.fraction - m_shownHealth.fraction) < 0.005f
      && band(m_health.fraction) == band(m_shownHealth.fraction);
    // Without the strip the heading does not matter
    bool sameHeading = !m_config.enabled || std::fabs(vrCompassOffset(compassHeading, m_shownHeading)) < redraw;
    bool sameExtras = m_extras.actionPoints == m_shownExtras.actionPoints
      && m_extras.radiation == m_shownExtras.radiation
      && m_extras.questTitle == m_shownExtras.questTitle && m_extras.questObjective == m_shownExtras.questObjective;
    bool same = m_drawn && sameHealth && sameExtras && m_ammo == m_shownAmmo && sameHeading && markers.size() == m_shownMarkers.size();

    for (size_t i = 0; same && i < markers.size(); i++) {
      same = markers[i].kind == m_shownMarkers[i].kind && markers[i].initial == m_shownMarkers[i].initial
        && markers[i].metres == m_shownMarkers[i].metres && markers[i].level == m_shownMarkers[i].level
        && markers[i].health == m_shownMarkers[i].health
        && std::fabs(vrCompassOffset(markers[i].bearing, m_shownMarkers[i].bearing)) < redraw;
    }

    if (!same) {
      VrCompassPictures pictures;
      pictures.strip  = m_config.gameStrip ? m_images.picture(StripPicture) : nullptr;
      pictures.quest  = m_images.picture(QuestPicture);
      pictures.custom = m_images.picture(CustomPicture);
      pictures.person = m_images.picture(PersonPicture);
      pictures.healthBar = m_config.health && m_config.healthPicture ? m_images.picture(HealthPicture) : nullptr;

      vrPaintCompass(m_list, m_config, compassHeading, markers, VrGameImages::hudColour(), m_images.font(),
        pictures, m_health, m_ammo, m_extras);

      if (!m_panel.paint(m_list)) {
        Logger::err("VR: Failed to draw the compass, it is not shown");
        m_failed = true;
        hide();
        return;
      }

      m_drawn        = true;
      m_placed       = false;
      m_shownHeading = compassHeading;
      m_shownMarkers = markers;
      m_shownHealth  = m_health;
      m_shownAmmo    = m_ammo;
      m_shownExtras  = m_extras;
    }

    // Fixed to the head: given again for a new image or after it was hidden,
    // as the runtime takes the image when it is given; moved when the field
    // of view changes
    VrCompassPlacement place = vrCompassPlace(m_config, fov);
    bool moved = std::fabs(place.angle - m_place.angle) > 0.05f || std::fabs(place.elevation - m_place.elevation) > 0.05f;

    if (!m_placed || !m_panel.shown()) {
      m_panel.show(vrCompassPose(m_config, place), vrCompassWidth(m_config, place), VrPanelAnchor::Head);
      m_placed = true;
      m_place  = place;
    } else if (moved) {
      m_panel.move(vrCompassPose(m_config, place), vrCompassWidth(m_config, place), VrPanelAnchor::Head);
      m_place  = place;
    }
  }


  void VrCompass::hide() {
    m_panel.hide();
    m_placed = false;
    // Shown again, e.g. after a load door: the targets are read at once
    m_frame  = 0;
  }

}
