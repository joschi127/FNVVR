#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <vector>

#include "../../util/log/log.h"
#include "../../util/util_string.h"

#include "vr_body_pose.h"
#include "vr_d3d9_bridge.h"
#include "vr_fader_size.h"
#include "vr_game_addresses.h"
#include "vr_game_depth.h"
#include "vr_game_ammo.h"
#include "vr_game_console.h"
#include "vr_game_text_edit.h"
#include "vr_game_memory.h"
#include "vr_game_nodes.h"
#include "vr_game_sound.h"
#include "vr_head_hud.h"
#include "vr_options_file.h"
#include "vr_preview_panels.h"
#include "vr_math.h"
#include "vr_menu_cursor.h"
#include "vr_status_window.h"
#include "vr_stereo_renderer.h"
#include "vr_test_hooks.h"
#include "vr_tree_leaves.h"
#include "vr_water_reflection.h"
#include "vr_weapon_types.h"

namespace dxvk {

  namespace {

    // A script holds the player still and unarmed: the intro before its
    // first steps, while the character is not made yet
    bool playerHeldStill() {
      auto player = *reinterpret_cast<const uint8_t* const*>(VrGame::Player);

      if (!player)
        return false;

      uint8_t disabled = player[VrGame::PlayerDisabledControls];
      return (disabled & VrGame::ControlMovement) && (disabled & VrGame::ControlFighting);
    }

    // Main::Swap is __thiscall without stack arguments
    using SwapFn = void (__fastcall*)(void* main, void* unused);

    // InterfaceManager::RenderInterface is __thiscall with two stack arguments,
    // which a __fastcall function with an unused second argument matches exactly
    using RenderInterfaceFn = void (__fastcall*)(void* interfaceManager, void* unused,
      void* arg0, uint32_t arg1);

    // The interface cull is __cdecl with three arguments
    using InterfaceCullFn = void (__cdecl*)(void* camera, void* sceneGraph, void* data);

    // MTRenderManager::AddAccumTask is __thiscall with nine stack arguments
    using AccumTaskFn = void (__fastcall*)(void* manager, void* unused,
      uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4,
      uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8);

    // The surface of the texture the open Pip-Boy's menus are drawn into:
    // InterfaceFxTexture (NiPointer<BSRenderedTexture>) -> NiRenderedTexture
    // -> its renderer data -> the device's texture. Main::Swap gives the
    // texture back at the end of each frame.
    bool pipBoyScreenSurface(Com<IDirect3DSurface9>& surface) {
      auto rendered = *reinterpret_cast<uint8_t* const*>(VrGame::InterfaceFxTexture);
      auto texture  = rendered ? *reinterpret_cast<uint8_t* const*>(rendered + VrGame::RenderedTextureFirst) : nullptr;
      auto data     = texture ? *reinterpret_cast<uint8_t* const*>(texture + VrGame::TextureRendererData) : nullptr;
      auto base     = data ? *reinterpret_cast<IDirect3DBaseTexture9* const*>(data + VrGame::TextureDataD3DTexture) : nullptr;

      Com<IDirect3DTexture9> d3dTexture;

      return base && base->GetType() == D3DRTYPE_TEXTURE
          && SUCCEEDED(base->QueryInterface(__uuidof(IDirect3DTexture9), reinterpret_cast<void**>(&d3dTexture)))
          && SUCCEEDED(d3dTexture->GetSurfaceLevel(0, &surface));
    }

    // PlaceCamera is __thiscall without arguments
    using PlaceCameraFn = void (__fastcall*)(void* main, void* unused);

    // NiCamera::UpdateWorldData is __thiscall with one stack argument
    using CameraUpdateFn = void (__fastcall*)(void* camera, void* unused, void* updateData);

    VrStereoRenderer* g_stereoRenderer = nullptr;

    // HUD groups shown on the panel in front of the head
    constexpr uintptr_t HeadHudGroups[] = {
      VrGame::HudMessages, VrGame::HudQuestReminder, VrGame::HudSubtitles,
      VrGame::HudRadiationMeter, VrGame::HudXpMeter, VrGame::HudSneakMeter,
      VrGame::HudBreathMeter };

    // HUD groups shown on the hands
    constexpr uintptr_t HandHudGroups[] = {
      VrGame::HudHitPoints, VrGame::HudActionPoints, VrGame::HudAmmoTypeLabel,
      VrGame::HudConditionArrows, VrGame::HudInfo };

    // Head pose used to place the panel before the headset reported one:
    // standing at the origin and looking ahead
    constexpr float DefaultHeadHeight = 1.6f;

    // Head rotation the culling view allows for on every side, in radians:
    // the game culls with the head pose of the previous frame
    constexpr float CullingMargin = 0.1745329f;

    // Steepest slope of the line from the head to a dialogue's speaker that
    // the panel follows, in radians
    constexpr float MaxSpeakerPanelPitch = 0.7853982f;

    // Lowest the head may look and still look ahead, as the sine of the
    // angle below level (15 degrees), see updatePipBoyGaze
    constexpr float MaxLookAheadDrop = 0.2588190f;

    // The sound the game's menus play when the cursor comes onto a button
    constexpr char FocusSound[] = "UIMenuFocus";

    // Frames, counted once the Pip-Boy is closed, during which the game's
    // Pip-Boy control cannot reopen it after the gaze pressed back
    constexpr uint32_t PipBoyBackReleaseFrames = 3;

    // Pulse on the right controller when a melee swing hits, stronger for
    // a power attack, with its duration in nanoseconds
    constexpr float   MeleeHitHaptic      = 0.5f;
    constexpr float   MeleePowerHaptic    = 1.0f;
    constexpr int64_t MeleeHapticDuration = 40'000'000;

    // Short tick on the right controller when a power attack is charged
    constexpr float   ChargedHaptic         = 0.3f;
    constexpr int64_t ChargedHapticDuration = 15'000'000;

    constexpr uint32_t MaxLoggedPowerHits = 200;

    // Pulses of a throw by hand: a faint one on the left controller when it
    // takes the pin or the lighter reaches the fuse, a firm one when the
    // weapon is armed, and one on the right controller when it leaves
    constexpr float   ThrowTouchHaptic    = 0.15f;
    constexpr float   ThrowArmedHaptic    = 0.6f;
    constexpr float   ThrowReleaseHaptic  = 0.4f;
    constexpr int64_t ThrowHapticDuration = 25'000'000;

    // Pulses of the manual reload: on the left controller when it takes a
    // magazine, on both when the magazine goes in, a faint one when the
    // magazine enters or leaves its well, and a long dull one when no
    // rounds are left behind the back, unlike any other
    constexpr float   MagazineTakenHaptic    = 0.4f;
    constexpr float   MagazineInsertedHaptic = 0.7f;
    constexpr float   MagazineFaintHaptic    = 0.15f;
    constexpr int64_t MagazineHapticDuration = 25'000'000;
    constexpr float   NoRoundsHaptic         = 0.3f;
    constexpr int64_t NoRoundsHapticDuration = 150'000'000;

    // Pulses of the right hand at the holster: a light one when it gets
    // there, a firm one when the weapon goes in or comes out
    constexpr float   HolsterReachedHaptic   = 0.15f;
    constexpr float   HolsterHaptic          = 0.6f;
    constexpr int64_t HolsterHapticDuration  = 25'000'000;

    // A hand taking hold of an object, and letting go of it
    constexpr float   GrabHaptic             = 0.4f;
    constexpr float   ReleaseHaptic          = 0.1f;
    constexpr int64_t GrabHapticDuration     = 20'000'000;

    // The quick wheel opens with the right stick pushed this far down (or
    // up, see vrChooseQuickWheelStick), and stays open while it is pushed
    // at least this far any way
    constexpr float   WheelOpenDeflection    = 0.6f;
    constexpr float   WheelKeepDeflection    = 0.3f;

    // Pulses of the quick wheel and of the ammunition in the left hand:
    // a tick for each cell or type, a firm one when it is used, a long dull
    // one when it is refused
    constexpr float   QuickTickHaptic        = 0.12f;
    constexpr int64_t QuickTickDuration      = 12'000'000;
    constexpr float   QuickUsedHaptic        = 0.5f;
    constexpr int64_t QuickUsedDuration      = 30'000'000;

    /**
     * \brief Checks whether a state has no 3D scene and is shown on the panel
     */
    bool showsPanel(VrGameStateKind state) {
      return state == VrGameStateKind::MainMenu
          || state == VrGameStateKind::Loading;
    }

    /**
     * \brief Converts a rectangle in interface units to pixels of an image
     */
    RECT interfaceToPixels(const VrInterfaceRect& rect, float scale, const D3DSURFACE_DESC& desc) {
      return {
        std::clamp(LONG(std::lround(rect.left   * scale)), LONG(0), LONG(desc.Width)),
        std::clamp(LONG(std::lround(rect.top    * scale)), LONG(0), LONG(desc.Height)),
        std::clamp(LONG(std::lround(rect.right  * scale)), LONG(0), LONG(desc.Width)),
        std::clamp(LONG(std::lround(rect.bottom * scale)), LONG(0), LONG(desc.Height)) };
    }

    /**
     * \brief Size of the interface's panel images for the game's frame
     */
    VrExtent interfaceExtent(const D3DSURFACE_DESC& frame) {
      return vrComputeInterfaceExtent({ frame.Width, frame.Height });
    }

    VrInterfaceRect pixelsToRect(const RECT& rect) {
      return { float(rect.left), float(rect.top), float(rect.right), float(rect.bottom) };
    }

    RECT rectToPixels(const VrInterfaceRect& rect) {
      return { LONG(rect.left), LONG(rect.top), LONG(rect.right), LONG(rect.bottom) };
    }

    SwapFn            g_originalSwap            = reinterpret_cast<SwapFn>(VrGame::Swap);
    RenderInterfaceFn g_originalRenderInterface = reinterpret_cast<RenderInterfaceFn>(VrGame::RenderInterface);
    uintptr_t         g_previousRenderInterface = VrGame::RenderInterface;
    InterfaceCullFn   g_originalInterfaceCull   = reinterpret_cast<InterfaceCullFn>(VrGame::InterfaceCull);
    AccumTaskFn       g_originalAccumTask       = reinterpret_cast<AccumTaskFn>(VrGame::AddAccumTask);
    PlaceCameraFn     g_originalPlaceCamera     = reinterpret_cast<PlaceCameraFn>(VrGame::PlaceCamera);
    CameraUpdateFn    g_originalCameraUpdate    = reinterpret_cast<CameraUpdateFn>(VrGame::CameraUpdateWorldData);

  }


  VrStereoRenderer::VrStereoRenderer(IVRBackend& backend, IDirect3DDevice9* device,
    bool showPreview, const VrPanelConfig& panel)
  : m_backend(backend), m_device(device), m_showPreview(showPreview), m_panelConfig(panel),
    m_submitter(device, backend), m_controls(backend) { }


  VrStereoRenderer::~VrStereoRenderer() {
    // The patched calls stay in place and fall through to the game's own code
    g_stereoRenderer = nullptr;
    // Other mods must not keep a pose or an open microphone from a renderer gone
    vrSetBodyPose(nullptr, nullptr, nullptr);
    vrSetVoiceGestureState(-1);
    hidePanel();
    hideHud();
    hideHandHud();
    m_submitter.finish();
  }


  std::unique_ptr<VrStereoRenderer> VrStereoRenderer::install(
          IVRBackend&           backend,
          IDirect3DDevice9*     device,
          bool                  showPreview,
    const VrPanelConfig&        panel,
    const VrTurnConfig&         turn,
          bool                  weaponInHand,
    const VrGameTimerConfig&    timer,
    const VrRenderPassConfig&   passes,
    const VrDeveloperConfig&    developer,
    const VrSwingConfig&        swing,
    const VrTexts&              texts) {
    if (g_stereoRenderer)
      return nullptr;

    // Every hook forwards to the game's own function while no renderer is
    // active, so a patch that stays in place after a later one failed is inert
    bool patched = VrGameMemory::redirectCall(VrGame::SwapCallSite, VrGame::Swap,
      reinterpret_cast<const void*>(&VrStereoRenderer::swapHook));

    // JohnnyGuitar holds this call for its camera overlays
    patched = patched && VrGameMemory::chainCall(VrGame::RenderInterfaceCallSite,
      VrGame::RenderInterface, reinterpret_cast<const void*>(&VrStereoRenderer::renderInterfaceHook),
      &g_previousRenderInterface);

    patched = patched && VrGameMemory::redirectCall(VrGame::InterfaceCullCallSite,
      VrGame::InterfaceCull, reinterpret_cast<const void*>(&VrStereoRenderer::interfaceCullHook));

    patched = patched && VrGameMemory::redirectCall(VrGame::InterfaceAccumTaskCallSite,
      VrGame::AddAccumTask, reinterpret_cast<const void*>(&VrStereoRenderer::accumTaskHook));

    for (uintptr_t site : VrGame::PlaceCameraCallSites) {
      patched = patched && VrGameMemory::redirectCall(site, VrGame::PlaceCamera,
        reinterpret_cast<const void*>(&VrStereoRenderer::placeCameraHook));
    }

    patched = patched && VrGameMemory::redirectVirtual(VrGame::CameraUpdateWorldDataSlot,
      VrGame::CameraUpdateWorldData, reinterpret_cast<const void*>(&VrStereoRenderer::cameraUpdateHook));

    if (!patched) {
      Logger::info("VR: The game's frame code was not found, stereo rendering is disabled");
      return nullptr;
    }

    std::unique_ptr<VrStereoRenderer> renderer(new VrStereoRenderer(backend, device, showPreview, panel));

    if (!renderer->m_gameState.initialize())
      Logger::info("VR: The game state flags were not found, game state changes are not logged");

    renderer->m_hudAvailable = renderer->m_hudLayers.initialize();
    renderer->m_tileTextureRetry.initialize();
    renderer->m_pipBoyIcons.initialize();

    if (!renderer->m_hudAvailable)
      Logger::info("VR: The HUD layout was not found, the HUD is not shown in the headset");
    else if (!renderer->m_hudLayers.menusFound())
      Logger::info("VR: The menu list was not found, HUD messages are not shown while a menu is open");

    renderer->m_hudMetersAvailable = renderer->m_hudAvailable && renderer->m_hudLayers.rectsFound()
      && renderer->m_hudMeters.initialize();

    if (renderer->m_hudAvailable && !renderer->m_hudMetersAvailable)
      Logger::info("VR: The radiation, XP and sneak meters' layout was not found, they are shown where the game places them on the HUD panel");

    renderer->m_handHudAvailable = renderer->m_hudAvailable && renderer->m_hudLayers.rectsFound();
    renderer->m_promptAvailable  = renderer->m_handHudAvailable
      && renderer->m_activateTarget.initialize();

    if (!renderer->m_handHudAvailable)
      Logger::info("VR: The health bar, compass, action points, ammunition and interaction prompt are not shown in the headset");
    else if (!renderer->m_promptAvailable)
      Logger::info("VR: The activation target was not found, the interaction prompt is not shown in the headset");
    else if (!renderer->m_promptIcon.initialize())
      Logger::info("VR: The prompt's button icon was not found, the prompt shows the activate button at both hands");

    if (!renderer->m_menuScenes.initialize())
      Logger::info("VR: The menu scene functions were not found, menus such as lockpicking show no 3D model in the headset");

    renderer->m_menuBackgroundFound =VrGameMemory::matches(VrGame::StaticMenuBackgroundReadSite,
        VrGame::StaticMenuBackgroundRead, sizeof(VrGame::StaticMenuBackgroundRead))
      && VrGameMemory::readable(VrGame::StaticMenuBackground, 1);

    if (!renderer->m_menuBackgroundFound)
      Logger::info("VR: The menu background setting was not found, menus may show a frozen image of the world");

    renderer->m_controls.setHeadLook(VrHeadLook::install(turn));

    auto sneak = VrSneak::install();

    if (!sneak)
      Logger::info("VR: The player's sneak state was not found, the player sneaks with the sneak button only");

    renderer->m_controls.setSneak(std::move(sneak));

    if (weaponInHand)
      renderer->m_weaponHand = VrWeaponHand::install();

    // The blade is measured where the weapon is drawn in the hand
    if (renderer->m_weaponHand)
      renderer->m_meleeSwing = VrMeleeSwing::install(swing);

    if (renderer->m_weaponHand)
      renderer->m_handThrow = VrHandThrow::install(*renderer->m_weaponHand);

    if (!renderer->m_handThrow)
      Logger::info("VR: Grenades and thrown weapons are thrown by the game's animation, as with a gamepad");

    if (!renderer->m_meleeSwing)
      Logger::info("VR: Melee weapons are swung by the game's animation, as with a gamepad");
    else
      renderer->m_powerRules = VrPowerAttackRules::install(swing.powerCost);

    if (renderer->m_meleeSwing && !renderer->m_powerRules)
      Logger::warn("VR: The game's power attack rules were not found, melee swings are never power attacks");

    renderer->m_painter    = std::make_unique<VrPainter>(device);
    renderer->m_chargeRing = std::make_unique<VrChargeRing>(*renderer->m_painter, backend);
    if (panel.quickWheel)
      renderer->m_quickWheel = std::make_unique<VrQuickWheel>(*renderer->m_painter, backend, renderer->m_gameImages);
    else
      Logger::info("VR: The quick wheel is off (d3d9.vrQuickWheel)");
    renderer->m_ammoLabel  = std::make_unique<VrAmmoLabel>(*renderer->m_painter, backend, renderer->m_gameImages);
    renderer->m_pipBoyHint = std::make_unique<VrPipBoyHint>(*renderer->m_painter, backend, renderer->m_gameImages,
      texts.text("pipboy.close", "Close"));
    renderer->m_pipBoyHint->setSubmitter(&renderer->m_submitter);
    renderer->m_pipBoyLampBar = std::make_unique<VrPipBoyLampBar>(*renderer->m_painter, backend, renderer->m_gameImages);
    renderer->m_pipBoyLampBar->setSubmitter(&renderer->m_submitter);

    if (panel.buttonLegend) {
      renderer->m_buttonLegend = std::make_unique<VrButtonLegend>(*renderer->m_painter, backend,
        renderer->m_gameImages, panel.buttonLegendSize);
      renderer->m_buttonLegend->setSubmitter(&renderer->m_submitter);
      Logger::info("VR: The button legend is on (d3d9.vrButtonLegend), it shows above the hand looked at");
    }
    renderer->m_pipBoyArmTexture = std::make_unique<VrPipBoyArmTexture>(device);
    renderer->m_caravanValues = std::make_unique<VrCaravanValues>(*renderer->m_painter, backend, renderer->m_gameImages);

    renderer->m_controls.setVoiceGestureMode(panel.voiceGesture);
    renderer->m_controls.setQuicksaveGesture(panel.quicksaveGesture && VrMenuCursor::quicksaveAvailable());
    renderer->m_controls.setStickUpJump(panel.stickUpJump);

    if (panel.stickUpJump)
      Logger::info("VR: Pushing the right stick up jumps (d3d9.vrStickUpJump)");

    renderer->m_recenterKey    = VrHotkey(panel.recenterKey);
    renderer->m_recenteredText = texts.text("recenter.done", "Recentered");
    renderer->m_postToggleKey  = VrHotkey(panel.postToggleKey);
    renderer->m_postOnText     = texts.text("postprocess.on", "Post-processing: ON");
    renderer->m_postOffText    = texts.text("postprocess.off", "Post-processing: OFF");
    renderer->m_hudMessageFound = VrGameMemory::matches(VrGame::ShowHudMessage,
      VrGame::ShowHudMessagePrologue, sizeof(VrGame::ShowHudMessagePrologue));

    if (panel.quicksaveKey && !VrMenuCursor::quicksaveAvailable())
      Logger::warn("VR: d3d9.vrQuicksaveKey is set, but the game's quicksave was not found; the key does nothing");
    else
      renderer->m_quicksaveKey = VrHotkey(panel.quicksaveKey);

    if (renderer->m_hudAvailable) {
      renderer->m_worldTiles = std::make_unique<VrWorldTiles>(*renderer->m_painter, backend, renderer->m_gameImages);
      renderer->m_worldTiles->setSubmitter(&renderer->m_submitter);

      if (renderer->m_worldTiles->initialize())
        renderer->m_worldTiles->setConfig(panel.worldTiles, panel.hudHeadTiles, panel.hudStandTiles, panel.hudStand);
      else
        renderer->m_worldTiles = nullptr;
    }

    // The compass's panel also carries the health bar, the meters, the
    // ammunition and the quest's text
    // It also reads the quest's targets for their marker in the world
    if (panel.compass.enabled || panel.compass.health || panel.compass.ammo || panel.compass.actionPoints
     || panel.compass.radiation || panel.compass.questText || panel.questMarker.enabled) {
      renderer->m_compass = std::make_unique<VrCompass>(*renderer->m_painter, backend, renderer->m_gameImages);
      renderer->m_compass->setSubmitter(&renderer->m_submitter);

      if (renderer->m_compass->initialize()) {
        renderer->m_compass->setConfig(panel.compass);
        renderer->m_compass->setTargetsWanted(panel.questMarker.enabled);
      } else {
        renderer->m_compass = nullptr;
      }
    }

    if (renderer->m_compass && panel.questMarker.enabled) {
      renderer->m_questMarker = std::make_unique<VrQuestMarker>(*renderer->m_painter, backend, renderer->m_gameImages);
      renderer->m_questMarker->setSubmitter(&renderer->m_submitter);
      renderer->m_questMarker->setConfig(panel.questMarker);
    }

    if (VrGameConsole::install())
      renderer->m_terminal = std::make_unique<VrConsoleTerminal>(*renderer->m_painter, backend, texts);

    if (VrOcclusionCulling::pluginLoaded()) {
      renderer->m_occlusionPluginNotice = texts.text("occlusion.plugin",
        "Uninstall the Occlusion Culling plugin: in VR it gives both eyes the same answers. "
        "FNVVR has its own, made for VR.");
    }

    if (VrGameTextEdit::install())
      renderer->m_textFieldKeyboard = std::make_unique<VrTextFieldKeyboard>(
        *renderer->m_painter, backend, renderer->m_gameImages, texts);

    renderer->m_handPick = VrHandActivatePick::install();

    if (!renderer->m_handPick)
      Logger::info("VR: The activation pick was not found, the activation target follows the view");

    renderer->m_skyAnchor = VrSkyAnchor::install();

    if (!renderer->m_skyAnchor)
      Logger::warn("VR: The sky placement was not found, the sky is drawn around the camera instead of each eye");

    if (!VrTreeLeaves::install())
      Logger::warn("VR: The SpeedTree leaf shader was not found, tree leaves turn with the head");

    VrStereoRenderer* self = renderer.get();
    renderer->m_cullingCamera = VrCullingCamera::install(
      [self] (VrGameCameraPose& pose, VrGameFrustum& frustum) { return self->cullingView(pose, frustum); });

    // The gaze finds the Pip-Boy's screen through the free left hand's pose
    renderer->m_pipBoyGazeAvailable = renderer->m_weaponHand && renderer->m_pipBoyControl.initialize();

    if (!renderer->m_pipBoyGazeAvailable)
      Logger::info("VR: The Pip-Boy does not open when the left forearm is looked at");

    renderer->m_pipBoyRender = VrPipBoyRender::install(
      [self] (const VrVector3* shift) { self->setScreenPass(shift); });

    renderer->m_pipBoyAnimation = VrPipBoyAnimation::install();

    // The finger is measured on the drawn model, which VrWeaponHand places
    if (renderer->m_weaponHand)
      renderer->m_pipBoyTouch = VrPipBoyTouchGame::install();

    if (!renderer->m_pipBoyAnimation)
      Logger::info("VR: The Pip-Boy animation waits were not found, the arm is raised and lowered as in the game");

    renderer->m_weaponDrawn = VrWeaponDrawn::install();

    if (!renderer->m_weaponDrawn)
      Logger::info("VR: The weapon draw code was not found, the weapon is drawn and holstered as in the game");

    // Items of the quick wheel with B42 Inject's animations are consumed
    // by hand
    renderer->m_consumables = VrConsumables::install(texts);

    if (renderer->m_consumables && renderer->m_quickWheel) {
      renderer->m_quickWheel->setConsumer([self] (uint32_t slot, const VrHotKeyItem& item) {
        return self->m_consumables->begin(slot, item);
      });
    }

    renderer->m_comfortSettings = VrComfortSettings::install();

    if (!renderer->m_comfortSettings)
      Logger::info("VR: The idle and kill camera settings were not found, the game may leave the first person");

    renderer->m_fadersOverlaid = renderer->m_faderOverlay.initialize() && VrFaderSize::install();

    VrWaterReflection::install();

    renderer->m_roomscale = VrRoomscale::install();

    if (!renderer->m_roomscale) {
      Logger::info("VR: The player's move was not found, the capsule does not follow the head");
      Logger::info("VR: The player's move hook is unavailable, sprinting is disabled");
    } else {
      auto sprint = VrSprint::install();

      if (!sprint)
        Logger::info("VR: The player's movement state was not found, sprinting is disabled");

      renderer->m_controls.setSprint(std::move(sprint));
    }

    renderer->m_bodyView = VrBodyView::install();

    if (!renderer->m_bodyView)
      Logger::info("VR: The temporary third person was not found, sitting down is seen from behind the player");

    renderer->m_npcGaze = VrNpcGaze::install();

    if (!renderer->m_npcGaze)
      Logger::info("VR: The player's look-at location was not found, actors look at the game's camera");

    renderer->m_manualReload = VrManualReload::install();

    if (!renderer->m_manualReload)
      Logger::info("VR: The player's reload was not found, the weapons are reloaded as in the game");

    renderer->m_physicsGrab = VrPhysicsGrab::install();

    if (renderer->m_physicsGrab) {
      renderer->m_controls.setGrabByHands(true);
      renderer->m_npcReaction = VrNpcReaction::install();

      if (!renderer->m_npcReaction)
        Logger::info("VR: The game's comments on the player's actions were not found, grabbed actors do not react");

      renderer->m_physicsGrab->setNpcReaction(renderer->m_npcReaction.get());

      // Objects are struck while Havok is idle, in the player's update
      if (renderer->m_meleeSwing) {
        renderer->m_meleeObjectHit = VrMeleeObjectHit::install();

        if (renderer->m_meleeObjectHit) {
          VrMeleeObjectHit* objectHit = renderer->m_meleeObjectHit.get();
          renderer->m_meleeSwing->setObjectHit(objectHit);
          renderer->m_physicsGrab->setPlayerUpdateTask([objectHit] (uint8_t* player, float dt) {
            objectHit->run(player, dt);
          });
        } else {
          Logger::info("VR: The game's melee hits on objects were not found, swings only hit actors");
        }
      }
    } else
      Logger::info("VR: The game's grab was not found, the right grip grabs as the game's grab key");

    if (renderer->m_manualReload && renderer->m_weaponHand) {
      renderer->m_partHighlight = VrPartHighlight::install(
        [self] (uint8_t*& root, std::vector<uint8_t*>& parts, VrGameWorldTransforms& drawn) {
          return self->m_weaponHand->takeHighlight(root, parts, drawn);
        });

      if (!renderer->m_partHighlight)
        Logger::info("VR: The game's V.A.T.S. highlight was not found, the weapon's parts to work do not glow");
    }

    if (developer.enabled) {
      renderer->m_developerMode = VrDeveloperMode::install(developer.weaponTypes);

      if (renderer->m_developerMode) {
        std::string types;

        for (uint32_t type = 0; type < VrWeaponTypeCount; type++) {
          if (developer.weaponTypes & (1u << type))
            types += str::format(types.empty() ? "" : ", ", vrWeaponTypeName(type));
        }

        Logger::info(str::format("VR: Developer mode is on: god mode, unlimited ammunition and the weapons of type ",
          types.empty() ? "(none)" : types, " after each loading screen"));
      } else
        Logger::warn("VR: The functions the developer mode calls were not found, it is off");
    }

    renderer->m_gameTimer = VrGameTimer::install(timer);

    renderer->m_renderPasses = VrRenderPasses::install(passes,
      [self] (VrGameCameraPose& pose, VrGameFrustum& frustum) { return self->sharedPassView(pose, frustum); });

    if (!renderer->m_renderPasses)
      Logger::info("VR: The world render's passes were not found, they are drawn for each eye and not timed");

    renderer->m_spikeLogWanted = passes.spikeLog && renderer->m_renderPasses;
    renderer->m_cpuSamplesWanted = passes.cpuSamples;

    if (passes.gpuTimings) {
      renderer->m_gpuTimer = VrGpuTimer::create(device);

      if (!renderer->m_gpuTimer)
        Logger::warn("VR: The device has no timestamp queries, GPU timings are off");
      else if (renderer->m_renderPasses)
        renderer->m_renderPasses->setGpuTimer(renderer->m_gpuTimer.get());
    }

    renderer->m_repeatedPasses = VrRepeatedPasses::install();

    if (!renderer->m_repeatedPasses)
      Logger::info("VR: The game's timers were not found, time moves on in every eye's world pass");

    if (renderer->m_renderPasses) {
      renderer->m_foveation = VrFoveation::create(device, passes.foveationZones);
      renderer->m_foveationTestGaze = passes.foveationTestGaze;

      renderer->m_renderPasses->setWorldCallbacks(
        [self] (uint32_t eye) {
          if (self->m_foveation)
            self->m_foveation->beginWorld(eye);

          if (self->m_occlusion)
            self->m_occlusion->beginWorld(eye);
        },
        [self] {
          if (self->m_foveation)
            self->m_foveation->endWorld();

          if (self->m_occlusion)
            self->m_occlusion->endWorld();
        });
    }

    renderer->m_scopeGame = VrScopeGame::install();

    if (renderer->m_weaponHand && renderer->m_renderPasses) {
      renderer->m_scopeRender = VrScopeRender::install(device, passes.scopeResolution);

      if (renderer->m_scopeRender) {
        std::string corrections;

        if (VrOptionsFile::readText(L"scopes.ini", corrections)) {
          size_t count = renderer->m_weaponHand->scopeTable().parse(corrections);
          Logger::info(str::format("VR: ", count, " scope places read from fnvvr\\scopes.ini"));
        }

        renderer->m_renderPasses->setAfterFirstPerson([self] { self->drawScopeLens(); });
        renderer->m_weaponHand->setScopesEnabled(renderer->m_scopesEnabled);
      }
    }

    if (!renderer->m_gameTimer)
      Logger::info("VR: The game's frame timer update was not found, it is not measured");

    g_stereoRenderer = renderer.get();
    return renderer;
  }


  void __fastcall VrStereoRenderer::swapHook(
          void*                 main,
          void*                 unused) {
    if (g_stereoRenderer)
      g_stereoRenderer->renderFrame(main);
    else
      g_originalSwap(main, nullptr);
  }


  void __fastcall VrStereoRenderer::renderInterfaceHook(
          void*                 interfaceManager,
          void*                 unused,
          void*                 arg0,
          uint32_t              arg1) {
    // The 3D image is complete here and the interface is not drawn yet
    if (g_stereoRenderer) {
      g_stereoRenderer->captureEye();

      uint32_t eye = g_stereoRenderer->m_eye;
      uint32_t token = eye != NoEye
        ? g_stereoRenderer->gpuBegin(VrGpuSection::pass(eye, VrRenderPass::Interface))
        : VrGpuTimer::NoToken;

      bool drawn = g_stereoRenderer->renderLayer(interfaceManager, arg0, arg1);
      g_stereoRenderer->gpuEnd(token);

      if (drawn)
        return;
    }

    reinterpret_cast<RenderInterfaceFn>(g_previousRenderInterface)(interfaceManager, nullptr, arg0, arg1);
  }


  void __cdecl VrStereoRenderer::interfaceCullHook(
          void*                 camera,
          void*                 sceneGraph,
          void*                 data) {
    if (g_stereoRenderer)
      g_stereoRenderer->isolateHud();

    g_originalInterfaceCull(camera, sceneGraph, data);
  }


  void __fastcall VrStereoRenderer::accumTaskHook(
          void*                 manager,
          void*                 unused,
          uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4,
          uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8) {
    if (g_stereoRenderer)
      g_stereoRenderer->isolateHud();

    g_originalAccumTask(manager, nullptr, a0, a1, a2, a3, a4, a5, a6, a7, a8);
  }


  void __fastcall VrStereoRenderer::placeCameraHook(
          void*                 main,
          void*                 unused) {
    if (g_stereoRenderer && g_stereoRenderer->m_eyeView && g_stereoRenderer->m_weaponHand)
      g_stereoRenderer->m_weaponHand->beforePlaceCamera(main, g_stereoRenderer->m_eyePosition);

    g_originalPlaceCamera(main, nullptr);

    if (g_stereoRenderer && g_stereoRenderer->m_eyeView)
      g_stereoRenderer->applyEyePose();
  }


  void __fastcall VrStereoRenderer::cameraUpdateHook(
          void*                 camera,
          void*                 unused,
          void*                 updateData) {
    g_originalCameraUpdate(camera, nullptr, updateData);

    if (g_stereoRenderer && g_stereoRenderer->m_eyeView
     && g_stereoRenderer->m_renderCamera.isCamera(camera))
      g_stereoRenderer->applyEyePose();
  }


  VrPresentMode VrStereoRenderer::onPresent(IDirect3DSwapChain9* swapchain) {
    if (m_eye == 0)
      return VrPresentMode::Drop;

    bool paced = m_swapped && m_paced;

    if (m_eye == NoEye) {
      // No main loop frame came before: a movie, or the game's start before
      // its main loop, which runs on the thread that will be the main one
      bool outsideLoop = !m_swapped
        && (!m_mainThread || m_mainThread == GetCurrentThreadId());

      if (outsideLoop && m_mainThread)
        updateBlockedInput();

      m_swapped = false;
      updatePanel(swapchain);

      if (outsideLoop && m_backend.panelsNeedFrames())
        paced = endFrameOutsideLoop();
    }

    if (!paced)
      return VrPresentMode::Game;

    if (!m_loggedImmediatePresent) {
      Logger::info("VR: Frames paced by the headset are presented to the window without waiting for its vertical blank");
      m_loggedImmediatePresent = true;
    }

    return VrPresentMode::Immediate;
  }


  void VrStereoRenderer::renderFrame(void* main) {
    m_mainThread   = GetCurrentThreadId();

    // Before the frame begins: nothing is drawn yet
    updateSpectator();

    // The body pose for other mods holds only while frames set it again
    // (updateBodyPose): not on loading screens, menus or frames not drawn.
    // Cleared here only when the last frame did not set it, so that a reader
    // on another thread does not see it gone while this frame waits
    if (!m_bodyPoseSet)
      vrSetBodyPose(nullptr, nullptr, nullptr);
    m_bodyPoseSet = false;

    if (m_cpuSamplesWanted) {
      m_cpuSamplesWanted = false;
      m_cpuSampler = VrCpuSampler::start(m_mainThread);

      if (m_cpuSampler && m_renderPasses)
        m_renderPasses->setCpuSampler(m_cpuSampler.get());
    }

    VrCpuPhaseScope framePhase(m_cpuSampler.get(), uint8_t(VrCpuPhase::Frame));
    m_swapped      = true;
    m_paced        = false;
    m_blockedInput = false;

    if (m_repeatedPasses)
      m_repeatedPasses->beginFrame();

    disableStaticMenuBackground();

    m_tileTextureRetry.update();

    VrGameStateKind state = readGameState();

    // The grips page through the open Pip-Boy, see VrControls
    m_pipBoyIcons.update(state == VrGameStateKind::PipBoy);

    if (m_comfortSettings)
      m_comfortSettings->update(state == VrGameStateKind::InGame, m_weaponHand && m_weaponHand->hidesModel());

    if (m_developerMode)
      m_developerMode->update(state);

    if (m_manualReload)
      m_manualReload->update();

    if (showsPanel(state)) {
      m_layer = InterfaceLayer::None;
      hideHud();
      hideHandHud();
      m_powerCharge.reset();
      m_powerRefusal.reset();

      if (m_chargeRing)
        m_chargeRing->hide();

      // Drawn only on stereo frames, see showWorldHud
      if (m_compass)
        m_compass->hide();

      if (m_questMarker)
        m_questMarker->hide();

      if (m_buttonLegend)
        m_buttonLegend->hide();

      if (m_worldTiles)
        m_worldTiles->hide();

      hideQuickPanels();
      renderPanelFrame(main, state);
      return;
    }

    if (m_weaponDrawn && state == VrGameStateKind::InGame)
      m_weaponDrawn->update();

    m_layer = chooseLayer(state);
    m_hudRendered  = false;
    m_handHudRendered = false;
    m_menuRendered = false;
    m_pipBoyPanelDrawn = false;
    m_overPipBoy   = state == VrGameStateKind::PipBoy;
    m_menuDrawn    = !m_overPipBoy;
    m_dialogueSpeaker = m_controls.takeDialogueSpeaker();

    // The panel is placed again when it switches from the whole frame to a
    // menu drawn in game
    if (m_layer != InterfaceLayer::Menu || !m_panelShowsMenu)
      hidePanel();

    if (m_texturesFailed || !m_renderCamera.acquire() || !createEyeTextures()) {
      g_originalSwap(main, nullptr);
      return;
    }

    VrFrameTiming timing = waitFrame();
    VrD3D9Bridge::beginFrame(m_device, m_backend);
    m_paced = timing.paced;
    countFrame(timing);
    showOcclusionPluginNotice(state);

    if (!timing.shouldRender) {
      VrD3D9Bridge::submitEmptyFrame(m_device, m_backend, timing.predictedDisplayTime);
      g_originalSwap(main, nullptr);
      return;
    }

    if (FAILED(m_device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &m_gameTarget))) {
      VrD3D9Bridge::submitEmptyFrame(m_device, m_backend, timing.predictedDisplayTime);
      g_originalSwap(main, nullptr);
      return;
    }

    VrInputState input = m_backend.pollInput(timing.predictedDisplayTime);
    trackHead(input);

    // The recenter key: the view is set again as at the start, from where the
    // head is and looks now
    bool recenter = m_recenterKey.update(m_recenterKey.enabled()
      && (GetAsyncKeyState(m_recenterKey.key()) & 0x8000) != 0);

    if (recenter && input.isHeadTracked && m_hasReference)
      m_hasReference = false;
    else
      recenter = false;

    if (!m_hasReference && input.isHeadTracked) {
      m_reference    = vrMakeRecenterReference(input.headPose);
      m_hasReference = true;
    }

    if (recenter) {
      Logger::info("VR: Recentered by the recenter key");

      if (m_hudMessageFound) {
        using ShowHudMessageFn = uint32_t (__cdecl*)(const char* text, uint32_t emotion, const char* image,
          const char* sound, float seconds, uint32_t instant);
        reinterpret_cast<ShowHudMessageFn>(VrGame::ShowHudMessage)(m_recenteredText.c_str(), 0, nullptr, nullptr, 2.0f, 0);
      }
    }

    updatePostProcess();

    // The weapon hand decided on the previous frame whether the game aims,
    // the melee guard whether it blocks (the same control), and the gaze
    // whether the Pip-Boy closes
    if (m_weaponHand) {
      m_controls.setGameAim(m_weaponHand->wantsGameAim() || (m_meleeSwing && m_meleeSwing->wantsBlock()));

      if (m_scopeGame)
        m_scopeGame->setSteadied(m_weaponHand->leftHandOnWeapon());
    }

    m_shutterHeld = input.hasActions && input.actions.isPressed(VrAction::Attack);

    m_controls.setSwingsWithHand((m_meleeSwing && m_meleeSwing->swingsWithHand())
      || (m_handThrow && m_handThrow->throwsWithHand()));

    m_controls.setMenuBack(m_closePipBoy);

    // The prompt's hand was chosen on the previous frame too
    m_controls.setPromptAtLeftHand(m_promptShown && m_promptAt == VrHand::Left);
    m_controls.setLootListAt(m_promptShown && m_promptShowsLootList, m_promptAt);

    // A releases a locked-back slide while it would activate nothing
    m_controls.setSlideReleasable(!m_promptShown && !m_activateTarget.exists()
      && m_manualReload && m_manualReload->slideReleasable()
      && !(m_weaponDrawn && m_weaponDrawn->handsFree()));

    // The right grip switches the Pip-Boy light while the right hand is at it
    m_rightHandAtPipBoy = isRightHandAtPipBoy(input, state);
    m_controls.setRightHandAtPipBoy(m_rightHandAtPipBoy ? m_pipBoyControl.lightHoldTime() : 0.0f);
    // A at the Pip-Boy is the voice gesture's while it is on
    m_controls.setVoiceAtPipBoy(m_rightHandAtPipBoy);
    // B at the Pip-Boy quicksaves instead of jumping while it is on
    m_controls.setQuicksaveAtPipBoy(m_rightHandAtPipBoy);

    // The right grip holsters or draws at the holster, and the trigger does
    // not draw the holstered weapon
    m_controls.setRightHandAtHolster(m_holster.atHolster());

    // X changes the ammunition in the left hand, the quick wheel holds the
    // right stick
    m_controls.setReloadTaken(m_ammoInHand);
    m_controls.setRightStickTaken(m_quickWheel && m_quickWheel->isOpen());

    // The Pip-Boy inventory's hotkey wheel takes the navigation stick
    m_controls.setHotKeyWheelShown(state == VrGameStateKind::PipBoy && VrGameHotKeys::inventoryWheelShown());
    m_controls.setHandsFree(m_weaponDrawn && m_weaponDrawn->handsFree());

    float dt = float(timing.predictedPeriod) * 1e-9f;

    // Eating a corpse holds the stick from this frame's controls on
    if (m_bodyView)
      m_bodyView->updateMoveHold();

    m_controls.setMoveHeld(m_bodyView && m_bodyView->holdsMove());

    updateControls(input, state, true, dt);

    if (m_controls.switchesPipBoyLight() && !m_loggedPipBoyLight) {
      Logger::info("VR: The right grip at the Pip-Boy holds the Pip-Boy control to switch the light");
      m_loggedPipBoyLight = true;
    }

    auto views = m_backend.locateViews(timing.predictedDisplayTime);
    updateFoveation(views, dt);

    m_cullingFov    = vrComputeCullingFov(views[0].fov, views[1].fov, CullingMargin);
    m_hasCullingFov = true;

    m_gameCamera     = m_renderCamera.save();
    logGameFrustum();
    m_gameCameraPose = m_renderCamera.readPose();

    // The game placed its first-person model for its own camera
    VrGameCameraPose modelCamera = m_gameCameraPose;

    if (m_bodyView)
      m_bodyView->placeCamera(m_gameCameraPose, dt);

    // The game turned its camera with the head already
    bool headTurnsCamera = m_controls.updateCamera(m_gameCameraPose, dt);

    if (m_bodyView) {
      m_bodyView->finishCamera(m_gameCameraPose, headTurnsCamera, dt);

      // The frame the animation lets go of the head, the head's look starts
      // again from the view's heading
      float viewHeading = m_bodyView->viewHeading();
      bool holdsLook = m_bodyView->holdsLook();

      m_controls.holdBodyHeading(m_bodyView->movesView() || m_heldLook ? &viewHeading : nullptr);
      m_controls.holdLook(holdsLook);
      m_heldLook = holdsLook;
    }

    bool moveHeld = m_bodyView && m_bodyView->holdsMove();

    m_viewMoved = m_bodyView && m_bodyView->movesView();

    // A mini-game on an object of the world has brought the player to it. It
    // comes last: its heading is the object's, not the body's.
    if (const VrGameCameraPose* seat = m_minigames ? m_minigames->seatCamera() : nullptr) {
      m_gameCameraPose = *seat;
      m_viewMoved = true;
    } else if (m_minigames) {
      m_minigames->viewFrom(m_gameCameraPose);
    }

    if (m_roomscale && m_hasReference) {
      m_roomscale->update(m_reference, m_gameCameraPose, m_hasHeadPose ? &m_headPose : nullptr,
        state == VrGameStateKind::InGame && m_controls.cameraFollowsHead() && !m_viewMoved && !moveHeld);
    }

    updateNpcGaze();
    updateBodyPose(input, state);
    updateHolster(input, state);
    updateQuickWheel(input, state);
    updateConsumables(input, state, dt);
    updateWeaponHand(input, state, modelCamera, dt);
    updateManualReload(input, state, dt);
    updateAmmoChoice(input, state);
    updateMeleeSwing(input, state, dt);
    updatePunches(input, state, dt);
    updateHandThrow(input, state, dt);
    updatePhysicsGrab(input, state);
    updateHandPick(input, state);
    updatePipBoyGaze(input, state, dt);

    // The HUD tiles other mods anchor in the world, before the interface
    // passes hide them
    if (m_worldTiles)
      m_worldTiles->update();

    // Before the interface's tiles are updated for this frame
    D3DSURFACE_DESC targetDesc = { };
    m_gameTarget->GetDesc(&targetDesc);

    VrExtent interfaceSize = interfaceExtent(targetDesc);

    m_hudMetersPlaced = m_hudMetersAvailable
      ? m_hudMeters.place(vrComputeInterfaceSize(interfaceSize.width, interfaceSize.height).y)
      : VrHudMetersPlaced();

    if (m_gpuTimer)
      m_gpuTimer->beginFrame(m_frameId);

    uint32_t scopeGpu = gpuBegin(VrGpuSection::part(VrGpuFramePart::Scope));
    renderScope(state, main, views);
    gpuEnd(scopeGpu);

    m_minigameDrawn = { };

    // After the game's update, for both eyes only
    if (m_minigames)
      m_minigames->bendChallengerArm();

    // The arm's tabs name the grips while the eyes are drawn, see
    // VrPipBoyArmTexture
    if (m_pipBoyArmTexture && m_weaponHand)
      m_pipBoyArmTexture->beginDraw(m_weaponHand->pipBoyDevice(), m_gameImages);

    for (uint32_t eye = 0; eye < VrEyeCount; eye++) {
      m_eyeCopied[eye] = false;
      renderEye(eye, views[eye], main);
    }

    if (m_pipBoyArmTexture)
      m_pipBoyArmTexture->endDraw();

    if (m_minigames)
      m_minigames->restoreChallengerArm();

    if (m_renderPasses)
      m_renderPasses->endFrame();

    if (m_occlusion)
      m_occlusion->endFrame();

    if (m_spikeLog && m_renderPasses)
      m_spikeLog->setCpuPasses(m_frameId, m_renderPasses->lastFrame());

    m_renderCamera.restore(m_gameCamera);
    m_gameTarget = nullptr;

    if (!m_eyeCopied[0] || !m_eyeCopied[1]) {
      if (!m_loggedFailure) {
        Logger::err("VR: The game did not reach the interface while drawing an eye, the frame is dropped");
        m_loggedFailure = true;
      }

      if (m_gpuTimer)
        m_gpuTimer->cancelFrame();

      VrD3D9Bridge::submitEmptyFrame(m_device, m_backend, timing.predictedDisplayTime);
      return;
    }

    IDirect3DTexture9* eyes[VrEyeCount] = { m_eyeTextures[0].ptr(), m_eyeTextures[1].ptr() };

    uint32_t panelsGpu = gpuBegin(VrGpuSection::part(VrGpuFramePart::Panels));

    drawFaders(eyes);

    // The panels go to the runtime with the eyes, before them
    m_submitter.beginFrame();

    if (m_hudRendered)
      submitHud();
    else
      hideHud();

    if (m_handHudRendered)
      submitHandHud(input, dt);
    else
      hideHandHud();

    // In game only: the menus have their own button hints
    if (m_buttonLegend) {
      if (state == VrGameStateKind::InGame && input.hasActions)
        m_buttonLegend->update(m_hasHeadPose ? &m_headPose : nullptr, input.controllers.data(), dt);
      else
        m_buttonLegend->hide();
    }

    showWorldHud(views);

    // A menu keeps its last image for a frame where it was not drawn. The
    // console's terminal stands in front of the menu it is opened from,
    // and the runtime would draw the menu over it.
    if (m_terminal && m_terminal->showsScreen())
      hidePanel();
    else if (leftRenderedMenu(state))
      hidePanel();
    else if (m_menuRendered)
      submitMenu();
    else if (m_overPipBoy)
      hidePanel();

    // Given before the eyes' images: after them, the copy waits for their
    // whole frame on the GPU (5 ms)
    bool pipBoyHint = m_overPipBoy && m_menuRendered && m_pipBoyPanelDrawn && m_panelShown;

    if (pipBoyHint && m_pipBoyHint && m_pipBoyLampBar) {
      showPipBoyExtras();
    } else {
      m_pipBoyExtrasShown = false;

      if (m_pipBoyHint)
        m_pipBoyHint->hide();

      if (m_pipBoyLampBar)
        m_pipBoyLampBar->hide();
    }

    gpuEnd(panelsGpu);

    // The last commands before submitFrame's flush: the backend, the preview
    // and spectator windows and captures all get the result
    if (m_postProcess->active()) {
      uint32_t postGpu = gpuBegin(VrGpuSection::part(VrGpuFramePart::PostProcess));
      m_postProcess->apply(eyes);
      gpuEnd(postGpu);
    }

    if (VrTestHooks::enabled())
      publishPostProcess();

    if (m_gpuTimer)
      m_gpuTimer->endFrame();

    if (!m_submitter.submitFrame(eyes, views, timing.predictedDisplayTime) && !m_loggedFailure) {
      Logger::err("VR: The eye images could not be handed to the backend");
      m_loggedFailure = true;
    }

    // Also set while the panel shows the Pip-Boy's screen, so that looking
    // at the panel does not close the Pip-Boy: the back button does
    m_menuOverPipBoy = m_overPipBoy && m_menuRendered;
    m_pipBoyOnPanel  = m_overPipBoy && m_menuRendered && m_pipBoyPanelDrawn;
    // A menu over the Pip-Boy, such as a message box, is picked at the
    // cursor as on the other menus
    VrMenuCursor::setPipBoyPanel(m_pipBoyOnPanel && !m_menuDrawn, m_pipBoyCrop, m_pipBoyInside);

    if (m_preview) {
      // The emulator's preview draws the panels as the backend shows them:
      // let the frame's panels reach it first (emulator only)
      if (VrPreviewWindow::panels())
        m_submitter.finish();

      m_preview->present(eyes, views);
    }

    // The spectator draws the panels as the backend got them by the last
    // frame: a frame late with the submission thread, which no one watching
    // the monitor sees
    createSpectator();

    if (m_spectator)
      m_spectator->presentEyes(eyes, views);
  }


  void VrStereoRenderer::createSpectator() {
    // Once, and only on the thread that pumps the game's messages, which
    // owns the window: the main loop's, or before it the start's
    if (m_spectatorTried || (m_mainThread && m_mainThread != GetCurrentThreadId()))
      return;

    m_spectatorTried = true;

    // Opened from the small window on the desktop already
    if (m_spectator)
      return;

    m_spectator = VrSpectatorWindow::create(m_device, false);

    // The small window is there since the start without d3d9.vrSpectator, and
    // takes the spectator's place if that could not be created
    if (!m_spectator)
      VrStatusWindow::start();

    // Without the window nothing needs the panels: the recording would only
    // keep textures alive. The small window's button can still ask for it
    if (!m_spectator && !VrStatusWindow::enabled() && !VrPreviewWindow::panels())
      VrPreviewPanels::disable();
  }


  void VrStereoRenderer::updateSpectator() {
    switch (VrStatusWindow::spectatorStep(m_spectator != nullptr)) {
      case VrDesktopWindows::Step::Open:
        m_spectator = VrSpectatorWindow::create(m_device, true);
        VrStatusWindow::spectatorOpened(m_spectator != nullptr);
        break;

      case VrDesktopWindows::Step::Close:
        m_spectator = nullptr;
        VrStatusWindow::spectatorClosed();
        break;

      case VrDesktopWindows::Step::None:
        break;
    }

    // The panels stay recorded for a spectator window that may come: it
    // shows those that are not drawn anew. Hidden ones are let go, as the
    // spectator window does
    if (!m_spectator && VrPreviewPanels::enabled())
      VrPreviewPanels::releaseHidden();
  }


  void VrStereoRenderer::renderPanelFrame(void* main, VrGameStateKind state) {
    // The runtime draws the panel. The game draws one frame, which
    // onPresent copies to the panel. Waiting still paces the game to the
    // headset and provides the head pose the panel is placed with.
    VrFrameTiming timing = waitFrame();
    VrD3D9Bridge::beginFrame(m_device, m_backend);
    m_paced = timing.paced;
    countFrame(timing);
    // Answers of the world's last frames age while it is not drawn
    if (m_occlusion)
      m_occlusion->endFrame();

    VrInputState input = m_backend.pollInput(timing.predictedDisplayTime);
    trackHead(input);

    // No hand is at the Pip-Boy on a panel frame (a menu or loading screen)
    m_rightHandAtPipBoy = false;
    m_controls.setVoiceAtPipBoy(false);
    m_controls.setQuicksaveAtPipBoy(false);
    updateControls(input, state, false, float(timing.predictedPeriod) * 1e-9f);

    // Nothing in the world can be pointed at without the stereo view
    if (m_handPick)
      m_handPick->setRays({ });

    // Nor held
    if (m_physicsGrab) {
      for (uint32_t i = 0; i < VrHandCount; i++)
        m_physicsGrab->setHand(VrHand(i), nullptr, false, false, false, false);
    }

    if (m_npcGaze)
      m_npcGaze->setHead(nullptr);

    VrD3D9Bridge::submitEmptyFrame(m_device, m_backend, timing.predictedDisplayTime);

    g_originalSwap(main, nullptr);
  }


  void VrStereoRenderer::updateControls(const VrInputState& input, VrGameStateKind state, bool stereo, float dt) {
    if (m_minigames) {
      VrMinigameFrame frame;
      frame.head          = m_headPose;
      frame.stereo        = stereo && state == VrGameStateKind::Menu && m_hasHeadPose;
      frame.panelWidth    = m_panelConfig.hudWidth;
      frame.panelDistance = m_panelConfig.hudDistance;
      frame.dt            = dt;
      frame.hasReference  = m_hasReference;
      frame.reference     = m_reference;

      if (frame.stereo)
        frame.cameraHeight = m_renderCamera.readPose().position.z;

      frame.camera = m_gameCameraPose;

      Com<IDirect3DSurface9> backBuffer;
      D3DSURFACE_DESC desc = { };

      if (SUCCEEDED(m_device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer))
       && SUCCEEDED(backBuffer->GetDesc(&desc)) && desc.Width) {
        VrExtent panel = interfaceExtent(desc);
        frame.panelAspect = float(panel.height) / float(panel.width);
      }

      m_minigames->update(frame, input, m_controls.pointerSurfaceState());

      bool valuesShown = false;

      if (const VrCaravanBoard* board = m_minigames->caravanBoard())
        valuesShown = m_caravanValues && m_caravanValues->show(*board);
      else if (m_caravanValues)
        m_caravanValues->hide();

      m_minigames->setCaravanValuesShown(valuesShown);

      m_controls.setMinigamePad(m_minigames->pad());
      m_controls.setPointerSurface(m_minigames->surface());
      m_menuScenes.leaveToEyes(m_minigames->menuId(), m_minigames->showsRenderedMenu());
    }

    // The sign and the lamp bar around the Pip-Boy's panel take the lasers
    if (m_pipBoyExtrasShown && m_pipBoyOnPanel) {
      clickPipBoyExtras();
      pagePipBoy();
      m_controls.setPointerSurface(&m_pipBoyExtras);
    } else {
      m_pipBoyPager.cancel();
      m_pipBoyExtrasTrigger = false;
      m_pipBoyHintHovered   = false;
    }

    VrPose head;
    head.position.y = DefaultHeadHeight;

    if (m_hasHeadPose)
      head = m_headPose;

    // The console's terminal and the text field's keyboard share the
    // lasers' terminal panel, the console first; the text field's keyboard
    // reads what the lasers did on it in the last update
    const VrPanelPlacement* terminal = m_terminal ? m_terminal->placement() : nullptr;

    if (m_textFieldKeyboard) {
      m_textFieldKeyboard->update(head, m_controls.terminalPointer(), terminal != nullptr, dt);

      if (!terminal)
        terminal = m_textFieldKeyboard->placement();
    }

    m_controls.setDialogueShown(stereo && m_dialogueSpeaker);
    m_controls.setCompanionWheelShown(stereo && VrMenuCursor::companionWheelShown());
    m_controls.setWaitMenuShown(VrMenuCursor::sleepWaitShown());
    m_controls.setTerminalPanel(terminal);

    // The fingertip measured on the Pip-Boy drawn in the previous frame;
    // a menu over the Pip-Boy is pointed at with the lasers
    if (m_pipBoyTouch) {
      m_pipBoyTouch->beginFrame();

      // Not with the Pip-Boy on the panel: the lasers point at it there
      bool touchable = m_pipBoyTouchEnabled && !m_pipBoyPanel
        && state == VrGameStateKind::PipBoy && !m_menuOverPipBoy;
      m_controls.setPipBoyTouch(touchable ? m_pipBoyTouch->point() : nullptr);
    }

    m_controls.update(input, state, m_hasReference ? &m_reference : nullptr, menuPanel(), dt);

    if (m_roomscale)
      m_roomscale->setMoveScale(m_controls.sprintSpeedMult());

    bool quicksaveKey = m_quicksaveKey.update(m_quicksaveKey.enabled()
      && (GetAsyncKeyState(m_quicksaveKey.key()) & 0x8000) != 0);

    if (m_controls.quicksavePressed() || quicksaveKey)
      VrMenuCursor::tapQuicksave();

    if (m_pipBoyTouch) {
      const VrPipBoyTouchState& touch = m_controls.pipBoyTouch();
      m_pipBoyTouch->setAim(touch.aim, touch.cursorActive);
      m_pipBoyTouch->updateMap(touch.dragsMap, touch.zoom);
      m_pipBoyTouch->logMapTouch(touch.ended);
    }

    if (m_terminal)
      m_terminal->update(head, stereo, m_controls.terminalPointer(), m_controls.terminalBack(), dt);
  }


  void VrStereoRenderer::updateBlockedInput() {
    // A movie (the intro of a new game) runs a loop of its own, which polls
    // the gamepad to skip the movie but never reaches Main::Swap, so the
    // controllers would keep the state of the last game frame. They are
    // read here instead. The runtime is not waited on: the movie paces
    // itself, and the panel shows its frames.
    auto now = high_resolution_clock::now();

    float dt = m_blockedInput
      ? std::chrono::duration<float>(now - m_blockedInputTime).count()
      : 0.0f;

    if (!m_loggedBlockedInput) {
      Logger::info("VR: The game presents outside of its main loop, the controllers are read at each present");
      m_loggedBlockedInput = true;
    }

    m_blockedInputTime = now;
    m_blockedInput     = true;

    VrInputState input = m_backend.pollInput(0);
    trackHead(input);

    m_controls.update(input, readGameState(),
      m_hasReference ? &m_reference : nullptr, menuPanel(), dt);

    if (m_roomscale)
      m_roomscale->setMoveScale(m_controls.sprintSpeedMult());
  }


  bool VrStereoRenderer::endFrameOutsideLoop() {
    // The panel's new image is only shown with a frame. The movie paces
    // itself at a lower rate than the headset, so waiting for the headset
    // takes less than one movie frame.
    if (!m_loggedFrameOutsideLoop) {
      Logger::info("VR: Presents outside of the main loop end a headset frame each, to show the panel's new image");
      m_loggedFrameOutsideLoop = true;
    }

    VrFrameTiming timing = waitFrame();
    VrD3D9Bridge::beginFrame(m_device, m_backend);
    VrD3D9Bridge::submitEmptyFrame(m_device, m_backend, timing.predictedDisplayTime);
    return timing.paced;
  }


  void VrStereoRenderer::trackHead(const VrInputState& input) {
    if (!input.isHeadTracked)
      return;

    m_headPose    = input.headPose;
    m_hasHeadPose = true;
  }


  void VrStereoRenderer::disableStaticMenuBackground() {
    // The game reads the setting once at startup, possibly after the
    // renderer was installed, so the flag is cleared before every frame.
    // A frozen background is a single mono image, which looks flat and
    // stuck to the head in the headset.
    if (!m_menuBackgroundFound)
      return;

    auto flag = reinterpret_cast<volatile uint8_t*>(VrGame::StaticMenuBackground);

    if (!*flag)
      return;

    *flag = 0;

    if (!m_loggedMenuBackground) {
      Logger::info("VR: Disabled the static menu background, the world stays live behind menus");
      m_loggedMenuBackground = true;
    }
  }


  VrGameStateKind VrStereoRenderer::readGameState() {
    VrGameStateKind state = m_gameState.read();

    if (state != m_lastGameState) {
      Logger::info(str::format("VR: Game state: ", VrGameState::name(state)));
      m_lastGameState = state;
    }

    return state;
  }


  bool VrStereoRenderer::createEyeTextures() {
    if (m_eyeTextures[0] != nullptr)
      return true;

    Com<IDirect3DSurface9> target;

    if (FAILED(m_device->GetRenderTarget(0, &target)))
      return false;

    D3DSURFACE_DESC desc = { };
    target->GetDesc(&desc);

    VrExtent extent = m_backend.recommendedEyeExtent();

    for (uint32_t i = 0; i < VrEyeCount; i++) {
      if (FAILED(m_device->CreateTexture(extent.width, extent.height, 1,
          D3DUSAGE_RENDERTARGET, desc.Format, D3DPOOL_DEFAULT,
          &m_eyeTextures[i], nullptr))) {
        Logger::err(str::format("VR: Failed to create the ", extent.width, "x",
          extent.height, " eye textures"));
        m_eyeTextures[0] = nullptr;
        m_eyeTextures[1] = nullptr;
        m_texturesFailed = true;
        return false;
      }
    }

    m_postProcess = std::make_unique<VrPostProcess>(m_device, m_postConfig);

    if (m_showPreview)
      m_preview = VrPreviewWindow::create(m_device, extent);

    if (!m_loggedStart) {
      Logger::info(str::format("VR: Stereo rendering started, eye size ",
        extent.width, "x", extent.height, ", game target ", desc.Width, "x", desc.Height));
      m_loggedStart = true;
    }

    return true;
  }


  void VrStereoRenderer::drawFaders(IDirect3DTexture9* const* eyes) {
    if (!m_fadersOverlaid || !m_painter)
      return;

    D3DSURFACE_DESC desc = { };

    if (FAILED(eyes[0]->GetLevelDesc(0, &desc)))
      return;

    if (!m_faderOverlay.update(float(desc.Width), float(desc.Height)))
      return;

    for (uint32_t eye = 0; eye < VrEyeCount; eye++)
      m_painter->paint(eyes[eye], m_faderOverlay.fills(), false);
  }


  void VrStereoRenderer::renderEye(
          uint32_t              eye,
    const VrEyeView&            view,
          void*                 main) {
    m_eye     = eye;
    m_eyeView = &view;

    m_hudIsolated = false;

    applyEyePose();

    if (m_skyAnchor)
      m_skyAnchor->setEye(&m_eyePosition);

    if (m_renderPasses)
      m_renderPasses->beginEye(eye);

    // The left eye's pass moves time on for the frame
    bool repeat = eye != 0 && m_repeatedPasses;

    if (repeat)
      m_repeatedPasses->beginRepeat();

    g_originalSwap(main, nullptr);

    if (repeat)
      m_repeatedPasses->endRepeat();

    if (m_renderPasses)
      m_renderPasses->endEye();

    if (m_skyAnchor)
      m_skyAnchor->setEye(nullptr);

    // Normally restored right after the interface pass
    m_hudLayers.restore();

    m_eye     = NoEye;
    m_eyeView = nullptr;
  }


  VrFoveationSupport VrStereoRenderer::foveationSupport() {
    if (!m_foveation)
      return VrFoveationSupport::NoGpuSupport;

    if (!m_foveationTestGaze && !m_backend.supportsEyeTracking())
      return VrFoveationSupport::NoEyeTracking;

    return VrFoveationSupport::Available;
  }


  void VrStereoRenderer::setFoveationEnabled(bool enabled) {
    if (enabled == m_foveationEnabled)
      return;

    m_foveationEnabled = enabled;
    m_gazeHold.reset();

    if (m_foveation && !enabled)
      m_foveation->stop();

    Logger::info(str::format("VR: Eye-tracked foveation is ", enabled ? "on" : "off",
      enabled && !m_foveation ? ", but the GPU cannot draw it" : ""));
  }


  void VrStereoRenderer::updateFoveation(const std::array<VrEyeView, VrEyeCount>& views, float dt) {
    if (!m_foveation || !m_foveationEnabled)
      return;

    std::array<VrGaze, VrEyeCount> tracked;
    const std::array<VrGaze, VrEyeCount>* gaze = nullptr;

    if (m_backend.locateGaze(tracked))
      gaze = m_gazeHold.update(&tracked, dt);
    else if (m_foveationTestGaze)
      gaze = m_gazeHold.update(&(tracked = { }), dt);
    else
      gaze = m_gazeHold.update(nullptr, dt);

    // The world is drawn into targets of the game's resolution
    D3DSURFACE_DESC target = { };
    m_gameTarget->GetDesc(&target);

    m_foveation->prepareFrame(views, gaze, VrExtent { target.Width, target.Height });
  }


  void VrStereoRenderer::setAsyncSubmit(bool enabled) {
    m_submitter.setThreaded(enabled);
  }


  void VrStereoRenderer::setPostProcess(const VrPostProcessConfig& config) {
    m_postConfig = config;
  }


  void VrStereoRenderer::updatePostProcess() {
    bool changed = false;

    for (const auto& [name, value] : VrTestHooks::takePostProcessRequests())
      changed |= vrSetPostProcessValue(m_postConfig, name, value);

    if (m_postToggleKey.update(m_postToggleKey.enabled()
     && (GetAsyncKeyState(m_postToggleKey.key()) & 0x8000) != 0)) {
      m_postConfig.enabled = !m_postConfig.enabled;
      m_postMessageDue = m_hudMessageFound;
      changed = true;
    }

    // The game shows its messages one after the other. Pressed quickly to
    // compare, one message with the state then replaces a queue of old ones.
    constexpr float MessageSeconds = 2.0f;
    auto now = std::chrono::steady_clock::now();

    if (m_postMessageDue && now - m_postMessageTime >= std::chrono::duration<float>(MessageSeconds)) {
      using ShowHudMessageFn = uint32_t (__cdecl*)(const char* text, uint32_t emotion, const char* image,
        const char* sound, float seconds, uint32_t instant);
      const std::string& text = m_postConfig.enabled ? m_postOnText : m_postOffText;
      reinterpret_cast<ShowHudMessageFn>(VrGame::ShowHudMessage)(text.c_str(), 0, nullptr, nullptr, MessageSeconds, 0);
      m_postMessageDue  = false;
      m_postMessageTime = now;
    }

    if (changed) {
      m_postProcess->setConfig(m_postConfig);
      m_postPublished = false;
    }
  }


  void VrStereoRenderer::publishPostProcess() {
    VrPostProcessStatus status = m_postProcess->status();

    if (m_postPublished && status == m_postStatus)
      return;

    VrTestHooks::publishPostProcess(vrDescribePostProcess(m_postProcess->config(), status));
    m_postStatus    = status;
    m_postPublished = true;
  }


  void VrStereoRenderer::setOcclusionCulling(bool enabled) {
    // Its eyes are told by the render passes' world callbacks
    if (enabled && !m_occlusionTried && m_renderPasses) {
      m_occlusionTried = true;
      m_occlusion = VrOcclusionCulling::install(m_device);
    }

    if (m_occlusion)
      m_occlusion->setEnabled(enabled);
  }


  void VrStereoRenderer::showOcclusionPluginNotice(VrGameStateKind state) {
    // A few seconds into the world, past the fade from the loading screen
    constexpr uint32_t NoticeDelayFrames = 360;
    constexpr float    NoticeSeconds     = 10.0f;

    using ShowHudMessageFn = uint32_t (__cdecl*)(const char* text, uint32_t emotion, const char* image,
      const char* sound, float time, uint32_t instant);

    if (!m_occlusionPluginNotice || state != VrGameStateKind::InGame || ++m_noticeFrames < NoticeDelayFrames)
      return;

    if (VrGameMemory::matches(VrGame::ShowHudMessage, VrGame::ShowHudMessagePrologue, sizeof(VrGame::ShowHudMessagePrologue))) {
      reinterpret_cast<ShowHudMessageFn>(VrGame::ShowHudMessage)(m_occlusionPluginNotice,
        VrGame::HudMessageSad, nullptr, nullptr, NoticeSeconds, 0);
      Logger::info("VR: The player was told to uninstall the Occlusion Culling plugin");
    }

    m_occlusionPluginNotice = nullptr;
  }


  void VrStereoRenderer::setScopesEnabled(bool enabled) {
    m_scopesEnabled = enabled;

    if (m_weaponHand && m_scopeRender)
      m_weaponHand->setScopesEnabled(enabled);
  }


  VrGameCameraPose VrStereoRenderer::eyeInGame(const VrEyeView& view) const {
    return vrComputeEyeCameraPose(m_gameCameraPose,
      vrComputeEyeInReference(m_reference, view.pose), VrGameUnitsPerMetre);
  }


  void VrStereoRenderer::renderScope(VrGameStateKind state, void* main, const std::array<VrEyeView, VrEyeCount>& views) {
    constexpr float FallbackDefaultFov = 75.0f;
    constexpr float RadiansPerDegree   = 3.14159265f / 180.0f;

    m_scopeVisible = false;

    // The game's menu mode follows the Pip-Boy's state by a frame
    if (!m_scopeRender || !m_scopesEnabled || state != VrGameStateKind::InGame || !m_hasReference
     || !m_weaponHand || m_pipBoyControl.state() != VrPipBoyState::Closed)
      return;

    if (!m_weaponHand->scopeLens(m_scopeLens))
      return;

    m_scopeVisible = true;

    if (m_scopeLens.kind == VrOpticKind::Binoculars) {
      VrGameCameraPose head = eyeInGame(views[0]);
      head.position = (head.position + eyeInGame(views[1]).position) * 0.5f;
      vrRaiseBinoculars(m_scopeLens, head);
    }

    // Without an eye at the eyepiece the lens is a dark glass, and costs no render
    bool seen = false;

    for (uint32_t eye = 0; eye < VrEyeCount; eye++)
      seen |= vrScopeLensShowsImage(m_scopeLens, eyeInGame(views[eye]), views[eye].fov);

    VrEquippedScope equipped;

    if (!seen || !VrScopeGame::readEquipped(equipped)) {
      m_scopeRender->forgetImage();
      m_screenShown = false;
      return;
    }

    bool onScreen = m_scopeLens.kind == VrOpticKind::Screen;
    float screenFlash = 0.0f;
    bool drawView = true;

    if (onScreen)
      drawView = updateScreenTurn(screenFlash);

    if (!drawView) {
      // The held view still flickers and flashes on the tube
      if (m_shutterLeft > 0.0f && m_screenTurn)
        m_scopeRender->updateScreen(false, screenFlash);

      return;
    }

    m_scopeRender->selectReticle(m_scopeLens.kind == VrOpticKind::Scope ? equipped.scopeModel : nullptr);

    float magnification = 1.0f;
    float imageTangent  = std::tan(0.5f * equipped.sightFov * RadiansPerDegree);

    if (!onScreen) {
      float defaultFov = *reinterpret_cast<const float*>(VrGame::SettingDefaultWorldFov + VrGame::SettingValue);

      if (!(defaultFov > equipped.sightFov && defaultFov < 170.0f))
        defaultFov = std::max(FallbackDefaultFov, equipped.sightFov);

      magnification = vrComputeScopeMagnification(equipped.sightFov, defaultFov);
      imageTangent  = m_scopeLens.apparentTangent;
    }

    VrEyeView view;

    if (!m_scopeRender->prepareView(magnification, imageTangent, m_scopeLens.kind, view.fov)) {
      m_scopeRender->forgetImage();
      m_screenShown = false;
      return;
    }

    VrGameCameraPose camera = vrComputeScopeCamera(m_scopeLens);

    // The camera hooks keep the camera on this view while the world is drawn
    m_eye         = NoEye;
    m_eyeView     = &view;
    m_scopeCamera = &camera;
    applyEyePose();

    if (m_skyAnchor)
      m_skyAnchor->setEye(&m_eyePosition);

    if (m_renderPasses)
      m_renderPasses->setSceneScissor(&m_scopeRender->area());

    // Drawn before the eyes, but the left eye's pass moves time on
    if (m_repeatedPasses)
      m_repeatedPasses->beginRepeat();

    m_scopeRender->render(main);

    if (m_repeatedPasses)
      m_repeatedPasses->endRepeat();

    if (m_renderPasses)
      m_renderPasses->setSceneScissor(nullptr);

    if (m_skyAnchor)
      m_skyAnchor->setEye(nullptr);

    m_scopeCamera = nullptr;
    m_eyeView     = nullptr;
    m_renderCamera.restore(m_gameCamera);

    if (m_cullingCamera)
      m_cullingCamera->cullAgain();

    if (onScreen) {
      m_scopeRender->updateScreen(true, screenFlash);
      m_screenShown = true;
    }
  }


  bool VrStereoRenderer::updateScreenTurn(float& flash) {
    // The view held on the screen after the shutter, and how long the flash lasts
    constexpr float HoldSeconds  = 0.7f;
    constexpr float FlashSeconds = 0.25f;

    auto now = std::chrono::steady_clock::now();
    float elapsed = m_screenShown ? std::chrono::duration<float>(now - m_screenClock).count() : 0.0f;
    m_screenClock = now;

    bool pressed = m_shutterHeld && !m_shutterWasHeld;
    m_shutterWasHeld = m_shutterHeld;

    m_shutterLeft = pressed ? HoldSeconds : std::max(m_shutterLeft - elapsed, 0.0f);
    flash = std::max((m_shutterLeft - (HoldSeconds - FlashSeconds)) / FlashSeconds, 0.0f);

    m_screenTurn = !m_screenTurn;

    // A view from the first frame on, or a picture would have nothing to show
    return !m_screenShown || (m_shutterLeft <= 0.0f && m_screenTurn);
  }


  void VrStereoRenderer::drawScopeLens() {
    constexpr uint32_t NearIndex = 4;
    constexpr uint32_t FarIndex  = 5;

    if (!m_scopeVisible || m_eye == NoEye || !m_eyeView)
      return;

    VrGameCameraState camera = m_renderCamera.save();

    m_scopeRender->drawLens(m_scopeLens, eyeInGame(*m_eyeView), m_eyeView->fov,
      camera.frustum[NearIndex], camera.frustum[FarIndex]);
  }


  void VrStereoRenderer::applyEyePose() {
    VrPose eyeInReference = m_hasReference
      ? vrComputeEyeInReference(m_reference, m_eyeView->pose)
      : VrPose();

    VrGameCameraPose pose = m_scopeCamera
      ? *m_scopeCamera
      : vrComputeEyeCameraPose(m_gameCameraPose, eyeInReference, VrGameUnitsPerMetre);
    m_eyePosition = pose.position;

    if (m_screenPass)
      pose.position = pose.position - m_screenShift;

    m_renderCamera.apply(pose, vrComputeGameFrustum(m_eyeView->fov));
  }


  void VrStereoRenderer::setScreenPass(const VrVector3* shift) {
    // The pass updates the camera itself, which re-applies the pose through
    // cameraUpdateHook, and restores it before it returns
    m_screenPass = shift != nullptr;

    if (shift)
      m_screenShift = *shift;

    if (m_eyeView)
      applyEyePose();
  }


  void VrStereoRenderer::updateWeaponHand(
    const VrInputState&         input,
          VrGameStateKind       state,
    const VrGameCameraPose&     gameCamera,
          float                 dt) {
    if (!m_weaponHand)
      return;

    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];
    const VrControllerState& left  = input.controllers[uint32_t(VrHand::Left)];

    // A hand that holds an object is drawn on it, its fingers closed on it
    std::array<VrGrabCorrection, VrHandCount> glue;
    bool holds = state == VrGameStateKind::InGame && m_physicsGrab;

    for (uint32_t i = 0; i < VrHandCount; i++) {
      const VrControllerState& controller = input.controllers[i];
      const VrFingerCurls* tracked = controller.isActive && controller.hasFingers ? &controller.fingerCurl : nullptr;

      VrFingerCurls curls;
      bool posed = m_grabFingers[i].update(tracked, holds ? m_physicsGrab->heldFingers(VrHand(i)) : nullptr, dt, curls);
      m_weaponHand->setFingers(VrHand(i), posed ? &curls : nullptr);
    }

    for (uint32_t i = 0; i < VrHandCount; i++)
      glue[i] = m_grabGlue[i].update(holds ? m_physicsGrab->handCorrection(VrHand(i)) : nullptr, dt);

    // The right hand points at the Pip-Boy's screen to touch it; not with
    // the Pip-Boy on the panel, where it could not touch anything
    bool touches = m_pipBoyTouch && m_pipBoyTouchEnabled && !m_pipBoyPanel;
    m_weaponHand->setPipBoyTouch(touches ? m_pipBoyTouch.get() : nullptr);

    if (state == VrGameStateKind::PipBoy && m_hasReference && left.isActive) {
      VrGameCameraPose otherHand = handInGame(left);
      VrGameCameraPose hand      = handInGame(right);
      m_weaponHand->beginFrame(gameCamera, touches && right.isActive ? &hand : nullptr,
        &otherHand, false, VrFirstPersonMode::PipBoy, dt);
      return;
    }

    // Caravan's cards are held in the left hand and chosen with the right,
    // the slot machine's lever is pulled by hand: both hands are shown
    // there, the weapon put away. A hand on the lever stays on it.
    if (state == VrGameStateKind::Menu && m_minigames && m_minigames->showsHands()
     && m_hasReference && right.isActive) {
      VrControllerState onRight = right;
      VrControllerState onLeft  = left;
      onRight.gripPose.position = right.gripPose.position + m_minigames->handShift(VrHand::Right);
      onLeft.gripPose.position  = left.gripPose.position  + m_minigames->handShift(VrHand::Left);

      VrGameCameraPose hand      = handInGame(onRight);
      VrGameCameraPose otherHand = handInGame(onLeft);
      m_weaponHand->beginFrame(gameCamera, &hand, left.isActive ? &otherHand : nullptr,
        false, VrFirstPersonMode::FreeHands, dt);
      return;
    }

    // Menus are pointed at with the lasers, and the game animates the arms
    // in front of its camera meanwhile. V.A.T.S. is driven by the sticks
    // and shows the weapon as the game does.
    if (state == VrGameStateKind::Menu && input.hasActions
     && !*reinterpret_cast<const uint32_t*>(VrGame::VatsCameraState)) {
      m_weaponHand->beginFrame(gameCamera, nullptr, nullptr, false, VrFirstPersonMode::Hidden, dt);
      return;
    }

    // The body is the scene's until the game lets the player move, and the
    // hands would show a skin the player has not chosen yet
    bool heldStill = state == VrGameStateKind::InGame && playerHeldStill();

    if (heldStill != m_handsHeldStill) {
      m_handsHeldStill = heldStill;
      Logger::info(heldStill
        ? "VR: The hands are hidden while a script holds the player still"
        : "VR: The hands are shown again");
    }

    if (heldStill) {
      m_weaponHand->beginFrame(gameCamera, nullptr, nullptr, false, VrFirstPersonMode::Hidden, dt);
      return;
    }

    if (state != VrGameStateKind::InGame || !m_hasReference || !right.isActive) {
      m_weaponHand->beginFrame(gameCamera, nullptr, nullptr, false, VrFirstPersonMode::Hands, dt);
      return;
    }

    VrGameCameraPose hand      = vrGrabCorrectHand(handInGame(right), glue[uint32_t(VrHand::Right)]);
    VrGameCameraPose otherHand = vrGrabCorrectHand(handInGame(left), glue[uint32_t(VrHand::Left)]);

    VrFirstPersonMode mode = m_weaponDrawn && m_weaponDrawn->handsFree()
      ? VrFirstPersonMode::FreeHands
      : VrFirstPersonMode::Hands;

    m_weaponHand->beginFrame(gameCamera, &hand, left.isActive ? &otherHand : nullptr,
      leftGripOnWeapon(input), mode, dt);
  }


  void VrStereoRenderer::updateQuickWheel(const VrInputState& input, VrGameStateKind state) {
    if (!m_quickWheel)
      return;

    // Not while an item is in the hand to be consumed
    if (state != VrGameStateKind::InGame || (m_consumables && m_consumables->busy())) {
      m_quickWheel->close();
      return;
    }

    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];
    bool tracked = input.hasActions && right.isActive && m_hasHeadPose;

    const VrVector2& stick = input.actions.turn;

    // Pulling the stick down sneaks, so the wheel opens with it pushed up,
    // or not at all when that jumps
    VrQuickWheelStick way = vrChooseQuickWheelStick(m_controls.rightStickDownSneaks(), m_controls.stickUpJump());

    if (way != m_wheelStick || !m_wheelStickLogged) {
      Logger::info(way == VrQuickWheelStick::Down
        ? "VR: The quick wheel opens with the right stick pulled down"
        : way == VrQuickWheelStick::Up
          ? "VR: The quick wheel opens with the right stick pushed up (pulling it down sneaks)"
          : "VR: The right stick does not open the quick wheel (down sneaks, up jumps)");
      m_wheelStick = way;
      m_wheelStickLogged = true;
    }

    // While Just Loot Menu's list is at the right hand, its stick scrolls
    // the list. The wheel opens again once the stick was let go, so that
    // scrolling to the list's end does not open it.
    if (m_promptShown && m_promptShowsLootList && m_promptAt == VrHand::Right)
      m_wheelWaitsForStick = true;
    else if (std::abs(stick.y) < WheelOpenDeflection)
      m_wheelWaitsForStick = false;

    VrQuickWheelInput wheel;
    wheel.head = tracked ? &m_headPose : nullptr;
    wheel.hand = tracked ? &right.gripPose : nullptr;
    wheel.manualReload = m_manualReload && m_manualReload->enabled();
    wheel.held = vrQuickWheelStickHeld(stick, way, m_quickWheel->isOpen(), WheelOpenDeflection, WheelKeepDeflection)
      && (m_quickWheel->isOpen() || !m_wheelWaitsForStick);

    switch (m_quickWheel->update(wheel)) {
      case VrQuickWheelEvent::Opened:
      case VrQuickWheelEvent::Picked:
        m_backend.applyHaptic(VrHand::Right, QuickTickHaptic, QuickTickDuration);
        break;

      case VrQuickWheelEvent::Used:
        m_backend.applyHaptic(VrHand::Right, QuickUsedHaptic, QuickUsedDuration);

        // A weapon chosen on the wheel comes into the hand
        if (m_quickWheel->drawsWeapon() && m_weaponDrawn)
          m_weaponDrawn->draw();
        break;

      case VrQuickWheelEvent::Failed:
        m_backend.applyHaptic(VrHand::Right, NoRoundsHaptic, NoRoundsHapticDuration);
        break;

      case VrQuickWheelEvent::Closed:
      case VrQuickWheelEvent::None:
        break;
    }
  }


  void VrStereoRenderer::updateConsumables(const VrInputState& input, VrGameStateKind state, float dt) {
    if (!m_consumables)
      return;

    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];
    const VrControllerState& left  = input.controllers[uint32_t(VrHand::Left)];

    VrConsumablesInput consume;
    consume.inGame = state == VrGameStateKind::InGame && m_hasReference && m_hasHeadPose
      && input.hasActions && left.isActive && right.isActive;
    consume.dt = dt;

    if (consume.inGame) {
      consume.head = vrComputeEyeCameraPose(m_gameCameraPose,
        vrComputeEyeInReference(m_reference, m_headPose), VrGameUnitsPerMetre);
      consume.otherHand = handInGame(right).position;
      consume.otherGrip = input.actions.isPressed(VrAction::Grab);
    }

    switch (m_consumables->update(consume, m_weaponDrawn.get(), m_weaponHand.get())) {
      case VrConsumablesEvent::Started:
        m_backend.applyHaptic(VrHand::Left, QuickTickHaptic, QuickTickDuration);
        break;

      case VrConsumablesEvent::CapTaken:
        m_backend.applyHaptic(VrHand::Right, QuickTickHaptic, QuickTickDuration);
        break;

      case VrConsumablesEvent::CapBitten:
        m_backend.applyHaptic(VrHand::Left, QuickTickHaptic, QuickTickDuration);
        break;

      case VrConsumablesEvent::Consumed:
        m_backend.applyHaptic(VrHand::Left, QuickUsedHaptic, QuickUsedDuration);
        break;

      case VrConsumablesEvent::Cancelled:
        m_backend.applyHaptic(VrHand::Left, NoRoundsHaptic, NoRoundsHapticDuration);
        break;

      case VrConsumablesEvent::None:
        break;
    }
  }


  void VrStereoRenderer::updateAmmoChoice(const VrInputState& input, VrGameStateKind state) {
    bool inGame = state == VrGameStateKind::InGame && input.hasActions;
    bool down   = inGame && input.actions.isPressed(VrAction::Reload);
    bool pressed = down && !m_ammoButtonDown;
    m_ammoButtonDown = down;

    bool holds = inGame && m_manualReload && m_manualReload->holdsAmmo();

    // The press was kept from the game if the hand already held it
    if (pressed && holds && m_ammoInHand) {
      if (m_manualReload->cycleAmmo())
        m_backend.applyHaptic(VrHand::Left, QuickTickHaptic * 2.0f, QuickTickDuration);
      else
        m_backend.applyHaptic(VrHand::Left, NoRoundsHaptic, NoRoundsHapticDuration);
    }

    m_ammoInHand = holds;

    const VrControllerState& left = input.controllers[uint32_t(VrHand::Left)];

    if (!m_ammoLabel || !holds || !left.isActive || !m_hasHeadPose || !VrGameAmmo::available()) {
      if (m_ammoLabel)
        m_ammoLabel->hide();
      return;
    }

    // Only a weapon that takes several types says which one the hand holds
    std::vector<VrAmmoType> types = VrGameAmmo::types();
    const VrAmmoType* held = nullptr;
    bool more = false;

    for (const VrAmmoType& type : types) {
      if (type.form == m_manualReload->heldAmmo())
        held = &type;
      else if (type.held > 0)
        more = true;
    }

    if (types.size() < 2 || !held) {
      m_ammoLabel->hide();
      return;
    }

    m_ammoLabel->show(m_headPose, left.gripPose.position, held->name, held->held, more);
  }


  void VrStereoRenderer::hideQuickPanels() {
    if (m_quickWheel)
      m_quickWheel->close();

    if (m_ammoLabel)
      m_ammoLabel->hide();
  }


  void VrStereoRenderer::updateHolster(const VrInputState& input, VrGameStateKind state) {
    if (!m_weaponDrawn)
      return;

    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];

    int32_t type = -1;
    VrWeaponDrawn::equippedWeapon(type);

    VrHolsterInput holster;
    holster.active = state == VrGameStateKind::InGame && m_hasReference && m_hasHeadPose
      && right.isActive && input.hasActions && !m_rightHandAtPipBoy && !VrWeaponDrawn::fightingDisabled()
      && !(m_consumables && m_consumables->busy());
    holster.kind   = vrHolsterForWeaponType(type);
    holster.drawn  = !m_weaponDrawn->playerHolstered();
    holster.grip   = input.actions.isPressed(VrAction::Grab);

    if (holster.active) {
      holster.head = vrComputeEyeCameraPose(m_gameCameraPose,
        vrComputeEyeInReference(m_reference, m_headPose), VrGameUnitsPerMetre);
      holster.hand = handInGame(right).position;
    }

    switch (m_holster.update(holster)) {
      case VrHolsterEvent::Entered:
        m_backend.applyHaptic(VrHand::Right, HolsterReachedHaptic, HolsterHapticDuration);
        break;

      case VrHolsterEvent::Holstered:
        m_weaponDrawn->holster();
        m_backend.applyHaptic(VrHand::Right, HolsterHaptic, HolsterHapticDuration);
        break;

      case VrHolsterEvent::Drawn:
        m_weaponDrawn->draw();
        m_backend.applyHaptic(VrHand::Right, HolsterHaptic, HolsterHapticDuration);
        break;

      case VrHolsterEvent::None:
        break;
    }
  }


  void VrStereoRenderer::updatePhysicsGrab(
    const VrInputState&         input,
          VrGameStateKind       state) {
    if (!m_physicsGrab)
      return;

    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];
    const VrControllerState& left  = input.controllers[uint32_t(VrHand::Left)];

    bool inGame = state == VrGameStateKind::InGame && m_hasReference && input.hasActions;

    // The right hand holds objects unless it holds the weapon: holstered by
    // the player or by a script that disabled fighting, or unarmed (no
    // weapon, or one worn on the fist). A press at the holster, at the
    // Pip-Boy or with the quick wheel open does something else, but an
    // object held there stays held.
    int32_t type = -1;
    VrWeaponDrawn::equippedWeapon(type);

    bool unarmed = type < 0 || type == VrGame::WeaponTypeHandToHand;
    bool rightBusy = m_holster.atHolster() || m_rightHandAtPipBoy || (m_quickWheel && m_quickWheel->isOpen());
    bool rightFree = m_weaponDrawn && (m_weaponDrawn->handsFree() || unarmed)
      && (m_physicsGrab->holds(VrHand::Right) || !rightBusy);

    // The left hand is free unless it holds the weapon, arms a grenade or
    // reloads
    bool leftFree = !(m_weaponHand && m_weaponHand->leftHandOnWeapon())
      && !(m_handThrow && m_handThrow->throwsWithHand())
      && !(m_manualReload && m_manualReload->leftHandBusy());

    // The hands are on an item being consumed
    if (m_consumables && m_consumables->busy()) {
      rightFree = rightFree && m_physicsGrab->holds(VrHand::Right);
      leftFree  = leftFree && m_physicsGrab->holds(VrHand::Left);
    }

    // A fist closing as it lands punches, it does not take what it hits;
    // an object already held stays held
    for (uint32_t i = 0; i < VrHandCount; i++) {
      VrHand hand = VrHand(i);

      if (m_meleeSwing && m_meleeSwing->punches(hand) && !m_physicsGrab->holds(hand))
        (hand == VrHand::Right ? rightFree : leftFree) = false;
    }

    VrGameCameraPose rightHand;
    VrGameCameraPose leftHand;

    if (inGame && right.isActive)
      rightHand = handInGame(right);

    if (inGame && left.isActive)
      leftHand = handInGame(left);

    // The hand whose ray named the game's activation target may pull it;
    // the target stays the game's until its next pick, after this frame
    bool aimedRight = m_handPick && m_handPick->pickedWithHands() && m_handPick->hand() == VrHand::Right;
    bool aimedLeft  = m_handPick && m_handPick->pickedWithHands() && m_handPick->hand() == VrHand::Left;

    // Without fighting, living actors are neither held nor shoved
    m_physicsGrab->setLivingAllowed(!VrWeaponDrawn::fightingDisabled());

    for (uint32_t i = 0; i < VrHandCount; i++)
      m_physicsGrab->setFingerRig(VrHand(i), m_weaponHand ? m_weaponHand->fingerRig(VrHand(i)) : nullptr);

    // A held item let go of at the chest goes into the inventory
    bool chestRight = false;
    bool chestLeft  = false;

    if (inGame && m_hasHeadPose) {
      VrGameCameraPose head = vrComputeEyeCameraPose(m_gameCameraPose,
        vrComputeEyeInReference(m_reference, m_headPose), VrGameUnitsPerMetre);
      chestRight = right.isActive && vrGrabAtChest(head, rightHand.position, VrGrabChestZone());
      chestLeft  = left.isActive  && vrGrabAtChest(head, leftHand.position, VrGrabChestZone());
    }

    m_physicsGrab->setHand(VrHand::Right, inGame && right.isActive ? &rightHand : nullptr,
      input.actions.isPressed(VrAction::Grab), rightFree, aimedRight, chestRight);
    m_physicsGrab->setHand(VrHand::Left, inGame && left.isActive ? &leftHand : nullptr,
      input.actions.isPressed(VrAction::TwoHandGrip), leftFree, aimedLeft, chestLeft);

    // What the player's last update did
    VrPhysicsGrabEvents events = m_physicsGrab->takeEvents();

    for (uint32_t i = 0; i < VrHandCount; i++) {
      if (events.grabbed[i] || events.shoved[i])
        m_backend.applyHaptic(VrHand(i), GrabHaptic, GrabHapticDuration);
      else if (events.stored[i])
        m_backend.applyHaptic(VrHand(i), GrabHaptic * 2.0f, GrabHapticDuration * 2.0f);
      else if (events.released[i])
        m_backend.applyHaptic(VrHand(i), ReleaseHaptic, GrabHapticDuration);
    }
  }


  bool VrStereoRenderer::leftGripOnWeapon(const VrInputState& input) const {
    // A left hand holding an object keeps it off the weapon
    return input.hasActions && input.actions.isPressed(VrAction::TwoHandGrip)
      && !(m_physicsGrab && m_physicsGrab->holds(VrHand::Left));
  }


  void VrStereoRenderer::updateManualReload(
    const VrInputState&         input,
          VrGameStateKind       state,
          float                 dt) {
    if (!m_manualReload)
      return;

    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];
    const VrControllerState& left  = input.controllers[uint32_t(VrHand::Left)];

    VrManualReloadInput hands;
    VrGameCameraPose head, rightHand, leftHand;
    hands.frameTime = dt;

    bool tracked = state == VrGameStateKind::InGame && m_hasReference && m_hasHeadPose
      && right.isActive && left.isActive && input.hasActions;

    if (tracked) {
      head      = vrComputeEyeCameraPose(m_gameCameraPose,
        vrComputeEyeInReference(m_reference, m_headPose), VrGameUnitsPerMetre);
      rightHand = handInGame(right);
      leftHand  = handInGame(left);

      hands.head         = &head;
      hands.rightHand    = &rightHand;
      hands.leftHand     = &leftHand;
      hands.leftOnWeapon = leftGripOnWeapon(input);
      hands.grip         = input.actions.isPressed(VrAction::Magazine);
      hands.releaseSlide = m_controls.slideReleased();
    }

    // The magazine and the rack part were measured when the model was
    // last drawn
    if (m_weaponHand) {
      hands.well       = m_weaponHand->magazineWell();
      hands.axis       = m_weaponHand->magazineAxis();
      hands.held       = m_weaponHand->magazineHeld();
      hands.fired      = m_weaponHand->magazineFired();
      hands.animation  = m_weaponHand->reloadAnimation();
      hands.rack       = m_weaponHand->rackPart();
      hands.rackAxis   = m_weaponHand->rackAxis();
      hands.rackTravel = m_weaponHand->rackTravel();
      hands.barrel     = m_weaponHand->actionBarrel();
      hands.roll       = m_weaponHand->actionRoll();
      hands.port       = m_weaponHand->roundPort();
      hands.lock       = m_weaponHand->lockPivot();
      hands.lockAxis   = m_weaponHand->lockAxis();
      hands.lockArm    = m_weaponHand->lockArm();
      hands.lockAngle  = m_weaponHand->lockAngle();
    }

    VrReloadEvents events = m_manualReload->updateHands(hands);

    switch (events.magazine) {
      case VrMagazineEvent::Ejected:
      case VrMagazineEvent::Taken:
        m_backend.applyHaptic(VrHand::Left, MagazineTakenHaptic, MagazineHapticDuration);
        break;

      case VrMagazineEvent::Inserted:
        m_backend.applyHaptic(VrHand::Left, MagazineInsertedHaptic, MagazineHapticDuration);
        m_backend.applyHaptic(VrHand::Right, MagazineInsertedHaptic, MagazineHapticDuration);
        break;

      case VrMagazineEvent::NoRounds:
        m_backend.applyHaptic(VrHand::Left, NoRoundsHaptic, NoRoundsHapticDuration);
        break;

      case VrMagazineEvent::Cleared:
      case VrMagazineEvent::Engaged:
        m_backend.applyHaptic(VrHand::Left, MagazineFaintHaptic, MagazineHapticDuration);
        break;

      case VrMagazineEvent::Dropped:
      case VrMagazineEvent::None:
        break;
    }

    switch (events.round) {
      case VrRoundEvent::Taken:
        m_backend.applyHaptic(VrHand::Left, MagazineTakenHaptic, MagazineHapticDuration);
        break;

      case VrRoundEvent::Placed:
        m_backend.applyHaptic(VrHand::Left, MagazineInsertedHaptic, MagazineHapticDuration);
        break;

      case VrRoundEvent::NoRounds:
        m_backend.applyHaptic(VrHand::Left, NoRoundsHaptic, NoRoundsHapticDuration);
        break;

      case VrRoundEvent::Started:
      case VrRoundEvent::Full:
        m_backend.applyHaptic(VrHand::Left, MagazineFaintHaptic, MagazineHapticDuration);
        break;

      case VrRoundEvent::Stopped:
      case VrRoundEvent::Dropped:
      case VrRoundEvent::None:
        break;
    }

    switch (events.rack) {
      case VrRackEvent::Grabbed:
        m_backend.applyHaptic(VrHand::Left, MagazineFaintHaptic, MagazineHapticDuration);
        break;

      case VrRackEvent::Racked:
        m_backend.applyHaptic(VrHand::Left, MagazineInsertedHaptic, MagazineHapticDuration);
        m_backend.applyHaptic(VrHand::Right, MagazineInsertedHaptic, MagazineHapticDuration);
        break;

      case VrRackEvent::Released:
      case VrRackEvent::None:
        break;
    }

    switch (events.action) {
      case VrBreakEvent::Opened:
      case VrBreakEvent::Closed:
        m_backend.applyHaptic(VrHand::Left, MagazineInsertedHaptic, MagazineHapticDuration);
        m_backend.applyHaptic(VrHand::Right, MagazineInsertedHaptic, MagazineHapticDuration);
        break;

      case VrBreakEvent::None:
        break;
    }

    switch (events.lock) {
      case VrLockEvent::Grabbed:
        m_backend.applyHaptic(VrHand::Left, MagazineFaintHaptic, MagazineHapticDuration);
        break;

      case VrLockEvent::Opened:
      case VrLockEvent::Shut:
        m_backend.applyHaptic(VrHand::Left, MagazineInsertedHaptic, MagazineHapticDuration);
        break;

      case VrLockEvent::None:
        break;
    }

    if (events.jammed)
      m_backend.applyHaptic(VrHand::Right, MagazineInsertedHaptic, MagazineHapticDuration);

    if (m_weaponHand) {
      m_weaponHand->setMagazine(m_manualReload->magazineState(), m_manualReload->magazineSeat());
      m_weaponHand->setRack(m_manualReload->rackHeld(), m_manualReload->rackPull(), m_manualReload->rackRest());
      m_weaponHand->setActionOpen(m_manualReload->actionOpen());
      m_weaponHand->setLock(m_manualReload->lockTurn(), m_manualReload->lockDriven());
      m_weaponHand->setRoundLoop(m_manualReload->roundState(), m_manualReload->roundTime());
      m_weaponHand->setHighlight(vrPartsToWork(m_manualReload->situation()));
    }
  }


  void VrStereoRenderer::updateMeleeSwing(
    const VrInputState&         input,
          VrGameStateKind       state,
          float                 dt) {
    if (!m_meleeSwing)
      return;

    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];

    if (state != VrGameStateKind::InGame || !m_hasReference || !right.isActive || !input.isHeadTracked) {
      m_meleeSwing->update(nullptr, nullptr, false, false, m_gameCameraPose, m_gameCameraPose, dt);
      m_powerCharge.reset();
      m_powerRefusal.reset();
      m_chargeRing->hide();
      return;
    }

    int32_t cost = 0;
    bool charged = updatePowerCharge(input, cost);

    VrGameCameraPose hand = handInGame(right);
    VrGameCameraPose head = vrComputeEyeCameraPose(m_gameCameraPose,
      vrComputeEyeInReference(m_reference, input.headPose), VrGameUnitsPerMetre);

    VrMeleeHit hit = m_meleeSwing->update(&hand, m_weaponHand->blade(), m_weaponHand->bladeIsAutomatic(),
      charged, head, m_gameCameraPose, dt);

    // One power attack spends the charge and its action points, however
    // many actors the swing hit
    if (hit.power) {
      float before = m_powerRules->actionPoints();
      m_powerRules->spend(cost);
      m_powerCharge.spend();

      if (m_loggedPowerHits < MaxLoggedPowerHits) {
        Logger::info(str::format("VR: The charged swing made a power attack for ", cost,
          " action points, from ", before, " to ", m_powerRules->actionPoints()));
        m_loggedPowerHits++;
      }
    }

    if (hit.count)
      m_backend.applyHaptic(VrHand::Right, hit.power ? MeleePowerHaptic : MeleeHitHaptic, MeleeHapticDuration);

    if (m_powerCharge.charging())
      m_chargeRing->show(vrComputeChargeRingPose(right, input.headPose), m_powerCharge.fill(), m_powerCharge.charged());
    else
      m_chargeRing->hide();
  }


  void VrStereoRenderer::updatePunches(
    const VrInputState&         input,
          VrGameStateKind       state,
          float                 dt) {
    if (!m_meleeSwing)
      return;

    int32_t type = -1;
    bool equipped = VrWeaponDrawn::equippedWeapon(type) != nullptr;

    // No fist strikes while a script disabled fighting, nor while swimming:
    // the game refuses every attack in the water
    bool inGame = state == VrGameStateKind::InGame && m_hasReference && input.hasActions && m_weaponDrawn
      && !VrWeaponDrawn::fightingDisabled() && !m_weaponDrawn->swimming();
    bool holstered = m_weaponDrawn && m_weaponDrawn->playerHolstered();
    bool wornOnFist = type == VrGame::WeaponTypeHandToHand;

    // Unarmed, the right fist takes the place of the game's attack: no
    // weapon, or a hand-to-hand weapon, drawn
    bool out = inGame && !holstered && (type < 0 || wornOnFist);

    // Any free hand punches: the right one unless it holds the weapon, the
    // left one whatever the right holds. Only the right fist wears a
    // hand-to-hand weapon; a fist without it hits bare.
    std::array<bool, VrHandCount> punches = { };
    punches[uint32_t(VrHand::Right)] = out || (inGame && holstered);
    punches[uint32_t(VrHand::Left)]  = inGame;

    std::array<bool, VrHandCount> bare = { };
    bare[uint32_t(VrHand::Right)] = equipped && (holstered || !wornOnFist);
    bare[uint32_t(VrHand::Left)]  = equipped;

    // A hand busy elsewhere does not punch; one holding an object does
    // not either, the object is swung instead
    std::array<bool, VrHandCount> busy = { };
    bool consuming = m_consumables && m_consumables->busy();
    busy[uint32_t(VrHand::Right)] = m_rightHandAtPipBoy || m_holster.atHolster()
      || (m_quickWheel && m_quickWheel->isOpen()) || consuming;
    busy[uint32_t(VrHand::Left)] = consuming || (m_handThrow && m_handThrow->throwsWithHand())
      || (m_manualReload && m_manualReload->leftHandBusy())
      || (m_weaponHand && m_weaponHand->leftHandOnWeapon());

    const VrAction grips[VrHandCount] = { VrAction::TwoHandGrip, VrAction::Grab };
    static_assert(uint32_t(VrHand::Left) == 0, "Grip actions are listed left hand first");

    std::array<VrGameCameraPose, VrHandCount> poses;
    std::array<VrFistInput, VrHandCount> fists;

    for (uint32_t i = 0; i < VrHandCount; i++) {
      const VrControllerState& controller = input.controllers[i];

      if (!punches[i] || !controller.isActive || busy[i] || (m_physicsGrab && m_physicsGrab->holds(VrHand(i))))
        continue;

      poses[i] = handInGame(controller);
      fists[i].hand   = &poses[i];
      fists[i].closed = controller.hasFingers
        ? vrIsFist(controller.fingerCurl)
        : input.actions.isPressed(grips[i]);
      fists[i].bare   = bare[i];
    }

    std::array<uint32_t, VrHandCount> hits = m_meleeSwing->updateFists(fists, out, m_gameCameraPose, dt);

    for (uint32_t i = 0; i < VrHandCount; i++) {
      if (hits[i])
        m_backend.applyHaptic(VrHand(i), MeleeHitHaptic, MeleeHapticDuration);
    }
  }


  void VrStereoRenderer::updateHandThrow(
    const VrInputState&         input,
          VrGameStateKind       state,
          float                 dt) {
    if (!m_handThrow)
      return;

    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];
    const VrControllerState& left  = input.controllers[uint32_t(VrHand::Left)];

    VrHandThrowInput hands;
    VrGameCameraPose rightHand, leftHand;

    hands.body = m_gameCameraPose;
    hands.dt   = dt;

    if (state == VrGameStateKind::InGame && m_hasReference && right.isActive && input.hasActions) {
      rightHand     = handInGame(right);
      hands.hand    = &rightHand;
      hands.attack  = input.actions.isPressed(VrAction::Attack);
      hands.grip    = leftGripOnWeapon(input);
      hands.trigger = input.actions.isPressed(VrAction::Magazine);

      if (left.isActive) {
        leftHand        = handInGame(left);
        hands.otherHand = &leftHand;
      }
    }

    VrHandThrowEvents events = m_handThrow->update(hands);

    switch (events.arm) {
      case VrArmEvent::PinTaken:
      case VrArmEvent::Lighting:
        m_backend.applyHaptic(VrHand::Left, ThrowTouchHaptic, ThrowHapticDuration);
        break;

      case VrArmEvent::Armed:
        m_backend.applyHaptic(VrHand::Left, ThrowArmedHaptic, ThrowHapticDuration);
        break;

      case VrArmEvent::PinDropped:
      case VrArmEvent::None:
        break;
    }

    if (events.thrown)
      m_backend.applyHaptic(VrHand::Right, ThrowReleaseHaptic, ThrowHapticDuration);
  }


  bool VrStereoRenderer::updatePowerCharge(
    const VrInputState&         input,
          int32_t&              cost) {
    // Only melee weapons swung with the hand charge: the trigger runs
    // automatic ones and fires the others
    bool swung = m_meleeSwing->chargesWithTrigger();
    bool held  = swung && input.hasActions && input.actions.isPressed(VrAction::Attack);
    bool lacksActionPoints = false;
    bool allowed = held && m_powerRules && m_powerRules->allowed(cost, lacksActionPoints);
    bool wasCharged = m_powerCharge.charged();

    if (!m_powerRules) {
      m_powerCharge.reset();
      return false;
    }

    m_powerCharge.update(held, allowed, m_powerRules->frameTime(), m_powerRules->holdTime());

    if (m_powerRefusal.update(held, lacksActionPoints, m_powerRules->frameTime(), m_powerRules->holdTime())) {
      Logger::info(str::format("VR: A power attack for ", cost, " action points was refused, the player has ",
        m_powerRules->actionPoints()));
      m_powerRules->tellLowActionPoints();
    }

    if (m_powerCharge.charged() && !wasCharged)
      m_backend.applyHaptic(VrHand::Right, ChargedHaptic, ChargedHapticDuration);

    return m_powerCharge.charged();
  }


  void VrStereoRenderer::updatePipBoyGaze(
    const VrInputState&         input,
          VrGameStateKind       state,
          float                 dt) {
    m_closePipBoy = m_pipBoyCloseClicked;
    m_pipBoyCloseClicked = false;

    // The head bends down before it turns to the wrist: only a pose that
    // looks about level and not at the Pip-Boy counts as looking ahead
    if (input.isHeadTracked && state == VrGameStateKind::InGame && !m_pipBoyGaze.isLooking()) {
      VrVector3 forward = vrRotate(input.headPose.orientation, VrVector3 { 0.0f, 0.0f, -1.0f });

      // The head starts to turn to the wrist before it bends down: the
      // pose kept is the oldest of the last frames, about 0.35 s back
      if (forward.y > -MaxLookAheadDrop) {
        m_lookAheadPoses[m_lookAheadNext] = input.headPose;
        m_lookAheadNext  = (m_lookAheadNext + 1) % m_lookAheadPoses.size();
        m_lookAheadCount = std::min<size_t>(m_lookAheadCount + 1, m_lookAheadPoses.size());
        m_lookAheadPose  = m_lookAheadPoses[m_lookAheadCount < m_lookAheadPoses.size() ? 0 : m_lookAheadNext];
        m_hasLookAheadPose = true;
      }
    }

    if (!m_pipBoyGazeAvailable)
      return;

    const VrControllerState& left = input.controllers[uint32_t(VrHand::Left)];
    const VrVector3* offset = m_weaponHand->pipBoyScreen();
    const VrVector3* facing = m_weaponHand->pipBoyScreenNormal();

    VrVector3 screen;
    VrVector3 normal;

    if (left.isActive && offset && facing) {
      screen = vrComputeControllerPoint(left, *offset);
      normal = vrComputeControllerDirection(left, *facing);
    }

    // The left hand holding the weapon is not where the screen would be,
    // nor is one bringing a magazine, a round or an item to consume to it,
    // or arming a grenade
    bool gripped = input.hasActions && input.actions.isPressed(VrAction::TwoHandGrip);
    bool loading = (m_manualReload && m_manualReload->leftHandBusy())
                || (m_handThrow && m_handThrow->leftHandBusy())
                || (m_consumables && m_consumables->busy());

    VrPipBoyGazeInput gaze;
    gaze.head     = input.isHeadTracked ? &input.headPose : nullptr;
    gaze.screen   = left.isActive && offset && facing ? &screen : nullptr;
    gaze.normal   = left.isActive && offset && facing ? &normal : nullptr;
    gaze.state    = m_pipBoyControl.state();
    // The right hand at the Pip-Boy reaches for its light, not its screen
    gaze.canOpen  = state == VrGameStateKind::InGame && !gripped && !loading
                 && !m_rightHandAtPipBoy && !m_controls.switchesPipBoyLight();
    gaze.canClose = state == VrGameStateKind::PipBoy && !m_menuOverPipBoy;
    gaze.dt       = dt;

    VrPipBoyRequest request = m_pipBoyGaze.update(gaze);

    // The VR test channel opens and closes it the same way, and sees where
    // its screen is
    if (VrTestHooks::enabled()) {
      VrTestPipBoyInfo info;
      info.known   = offset && facing;
      info.screen  = offset ? *offset : VrVector3();
      info.facing  = facing ? *facing : VrVector3();
      info.looking = m_pipBoyGaze.isLooking();
      info.state   = gaze.state == VrPipBoyState::Closed ? 0 : gaze.state == VrPipBoyState::Open ? 2 : 1;
      VrTestHooks::publishPipBoy(info);

      switch (VrTestHooks::takePipBoyRequest()) {
        case VrTestPipBoyRequest::Open:
          if (gaze.canOpen && gaze.state == VrPipBoyState::Closed)
            request = VrPipBoyRequest::Open;
          break;

        case VrTestPipBoyRequest::Close:
          // As B or the close sign do, also on the panel, where looking
          // away does not close it
          if (gaze.state != VrPipBoyState::Closed)
            m_closePipBoy = true;
          break;

        case VrTestPipBoyRequest::None:
          break;
      }
    }

    switch (request) {
      case VrPipBoyRequest::Open:
        m_pipBoyControl.open();

        if (!m_loggedPipBoyGaze) {
          Logger::info("VR: The left forearm is looked at, the Pip-Boy opens");
          m_loggedPipBoyGaze = true;
        }
        break;

      case VrPipBoyRequest::Close:
        // ClosePipboy called here, between the game's updates, left the
        // first-person model invisible once the Pip-Boy had closed: the
        // back button closes it from the game's own interface update
        m_closePipBoy = true;

        if (!m_loggedPipBoyGazeAway) {
          Logger::info("VR: The left forearm is no longer looked at, the Pip-Boy closes");
          m_loggedPipBoyGazeAway = true;
        }
        break;

      case VrPipBoyRequest::None:
        break;
    }

    // The back button is pressed on the next frame and released on the
    // one after, and the game sees each change on its following update
    if (m_closePipBoy)
      m_pipBoyBackFrames = PipBoyBackReleaseFrames;
    else if (m_pipBoyBackFrames && gaze.state == VrPipBoyState::Closed)
      m_pipBoyBackFrames -= 1;

    m_pipBoyControl.blockGameOpen(m_pipBoyBackFrames != 0);

    // The Pip-Boy grows while it opens and is open, and goes back to its
    // size once the player looks away and it closes
    bool grown = gaze.state == VrPipBoyState::Open
      || (gaze.state == VrPipBoyState::Changing && m_pipBoyGaze.isLooking());

    m_weaponHand->setPipBoyScale(m_pipBoyGrowth.update(grown, m_pipBoyScale, dt));
    m_weaponHand->setPipBoyAngle(m_pipBoyAngle);
  }


  bool VrStereoRenderer::isRightHandAtPipBoy(
    const VrInputState&         input,
          VrGameStateKind       state) {
    // The right hand taking an item's cap off is near the left wrist too
    if (!m_pipBoyGazeAvailable || state != VrGameStateKind::InGame
     || m_pipBoyControl.state() != VrPipBoyState::Closed
     || (m_consumables && m_consumables->busy()))
      return false;

    const VrControllerState& left  = input.controllers[uint32_t(VrHand::Left)];
    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];
    const VrVector3* offset = m_weaponHand->pipBoyScreen();

    // With both hands on the weapon, the right hand is close to the left
    // one and a squeeze of its grip does not reach for the light
    bool gripped = input.hasActions && input.actions.isPressed(VrAction::TwoHandGrip);

    return left.isActive && right.isActive && offset && !gripped
        && vrIsHandAtPipBoy(right, vrComputeControllerPoint(left, *offset));
  }


  void VrStereoRenderer::updateHandPick(
    const VrInputState&         input,
          VrGameStateKind       state) {
    if (!m_handPick)
      return;

    // The game picks after this frame is drawn, from the same camera
    std::array<VrHandRay, VrHandCount> rays;
    std::array<const VrHandRay*, VrHandCount> tracked = { };

    for (uint32_t i = 0; i < VrHandCount; i++) {
      const VrControllerState& controller = input.controllers[i];

      if (state != VrGameStateKind::InGame || !m_hasReference || !controller.isActive)
        continue;

      VrGameCameraPose aim = vrComputeEyeCameraPose(m_gameCameraPose,
        vrComputeEyeInReference(m_reference, controller.aimPose), VrGameUnitsPerMetre);

      rays[i]    = { aim.position, aim.forward };
      tracked[i] = &rays[i];
    }

    m_handPick->setRays(tracked);
  }


  VrGameCameraPose VrStereoRenderer::handInGame(const VrControllerState& controller) const {
    // Points where the controller points, held where the controller is
    VrGameCameraPose hand = vrComputeEyeCameraPose(m_gameCameraPose,
      vrComputeEyeInReference(m_reference, controller.aimPose), VrGameUnitsPerMetre);
    hand.position = vrComputeEyeCameraPose(m_gameCameraPose,
      vrComputeEyeInReference(m_reference, controller.gripPose), VrGameUnitsPerMetre).position;
    return hand;
  }


  void VrStereoRenderer::updateNpcGaze() {
    if (!m_npcGaze)
      return;

    // The Caravan challenger looks down at the cards on their way
    VrVector3 table;

    if (m_minigames && m_minigames->caravanTableGaze(table)) {
      m_npcGaze->setHead(&table);
      return;
    }

    if (!m_hasReference || !m_hasHeadPose) {
      m_npcGaze->setHead(nullptr);
      return;
    }

    VrVector3 head = vrComputeEyeCameraPose(m_gameCameraPose,
      vrComputeEyeInReference(m_reference, m_headPose), VrGameUnitsPerMetre).position;
    m_npcGaze->setHead(&head);
  }


  void VrStereoRenderer::updateBodyPose(
    const VrInputState&         input,
          VrGameStateKind       state) {
    // For other mods (FNVVR_BodyPose): the head and the hands in the world,
    // only in the game, where the player's character stands
    m_bodyPoseSet = true;

    if (state != VrGameStateKind::InGame || !m_hasReference || m_viewMoved) {
      vrSetBodyPose(nullptr, nullptr, nullptr);
      return;
    }

    VrGameCameraPose head, hands[VrHandCount];
    const VrGameCameraPose* parts[VrHandCount] = { };

    if (m_hasHeadPose) {
      head = vrComputeEyeCameraPose(m_gameCameraPose,
        vrComputeEyeInReference(m_reference, m_headPose), VrGameUnitsPerMetre);
    }

    for (uint32_t i = 0; i < VrHandCount; i++) {
      if (input.controllers[i].isActive) {
        hands[i] = handInGame(input.controllers[i]);
        parts[i] = &hands[i];
      }
    }

    float body = 0.0f;
    bool hasBody = m_controls.bodyHeading(body);

    vrSetBodyPose(m_hasHeadPose ? &head : nullptr,
      parts[uint32_t(VrHand::Left)], parts[uint32_t(VrHand::Right)], hasBody ? &body : nullptr);
  }


  bool VrStereoRenderer::cullingView(VrGameCameraPose& pose, VrGameFrustum& frustum) {
    // The eyes are drawn on the same camera, see renderFrame
    if (!m_hasReference || !m_hasHeadPose || !m_hasCullingFov)
      return false;

    // The game passes its own camera, behind the player or far from a seat:
    // the eyes' camera of the last frame is what is about to be seen
    if (m_viewMoved)
      pose = m_gameCameraPose;
    else
      m_controls.adjustCamera(pose);

    pose = vrComputeEyeCameraPose(pose,
      vrComputeEyeInReference(m_reference, m_headPose), VrGameUnitsPerMetre);
    frustum = vrComputeGameFrustum(m_cullingFov);
    return true;
  }


  bool VrStereoRenderer::sharedPassView(VrGameCameraPose& pose, VrGameFrustum& frustum) {
    // The head on the eyes' base camera, with the view of both eyes
    if (!m_hasReference || !m_hasHeadPose || !m_hasCullingFov)
      return false;

    pose = vrComputeEyeCameraPose(m_gameCameraPose,
      vrComputeEyeInReference(m_reference, m_headPose), VrGameUnitsPerMetre);
    frustum = vrComputeGameFrustum(m_cullingFov);
    return true;
  }


  void VrStereoRenderer::captureEye() {
    if (m_eye == NoEye || m_eyeCopied[m_eye])
      return;

    // A mini-game's scene drawn at the last moment: when the first-person
    // pass did not run, and for the rendered menus, like the console's. The
    // game's clear does nothing outside of its render group.
    if (m_minigames && m_minigames->active() && !m_minigameDrawn[m_eye]) {
      if (!m_minigames->showsRenderedMenu())
        m_device->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, vrGameDepthClear(), 0);

      drawMinigame();
    }

    // The console's terminal belongs to the 3D image, drawn with the eye
    if (m_terminal)
      m_terminal->drawEye(*m_eyeView);

    logEyeCapture();

    uint32_t copyGpu = gpuBegin(VrGpuSection::pass(m_eye, VrRenderPass::EyeCopy));
    m_eyeCopied[m_eye] = copyRenderTarget(m_eye);
    gpuEnd(copyGpu);

    if (m_eyeCopied[m_eye] && m_scopeVisible) {
      Com<IDirect3DSurface9> eyeSurface;

      if (SUCCEEDED(m_eyeTextures[m_eye]->GetSurfaceLevel(0, &eyeSurface)))
        m_scopeRender->presentLens(eyeSurface.ptr());
    }

    if (!m_eyeCopied[m_eye] && !m_loggedFailure) {
      Logger::err("VR: Failed to copy the rendered eye image");
      m_loggedFailure = true;
    }
  }


  void VrStereoRenderer::setMinigamesEnabled(bool enabled) {
    if (enabled == (m_minigames != nullptr))
      return;

    m_menuScenes.leaveToEyes(0, false);

    if (m_renderPasses)
      m_renderPasses->setBeforeFirstPerson(nullptr);

    if (!enabled) {
      if (m_caravanValues)
        m_caravanValues->hide();

      m_minigames->setCaravanValuesShown(false);
      m_minigames = nullptr;
      return;
    }

    m_minigames = VrMinigames::create(m_device, m_backend);

    if (!m_minigames) {
      Logger::warn("VR: The mini-games' data was not found, they stay on the menu panel");
      return;
    }

    Logger::info("VR: The mini-games' scenes are drawn in the eye images");

    if (m_renderPasses) {
      m_renderPasses->setBeforeFirstPerson([this] {
        if (m_minigames && m_minigames->drawsBeforeFirstPerson()
         && m_eye != NoEye && m_eyeView && !m_minigameDrawn[m_eye])
          drawMinigame();
      });
    }
  }


  void VrStereoRenderer::drawMinigame() {
    m_minigameDrawn[m_eye] = true;

    VrGameCameraState world = m_renderCamera.save();
    m_minigames->drawEye(*m_eyeView, world.frustum[4], world.frustum[5]);
  }


  void VrStereoRenderer::logGameFrustum() {
    constexpr float DegreesPerRadian = 57.2957795f;
    constexpr float Tolerance = 1e-4f;

    const float* frustum = m_gameCamera.frustum;
    bool changed = false;

    for (uint32_t i = 0; i < 4; i++)
      changed |= std::abs(frustum[i] - m_loggedGameFrustum[i]) > Tolerance;

    if (!changed || m_gameFrustumLogs > MaxGameFrustumLogs)
      return;

    std::copy(frustum, frustum + 4, m_loggedGameFrustum);

    if (m_gameFrustumLogs++ == MaxGameFrustumLogs) {
      Logger::info("VR: The game's camera frustum keeps changing, further changes are not logged");
      return;
    }

    // Left, right, top and bottom are tangents of the half angles
    Logger::info(str::format("VR: The game's camera frustum is left ", frustum[0], " right ", frustum[1],
      " top ", frustum[2], " bottom ", frustum[3], " (",
      (std::atan(frustum[1]) - std::atan(frustum[0])) * DegreesPerRadian, "x",
      (std::atan(frustum[2]) - std::atan(frustum[3])) * DegreesPerRadian, " degrees), near ",
      frustum[4], " far ", frustum[5]));
  }


  void VrStereoRenderer::logEyeCapture() {
    D3DSURFACE_DESC target = { };
    m_gameTarget->GetDesc(&target);

    if (target.Width != m_loggedTargetWidth || target.Height != m_loggedTargetHeight) {
      D3DVIEWPORT9 viewport = { };
      m_device->GetViewport(&viewport);

      D3DSURFACE_DESC eye = { };
      m_eyeTextures[m_eye]->GetLevelDesc(0, &eye);

      Logger::info(str::format("VR: Eye image copied from a ", target.Width, "x", target.Height,
        " game target (viewport ", viewport.X, ",", viewport.Y, " ", viewport.Width, "x", viewport.Height,
        ") into a ", eye.Width, "x", eye.Height, " eye texture"));

      m_loggedTargetWidth  = target.Width;
      m_loggedTargetHeight = target.Height;
    }

    if (m_warnedEyeFrustum || m_screenPass)
      return;

    // The game may set its own field of view while it draws the frame
    VrGameFrustum written = vrComputeGameFrustum(m_eyeView->fov);
    const float expected[4] = { written.left, written.right, written.top, written.bottom };
    VrGameCameraState camera = m_renderCamera.save();
    const float* used = camera.frustum;

    for (uint32_t i = 0; i < 4; i++) {
      if (std::abs(used[i] - expected[i]) > 1e-4f) {
        Logger::warn(str::format("VR: The eye was drawn with the frustum left ", used[0], " right ", used[1],
          " top ", used[2], " bottom ", used[3], " instead of the headset's left ", expected[0],
          " right ", expected[1], " top ", expected[2], " bottom ", expected[3]));
        m_warnedEyeFrustum = true;
        return;
      }
    }

    if (!m_loggedEyeFrustum) {
      Logger::info("VR: The eye is drawn with the headset's frustum");
      m_loggedEyeFrustum = true;
    }
  }


  VrFrameTiming VrStereoRenderer::waitFrame() {
    // The last frame reaches the runtime before it is asked for the next
    m_submitter.finish();

    VrCpuPhaseScope phase(m_cpuSampler.get(), uint8_t(VrCpuPhase::Wait));
    return m_backend.waitFrame();
  }


  void VrStereoRenderer::countFrame(const VrFrameTiming& timing) {
    if (m_spikeLog && timing.hasPreviousCycle)
      m_spikeLog->setCycle(m_frameId, timing.previousCycle, timing.previousCycleEnd);

    m_frameId += 1;

    if (m_cpuSampler)
      m_cpuSampler->setFrame(m_frameId);

    double periodMs = double(timing.predictedPeriod) * 1e-6;

    if (!m_spikeLogWanted || periodMs <= 0.0 || (m_spikeLog && m_spikeLogPeriodMs == periodMs))
      return;

    m_spikeLogPeriodMs = periodMs;
    m_spikeLog = std::make_unique<VrSpikeLog>(periodMs, m_gpuTimer != nullptr,
      [] (const std::string& line) { Logger::info(line); });

    if (m_gpuTimer) {
      m_gpuTimer->setFrameCallback([this] (uint64_t frameId, const VrGpuFrameTimes& times) {
        m_spikeLog->setGpu(frameId, times);
      });
    }

    if (m_cpuSampler) {
      VrCpuSampler* sampler = m_cpuSampler.get();
      m_spikeLog->setSpikeCallback([sampler] (uint64_t frameId) { sampler->markSpike(frameId); });
    }

    Logger::info(str::format("VR: Frames longer than the period of ", periodMs, " ms are logged one by one"));
  }


  uint32_t VrStereoRenderer::gpuBegin(VrGpuSection section) {
    return m_gpuTimer ? m_gpuTimer->begin(section) : VrGpuTimer::NoToken;
  }


  void VrStereoRenderer::gpuEnd(uint32_t token) {
    if (m_gpuTimer)
      m_gpuTimer->end(token);
  }


  bool VrStereoRenderer::copyRenderTarget(uint32_t eye) {
    Com<IDirect3DSurface9> destination;

    if (FAILED(m_eyeTextures[eye]->GetSurfaceLevel(0, &destination)))
      return false;

    return SUCCEEDED(m_device->StretchRect(
      m_gameTarget.ptr(), nullptr, destination.ptr(), nullptr, D3DTEXF_LINEAR));
  }



  bool VrStereoRenderer::leftRenderedMenu(VrGameStateKind state) {
    // A terminal powering off, then the menu mode the game stays in for a
    // few frames, leave nothing but the interface's cursor to draw: the
    // panel waits for a menu to be drawn there
    bool renderedMenu = m_minigames && m_minigames->drawsRenderedMenu();

    if (m_renderedMenuShown && !renderedMenu)
      m_leavingRenderedMenu = true;

    m_renderedMenuShown = renderedMenu;

    if (m_leavingRenderedMenu && (state != VrGameStateKind::Menu || renderedMenu
     || !m_hudLayers.menusFound() || m_hudLayers.isMenuDrawn()))
      m_leavingRenderedMenu = false;

    return m_leavingRenderedMenu;
  }


  VrStereoRenderer::InterfaceLayer VrStereoRenderer::chooseLayer(VrGameStateKind state) const {
    if (m_interfaceFailed)
      return InterfaceLayer::None;

    switch (state) {
      case VrGameStateKind::InGame:
        return m_hudAvailable ? InterfaceLayer::Hud : InterfaceLayer::None;
      case VrGameStateKind::Menu:
        return InterfaceLayer::Menu;
      case VrGameStateKind::PipBoy:
        return m_hudLayers.menusFound() || m_pipBoyPanel ? InterfaceLayer::Menu : InterfaceLayer::None;
      default:
        return InterfaceLayer::None;
    }
  }


  VrStereoRenderer::InterfaceLayer VrStereoRenderer::eyeLayer() const {
    if (m_eye == 0)
      return m_layer;

    // The HUD that the game keeps over a menu, drawn without the menu
    if (m_eye == 1 && m_layer == InterfaceLayer::Menu && m_hudAvailable && m_hudLayers.menusFound())
      return InterfaceLayer::Hud;

    if (m_eye == 1 && m_layer == InterfaceLayer::Hud && m_handHudAvailable)
      return InterfaceLayer::HandHud;

    return InterfaceLayer::None;
  }


  bool VrStereoRenderer::renderLayer(
          void*                 interfaceManager,
          void*                 arg0,
          uint32_t              arg1) {
    InterfaceLayer layer = eyeLayer();

    if (layer == InterfaceLayer::None || !createInterfaceTextures())
      return false;

    IDirect3DTexture9* texture = m_menuTexture.ptr();

    if (layer == InterfaceLayer::Hud)
      texture = m_hudTexture.ptr();
    else if (layer == InterfaceLayer::HandHud)
      texture = m_handHudTexture.ptr();

    // The game draws its interface over the whole target, which must have
    // the size of its window for its scissor rectangles
    Com<IDirect3DSurface9> layerSurface;
    Com<IDirect3DSurface9> drawSurface;
    Com<IDirect3DSurface9> renderTarget;
    Com<IDirect3DSurface9> depthStencil;

    if (FAILED(texture->GetSurfaceLevel(0, &layerSurface))
     || FAILED(interfaceDrawTexture(texture)->GetSurfaceLevel(0, &drawSurface))
     || FAILED(m_device->GetRenderTarget(0, &renderTarget)))
      return false;

    // The interface draws without depth, and the game's depth buffer may not
    // match the texture's sample count
    m_device->GetDepthStencilSurface(&depthStencil);
    m_device->SetDepthStencilSurface(nullptr);
    m_device->SetRenderTarget(0, drawSurface.ptr());

    if (layer == InterfaceLayer::Menu && m_menuScenes.isAnyOpen())
      renderMenuScenes();
    else if (!(layer == InterfaceLayer::Menu && m_overPipBoy && m_pipBoyPanel
            && copyPipBoyScreen(drawSurface.ptr())))
      m_device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(0, 0, 0, 0), 1.0f, 0);

    // The other HUD groups were culled by isolateHud when the interface
    // was culled, which may run on a worker thread that this pass waits for.
    // This is the game's function, not a hook on its call: JohnnyGuitar's draws
    // camera overlays with a flat camera on the bound target, which a panel
    // must not get, and the cursor the game draws here without it.
    g_originalRenderInterface(interfaceManager, nullptr, arg0, arg1);
    m_hudLayers.restore();

    Com<IDirect3DSurface9> usedTarget;
    m_device->GetRenderTarget(0, &usedTarget);
    bool kept = usedTarget == drawSurface;

    // Stretched back to square pixels, see VrInterfaceShape
    if (kept && drawSurface != layerSurface)
      kept = SUCCEEDED(m_device->StretchRect(drawSurface.ptr(), nullptr, layerSurface.ptr(), nullptr, D3DTEXF_LINEAR));
    // Menus are shown even if the HUD could not be hidden: the game hides
    // most of it while a menu is open
    bool rendered = kept && (m_hudIsolated || layer == InterfaceLayer::Menu);

    if (layer == InterfaceLayer::Hud)
      m_hudRendered = rendered;
    else if (layer == InterfaceLayer::HandHud)
      m_handHudRendered = rendered;
    else
      m_menuRendered = rendered && (m_menuDrawn || m_pipBoyPanelDrawn);

    m_device->SetRenderTarget(0, renderTarget.ptr());
    m_device->SetDepthStencilSurface(depthStencil.ptr());

    if (!rendered && !m_loggedHudFailure) {
      Logger::err(kept
        ? "VR: The interface pass did not cull the HUD, the HUD is not shown in the headset"
        : "VR: The interface pass changed the render target, the HUD and menus are not shown in the headset");
      m_loggedHudFailure = true;
    }

    return true;
  }


  void VrStereoRenderer::renderMenuScenes() {
    // The panel stays transparent around the scene, so that the live world
    // is seen behind it as with the other menus
    m_device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(0, 0, 0, 0), 1.0f, 0);

    if (!createMenuSceneResources())
      return;

    m_device->SetDepthStencilSurface(m_menuDepth.ptr());
    m_device->Clear(0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, vrGameDepthClear(), 0);
    m_menuScenes.render();

    Com<IDirect3DSurface9> usedDepth;
    m_device->GetDepthStencilSurface(&usedDepth);
    bool depthKept = usedDepth == m_menuDepth;

    if (!depthKept && !m_loggedMenuDepthChange) {
      Logger::warn("VR: A menu scene changed the depth buffer, it is shown on an opaque background");
      m_loggedMenuDepthChange = true;
    }

    m_device->SetDepthStencilSurface(m_menuDepth.ptr());
    makeMenuSceneOpaque(depthKept);
    m_device->SetDepthStencilSurface(nullptr);
  }


  void VrStereoRenderer::showPipBoyExtras() {
    D3DSURFACE_DESC desc = { };

    if (FAILED(m_menuTexture->GetLevelDesc(0, &desc)) || !desc.Width)
      return;

    float width  = m_panelWidth;
    float height = width * float(desc.Height) / float(desc.Width);

    m_pipBoyHint->show(m_panelPose, width, height, m_pipBoyHintHovered);
    m_pipBoyLampBar->show(m_panelPose, width, height, currentPipBoyView());

    // One rectangle in the panel's plane from the bar's bottom to the
    // sign's top: the lasers point at it where the panel is not in the way
    float top    = 0.5f * height + VrPipBoyHintLayout::Gap + VrPipBoyHint::heightFor(width);
    float bottom = -(0.5f * height + VrPipBoyLampBarLayout::Gap + VrPipBoyLampBar::heightFor(width));

    m_pipBoyExtras.pose = m_panelPose;
    m_pipBoyExtras.pose.position = vrTransformPoint(m_panelPose, VrVector3 { 0.0f, 0.5f * (top + bottom), 0.0f });
    m_pipBoyExtras.width  = width;
    m_pipBoyExtras.height = top - bottom;
    m_pipBoyExtrasCentre  = 0.5f * (top + bottom);
    m_pipBoyExtrasPanelHeight = height;
    m_pipBoyExtrasShown   = true;
  }


  void VrStereoRenderer::clickPipBoyExtras() {
    const VrPointerSurfaceState& surface = m_controls.pointerSurfaceState();
    bool pressed = surface.hit && surface.trigger && !m_pipBoyExtrasTrigger;
    m_pipBoyExtrasTrigger = surface.hit && surface.trigger;

    // Back from the surface's point to the panel's plane, in metres from
    // its centre, +Y up
    float width  = m_pipBoyExtras.width;
    float height = m_pipBoyExtrasPanelHeight;
    float x = (surface.uv.x - 0.5f) * width;
    float y = (0.5f - surface.uv.y) * m_pipBoyExtras.height + m_pipBoyExtrasCentre;

    // The sign, right-aligned above the panel: framed, with the game's
    // focus sound, while a laser is on it
    float signWidth  = VrPipBoyHintLayout::WidthShare * width;
    float signBottom = 0.5f * height + VrPipBoyHintLayout::Gap;
    bool  onSign     = surface.hit && m_pipBoyExtrasShown && x >= 0.5f * width - signWidth && y >= signBottom;

    if (onSign && !m_pipBoyHintHovered && !vrPlayInterfaceSound(FocusSound) && !m_loggedFocusSound) {
      Logger::warn(str::format("VR: The sound ", FocusSound, " was not found, the Pip-Boy's close sign is silent"));
      m_loggedFocusSound = true;
    }

    m_pipBoyHintHovered = onSign;

    if (!pressed || !m_pipBoyExtrasShown)
      return;

    if (onSign) {
      m_pipBoyCloseClicked = true;
      Logger::info("VR: The Pip-Boy's close sign is clicked");
      return;
    }

    // The lamp bar, centred below the panel
    float barWidth  = VrPipBoyLampBarLayout::WidthShare * width;
    float barHeight = VrPipBoyLampBar::heightFor(width);
    float barTop    = -(0.5f * height + VrPipBoyLampBarLayout::Gap);

    float barX = x / barWidth + 0.5f;
    float barY = (barTop - y) / barHeight;

    VrPipBoyView view = vrPipBoyLampBarKnobAt(barX, barY);

    // The game's own "view to set" did not switch the view from here: the
    // knob pages to it with LT and RT, as the grips do, a step at a time
    VrPipBoyView current = currentPipBoyView();

    if (view != VrPipBoyView::None && current != VrPipBoyView::None && view != current) {
      m_pipBoyPager.start(view, pipBoyPagerClock());
      Logger::info(str::format("VR: The Pip-Boy's knob ", uint32_t(view), " on the lamp bar is clicked, ",
        int32_t(view) - int32_t(current), " page(s) from ", uint32_t(current)));
    }
  }


  void VrStereoRenderer::pagePipBoy() {
    float now = pipBoyPagerClock();
    VrPipBoyView current = currentPipBoyView();
    int32_t step = m_pipBoyPager.update(current, m_controls.isPagingPipBoy(), now);

    if (step) {
      m_controls.pagePipBoy(step);
      Logger::info(str::format("VR: The Pip-Boy pages ", step > 0 ? "forward" : "back", " from view ",
        uint32_t(current), ", ", uint32_t(std::round(1000.0f * m_pipBoyPager.elapsed(now))), " ms after the knob's click"));
    }
  }


  float VrStereoRenderer::pipBoyPagerClock() const {
    return std::chrono::duration<float>(std::chrono::steady_clock::now() - m_pipBoyPagerEpoch).count();
  }


  VrPipBoyView VrStereoRenderer::currentPipBoyView() const {
    using IsMenuActiveFn = bool (__cdecl*)(uint32_t menuId, uint32_t unused);
    auto active = [] (uint32_t id) {
      return reinterpret_cast<IsMenuActiveFn>(VrGame::IsMenuActive)(id, 0);
    };

    if (active(VrGame::StatsMenuId))
      return VrPipBoyView::Stats;

    if (active(VrGame::InventoryMenuId))
      return VrPipBoyView::Items;

    if (active(VrGame::MapMenuId))
      return VrPipBoyView::Data;

    return VrPipBoyView::None;
  }


  bool VrStereoRenderer::copyPipBoyScreen(IDirect3DSurface9* target) {
    // The Pip-Boy's menus are drawn into their texture before the world,
    // whose wrist screen shows it: the interface pass then draws the menus
    // that are not on the Pip-Boy, such as message boxes, over the copy
    Com<IDirect3DSurface9> screen;
    D3DSURFACE_DESC desc = { };

    // The part of the texture with the menus, around which the panel draws
    // a casing like the wrist's; the panel's image is the menu layer's, in
    // square pixels, while the target may be the narrower window's
    RECT used = { };
    D3DSURFACE_DESC targetDesc = { };
    D3DSURFACE_DESC layerDesc = { };
    RECT inside = { };

    bool found = pipBoyScreenSurface(screen) && SUCCEEDED(screen->GetDesc(&desc))
      && SUCCEEDED(target->GetDesc(&targetDesc)) && SUCCEEDED(m_menuTexture->GetLevelDesc(0, &layerDesc));

    if (found) {
      VrPipBoyPanelLayout layout = vrComputePipBoyPanelLayout(layerDesc.Width, layerDesc.Height,
        desc.Width, desc.Height, m_pipBoyCropWanted, m_pipBoyFrame);
      m_pipBoyCrop = layout.crop;
      m_pipBoyInside = { layout.inside.left, layout.inside.top, layout.inside.right, layout.inside.bottom };

      used.left   = LONG(std::round(layout.crop.left   * float(desc.Width)));
      used.top    = LONG(std::round(layout.crop.top    * float(desc.Height)));
      used.right  = LONG(std::round(layout.crop.right  * float(desc.Width)));
      used.bottom = LONG(std::round(layout.crop.bottom * float(desc.Height)));

      inside.left   = LONG(std::round(layout.inside.left   * float(targetDesc.Width)));
      inside.top    = LONG(std::round(layout.inside.top    * float(targetDesc.Height)));
      inside.right  = LONG(std::round(layout.inside.right  * float(targetDesc.Width)));
      inside.bottom = LONG(std::round(layout.inside.bottom * float(targetDesc.Height)));

      m_device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(0xFF, 0, 0, 0), 1.0f, 0);
    }

    if (!found || inside.right <= inside.left || inside.bottom <= inside.top || used.right <= used.left
     || FAILED(m_device->StretchRect(screen.ptr(), &used, target, &inside, D3DTEXF_LINEAR))) {
      if (!m_loggedPipBoyPanelFailure) {
        Logger::warn("VR: The Pip-Boy's screen texture was not found, the Pip-Boy is not shown on the panel");
        m_loggedPipBoyPanelFailure = true;
      }

      return false;
    }

    // The casing, blended over the copy: clear where the screen is, with its
    // rounded corners over the copy's dark rim. The alpha the game leaves in
    // the texture is not usable: the panel is opaque, as the wrist screen is
    if (createMenuSceneResources()) {
      VrPipBoyPanelLayout drawn;
      drawn.crop = m_pipBoyCrop;
      drawn.inside = { m_pipBoyInside.left, m_pipBoyInside.top, m_pipBoyInside.right, m_pipBoyInside.bottom };

      // With the casing, only the screen's place is made opaque: the casing
      // wrote its own alpha, clear in the rounded outer corners
      bool cased = drawPipBoyCasing(layerDesc, targetDesc, drawn);
      makeMenuSceneOpaque(false, cased ? &inside : nullptr);
    }

    if (!m_loggedPipBoyPanel) {
      Logger::info(str::format("VR: The Pip-Boy's screen is shown on the panel, ", used.right - used.left, "x",
        used.bottom - used.top, " at ", used.left, ",", used.top, " of a ", desc.Width, "x", desc.Height, " texture"));
      m_loggedPipBoyPanel = true;
    }

    m_pipBoyPanelDrawn = true;
    return true;
  }


  bool VrStereoRenderer::drawPipBoyCasing(const D3DSURFACE_DESC& layer,
      const D3DSURFACE_DESC& targetDesc, const VrPipBoyPanelLayout& layout) {
    // Painted at half the panel's size: a smooth surface, and only a few MB
    // of the game's address space for a moment while it is painted
    uint32_t width  = std::max<uint32_t>(1, layer.Width  / 2);
    uint32_t height = std::max<uint32_t>(1, layer.Height / 2);
    uint32_t left   = uint32_t(std::round(layout.inside.left   * float(width)));
    uint32_t top    = uint32_t(std::round(layout.inside.top    * float(height)));
    uint32_t right  = uint32_t(std::round(layout.inside.right  * float(width)));
    uint32_t bottom = uint32_t(std::round(layout.inside.bottom * float(height)));
    uint32_t radius = std::max<uint32_t>(2, uint32_t(std::round(0.018f * float(width))));
    uint32_t outer  = uint32_t(std::round(std::min(std::max(m_pipBoyCornerRadius, 0.0f), 0.2f) * float(width)));
    uint32_t key[7] = { width, height, left, top, right, bottom, outer };

    if (!m_pipBoyCasing.ptr() || std::memcmp(key, m_pipBoyCasingKey, sizeof(key)) != 0) {
      // Tried once per size: a failure, as with the address space nearly
      // full, is not retried every frame with a few MB each time
      if (std::memcmp(key, m_pipBoyCasingFailedKey, sizeof(key)) == 0)
        return false;

      m_pipBoyCasing = nullptr;
      std::memcpy(m_pipBoyCasingFailedKey, key, sizeof(key));
      Com<IDirect3DTexture9> staging;

      if (FAILED(m_device->CreateTexture(width, height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM,
            &staging, nullptr))
       || FAILED(m_device->CreateTexture(width, height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
            &m_pipBoyCasing, nullptr)))
        return false;

      std::vector<uint8_t> rgba = vrPaintPipBoyCasing(width, height, left, top, right, bottom, radius, outer);
      D3DLOCKED_RECT locked;

      if (FAILED(staging->LockRect(0, &locked, nullptr, 0)))
        return false;

      for (uint32_t y = 0; y < height; y++) {
        uint8_t* row = static_cast<uint8_t*>(locked.pBits) + size_t(y) * locked.Pitch;
        const uint8_t* src = &rgba[size_t(y) * width * 4];

        for (uint32_t x = 0; x < width; x++) {
          row[x * 4 + 0] = src[x * 4 + 2];
          row[x * 4 + 1] = src[x * 4 + 1];
          row[x * 4 + 2] = src[x * 4 + 0];
          row[x * 4 + 3] = src[x * 4 + 3];
        }
      }

      staging->UnlockRect(0);

      if (FAILED(m_device->UpdateTexture(staging.ptr(), m_pipBoyCasing.ptr()))) {
        m_pipBoyCasing = nullptr;
        return false;
      }

      std::memcpy(m_pipBoyCasingKey, key, sizeof(key));
      std::memset(m_pipBoyCasingFailedKey, 0, sizeof(m_pipBoyCasingFailedKey));
    }

    // A quad over the bound target, blended by the casing's alpha
    m_menuSceneState->Capture();

    D3DVIEWPORT9 viewport = { 0, 0, targetDesc.Width, targetDesc.Height, 0.0f, 1.0f };
    m_device->SetViewport(&viewport);
    m_device->SetVertexShader(nullptr);
    m_device->SetPixelShader(nullptr);
    m_device->SetTexture(0, m_pipBoyCasing.ptr());
    m_device->SetTexture(1, nullptr);
    m_device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);

    m_device->SetRenderState(D3DRS_ZENABLE,           D3DZB_FALSE);
    m_device->SetRenderState(D3DRS_ZWRITEENABLE,      FALSE);
    m_device->SetRenderState(D3DRS_STENCILENABLE,     FALSE);
    m_device->SetRenderState(D3DRS_ALPHABLENDENABLE,  TRUE);
    m_device->SetRenderState(D3DRS_SRCBLEND,          D3DBLEND_SRCALPHA);
    m_device->SetRenderState(D3DRS_DESTBLEND,         D3DBLEND_INVSRCALPHA);
    m_device->SetRenderState(D3DRS_BLENDOP,           D3DBLENDOP_ADD);
    // The alpha is the casing's: clear in its outer corners and over the
    // screen, which is made opaque afterwards
    m_device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
    m_device->SetRenderState(D3DRS_SRCBLENDALPHA,     D3DBLEND_ONE);
    m_device->SetRenderState(D3DRS_DESTBLENDALPHA,    D3DBLEND_ZERO);
    m_device->SetRenderState(D3DRS_BLENDOPALPHA,      D3DBLENDOP_ADD);
    m_device->SetRenderState(D3DRS_ALPHATESTENABLE,   FALSE);
    m_device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    m_device->SetRenderState(D3DRS_FOGENABLE,         FALSE);
    m_device->SetRenderState(D3DRS_LIGHTING,          FALSE);
    m_device->SetRenderState(D3DRS_CULLMODE,          D3DCULL_NONE);
    m_device->SetRenderState(D3DRS_SRGBWRITEENABLE,   FALSE);
    m_device->SetRenderState(D3DRS_COLORWRITEENABLE,  0xF);

    m_device->SetTextureStageState(0, D3DTSS_COLOROP,   D3DTOP_SELECTARG1);
    m_device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    m_device->SetTextureStageState(0, D3DTSS_ALPHAOP,   D3DTOP_SELECTARG1);
    m_device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    m_device->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    m_device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    m_device->SetTextureStageState(1, D3DTSS_COLOROP,   D3DTOP_DISABLE);
    m_device->SetTextureStageState(1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE);

    m_device->SetSamplerState(0, D3DSAMP_MINFILTER,   D3DTEXF_LINEAR);
    m_device->SetSamplerState(0, D3DSAMP_MAGFILTER,   D3DTEXF_LINEAR);
    m_device->SetSamplerState(0, D3DSAMP_MIPFILTER,   D3DTEXF_NONE);
    m_device->SetSamplerState(0, D3DSAMP_ADDRESSU,    D3DTADDRESS_CLAMP);
    m_device->SetSamplerState(0, D3DSAMP_ADDRESSV,    D3DTADDRESS_CLAMP);
    m_device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);

    // Pre-transformed vertices, offset by half a pixel to cover whole pixels
    float quadRight  = float(targetDesc.Width)  - 0.5f;
    float quadBottom = float(targetDesc.Height) - 0.5f;
    float quad[4][6] = {
      { -0.5f,  -0.5f,  0.0f, 1.0f, 0.0f, 0.0f },
      { quadRight, -0.5f,  0.0f, 1.0f, 1.0f, 0.0f },
      { -0.5f, quadBottom, 0.0f, 1.0f, 0.0f, 1.0f },
      { quadRight, quadBottom, 0.0f, 1.0f, 1.0f, 1.0f },
    };

    bool drawn = SUCCEEDED(m_device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0])));

    m_menuSceneState->Apply();
    return drawn;
  }


  void VrStereoRenderer::makeMenuSceneOpaque(bool depthTested, const RECT* only) {
    // The alpha written by the scene's shaders is not usable, so it is set
    // to one wherever the scene wrote depth, with a quad at the cleared
    // depth: the test does not depend on which way depth goes
    float cleared = vrGameDepthClear();
    D3DSURFACE_DESC desc = { };
    interfaceDrawTexture(m_menuTexture.ptr())->GetLevelDesc(0, &desc);

    m_menuSceneState->Capture();

    D3DVIEWPORT9 viewport = { 0, 0, desc.Width, desc.Height, 0.0f, 1.0f };
    m_device->SetViewport(&viewport);
    m_device->SetVertexShader(nullptr);
    m_device->SetPixelShader(nullptr);
    m_device->SetTexture(0, nullptr);
    m_device->SetFVF(D3DFVF_XYZRHW);

    m_device->SetRenderState(D3DRS_ZENABLE,           depthTested ? D3DZB_TRUE : D3DZB_FALSE);
    m_device->SetRenderState(D3DRS_ZFUNC,             D3DCMP_NOTEQUAL);
    m_device->SetRenderState(D3DRS_ZWRITEENABLE,      FALSE);
    m_device->SetRenderState(D3DRS_STENCILENABLE,     FALSE);
    m_device->SetRenderState(D3DRS_ALPHABLENDENABLE,  FALSE);
    m_device->SetRenderState(D3DRS_ALPHATESTENABLE,   FALSE);
    m_device->SetRenderState(D3DRS_SCISSORTESTENABLE, only ? TRUE : FALSE);
    m_device->SetRenderState(D3DRS_FOGENABLE,         FALSE);
    m_device->SetRenderState(D3DRS_LIGHTING,          FALSE);
    m_device->SetRenderState(D3DRS_CULLMODE,          D3DCULL_NONE);
    m_device->SetRenderState(D3DRS_COLORWRITEENABLE,  D3DCOLORWRITEENABLE_ALPHA);

    if (only)
      m_device->SetScissorRect(only);
    m_device->SetRenderState(D3DRS_TEXTUREFACTOR,     0xFFFFFFFF);

    m_device->SetTextureStageState(0, D3DTSS_COLOROP,   D3DTOP_SELECTARG1);
    m_device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    m_device->SetTextureStageState(0, D3DTSS_ALPHAOP,   D3DTOP_SELECTARG1);
    m_device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
    m_device->SetTextureStageState(1, D3DTSS_COLOROP,   D3DTOP_DISABLE);
    m_device->SetTextureStageState(1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE);

    // Pre-transformed vertices, offset by half a pixel to cover whole pixels
    float right  = float(desc.Width)  - 0.5f;
    float bottom = float(desc.Height) - 0.5f;
    float quad[4][4] = {
      { -0.5f,  -0.5f,  cleared, 1.0f },
      { right,  -0.5f,  cleared, 1.0f },
      { -0.5f,  bottom, cleared, 1.0f },
      { right,  bottom, cleared, 1.0f },
    };

    m_device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));

    m_menuSceneState->Apply();
  }


  bool VrStereoRenderer::createMenuSceneResources() {
    if (m_menuDepth != nullptr)
      return true;

    if (m_menuDepthFailed)
      return false;

    D3DSURFACE_DESC desc = { };
    interfaceDrawTexture(m_menuTexture.ptr())->GetLevelDesc(0, &desc);

    if (FAILED(m_device->CreateDepthStencilSurface(desc.Width, desc.Height, D3DFMT_D24S8,
        D3DMULTISAMPLE_NONE, 0, TRUE, &m_menuDepth, nullptr))
     || FAILED(m_device->CreateStateBlock(D3DSBT_ALL, &m_menuSceneState))) {
      Logger::err(str::format("VR: Failed to create the ", desc.Width, "x", desc.Height,
        " menu depth buffer or its state block, the 3D scenes of menus are not shown in the headset"));
      m_menuDepth = nullptr;
      m_menuSceneState = nullptr;
      m_menuDepthFailed = true;
      return false;
    }

    return true;
  }


  void VrStereoRenderer::isolateHud() {
    // The flags stay set until the eye's interface pass is drawn, see
    // renderLayer. Menus are drawn without any HUD group, and the HUD
    // without the menus that are open.
    InterfaceLayer layer = eyeLayer();

    // The game culled the menus drawn on the Pip-Boy's screen before this
    if (layer == InterfaceLayer::Menu && m_overPipBoy)
      m_menuDrawn = m_hudLayers.isMenuDrawn();

    if (layer == InterfaceLayer::None || !m_hudAvailable || m_hudIsolated)
      return;

    // Just Loot Menu's list is shown at the prompt's hand, and stays on the
    // head panel only when the prompt cannot be shown
    bool lootListOnHead = !m_promptAvailable;

    if (layer == InterfaceLayer::Menu)
      m_hudIsolated = m_hudLayers.isolate(nullptr, 0, false);
    else if (layer == InterfaceLayer::HandHud)
      m_hudIsolated = m_hudLayers.isolate(HandHudGroups, std::size(HandHudGroups), true);
    else if (m_layer == InterfaceLayer::Menu)
      m_hudIsolated = m_hudLayers.isolateFromMenus(HeadHudGroups, std::size(HeadHudGroups), lootListOnHead);
    else
      m_hudIsolated = m_hudLayers.isolate(HeadHudGroups, std::size(HeadHudGroups), lootListOnHead);

    // Tiles other mods anchor in the world are drawn at their place, not
    // flat; their screen-fixed tiles named for the head stay off the others
    if (m_hudIsolated && m_worldTiles) {
      m_cullTiles.clear();
      m_worldTiles->tilesToCull(layer == InterfaceLayer::Hud, m_cullTiles);
      m_hudLayers.cullTiles(m_cullTiles.data(), m_cullTiles.size());
    }
  }


  void VrStereoRenderer::showWorldHud(const std::array<VrEyeView, VrEyeCount>& views) {
    // In the world with the HUD shown in front of the head, not over a menu
    bool shown = m_layer == InterfaceLayer::Hud && m_hudRendered && m_hasReference && m_hasHeadPose;

    if (m_worldTiles)
      m_worldTiles->show(shown, m_reference, m_gameCameraPose, m_headPose);

    if (m_compass) {
      float heading = 0.0f;

      if (shown) {
        heading = vrComputeCameraHeading(vrComputeEyeCameraPose(m_gameCameraPose,
          vrComputeEyeInReference(m_reference, m_headPose), VrGameUnitsPerMetre));
      }

      // Both eyes' field of view together
      VrFov fov = views[0].fov;

      for (const VrEyeView& view : views) {
        fov.angleLeft  = std::min(fov.angleLeft, view.fov.angleLeft);
        fov.angleRight = std::max(fov.angleRight, view.fov.angleRight);
        fov.angleUp    = std::max(fov.angleUp, view.fov.angleUp);
        fov.angleDown  = std::min(fov.angleDown, view.fov.angleDown);
      }

      // The VR test channel tunes the compass live, in memory only
      if (VrTestHooks::enabled()) {
        auto requests = VrTestHooks::takeCompassRequests();

        if (!requests.empty()) {
          VrCompassConfig config = m_compass->config();

          for (const auto& [name, value] : requests)
            vrSetCompassValue(config, name, value);

          m_compass->setConfig(config);
          Logger::info(str::format("VR: Compass set by the test channel: ", vrDescribeCompass(config)));
          VrTestHooks::publishCompass(vrDescribeCompass(config));
        } else if (VrTestHooks::compass().empty()) {
          VrTestHooks::publishCompass(vrDescribeCompass(m_compass->config()));
        }
      }

      static const std::vector<VrWorldTileInfo> NoTiles;
      m_compass->show(shown, heading, m_worldTiles ? m_worldTiles->tiles() : NoTiles, fov);

      if (m_questMarker) {
        VrVector3 target = { };
        VrVector3 player = { };
        bool found = shown && m_compass->nearestQuestTarget(target, player);
        m_questMarker->show(found, target, player, m_reference, m_gameCameraPose, m_headPose);
      }
    }
  }


  bool VrStereoRenderer::createInterfaceTextures() {
    if (m_hudTexture != nullptr)
      return true;

    D3DSURFACE_DESC desc = { };
    m_gameTarget->GetDesc(&desc);

    // One texture per panel, since a panel keeps showing its last image.
    // The HUD is drawn into one texture and rearranged into the panel's,
    // and the hand HUD into another, which is cut out into the hand panels'.
    // They have the interface's aspect; a target narrower than that gets a
    // texture of its own size for the game to draw into.
    VrExtent size = interfaceExtent(desc);

    bool created = SUCCEEDED(m_device->CreateTexture(size.width, size.height, 1,
        D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_hudTexture, nullptr))
      && SUCCEEDED(m_device->CreateTexture(size.width, size.height, 1,
        D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_hudPanelTexture, nullptr))
      && SUCCEEDED(m_device->CreateTexture(size.width, size.height, 1,
        D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_handHudTexture, nullptr))
      && SUCCEEDED(m_device->CreateTexture(size.width, size.height, 1,
        D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_menuTexture, nullptr));

    if (created && size.width != desc.Width) {
      created = SUCCEEDED(m_device->CreateTexture(desc.Width, desc.Height, 1,
        D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_interfaceDrawTexture, nullptr));
    }

    if (!created) {
      Logger::err(str::format("VR: Failed to create the ", size.width, "x", size.height,
        " interface textures, the HUD and menus are not shown in the headset"));
      m_hudTexture  = nullptr;
      m_hudPanelTexture = nullptr;
      m_handHudTexture = nullptr;
      m_menuTexture = nullptr;
      m_interfaceDrawTexture = nullptr;
      m_interfaceFailed = true;
    }

    return created;
  }


  IDirect3DTexture9* VrStereoRenderer::interfaceDrawTexture(IDirect3DTexture9* layer) const {
    return m_interfaceDrawTexture != nullptr ? m_interfaceDrawTexture.ptr() : layer;
  }


  bool VrStereoRenderer::composeHud() {
    Com<IDirect3DSurface9> source;
    Com<IDirect3DSurface9> destination;

    if (FAILED(m_hudTexture->GetSurfaceLevel(0, &source))
     || FAILED(m_hudPanelTexture->GetSurfaceLevel(0, &destination)))
      return false;

    D3DSURFACE_DESC desc = { };
    source->GetDesc(&desc);

    VrVector2 imageSize = { float(desc.Width), float(desc.Height) };

    float shiftScale = m_panelConfig.hudWidth > 0.0f
      ? m_panelConfig.hudMessagesOffset / m_panelConfig.hudWidth : 0.0f;
    float shift = std::round(shiftScale * imageSize.x);

    // The crop of the meters placed in the top right corner, if shown:
    // the copy of a hidden meter would only erase the messages under it
    VrInterfaceRect radiationGroup;
    VrInterfaceRect xpGroup;
    bool hasRadiation = m_hudMetersPlaced.radiation && isHudMeterShown(VrGame::HudRadiationMeter)
      && m_hudLayers.groupRect(VrGame::HudRadiationMeter, radiationGroup);
    bool hasXp        = m_hudMetersPlaced.xp && isHudMeterShown(VrGame::HudXpMeter)
      && m_hudLayers.groupRect(VrGame::HudXpMeter, xpGroup);

    VrVector2       size = vrComputeInterfaceSize(desc.Width, desc.Height);
    VrInterfaceRect metersGroup;
    VrInterfaceRect meters;
    bool hasMeters = vrComputeHudMetersCrop(hasRadiation ? &radiationGroup : nullptr,
      hasXp ? &xpGroup : nullptr, size, metersGroup);

    if (hasMeters)
      meters = pixelsToRect(interfaceToPixels(metersGroup, imageSize.x / size.x, desc));

    // The messages and objectives in the top left corner, which the meters
    // must not cover
    VrInterfaceRect messagesGroup;
    VrInterfaceRect objectivesGroup;
    bool hasMessages   = m_hudLayers.groupRect(VrGame::HudMessages, messagesGroup);
    bool hasObjectives = m_hudLayers.groupRect(VrGame::HudQuestReminder, objectivesGroup);

    // A long text can reach past its group's rectangle
    extendHudCorner(VrGame::HudMessages, hasMessages, messagesGroup);
    extendHudCorner(VrGame::HudQuestReminder, hasObjectives, objectivesGroup);

    float cornerRight = vrComputeHudCornerRight(hasMessages ? &messagesGroup : nullptr,
      hasObjectives ? &objectivesGroup : nullptr) * imageSize.x / size.x;

    // A list of objectives can end below the middle, the move must not tear it
    float cornerBottom = std::max(hasMessages ? messagesGroup.bottom : 0.0f,
      hasObjectives ? objectivesGroup.bottom : 0.0f);

    VrInterfaceRect sneak;
    VrInterfaceRect subtitles;
    bool hasSneak     = m_hudLayers.groupContent(VrGame::HudSneakMeter, sneak);
    bool hasSubtitles = m_hudLayers.groupContent(VrGame::HudSubtitles, subtitles);

    // The breath meter shares the sneak meter's place: a model, which
    // groupContent does not measure, so its group's rectangle is used
    VrInterfaceRect breath;

    if (m_hudMetersPlaced.breath && m_hudLayers.groupShownRect(VrGame::HudBreathMeter, breath)) {
      sneak    = hasSneak ? vrUniteRects(sneak, breath) : breath;
      hasSneak = true;
    }

    float split = vrComputeHeadHudSplit(size.y, cornerBottom,
      hasSneak ? &sneak : nullptr, hasSubtitles ? &subtitles : nullptr);

    if (split > std::floor(0.5f * size.y) && !m_loggedHudSplitLowered) {
      Logger::info(str::format("VR: The HUD texts in the top left corner reach ", cornerBottom,
        " units down, the corner moves down to ", split, " units"));
      m_loggedHudSplitLowered = true;
    }

    VrHeadHudLayout layout = vrComputeHeadHudLayout(imageSize,
      std::round(split * imageSize.y / size.y), shift,
      hasMeters ? &meters : nullptr, std::round(cornerRight));

    if (FAILED(m_device->ColorFill(destination.ptr(), nullptr, D3DCOLOR_ARGB(0, 0, 0, 0))))
      return false;

    for (uint32_t i = 0; i < layout.count; i++) {
      RECT from = rectToPixels(layout.copies[i].source);
      RECT to   = rectToPixels(layout.copies[i].target);

      if (from.right <= from.left || from.bottom <= from.top)
        continue;

      if (FAILED(m_device->StretchRect(source.ptr(), &from, destination.ptr(), &to, D3DTEXF_NONE)))
        return false;
    }

    return true;
  }


  bool VrStereoRenderer::isHudMeterShown(uintptr_t group) const {
    VrInterfaceRect content;

    // Without a measure, the meter is assumed shown
    return !m_hudLayers.contentFound() || m_hudLayers.groupContent(group, content);
  }


  void VrStereoRenderer::extendHudCorner(uintptr_t group, bool known, VrInterfaceRect& rect) {
    VrInterfaceRect content;

    if (!known || !m_hudLayers.groupContent(group, content))
      return;

    if (content.right > rect.right && !m_loggedHudTextPastGroup) {
      Logger::info(str::format("VR: A HUD text in the top left corner reaches ", content.right - rect.right,
        " units past its group, the meters stop after it"));
      m_loggedHudTextPastGroup = true;
    }

    rect = vrUniteRects(rect, content);
  }


  void VrStereoRenderer::submitHud() {
    if (!composeHud()) {
      if (!m_loggedHudFailure) {
        Logger::err("VR: Failed to compose the HUD panel image");
        m_loggedHudFailure = true;
      }

      hideHud();
      return;
    }

    // In front of the eyes and slightly below them, facing the head
    VrPose pose;
    pose.position.y = m_panelConfig.hudHeight;
    pose.position.z = -m_panelConfig.hudDistance;

    m_hudShown = m_submitter.submitPanel(VrPanelId::HudHead,
      m_hudPanelTexture.ptr(), pose, m_panelConfig.hudWidth, VrPanelAnchor::Head);

    if (!m_hudShown && !m_loggedHudFailure) {
      Logger::err("VR: The backend rejected the HUD panel");
      m_loggedHudFailure = true;
    }
  }


  void VrStereoRenderer::submitMenu() {
    // Placed once when it appears, again once the head is known, and again
    // when a dialogue's speaker is first known or changes
    const VrPanelPlacement* minigamePanel = m_minigames ? m_minigames->panel() : nullptr;
    uint32_t minigameRevision = m_minigames ? m_minigames->panelRevision() : 0;

    if (!m_panelShown || (!m_panelPlacedWithHead && m_hasHeadPose)
     || (m_dialogueSpeaker && m_dialogueSpeaker != m_panelSpeaker)
     || minigameRevision != m_minigamePanelRevision)
      placeMenuPanel();

    m_minigamePanelRevision = minigameRevision;
    m_panelShowsMenu = true;

    float panelWidth = minigamePanel ? minigamePanel->width : m_panelConfig.hudWidth;

    m_panelShown = m_submitter.submitPanel(VrPanelId::Menu,
      m_menuTexture.ptr(), m_panelPose, panelWidth, VrPanelAnchor::Room);
    m_panelWidth = panelWidth;

    if (!m_panelShown && !m_loggedPanelFailure) {
      Logger::err("VR: The backend rejected the menu panel");
      m_loggedPanelFailure = true;
    }
  }


  void VrStereoRenderer::hideHud() {
    if (!m_hudShown)
      return;

    m_submitter.hidePanel(VrPanelId::HudHead);
    m_hudShown = false;
  }


  void VrStereoRenderer::submitHandHud(const VrInputState& input, float dt) {
    VrInterfaceRect hitPoints;
    VrInterfaceRect actionPoints;
    VrInterfaceRect info;

    if (!m_hudLayers.groupRect(VrGame::HudHitPoints, hitPoints)
     || !m_hudLayers.groupRect(VrGame::HudActionPoints, actionPoints)
     || !m_hudLayers.groupRect(VrGame::HudInfo, info)) {
      hideHandHud();
      return;
    }

    D3DSURFACE_DESC desc = { };
    m_handHudTexture->GetLevelDesc(0, &desc);

    VrVector2 size  = vrComputeInterfaceSize(desc.Width, desc.Height);
    float     scale = float(desc.Width) / size.x;

    // What the groups actually draw: a prompt that the game's data
    // replaces can be wider or taller than its group
    VrInterfaceRect  hitPointsContent;
    VrInterfaceRect  actionPointsContent;
    VrInterfaceRect  infoContent;
    VrHandHudContent content;

    if (m_hudLayers.groupContent(VrGame::HudInfo, infoContent)) {
      content.info = &infoContent;

      if (m_hudLayers.groupContent(VrGame::HudHitPoints, hitPointsContent))
        content.hitPoints = &hitPointsContent;

      if (m_hudLayers.groupContent(VrGame::HudActionPoints, actionPointsContent))
        content.actionPoints = &actionPointsContent;
    }

    VrHandHudCrops crops = vrComputeHandHudCrops(hitPoints, actionPoints, info, size, content);

    if (!m_loggedHandHudCrops) {
      Logger::info(str::format("VR: Hand HUD crops in interface units: health bar and compass ",
        crops.wrist.left, ",", crops.wrist.top, " to ", crops.wrist.right, ",", crops.wrist.bottom,
        ", action points and ammunition ", crops.actionPoints.left, ",", crops.actionPoints.top,
        " to ", crops.actionPoints.right, ",", crops.actionPoints.bottom,
        ", interaction prompt ", crops.prompt.left, ",", crops.prompt.top, " to ",
        crops.prompt.right, ",", crops.prompt.bottom));
      m_loggedHandHudCrops = true;
    }

    const VrPose* head = m_hasHeadPose ? &m_headPose : nullptr;

    // The health bar and compass, with the action points and ammunition
    // below them, while the back of the right hand is looked at. They are
    // stacked in pixels, so that each part is copied without scaling.
    RECT health = interfaceToPixels(crops.wrist, scale, desc);
    RECT weapon = interfaceToPixels(crops.actionPoints, scale, desc);
    VrWristStack stack = vrComputeWristStack(pixelsToRect(health), pixelsToRect(weapon));

    const HandPanelPart wristParts[] = {
      { health, rectToPixels(stack.health) },
      { weapon, rectToPixels(stack.actionPoints) } };

    float wristMetresPerPixel = VrHandHudLayout::WristMetresPerUnit / scale;

    const VrControllerState& right = input.controllers[uint32_t(VrHand::Right)];
    VrPose wristPose;

    if (right.isActive)
      wristPose = vrComputeWristPanelPose(right, stack.healthDrop() * wristMetresPerPixel);

    if (m_wristGaze.update(head, right.isActive ? &wristPose : nullptr, dt)) {
      m_wristShown = showHandPanel(VrPanelId::HudWrist, wristParts, std::size(wristParts),
        wristMetresPerPixel, wristPose, m_wristTexture);

      if (m_wristShown && !m_loggedWrist) {
        Logger::info("VR: The back of the right hand is looked at, the health bar, compass, action points and ammunition are shown on it");
        m_loggedWrist = true;
      }
    } else {
      hideHandPanel(VrPanelId::HudWrist, m_wristShown);
    }

    // The interaction prompt, at the hand nearest what the player would activate
    VrVector3 target;
    VrHand hand = VrHand::Right;

    if (!m_promptAvailable || !head || !m_hasReference || !m_activateTarget.find(target)) {
      hideHandPanel(VrPanelId::HudPrompt, m_promptShown);
      return;
    }

    target = vrTransformPoint(m_reference,
      vrComputeGamePointInReference(m_gameCameraPose, target, VrGameUnitsPerMetre));

    // The hand that pointed at the target, or the nearest one when the
    // game picked along the view
    if (m_handPick && m_handPick->pickedWithHands()) {
      hand = m_handPick->hand();

      if (!input.controllers[uint32_t(hand)].isActive) {
        hideHandPanel(VrPanelId::HudPrompt, m_promptShown);
        return;
      }
    } else if (!m_promptHand.update(input.controllers, target, hand)) {
      hideHandPanel(VrPanelId::HudPrompt, m_promptShown);
      return;
    }

    m_promptAt = hand;

    // The button that activates with this hand, from the next frame on
    m_promptIcon.show(hand);

    if (showLootList(input.controllers[uint32_t(hand)], *head, scale, desc))
      return;

    if (!crops.promptPartCount) {
      hideHandPanel(VrPanelId::HudPrompt, m_promptShown);
      return;
    }

    // The image keeps its size while the prompt changes and only grows,
    // so that its texture is not made again for each target
    if (m_promptImageSourceWidth != desc.Width) {
      m_promptImageSize        = VrVector2();
      m_promptImageSourceWidth = desc.Width;
    }

    VrInterfaceRect promptSources[2];

    for (uint32_t i = 0; i < crops.promptPartCount; i++)
      promptSources[i] = pixelsToRect(interfaceToPixels(crops.promptParts[i], scale, desc));

    VrPromptImage promptImage = vrComputePromptImage(promptSources, crops.promptPartCount, m_promptImageSize);
    m_promptImageSize = promptImage.size;

    HandPanelPart promptParts[2];

    for (uint32_t i = 0; i < crops.promptPartCount; i++)
      promptParts[i] = { rectToPixels(promptSources[i]), rectToPixels(promptImage.targets[i]) };

    if (content.info && !m_loggedMeasuredPrompt) {
      Logger::info(str::format("VR: The interaction prompt is cut out from what it draws, ",
        crops.prompt.left, ",", crops.prompt.top, " to ", crops.prompt.right, ",", crops.prompt.bottom,
        " in interface units, in ", crops.promptPartCount, " part(s)"));
      m_loggedMeasuredPrompt = true;
    }

    m_promptShowsLootList = false;
    m_promptShown = showHandPanel(VrPanelId::HudPrompt,
      promptParts, crops.promptPartCount, VrHandHudLayout::PromptMetresPerUnit / scale,
      vrComputePromptPanelPose(input.controllers[uint32_t(hand)], *head), m_promptTexture,
      UINT(promptImage.size.x), UINT(promptImage.size.y));

    if (m_promptShown && hand == VrHand::Left && !m_loggedLeftPrompt) {
      Logger::info("VR: The interaction prompt is at the left hand, the left hand's reload button activates");
      m_loggedLeftPrompt = true;
    }

    if (m_promptShown && !m_loggedPrompt) {
      Logger::info(str::format("VR: The interaction prompt is shown at the fingertip of the ",
        hand == VrHand::Left ? "left" : "right", " hand"));
      m_loggedPrompt = true;
    }
  }


  bool VrStereoRenderer::showLootList(
    const VrControllerState&    hand,
    const VrPose&               head,
          float                 scale,
    const D3DSURFACE_DESC&      desc) {
    VrInterfaceRect list;

    if (!m_hudLayers.lootListContent(list))
      return false;

    // A list that reaches past the interface's edges is not drawn whole:
    // it is centred, whole from the next frame on
    float interfaceWidth = float(desc.Width) / scale;

    if ((list.left < 0.0f || list.right > interfaceWidth) && m_hudLayers.centreLootList()) {
      Logger::info(str::format("VR: Just Loot Menu's list reached past the interface (",
        list.left, " to ", list.right, " of ", interfaceWidth, " units), it is centred"));
    }

    // The hand the list is at takes, the other one opens
    if (m_hudLayers.showLootListButtons(m_promptAt) && m_promptAt == VrHand::Left && !m_loggedLeftLootList) {
      Logger::info("VR: Just Loot Menu's list is at the left hand, its icons show X to take and A to open");
      m_loggedLeftLootList = true;
    }

    // Cut out within the HUD image
    VrInterfaceRect source = pixelsToRect(interfaceToPixels(vrComputeLootListCrop(list), scale, desc));

    if (source.isEmpty())
      return false;

    // The image only grows, as the prompt's, so that its texture is not
    // made again as the list gets shorter or for each container
    if (m_promptImageSourceWidth != desc.Width) {
      m_promptImageSize        = VrVector2();
      m_lootListImageSize      = VrVector2();
      m_promptImageSourceWidth = desc.Width;
    }

    VrPromptImage image = vrComputeLootListImage(source, m_lootListImageSize);
    m_lootListImageSize = image.size;

    const HandPanelPart part = { rectToPixels(source), rectToPixels(image.targets[0]) };

    // The list rises from where the prompt is centred
    float metresPerPixel = VrHandHudLayout::PromptMetresPerUnit / scale;
    float lift = 0.5f * image.size.y * metresPerPixel;

    m_promptShowsLootList = true;
    m_promptShown = showHandPanel(VrPanelId::HudPrompt, &part, 1, metresPerPixel,
      vrComputePromptPanelPose(hand, head, lift), m_lootListTexture,
      UINT(image.size.x), UINT(image.size.y));

    if (m_promptShown && !m_loggedLootList) {
      Logger::info(str::format("VR: Just Loot Menu's list is shown at the interaction prompt's hand, ",
        list.left, ",", list.top, " to ", list.right, ",", list.bottom, " in interface units"));
      m_loggedLootList = true;
    }

    return true;
  }


  bool VrStereoRenderer::showHandPanel(
          VrPanelId             id,
    const HandPanelPart*        parts,
          size_t                count,
          float                 metresPerPixel,
    const VrPose&               pose,
          Com<IDirect3DTexture9>& texture,
          UINT                  minWidth,
          UINT                  minHeight) {
    UINT width  = minWidth;
    UINT height = minHeight;

    for (size_t i = 0; i < count; i++) {
      width  = std::max(width,  UINT(std::max(parts[i].target.right,  LONG(0))));
      height = std::max(height, UINT(std::max(parts[i].target.bottom, LONG(0))));
    }

    if (!width || !height)
      return false;

    // The sizes only change with the game's resolution, or when a prompt
    // needs a larger image
    if (texture != nullptr) {
      D3DSURFACE_DESC current = { };
      texture->GetLevelDesc(0, &current);

      if (current.Width != width || current.Height != height)
        texture = nullptr;
    }

    if (texture == nullptr && FAILED(m_device->CreateTexture(width, height, 1,
        D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &texture, nullptr))) {
      texture = nullptr;

      if (!m_loggedHandHudFailure) {
        Logger::err(str::format("VR: Failed to create a ", width, "x", height, " hand HUD texture"));
        m_loggedHandHudFailure = true;
      }

      return false;
    }

    Com<IDirect3DSurface9> sourceSurface;
    Com<IDirect3DSurface9> panelSurface;

    // Parts narrower than the panel leave transparent space around them
    bool copied = SUCCEEDED(m_handHudTexture->GetSurfaceLevel(0, &sourceSurface))
      && SUCCEEDED(texture->GetSurfaceLevel(0, &panelSurface))
      && SUCCEEDED(m_device->ColorFill(panelSurface.ptr(), nullptr, D3DCOLOR_ARGB(0, 0, 0, 0)));

    for (size_t i = 0; i < count && copied; i++) {
      const HandPanelPart& part = parts[i];

      if (part.source.right <= part.source.left || part.source.bottom <= part.source.top)
        continue;

      copied = SUCCEEDED(m_device->StretchRect(sourceSurface.ptr(), &part.source,
        panelSurface.ptr(), &part.target, D3DTEXF_NONE));
    }

    bool shown = copied && m_submitter.submitPanel(id,
      texture.ptr(), pose, float(width) * metresPerPixel, VrPanelAnchor::Room);

    if (!shown && !m_loggedHandHudFailure) {
      Logger::err("VR: Failed to show a hand HUD panel");
      m_loggedHandHudFailure = true;
    }

    return shown;
  }


  void VrStereoRenderer::hideHandPanel(VrPanelId id, bool& shown) {
    if (!shown)
      return;

    m_submitter.hidePanel(id);
    shown = false;
  }


  void VrStereoRenderer::hideHandHud() {
    // The wrist display waits to be looked at again before it reappears
    m_wristGaze.reset();
    hideHandPanel(VrPanelId::HudWrist,  m_wristShown);
    hideHandPanel(VrPanelId::HudPrompt, m_promptShown);
  }


  void VrStereoRenderer::updatePanel(IDirect3DSwapChain9* swapchain) {
    // Other states are handled by renderFrame, which also runs when the
    // game draws a single frame in them
    if (!showsPanel(readGameState()) || m_panelFailed)
      return;

    // Placed again when it switches from a menu drawn in game to the whole frame
    if (m_panelShowsMenu)
      hidePanel();

    m_panelShowsMenu = false;

    Com<IDirect3DSurface9> backBuffer;

    if (FAILED(swapchain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &backBuffer))
     || !copyPanelImage(backBuffer.ptr())) {
      if (!m_loggedPanelFailure) {
        Logger::err("VR: Failed to copy the frame to the panel");
        m_loggedPanelFailure = true;
      }

      return;
    }

    // Placed once when it appears, and again once the head is known
    if (!m_panelShown || (!m_panelPlacedWithHead && m_hasHeadPose))
      placePanel(m_panelConfig.distance);

    m_panelShown = m_submitter.submitPanel(VrPanelId::Menu,
      m_panelTexture.ptr(), m_panelPose, m_panelConfig.width, VrPanelAnchor::Room);
    m_panelWidth = m_panelConfig.width;

    // The screen fills the spectator window, as in a flat game
    createSpectator();

    if (m_spectator)
      m_spectator->presentScreen(m_panelTexture.ptr());

    if (!m_panelShown && !m_loggedPanelFailure) {
      Logger::err("VR: The backend rejected the panel");
      m_loggedPanelFailure = true;
    }
  }


  const VrPanelPlacement* VrStereoRenderer::menuPanel() {
    Com<IDirect3DSurface9> backBuffer;
    D3DSURFACE_DESC desc = { };

    if (!m_panelShown
     || FAILED(m_device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer))
     || FAILED(backBuffer->GetDesc(&desc)) || !desc.Width)
      return nullptr;

    // Both images of the panel have the interface's aspect
    VrExtent size = interfaceExtent(desc);
    m_menuPanel.pose   = m_panelPose;
    m_menuPanel.width  = m_panelWidth;
    m_menuPanel.height = m_panelWidth * float(size.height) / float(size.width);
    return &m_menuPanel;
  }


  void VrStereoRenderer::placePanel(float distance) {
    VrPose head;
    head.position.y = DefaultHeadHeight;

    if (m_hasHeadPose)
      head = m_headPose;

    m_panelPose = vrComputePanelPose(head, distance);
    m_panelPlacedWithHead = m_hasHeadPose;
  }


  void VrStereoRenderer::placeMenuPanel() {
    m_panelSpeaker = m_dialogueSpeaker;

    // A mini-game keeps it out of the way of its scene
    if (const VrPanelPlacement* panel = m_minigames ? m_minigames->panel() : nullptr) {
      m_panelPose = panel->pose;
      m_panelPlacedWithHead = true;
      return;
    }

    // The speaker can stand anywhere around the player, even behind, and
    // sit lower than the eyes. The middle of the dialogue menu is left
    // free for the speaker's face, so it is put on the line to the head.
    VrVector3 head;

    // The Pip-Boy is opened looking at the wrist: its panel is put where
    // the head looked before, at the head's place now
    if (m_overPipBoy && m_pipBoyPanel && m_hasHeadPose && m_hasLookAheadPose) {
      VrPose ahead = m_headPose;
      ahead.orientation = m_lookAheadPose.orientation;

      m_panelPose = vrComputePanelPose(ahead, m_panelConfig.hudDistance);
      m_panelPlacedWithHead = true;
      return;
    }

    if (!m_dialogueSpeaker || !m_hasHeadPose || !m_hasReference
     || !vrFindActorHead(reinterpret_cast<uintptr_t>(m_dialogueSpeaker), head)) {
      placePanel(m_panelConfig.hudDistance);
      return;
    }

    VrVector3 target = vrTransformPoint(m_reference,
      vrComputeGamePointInReference(m_gameCameraPose, head, VrGameUnitsPerMetre));

    m_panelPose = vrComputePanelPoseTowards(m_headPose, target,
      m_panelConfig.hudDistance, MaxSpeakerPanelPitch);
    m_panelPlacedWithHead = true;

    if (!m_loggedSpeakerPanel) {
      Logger::info("VR: The dialogue panel is placed between the head and the speaker's head");
      m_loggedSpeakerPanel = true;
    }
  }


  void VrStereoRenderer::hidePanel() {
    m_panelSpeaker = nullptr;

    if (!m_panelShown)
      return;

    m_submitter.hidePanel(VrPanelId::Menu);
    m_panelShown = false;
  }


  bool VrStereoRenderer::createPanelTextures(const D3DSURFACE_DESC& desc) {
    VrExtent size = interfaceExtent(desc);

    if (m_panelTexture != nullptr) {
      D3DSURFACE_DESC current = { };
      m_panelTexture->GetLevelDesc(0, &current);

      if (current.Width == size.width && current.Height == size.height)
        return true;

      m_panelTexture = nullptr;
      m_panelStaging = nullptr;
    }

    // The panel has the interface's aspect, which the frame is stretched to
    bool created = SUCCEEDED(m_device->CreateTexture(size.width, size.height, 1,
      D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_panelTexture, nullptr));

    if (created && desc.Format != D3DFMT_X8R8G8B8) {
      created = SUCCEEDED(m_device->CreateTexture(desc.Width, desc.Height, 1,
        D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &m_panelStaging, nullptr));
    }

    if (!created) {
      Logger::err(str::format("VR: Failed to create the ", size.width, "x", size.height,
        " panel texture, menus are not shown in the headset"));
      m_panelTexture = nullptr;
      m_panelStaging = nullptr;
      m_panelFailed  = true;
    }

    return created;
  }


  bool VrStereoRenderer::copyPanelImage(IDirect3DSurface9* backBuffer) {
    D3DSURFACE_DESC desc = { };
    backBuffer->GetDesc(&desc);

    if (!createPanelTextures(desc))
      return false;

    Com<IDirect3DSurface9> panel;

    if (FAILED(m_panelTexture->GetSurfaceLevel(0, &panel)))
      return false;

    // The runtime blends the panel with its alpha channel, which the game
    // leaves undefined. DXVK reads the alpha of an X8R8G8B8 image as one
    // when it converts it, so an image with alpha is first copied into an
    // X8R8G8B8 texture.
    Com<IDirect3DSurface9> source = backBuffer;

    if (m_panelStaging != nullptr) {
      Com<IDirect3DSurface9> staging;

      if (FAILED(m_panelStaging->GetSurfaceLevel(0, &staging))
       || FAILED(m_device->StretchRect(backBuffer, nullptr, staging.ptr(), nullptr, D3DTEXF_NONE)))
        return false;

      source = staging;
    }

    return SUCCEEDED(m_device->StretchRect(
      source.ptr(), nullptr, panel.ptr(), nullptr, D3DTEXF_LINEAR));
  }

}
