#include <windows.h>

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

#include <algorithm>
#include <cstring>
#include "../../util/log/log.h"
#include "../../util/util_string.h"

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

    // DirectInput's mouse, below the script extender. xNVSE wraps the game's
    // keyboard and mouse devices and answers scripts' IsKeyPressed 256 (the
    // left button) and the wheel (264, 265) from what the real device's
    // GetDeviceState returns, not from the game's input object the poll
    // hook writes. Menus made by scripts, such as the Mod Configuration
    // Menu, read the button that way: the laser's button and wheel are
    // given there too, in the real devices' shared vtable, while the laser
    // drives the cursor. Without a mouse, or while the game's window is not
    // in front (the device is not acquired), the laser's state is given
    // alone.
    struct DiMouseState {
      LONG lX, lY, lZ;
      BYTE rgbButtons[8];
    };

    constexpr DWORD DiMouseStateSize  = 16;   // DIMOUSESTATE
    constexpr DWORD DiMouseState2Size = 20;   // DIMOUSESTATE2
    constexpr uint32_t GetDeviceStateSlot = 9;

    using GetDeviceStateFn = HRESULT (__stdcall*)(void* device, DWORD size, void* data);
    using DirectInput8CreateFn = HRESULT (__stdcall*)(HINSTANCE, DWORD, const GUID&, void**, void*);

    GetDeviceStateFn g_realGetDeviceState = nullptr;
    bool g_rawGiven = false;

    // Scripts look at the button only now and then (the Mod Configuration
    // Menu missed presses of a few frames): a click lasts at least this long
    // for them, in milliseconds
    constexpr DWORD MinScriptClickMs = 150;
    DWORD g_rawPressedAt = 0;
    bool  g_rawButton    = false;

    // The game reads the mouse only while its window is in front. While the
    // laser drives the cursor and it did not, the poll hook reads it through
    // the game's own device, so that what wraps it (the script extender)
    // sees the laser too. The device is found once in the input object,
    // among the pointers after its flags, by asking each for its type.
    bool     g_mouseRead      = false;
    int32_t  g_mouseDeviceAt  = -1;    // offset in the input object, -2 when not found
    uint32_t g_mouseSearches  = 0;

    bool readable(const void* p, size_t size) {
      MEMORY_BASIC_INFORMATION info = { };

      if (!p || !VirtualQuery(p, &info, sizeof(info)) || info.State != MEM_COMMIT
       || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
        return false;

      return reinterpret_cast<uintptr_t>(p) + size <= reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
    }

    // The real mouse device, as seen by the hook when the game read it once
    void* g_realMouseDevice = nullptr;

    // Whether a pointer in the input object is the game's mouse device: the
    // real device itself, or a wrapper holding it right after its vtable (as
    // the script extender's does). Nothing is called to find out.
    bool isGameMouseDevice(void* candidate) {
      if (!g_realMouseDevice || !readable(candidate, 2 * sizeof(void*)))
        return false;

      if (candidate == g_realMouseDevice)
        return true;

      void** table = *static_cast<void***>(candidate);
      return field<void*>(candidate, sizeof(void*)) == g_realMouseDevice
        && readable(table, (GetDeviceStateSlot + 1) * sizeof(void*));
    }

    void readMouseThroughGame(void* input) {
      // Without one read by the game the device cannot be told apart safely
      if (!g_realGetDeviceState || g_mouseDeviceAt == -2 || !g_realMouseDevice)
        return;

      if (g_mouseDeviceAt < 0) {
        // A few tries: the devices may come later than the first poll
        if (++g_mouseSearches > 8) {
          g_mouseDeviceAt = -2;
          Logger::warn("VR: The game's DirectInput mouse was not found, script menus see the laser only while the game's window is in front");
          return;
        }

        for (int32_t at = 0x08; at <= 0x40; at += 4) {
          void* candidate = field<void*>(input, uintptr_t(at));

          if (isGameMouseDevice(candidate)) {
            g_mouseDeviceAt = at;
            Logger::info(str::format("VR: The game's DirectInput mouse is at +0x", std::hex, at, " of its input object"));
            break;
          }
        }

        if (g_mouseDeviceAt < 0)
          return;
      }

      void* device = field<void*>(input, uintptr_t(g_mouseDeviceAt));

      if (!isGameMouseDevice(device))
        return;

      using GetStateFn = HRESULT (__stdcall*)(void* self, DWORD size, void* data);
      DiMouseState state = { };
      reinterpret_cast<GetStateFn>((*static_cast<void***>(device))[GetDeviceStateSlot])(device, DiMouseState2Size, &state);
    }

    HRESULT __stdcall getDeviceStateHook(void* device, DWORD size, void* data) {
      HRESULT hr = g_realGetDeviceState(device, size, data);

      if ((size != DiMouseStateSize && size != DiMouseState2Size) || !data)
        return hr;

      g_mouseRead = true;
      g_realMouseDevice = device;

      if (!g_state.cursorActive) {
        // Once more after the laser stopped, with the button up, so that a
        // device that gives nothing does not leave it held for the scripts
        if (g_rawGiven && FAILED(hr)) {
          std::memset(data, 0, size);
          hr = S_OK;
        }

        g_rawGiven  = false;
        g_rawButton = false;
        return hr;
      }

      if (FAILED(hr)) {
        std::memset(data, 0, size);
        hr = S_OK;
      }

      auto* mouse = static_cast<DiMouseState*>(data);

      // The laser places the cursor; the button and the wheel are its own
      mouse->lX = 0;
      mouse->lY = 0;
      mouse->lZ = g_state.wheel;

      DWORD now = GetTickCount();

      if (g_state.button && !g_rawButton) {
        g_rawButton    = true;
        g_rawPressedAt = now;
      } else if (!g_state.button && g_rawButton && now - g_rawPressedAt >= MinScriptClickMs) {
        g_rawButton = false;
      }

      mouse->rgbButtons[0] = g_rawButton ? 0x80 : 0;
      g_rawGiven = true;
      return hr;
    }

    void installDirectInputMouse() {
      HMODULE dinput = GetModuleHandleA("dinput8.dll");
      auto create = dinput ? reinterpret_cast<DirectInput8CreateFn>(GetProcAddress(dinput, "DirectInput8Create")) : nullptr;

      if (!create) {
        Logger::warn("VR: DirectInput is not loaded, script menus (such as the Mod Configuration Menu) do not see the laser's clicks");
        return;
      }

      static const GUID IidDirectInput8A = { 0xBF798030, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
      static const GUID SysMouse         = { 0x6F1D2B60, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

      // A device of our own, straight from DirectInput, to reach the real
      // devices' vtable; the game's devices share it
      void* input = nullptr;

      if (FAILED(create(GetModuleHandleA(nullptr), 0x0800, IidDirectInput8A, &input, nullptr)) || !input) {
        Logger::warn("VR: DirectInput could not be reached, script menus do not see the laser's clicks");
        return;
      }

      using CreateDeviceFn = HRESULT (__stdcall*)(void* self, const GUID& guid, void** device, void* outer);
      using ReleaseFn      = ULONG (__stdcall*)(void* self);
      void** inputTable = *static_cast<void***>(input);
      void*  mouse = nullptr;

      if (SUCCEEDED(reinterpret_cast<CreateDeviceFn>(inputTable[3])(input, SysMouse, &mouse, nullptr)) && mouse) {
        void** table = *static_cast<void***>(mouse);
        void** slot  = &table[GetDeviceStateSlot];
        DWORD oldProtect = 0;

        if (*slot == reinterpret_cast<void*>(&getDeviceStateHook)) {
          // Already in place
        } else if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
          g_realGetDeviceState = reinterpret_cast<GetDeviceStateFn>(*slot);
          *slot = reinterpret_cast<void*>(&getDeviceStateHook);
          VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
          Logger::info("VR: Laser clicks also reach DirectInput's mouse, for script menus such as the Mod Configuration Menu");
        } else {
          Logger::warn("VR: DirectInput's mouse could not be hooked, script menus do not see the laser's clicks");
        }

        reinterpret_cast<ReleaseFn>((*static_cast<void***>(mouse))[2])(mouse);
      } else {
        Logger::warn("VR: No DirectInput mouse, script menus do not see the laser's clicks");
      }

      reinterpret_cast<ReleaseFn>(inputTable[2])(input);
    }

    /// Lets go of the button the hook last wrote, without a release the interface would take for a click
    void letGo(void* input) {
      field<uint8_t>(input, VrGame::InputMouseButtons + g_lastLeft)       = 0;
      field<uint8_t>(input, VrGame::InputMouseButtonsBefore + g_lastLeft) = 0;
      g_lastButton = 0;
    }

    void __fastcall pollHook(void* input, void* unused) {
      g_mouseRead = false;
      reinterpret_cast<PollFn>(g_poll)(input, unused);

      // The game did not read the mouse (its window is not in front): read
      // it through its device, for what wraps the device; once more after
      // the laser stopped, so that the scripts see its button come up
      if ((g_state.cursorActive || g_rawGiven) && !g_mouseRead)
        readMouseThroughGame(input);

      uint32_t left = field<int32_t>(input, VrGame::InputMouseSwapped) ? 1 : 0;

      if (!g_state.cursorActive) {
        // Without a mouse device the game leaves the mouse state alone: let
        // go of the button and the wheel once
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

      // With swapped buttons the laser's button given to DirectInput (its
      // first) is the game's right one: not a right click
      if (left != 0 && g_rawGiven) {
        field<uint8_t>(input, VrGame::InputMouseButtons)       = 0;
        field<uint8_t>(input, VrGame::InputMouseButtonsBefore) = 0;
      }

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
        field<bool>(interfaceManager,  VrGame::InterfaceOverRenderedMenu) = true;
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

    uintptr_t wheelTarget = 0;

    if (g_installed && VrGameMemory::callTarget(VrGame::MouseWheelCallSite, &wheelTarget)
     && wheelTarget != VrGame::MouseAxis) {
      VrGameMemory::chainCall(VrGame::MouseWheelCallSite, VrGame::MouseAxis,
        reinterpret_cast<const void*>(&mouseWheelHook), &g_pluginMouseWheel);
    }

    if (g_installed)
      installDirectInputMouse();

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
