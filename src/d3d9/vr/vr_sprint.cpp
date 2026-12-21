#include <algorithm>
#include <cstdint>

#include "../../util/log/log.h"
#include "../../util/util_string.h"

#include "vr_game_addresses.h"
#include "vr_game_memory.h"
#include "vr_sprint.h"

namespace dxvk {

  namespace {

    using PlayerTestFn   = bool (__fastcall*)(const uint8_t* player, void* unused);
    using SitStateFn     = uint32_t (__fastcall*)(const uint8_t* player, void* unused);
    using IsSneakingFn   = uint32_t (__fastcall*)(const uint8_t* player, void* unused);
    using GetAvFloatFn   = float (__fastcall*)(const uint8_t* owner, void* unused, uint32_t index);
    using DamagePointsFn = void (__fastcall*)(const uint8_t* player, void* unused, float points);
    using IsGodModeFn    = bool (__cdecl*)();

    template<typename T>
    T readField(const void* base, uintptr_t offset) {
      return *reinterpret_cast<const T*>(reinterpret_cast<uintptr_t>(base) + offset);
    }

    template<typename Fn>
    Fn virtualFunction(const void* object, uintptr_t slot) {
      return reinterpret_cast<Fn>(readField<uintptr_t>(readField<const void*>(object, 0), slot));
    }

    const uint8_t* player() {
      return *reinterpret_cast<const uint8_t* const*>(VrGame::Player);
    }

    float currentActionPoints(const uint8_t* actor) {
      const uint8_t* values = actor + VrGame::ActorValueOwnerBase;
      return virtualFunction<GetAvFloatFn>(values, VrGame::AvOwnerFloatSlot)(values, nullptr,
        VrGame::AvActionPoints);
    }

    bool canSprint(const uint8_t* actor) {
      if (*reinterpret_cast<const uint32_t*>(VrGame::VatsCameraState) != 0)
        return false;

      if (readField<uint32_t>(actor, VrGame::ActorLifeState) != 0)
        return false;

      if (readField<uint8_t>(actor, VrGame::PlayerDisabledControls) & VrGame::ControlMovement)
        return false;

      if (virtualFunction<SitStateFn>(actor, VrGame::GetSitStateSlot)(actor, nullptr) != 0)
        return false;

      if (virtualFunction<PlayerTestFn>(actor, VrGame::ActorIsKnockedOutSlot)(actor, nullptr))
        return false;

      if (virtualFunction<PlayerTestFn>(actor, VrGame::PlayerOverEncumberedSlot)(actor, nullptr))
        return false;

      if (reinterpret_cast<PlayerTestFn>(VrGame::ActorIsSwimming)(actor, nullptr))
        return false;

      return true;
    }

  }


  std::unique_ptr<VrSprint> VrSprint::install() {
    bool found = VrGameMemory::readable(VrGame::Player, sizeof(uintptr_t))
      && VrGameMemory::readable(VrGame::VatsCameraState, sizeof(uint32_t))
      && VrGameMemory::matches(VrGame::ActorIsSneaking,
           VrGame::ActorIsSneakingPrologue, sizeof(VrGame::ActorIsSneakingPrologue))
      && VrGameMemory::canChainCall(VrGame::ActorIsSwimmingCallSite, VrGame::ActorIsSwimming);

    if (!found)
      return nullptr;

    std::unique_ptr<VrSprint> sprint(new VrSprint());
    sprint->m_canDrainAp = VrGameMemory::matches(VrGame::PlayerDamageActionPoints,
        VrGame::PlayerDamageActionPointsPrologue, sizeof(VrGame::PlayerDamageActionPointsPrologue))
      && VrGameMemory::matches(VrGame::PlayerIsGodMode,
        VrGame::PlayerIsGodModePrologue, sizeof(VrGame::PlayerIsGodModePrologue));

    if (!sprint->m_canDrainAp)
      Logger::warn("VR: PlayerDamageActionPoints was not found, sprinting will not drain action points");

    return sprint;
  }


  void VrSprint::setConfig(const VrSprintConfig& config) {
    m_rules.setConfig(config);

    if (!config.enabled)
      m_output = VrSprintOutput();

    if (!m_loggedMode) {
      if (config.enabled) {
        Logger::info(str::format("VR: Sprinting on left stick click (",
          config.hold ? "hold" : "toggle", ", ", config.speedMult, "x speed, ",
          config.apPerSecond, " AP/s)"));
      } else {
        Logger::info("VR: Sprinting is disabled (left stick click sneaks)");
      }

      m_loggedMode = true;
    }
  }


  void VrSprint::update(
          bool                  buttonPressed,
    const VrVector2&            move,
          bool                  inGame,
          bool                  physicalSneak,
          float                 dt) {
    const uint8_t* actor = player();

    if (!m_rules.config().enabled || !actor || !inGame) {
      m_rules.reset();
      m_output = VrSprintOutput();
      return;
    }

    bool godMode = m_canDrainAp && reinterpret_cast<IsGodModeFn>(VrGame::PlayerIsGodMode)();
    bool trackAp = m_canDrainAp && !godMode;
    float ap = trackAp ? currentActionPoints(actor) : std::max(m_rules.config().minStartAp, 1.0f);

    VrSprintInput input;
    input.buttonPressed = buttonPressed;
    input.move          = move;
    input.allowed       = canSprint(actor);
    input.sneaking      = (reinterpret_cast<IsSneakingFn>(VrGame::ActorIsSneaking)(actor, nullptr) & 0xFF) != 0;
    input.physicalSneak = physicalSneak;
    input.actionPoints  = ap;
    input.dt            = dt;

    m_output = m_rules.update(input);

    if (m_output.apDrain > 0.0f && trackAp && ap > 0.0f) {
      reinterpret_cast<DamagePointsFn>(VrGame::PlayerDamageActionPoints)(actor, nullptr,
        std::min(m_output.apDrain, ap));
    }
  }

}
