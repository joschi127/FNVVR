#include <algorithm>
#include <atomic>
#include "../../util/log/log.h"

#include "vr_game_addresses.h"
#include "vr_game_memory.h"
#include "vr_interface_shape.h"
#include "vr_menu_cursor.h"

namespace dxvk {

  namespace {

    // Both are __thiscall without arguments
    using PollFn         = void (__fastcall*)(void* input, void* unused);
    using UpdateCursorFn = void (__fastcall*)(void* interfaceManager, void* unused);

    using InterfaceSizeFn = float (__cdecl*)();
    using IsMenuActiveFn  = bool (__cdecl*)(uint32_t menuId, uint32_t unused);

    constexpr uint8_t ButtonDown = 0x80;

    using MouseAxisFn = int32_t (__fastcall*)(void* input, void* unused, int32_t axis);

    bool g_installed = false;

    VrPointerState g_state;
    bool g_pipBoyPanel = false;
    VrShareRect g_pipBoyCrop;
    VrPanelMargins g_pipBoyInside = { 0.0f, 0.0f, 1.0f, 1.0f };

    // The point on the Pip-Boy's screen, from 0 to 1, under a point of the
    // panel that shows the screen's part from cropFirst to cropLast between two edges
    float screenShare(float panel, float first, float last, float cropFirst, float cropLast) {
      float inside = std::max(last - first, 1e-3f);
      return cropFirst + std::min(std::max((panel - first) / inside, 0.0f), 1.0f) * (cropLast - cropFirst);
    }

    using ScreenSizeFn = int32_t (__cdecl*)();

    /// Whether the pointer pressed the right button, which only the touch
    /// of the Pip-Boy does: otherwise the button is left to the mouse
    bool g_rightButtonDown = false;

    uintptr_t g_pluginMouseWheel = 0;

    /// What the poll call reached before us, the game's function or a plugin's hook
    uintptr_t g_poll = VrGame::Poll;

    template<typename T>
    T& field(void* object, uintptr_t offset) {
      return *reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(object) + offset);
    }

    /// What the hook gave the game at the last poll it wrote, and whether it wrote
    uint8_t  g_lastButton = 0;
    uint32_t g_lastLeft   = 0;
    bool     g_wrote      = false;

    /// Lets go of the buttons the hook last wrote, without a release the interface would take for a click
    void letGo(void* input) {
      field<uint8_t>(input, VrGame::InputMouseButtons + g_lastLeft)       = 0;
      field<uint8_t>(input, VrGame::InputMouseButtonsBefore + g_lastLeft) = 0;

      if (g_rightButtonDown) {
        field<uint8_t>(input, VrGame::InputMouseButtons + 1 - g_lastLeft)       = 0;
        field<uint8_t>(input, VrGame::InputMouseButtonsBefore + 1 - g_lastLeft) = 0;
        g_rightButtonDown = false;
      }

      g_lastButton = 0;
    }

    using QuicksaveFn = void (__fastcall*)(void* manager, void* unused);
    using IsDeadFn    = uint32_t (__thiscall*)(uintptr_t actor, uint32_t notEssential);

    /// Whether the game may quicksave now: a living player, no menu, no
    /// loading screen, no save loading (the game's own caller only runs in play)
    bool quicksaveAllowed() {
      uintptr_t player = *reinterpret_cast<const uintptr_t*>(VrGame::Player);

      if (!player || *reinterpret_cast<const uint8_t*>(VrGame::MenuMode)
       || *reinterpret_cast<void* const*>(VrGame::LoadingMenu)
       || reinterpret_cast<bool (__cdecl*)()>(VrGame::IsInMenuMode)())
        return false;

      auto vtable = *reinterpret_cast<const uintptr_t*>(player);
      auto isDead = *reinterpret_cast<const IsDeadFn*>(vtable + VrGame::ActorIsDeadSlot);
      return !(isDead(player, 0) & 0xFF);
    }

    /// A quicksave asked for by the gesture, and whether the game's quicksave is as expected
    std::atomic<bool> g_quicksaveTap = { false };
    bool g_quicksaveFound = false;

    /// The game's own quicksave, on the main thread at the input poll (the
    /// Quicksave control cannot be pressed for it, see VrGame::Quicksave)
    void quicksaveIfAsked() {
      if (!g_quicksaveTap.exchange(false) || !g_quicksaveFound)
        return;

      void* manager = *reinterpret_cast<void**>(VrGame::SaveLoadManager);

      if (!manager)
        return;

      if (!quicksaveAllowed()) {
        Logger::info("VR: Quicksave by the gesture left out: the player is dead, or a menu or loading screen is up");
        return;
      }

      Logger::info("VR: Quicksave by the gesture");
      reinterpret_cast<QuicksaveFn>(VrGame::Quicksave)(manager, nullptr);
    }

    void __fastcall pollHook(void* input, void* unused) {
      reinterpret_cast<PollFn>(g_poll)(input, unused);

      quicksaveIfAsked();

      uint32_t left = field<int32_t>(input, VrGame::InputMouseSwapped) ? 1 : 0;

      if (!g_state.cursorActive) {
        // Without a mouse device the game leaves the mouse state alone: let
        // go of the buttons and the wheel once
        if (g_wrote) {
          field<int32_t>(input, VrGame::InputMouseWheel) = 0;
          letGo(input);
          g_wrote = false;
        }
        return;
      }

      // The buttons were swapped while the laser was on: the other byte is ours
      if (g_wrote && left != g_lastLeft)
        letGo(input);

      g_lastLeft = left;

      // The laser places the cursor, the real mouse would move it away
      field<int32_t>(input, VrGame::InputMouseX)     = 0;
      field<int32_t>(input, VrGame::InputMouseY)     = 0;
      field<int32_t>(input, VrGame::InputMouseWheel) = g_state.wheel;

      // The button before is what we gave at the last poll. With a mouse
      // device Poll has just copied it there; without one (no mouse attached
      // when the game started) nothing does, and the interface, which clicks
      // on a release, would never see the button come up
      uint8_t button = g_state.button ? ButtonDown : 0;
      field<uint8_t>(input, VrGame::InputMouseButtonsBefore + left) = g_lastButton;
      field<uint8_t>(input, VrGame::InputMouseButtons + left)       = button;
      g_lastButton = button;
      g_wrote      = true;

      // The right button only while the touch of the Pip-Boy holds it, and
      // once more to let it go, with its state before as for the left one
      if (g_state.rightButton || g_rightButtonDown) {
        field<uint8_t>(input, VrGame::InputMouseButtonsBefore + 1 - left) = g_rightButtonDown ? ButtonDown : 0;
        field<uint8_t>(input, VrGame::InputMouseButtons + 1 - left)       = g_state.rightButton ? ButtonDown : 0;
      }

      g_rightButtonDown = g_state.rightButton;
    }

    void __fastcall updateCursorHook(void* interfaceManager, void* unused) {
      void* tile = field<void*>(interfaceManager, VrGame::InterfaceCursorTile);
      void* node = tile ? field<void*>(tile, VrGame::TileNode) : nullptr;

      if (g_state.cursorActive && node) {
        float width  = reinterpret_cast<InterfaceSizeFn>(VrGame::InterfaceWidth)();
        float height = reinterpret_cast<InterfaceSizeFn>(VrGame::InterfaceHeight)();

        // X right and Z up, centred; the game clamps them to the interface
        float* translate = &field<float>(node, VrGame::NodeLocalTranslate);
        translate[0] = (g_state.cursor.x - 0.5f) * width;
        translate[2] = (0.5f - g_state.cursor.y) * height;
      }

      reinterpret_cast<UpdateCursorFn>(VrGame::UpdateCursor)(interfaceManager, unused);

      // The panel shows the Pip-Boy's screen whole: the laser's point on it
      // is the point on the screen the game picks the Pip-Boy's tiles at
      if (g_state.cursorActive && g_pipBoyPanel) {
        float height = float(reinterpret_cast<ScreenSizeFn>(VrGame::GameScreenHeight)());
        float aspect = float(VrInterfaceShape::renderedMenuPickAspect());

        float u = screenShare(g_state.cursor.x, g_pipBoyInside.left, g_pipBoyInside.right,  g_pipBoyCrop.left, g_pipBoyCrop.right);
        float v = screenShare(g_state.cursor.y, g_pipBoyInside.top,  g_pipBoyInside.bottom, g_pipBoyCrop.top,  g_pipBoyCrop.bottom);

        field<float>(interfaceManager, VrGame::InterfacePipBoyMouseX)     = u * height * aspect;
        field<float>(interfaceManager, VrGame::InterfacePipBoyMouseY)     = v * height;
        field<bool>(interfaceManager,  VrGame::InterfaceOverPipBoyScreen) = true;
        field<bool>(interfaceManager,  VrGame::InterfaceMouseOverRenderedMenu) = true;
      }
    }

    // Only on a call a plugin holds: its reading of the wheel does not look
    // at the input object, where the pointer's wheel is
    int32_t __fastcall mouseWheelHook(void* input, void* unused, int32_t axis) {
      uintptr_t read = g_state.cursorActive ? VrGame::MouseAxis : g_pluginMouseWheel;
      return reinterpret_cast<MouseAxisFn>(read)(input, unused, axis);
    }

    bool isMenuActive(uint32_t menuId) {
      return reinterpret_cast<IsMenuActiveFn>(VrGame::IsMenuActive)(menuId, 0);
    }

  }


  bool VrMenuCursor::install() {
    bool sizes = VrGameMemory::matches(VrGame::InterfaceWidth,
        VrGame::InterfaceSizePrologue, sizeof(VrGame::InterfaceSizePrologue))
      && VrGameMemory::matches(VrGame::InterfaceHeight,
        VrGame::InterfaceSizePrologue, sizeof(VrGame::InterfaceSizePrologue));

    g_installed = sizes
      && VrGameMemory::canChainCall(VrGame::PollCallSite, VrGame::Poll)
      && VrGameMemory::callsTo(VrGame::UpdateCursorCallSite, VrGame::UpdateCursor)
      && VrGameMemory::chainCall(VrGame::PollCallSite, VrGame::Poll,
           reinterpret_cast<const void*>(&pollHook), &g_poll)
      && VrGameMemory::redirectCall(VrGame::UpdateCursorCallSite, VrGame::UpdateCursor,
           reinterpret_cast<const void*>(&updateCursorHook));

    g_quicksaveFound = VrGameMemory::matches(VrGame::Quicksave,
      VrGame::QuicksavePrologue, sizeof(VrGame::QuicksavePrologue));

    if (!g_quicksaveFound)
      Logger::warn("VR: The game's quicksave is not as expected, the quicksave gesture does nothing");

    uintptr_t wheelTarget = 0;

    if (g_installed && VrGameMemory::callTarget(VrGame::MouseWheelCallSite, &wheelTarget)
     && wheelTarget != VrGame::MouseAxis) {
      VrGameMemory::chainCall(VrGame::MouseWheelCallSite, VrGame::MouseAxis,
        reinterpret_cast<const void*>(&mouseWheelHook), &g_pluginMouseWheel);
    }

    if (g_installed)
      Logger::info("VR: Menu cursor hooks installed, the controllers can point at the menu panel");
    else
      Logger::warn("VR: The game's cursor calls were not found, the controllers cannot point at menus");

    return g_installed;
  }


  bool VrMenuCursor::pointerAllowed() {
    return g_installed
      && !isMenuActive(VrGame::LockPickMenuId)
      && !isMenuActive(VrGame::VatsMenuId);
  }


  bool VrMenuCursor::overTarget() {
    if (!g_installed)
      return true;

    void* interfaceManager = *reinterpret_cast<void* const*>(VrGame::InterfaceManager);
    return interfaceManager && field<void*>(interfaceManager, VrGame::InterfaceOverTile);
  }


  bool VrMenuCursor::companionWheelShown() {
    return g_installed && isMenuActive(VrGame::CompanionWheelMenuId);
  }


  bool VrMenuCursor::sleepWaitShown() {
    return g_installed && isMenuActive(VrGame::SleepWaitMenuId);
  }


  bool VrMenuCursor::quicksaveAvailable() {
    return g_installed && g_quicksaveFound;
  }


  void VrMenuCursor::tapQuicksave() {
    if (g_installed && g_quicksaveFound)
      g_quicksaveTap = true;
  }


  void VrMenuCursor::update(const VrPointerState& state) {
    g_state = state;
  }


  void VrMenuCursor::setPipBoyPanel(bool shown, const VrShareRect& crop,
      const VrPanelMargins& inside) {
    g_pipBoyPanel  = shown;
    g_pipBoyCrop   = crop;
    g_pipBoyInside = inside;
  }

}
