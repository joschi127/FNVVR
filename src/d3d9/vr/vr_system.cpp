#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwctype>
#include <memory>

#include "../../dxvk/dxvk_instance.h"

#include "../../util/config/config.h"
#include "../../util/log/log.h"
#include "../../util/util_env.h"
#include "../../util/util_string.h"

#include "vr_backend_factory.h"
#include "vr_crash_log.h"
#include "vr_d3d9_bridge.h"
#include "vr_emulator_backend.h"
#include "vr_emulator_keyboard.h"
#include "vr_preview_panels.h"
#include "vr_own_present.h"
#include "vr_panel_tracker.h"
#include "vr_preview_window.h"
#include "vr_spectator_window.h"
#include "vr_status_window.h"
#include "vr_status_window_rules.h"
#include "vr_test_backend.h"
#include "vr_extension_provider.h"
#include "vr_game_console.h"
#include "vr_game_settings.h"
#include "vr_game_space.h"
#include "vr_gamepad_head.h"
#include "vr_game_hotkeys.h"
#include "vr_gamepad_hook.h"
#include "vr_hotkey.h"
#include "vr_large_address.h"
#include "vr_live_casino.h"
#include "vr_engine_patches.h"
#include "vr_game_heap.h"
#include "vr_fast_math.h"
#include "vr_loader_queue.h"
#include "vr_sound_focus.h"
#include "vr_game_window.h"
#include "vr_interface_shape.h"
#include "vr_launcher_overlay.h"
#include "vr_menu_cursor.h"
#include "vr_options_file.h"
#include "vr_options_menu.h"
#include "vr_stereo_renderer.h"
#include "vr_system.h"
#include "vr_text_files.h"
#include "vr_weapon_types.h"

namespace dxvk {

  static std::unique_ptr<VrSystem> g_vrSystem;
  static bool                      g_vrInitialized = false;

  // Never deleted: it runs on its own thread until the launcher's process ends
  static VrLauncherOverlay*        g_launcherOverlay = nullptr;


  namespace {

    std::wstring lowercase(std::wstring text) {
      for (wchar_t& c : text)
        c = wchar_t(std::towlower(c));
      return text;
    }

    /**
     * \brief Logs the modules loaded from outside the Windows folder
     *
     * Script extenders, plugins and other graphics wrappers (ENB, ReShade)
     * can change the camera or the image, so their presence is part of
     * what a distortion report needs.
     */
    void logLoadedModules() {
      WCHAR windows[MAX_PATH] = { };
      UINT length = GetSystemWindowsDirectoryW(windows, MAX_PATH);
      std::wstring windowsPath = lowercase(std::wstring(windows, length < MAX_PATH ? length : 0));

      HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);

      if (snapshot == INVALID_HANDLE_VALUE)
        return;

      std::string list;
      MODULEENTRY32W entry = { };
      entry.dwSize = sizeof(entry);

      for (BOOL found = Module32FirstW(snapshot, &entry); found; found = Module32NextW(snapshot, &entry)) {
        std::wstring path = lowercase(entry.szExePath);

        if (!windowsPath.empty() && path.compare(0, windowsPath.size(), windowsPath) == 0)
          continue;

        if (!list.empty())
          list += ", ";

        list += str::fromws(entry.szExePath);
      }

      CloseHandle(snapshot);
      Logger::info(str::format("VR: Modules loaded outside the Windows folder: ", list));
    }

    // Highest factor dxvk.conf may set on how hard actors are handled
    constexpr float MaxNpcHandlingFactor = 10.0f;

    /**
     * \brief Reads how hard the hands handle living actors
     *
     * Each factor is kept between 0 and \c MaxNpcHandlingFactor; 1 keeps
     * the mod's own value (findings/grab.md §21).
     */
    VrNpcHandling readNpcHandling(const Config& config) {
      auto factor = [&config] (const char* name, float value) {
        return std::clamp(config.getOption<float>(name, value), 0.0f, MaxNpcHandlingFactor);
      };

      VrNpcHandling handling;
      handling.knockDownSpeed  = factor("d3d9.vrNpcKnockDownSpeed", handling.knockDownSpeed);
      handling.strengthNeeded  = factor("d3d9.vrNpcStrengthNeeded", handling.strengthNeeded);
      handling.actionPointCost = factor("d3d9.vrNpcActionPointCost", handling.actionPointCost);

      if (handling.knockDownSpeed != 1.0f || handling.strengthNeeded != 1.0f || handling.actionPointCost != 1.0f) {
        Logger::info(str::format("VR: Handling living actors: knock-down speed x", handling.knockDownSpeed,
          ", Strength needed x", handling.strengthNeeded, ", action point costs x", handling.actionPointCost));
      }

      return handling;
    }

    /// Brought into range where they are used, see vrClampPostProcess
    VrPostProcessConfig readPostProcess(const Config& config) {
      VrPostProcessConfig post;
      post.enabled        = config.getOption<bool>("d3d9.vrPostProcess", post.enabled);
      post.sharpen        = config.getOption<float>("d3d9.vrPostSharpen", post.sharpen);
      post.exposure       = config.getOption<float>("d3d9.vrPostExposure", post.exposure);
      post.contrast       = config.getOption<float>("d3d9.vrPostContrast", post.contrast);
      post.saturation     = config.getOption<float>("d3d9.vrPostSaturation", post.saturation);
      post.vibrance       = config.getOption<float>("d3d9.vrPostVibrance", post.vibrance);
      post.tonemap        = config.getOption<float>("d3d9.vrPostTonemap", post.tonemap);
      post.bloom          = config.getOption<float>("d3d9.vrPostBloom", post.bloom);
      post.bloomThreshold = config.getOption<float>("d3d9.vrPostBloomThreshold", post.bloomThreshold);
      post.lut            = config.getOption<std::string>("d3d9.vrPostLut", "");
      post.lutStrength    = config.getOption<float>("d3d9.vrPostLutStrength", post.lutStrength);
      return post;
    }

  }


  VrSystem::VrSystem(std::unique_ptr<IVRBackend> backend, bool showPreview,
    const VrPanelConfig& panel, const VrTurnConfig& turn, bool weaponInHand, bool headsetResolution,
    const VrGameTimerConfig& timer, const VrRenderPassConfig& passes, const VrDeveloperConfig& developer,
    const VrSwingConfig& swing)
  : m_backend(std::move(backend)),
    m_extensionProvider(std::make_unique<VrExtensionProvider>(*m_backend)),
    m_showPreview(showPreview),
    m_panelConfig(panel),
    m_turnConfig(turn),
    m_weaponInHand(weaponInHand),
    m_timerConfig(timer),
    m_passConfig(passes),
    m_developerConfig(developer),
    m_swingConfig(swing),
    m_headsetResolution(headsetResolution) { }


  VrSystem::~VrSystem() {
    detachDevice();

    VrPreviewPanels::clear();
  }


  void VrSystem::initialize() {
    if (g_vrInitialized)
      return;

    g_vrInitialized = true;

    Config config = Config::getUserConfig();
    config.merge(Config::getAppConfig(env::getExePath()));

    std::string name = env::getEnvVar("DXVK_VR_BACKEND");

    if (name.empty())
      name = config.getOption<std::string>("d3d9.vrBackend", "off");

    if (name == "off" || name.empty())
      return;

    // The launcher loads this DLL too, and has no game to render
    if (VrLauncherOverlay::isLauncherProcess()) {
      if ((name == "openvr" || name == "openxr") && config.getOption<bool>("d3d9.vrLauncherOverlay", true)) {
        VrPanelConfig panel;
        g_launcherOverlay = new VrLauncherOverlay(name,
          config.getOption<float>("d3d9.vrPanelDistance", panel.distance),
          config.getOption<float>("d3d9.vrPanelWidth", panel.width));
      }

      return;
    }

    std::unique_ptr<IVRBackend> backend = vrCreateBackend(name);

    if (!backend) {
      Logger::err(str::format("VR: Backend '", name, "' is unknown or not available, VR is disabled"));
      return;
    }

    Logger::info(str::format("VR: Using backend '", backend->name(), "'"));

    VrCrashLog::install();

    // The emulator has no headset to look through, so it shows a window by default
    bool showPreview = config.getOption<bool>("d3d9.vrPreviewWindow", name == "emulator");

    VrPanelConfig panel;
    panel.distance = config.getOption<float>("d3d9.vrPanelDistance", panel.distance);
    panel.width    = config.getOption<float>("d3d9.vrPanelWidth",    panel.width);
    panel.hudDistance = config.getOption<float>("d3d9.vrHudDistance", panel.hudDistance);
    panel.hudWidth    = config.getOption<float>("d3d9.vrHudWidth",    panel.hudWidth);
    panel.hudHeight   = config.getOption<float>("d3d9.vrHudHeight",   panel.hudHeight);
    panel.hudMessagesOffset = config.getOption<float>("d3d9.vrHudMessagesOffset", panel.hudMessagesOffset);

    // HUD tiles other mods anchor in the world, and their tiles kept in front of the head
    VrWorldTileConfig& worldTiles = panel.worldTiles;
    worldTiles.enabled      = config.getOption<bool>("d3d9.vrWorldTiles", worldTiles.enabled);
    worldTiles.width        = std::clamp(config.getOption<float>("d3d9.vrWorldTileWidth", worldTiles.width), 0.1f, 20.0f);
    worldTiles.hideDistance = std::max(config.getOption<float>("d3d9.vrWorldTileHideDistance", worldTiles.hideDistance), 1.0f);
    worldTiles.maxDistance  = std::max(config.getOption<float>("d3d9.vrWorldTileMaxDistance", worldTiles.hideDistance), 1.0f);
    panel.hudHeadTiles = vrSplitNameList(config.getOption<std::string>("d3d9.vrHudHeadTiles", ""));

    // Screen-fixed lines of other mods (conversation, chat) on a panel standing in the room
    panel.hudStandTiles = vrSplitNameList(config.getOption<std::string>("d3d9.vrHudStandTiles", ""));
    VrStandTileConfig& stand = panel.hudStand;
    stand.distance  = std::clamp(config.getOption<float>("d3d9.vrHudStandDistance", stand.distance), 0.3f, 10.0f);
    stand.below     = std::clamp(config.getOption<float>("d3d9.vrHudStandBelow", stand.below), -60.0f, 60.0f);
    stand.width     = std::clamp(config.getOption<float>("d3d9.vrHudStandWidth", stand.width), 0.2f, 5.0f);
    stand.opacity   = std::clamp(config.getOption<float>("d3d9.vrHudStandOpacity", stand.opacity), 0.0f, 1.0f);
    stand.textSize  = std::clamp(config.getOption<float>("d3d9.vrHudStandTextSize", stand.textSize), 0.3f, 1.5f);
    stand.speakerGap = std::clamp(config.getOption<float>("d3d9.vrHudStandSpeakerGap", stand.speakerGap), 0.0f, 2.0f);

    // Talking switched by a gesture, for a mod with voice chat (off, toggle, hold)
    std::string voiceGesture = config.getOption<std::string>("d3d9.vrVoiceGesture", "off");
    if (!voiceGesture.empty() && !vrParseVoiceGestureMode(voiceGesture.c_str(), panel.voiceGesture))
      Logger::warn(str::format("VR: d3d9.vrVoiceGesture = ", voiceGesture, " is unknown (off, toggle or hold), the gesture is off"));

    // B with the right hand at the Pip-Boy quicksaves (the game's own quicksave)
    panel.quicksaveGesture = config.getOption<bool>("d3d9.vrQuicksaveGesture", panel.quicksaveGesture);

    // The quick wheel; off, pulling the right stick down only sneaks
    panel.quickWheel = config.getOption<bool>("d3d9.vrQuickWheel", panel.quickWheel);

    // Pushing the right stick up jumps, as pulling it down sneaks
    panel.stickUpJump = config.getOption<bool>("d3d9.vrStickUpJump", panel.stickUpJump);

    // The face buttons above the hand looked at, for players new to the controllers
    panel.buttonLegend     = config.getOption<bool>("d3d9.vrButtonLegend", panel.buttonLegend);
    panel.buttonLegendSize = std::clamp(config.getOption<float>("d3d9.vrButtonLegendSize", panel.buttonLegendSize), 0.01f, 0.1f);

    // Keys FNVVR reads itself, whatever window is in front: recenter the view, quicksave, post-processing on or off
    auto hotkey = [&] (const char* name) {
      std::string text = config.getOption<std::string>(name, "");
      int key = 0;
      if (!vrParseKeyName(text, key))
        Logger::warn(str::format("VR: ", name, " = ", text, " is not a known key name, no key is used"));
      return key;
    };
    panel.recenterKey   = hotkey("d3d9.vrRecenterKey");
    panel.quicksaveKey  = hotkey("d3d9.vrQuicksaveKey");
    panel.postToggleKey = hotkey("d3d9.vrPostToggleKey");

    // The compass along the top of the view
    VrCompassConfig& compass = panel.compass;
    compass.enabled   = config.getOption<bool>("d3d9.vrCompass", compass.enabled);
    compass.span      = std::clamp(config.getOption<float>("d3d9.vrCompassSpan", compass.span), 30.0f, 360.0f);
    // Width and top edge in degrees, or "auto" (or not set): from the headset's field of view
    auto degreesOrAuto = [&] (const char* name, float low, float high) {
      std::string text = config.getOption<std::string>(name, "");

      if (text.empty() || text == "auto" || text == "Auto")
        return 0.0f;

      char* end = nullptr;
      float value = std::strtof(text.c_str(), &end);

      if (!end || *end != '\0' || !std::isfinite(value)) {
        Logger::warn(str::format("VR: ", name, " '", text, "' is neither a number nor auto, auto is used"));
        return 0.0f;
      }

      // 0 means auto, so a fixed value keeps away from it
      value = std::clamp(value, low, high);
      return value == 0.0f ? 0.01f : value;
    };

    compass.angle      = degreesOrAuto("d3d9.vrCompassAngle", 10.0f, 120.0f);
    compass.top        = degreesOrAuto("d3d9.vrCompassTop", -60.0f, 80.0f);
    compass.widthShare = std::clamp(config.getOption<float>("d3d9.vrCompassWidthShare", compass.widthShare), 0.05f, 1.0f);
    compass.topShare   = std::clamp(config.getOption<float>("d3d9.vrCompassTopShare", compass.topShare), -1.0f, 1.0f);
    compass.distance   = std::clamp(config.getOption<float>("d3d9.vrCompassDistance", compass.distance), 0.3f, 10.0f);
    compass.backdrop   = config.getOption<bool>("d3d9.vrCompassBackdrop", compass.backdrop);
    compass.markerGap  = std::clamp(config.getOption<float>("d3d9.vrCompassMarkerGap", compass.markerGap), -40.0f, 14.0f);
    compass.markerGapNoBackdrop = std::clamp(config.getOption<float>("d3d9.vrCompassMarkerGapNoBackdrop",
      compass.markerGapNoBackdrop), -40.0f, 14.0f);
    compass.questScale = std::clamp(config.getOption<float>("d3d9.vrCompassQuestScale", compass.questScale), 0.5f, 2.0f);
    compass.stripHeight = std::clamp(config.getOption<float>("d3d9.vrCompassStripHeight", compass.stripHeight), 0.5f, 1.0f);
    compass.markerSize  = std::clamp(config.getOption<float>("d3d9.vrCompassMarkerSize", compass.markerSize), 0.5f, 1.5f);
    compass.gameStrip   = config.getOption<bool>("d3d9.vrCompassGameStrip", compass.gameStrip);
    compass.markerDistance = config.getOption<bool>("d3d9.vrCompassMarkerDistance", compass.markerDistance);
    compass.friendDistance = config.getOption<bool>("d3d9.vrCompassFriendDistance", compass.friendDistance);
    compass.actors       = config.getOption<bool>("d3d9.vrCompassActors", compass.actors);
    compass.actorRange   = std::clamp(config.getOption<float>("d3d9.vrCompassActorRange", compass.actorRange), 5.0f, 500.0f);
    compass.actorDotSize = std::clamp(config.getOption<float>("d3d9.vrCompassActorDotSize", compass.actorDotSize), 0.3f, 3.0f);
    compass.markerDistanceSize = std::clamp(config.getOption<float>("d3d9.vrCompassDistanceSize", compass.markerDistanceSize), 0.5f, 3.0f);
    compass.questText     = config.getOption<bool>("d3d9.vrCompassQuestText", compass.questText);
    compass.questTextSize = std::clamp(config.getOption<float>("d3d9.vrCompassQuestTextSize", compass.questTextSize), 0.5f, 1.5f);
    compass.backdropOpacity = std::clamp(config.getOption<float>("d3d9.vrCompassBackdropOpacity", compass.backdropOpacity), 0.0f, 1.0f);

    // The quest's marker standing in the world; the level of a target counts for the compass too
    VrQuestMarkerConfig& quest = panel.questMarker;
    quest.enabled      = config.getOption<bool>("d3d9.vrQuestWorldMarker", quest.enabled);
    quest.height       = std::clamp(config.getOption<float>("d3d9.vrQuestWorldMarkerHeight", quest.height), -5.0f, 20.0f);
    quest.width        = std::clamp(config.getOption<float>("d3d9.vrQuestWorldMarkerWidth", quest.width), 0.05f, 5.0f);
    quest.minAngle     = std::clamp(config.getOption<float>("d3d9.vrQuestWorldMarkerMinAngle", quest.minAngle), 0.0f, 30.0f);
    quest.minDistance  = std::clamp(config.getOption<float>("d3d9.vrQuestWorldMarkerMinDistance", quest.minDistance), 0.3f, 100.0f);
    quest.maxDistance  = std::clamp(config.getOption<float>("d3d9.vrQuestWorldMarkerMaxDistance", quest.maxDistance), 1.0f, 1000.0f);
    quest.hideDistance = std::clamp(config.getOption<float>("d3d9.vrQuestWorldMarkerHideDistance", quest.hideDistance), 0.0f, 100000.0f);
    quest.levelMetres  = std::clamp(config.getOption<float>("d3d9.vrQuestLevelMetres", quest.levelMetres), 0.0f, 100.0f);
    compass.levelMetres = quest.levelMetres;

    // Colours as RRGGBB; DXVK gives an empty text for an option not set
    auto colourOption = [&] (const char* name, uint32_t& colour) {
      std::string text = config.getOption<std::string>(name, "");

      if (text.empty())
        return;

      char* end = nullptr;
      unsigned long value = std::strtoul(text.c_str(), &end, 16);

      if (end && *end == '\0' && text.size() == 6)
        colour = uint32_t(value);
      else
        Logger::warn(str::format("VR: ", name, " '", text, "' is not RRGGBB, kept the default"));
    };

    // Friends: their name plates and their marks on the compass in one colour
    colourOption("d3d9.vrFriendColour", worldTiles.personColour);
    colourOption("d3d9.vrFriendAlertColour", worldTiles.alertColour);
    compass.friendColour = worldTiles.personColour;
    colourOption("d3d9.vrCompassHostileColour", compass.hostileColour);
    colourOption("d3d9.vrCompassNeutralColour", compass.neutralColour);

    // The health bar below the compass
    compass.health = config.getOption<bool>("d3d9.vrHealthBar", compass.health);
    compass.healthPicture = config.getOption<bool>("d3d9.vrHealthBarGamePicture", compass.healthPicture);
    compass.healthEcg       = config.getOption<bool>("d3d9.vrHealthBarEcg", compass.healthEcg);
    compass.healthEcgScroll = config.getOption<bool>("d3d9.vrHealthBarEcgScroll", compass.healthEcgScroll);
    compass.healthEcgBeat   = std::clamp(config.getOption<float>("d3d9.vrHealthBarEcgBeat", compass.healthEcgBeat), 0.05f, 1.0f);
    compass.healthEcgPeriod = std::clamp(config.getOption<float>("d3d9.vrHealthBarEcgPeriod", compass.healthEcgPeriod), 0.2f, 10.0f);

    // The drawn weapon's rounds, in the health bar's row at the strip's left end
    compass.ammo = config.getOption<bool>("d3d9.vrAmmoCounter", compass.ammo);
    std::string ammoStyle = config.getOption<std::string>("d3d9.vrAmmoCounterStyle", "");
    if (!ammoStyle.empty() && !vrParseAmmoStyle(ammoStyle, compass.ammoStyle))
      Logger::warn(str::format("VR: d3d9.vrAmmoCounterStyle '", ammoStyle, "' is not rounds, frame or numbers; rounds are used"));
    compass.ammoLow        = std::clamp(config.getOption<float>("d3d9.vrAmmoCounterLow", compass.ammoLow), 0.0f, 1.0f);
    compass.ammoReserveLow = std::clamp(config.getOption<float>("d3d9.vrAmmoCounterReserveLow", compass.ammoReserveLow), 0.0f, 10.0f);
    compass.ammoWidth      = std::clamp(config.getOption<float>("d3d9.vrAmmoCounterWidthShare", compass.ammoWidth), 0.1f, 1.0f);
    compass.ammoFill       = std::clamp(config.getOption<float>("d3d9.vrAmmoCounterFill", compass.ammoFill), 0.0f, 1.0f);
    std::string healthAlign = config.getOption<std::string>("d3d9.vrHealthBarAlign", "");
    if (healthAlign == "right" || healthAlign == "Right")
      compass.healthAlign = VrHealthAlign::Right;
    else if (healthAlign == "centre" || healthAlign == "center" || healthAlign == "Centre")
      compass.healthAlign = VrHealthAlign::Centre;
    else if (!healthAlign.empty())
      Logger::warn(str::format("VR: d3d9.vrHealthBarAlign '", healthAlign, "' is neither centre nor right, right is used"));
    compass.healthWidth    = std::clamp(config.getOption<float>("d3d9.vrHealthBarWidthShare", compass.healthWidth), 0.1f, 1.0f);
    compass.healthLow      = std::clamp(config.getOption<float>("d3d9.vrHealthBarLow", compass.healthLow), 0.0f, 1.0f);
    compass.healthCritical = std::clamp(config.getOption<float>("d3d9.vrHealthBarCritical", compass.healthCritical), 0.0f, 1.0f);
    compass.healthPulse    = config.getOption<bool>("d3d9.vrHealthBarPulse", compass.healthPulse);
    colourOption("d3d9.vrHealthBarColour", compass.healthColour);
    colourOption("d3d9.vrHealthBarLowColour", compass.healthLowColour);
    colourOption("d3d9.vrHealthBarCriticalColour", compass.healthCriticalColour);
    colourOption("d3d9.vrHealthBarPulseColour", compass.healthPulseColour);

    // A friend's health in the same colours, under their name and on the compass
    worldTiles.health          = config.getOption<bool>("d3d9.vrFriendHealth", worldTiles.health);
    worldTiles.healthLow       = compass.healthLow;
    worldTiles.healthCritical  = compass.healthCritical;
    worldTiles.healthColour    = compass.healthColour;
    worldTiles.healthLowColour = compass.healthLowColour;
    worldTiles.healthCriticalColour = compass.healthCriticalColour;
    compass.healthPulsePeriod = std::clamp(config.getOption<float>("d3d9.vrHealthBarPulsePeriod", compass.healthPulsePeriod), 0.2f, 10.0f);
    compass.healthPulseBeat   = std::clamp(config.getOption<float>("d3d9.vrHealthBarPulseBeat", compass.healthPulseBeat), 0.0f, 5.0f);
    compass.healthPulseGap    = std::clamp(config.getOption<float>("d3d9.vrHealthBarPulseGap", compass.healthPulseGap), 0.0f, 5.0f);

    // The meters below the health bar
    compass.actionPoints = config.getOption<bool>("d3d9.vrActionPointsBar", compass.actionPoints);
    colourOption("d3d9.vrActionPointsBarColour", compass.actionPointsColour);
    compass.radiation = config.getOption<bool>("d3d9.vrRadiationBar", compass.radiation);
    colourOption("d3d9.vrRadiationBarColour", compass.radiationColour);
    compass.radiationFlash = std::clamp(config.getOption<float>("d3d9.vrRadiationBarFlash", compass.radiationFlash), 0.0f, 10.0f);

    VrTurnConfig turn;
    turn.smooth      = config.getOption<bool>("d3d9.vrSmoothTurn", turn.smooth);
    turn.snapAngle   = config.getOption<float>("d3d9.vrSnapTurnAngle", turn.snapAngle);
    turn.smoothSpeed = config.getOption<float>("d3d9.vrSmoothTurnSpeed", turn.smoothSpeed);

    // What the player picked on the options page overrides dxvk.conf
    VrOptions options;
    options.smoothTurn      = turn.smooth;
    options.smoothTurnSpeed = turn.smoothSpeed;
    options.pipBoyScale     = std::min(std::max(config.getOption<float>("d3d9.vrPipBoyScale", options.pipBoyScale),
      VrPipBoyScaleMin), vrPipBoyStepToScale(VrPipBoyScaleSteps - 1));
    options.pipBoyAngle     = std::min(std::max(config.getOption<float>("d3d9.vrPipBoyAngle", options.pipBoyAngle),
      0.0f), vrPipBoyStepToAngle(VrPipBoyAngleSteps - 1));
    options.pipBoyPanel     = config.getOption<bool>("d3d9.vrPipBoyPanel", options.pipBoyPanel);
    options.manualReload    = config.getOption<bool>("d3d9.vrManualReload", options.manualReload);
    options.physicalSneak   = config.getOption<bool>("d3d9.vrPhysicalSneak", options.physicalSneak);
    options.scopeLens       = config.getOption<bool>("d3d9.vrScopes", options.scopeLens);
    options.roomscale       = config.getOption<bool>("d3d9.vrRoomscale", options.roomscale);
    options.foveation       = config.getOption<bool>("d3d9.vrFoveation", options.foveation);
    VrOptionsFile::load(options);
    turn.smooth      = options.smoothTurn;
    turn.smoothSpeed = options.smoothTurnSpeed;

    bool emulated = dynamic_cast<VrEmulatorBackend*>(backend.get()) != nullptr;
    bool testChannel = config.getOption<bool>("d3d9.vrTestChannel", false);

    // With the test channel, the emulator's controllers drive the game as a
    // headset's do (actions, sticks, the laser on the menu panel), so that
    // tests reach the same paths; the keyboard still moves the head
    bool emulatedControllers = emulated && testChannel;

    if (auto* emulator = dynamic_cast<VrEmulatorBackend*>(backend.get())) {
      VrEmulatorKeyboard keyboard;
      emulator->setInputSource([keyboard] {
        return vrMergeInput(keyboard.sample(), VrGamepadHook::headInput());
      });
    }

    if (emulated && !emulatedControllers) {
      VrGamepadHook::Options gamepad;
      gamepad.virtualPad  = config.getOption<bool>("d3d9.vrVirtualGamepad", true);
      gamepad.headControl = config.getOption<bool>("d3d9.vrGamepadHead", true);

      if (gamepad.virtualPad || gamepad.headControl)
        VrGamepadHook::install(gamepad);
    } else {
      // A headset session can come with a gamepad the player never touches
      // (Steam's virtual controllers), which takes the mouse cursor away.
      // The VR controllers take its place while they are in use.
      VrGamepadHook::Options gamepad;
      gamepad.hidePad     = config.getOption<bool>("d3d9.vrHideGamepad", true);
      gamepad.controllers = config.getOption<bool>("d3d9.vrControllers", true);
      gamepad.mouseModeTiles = vrSplitNameList(config.getOption<std::string>("d3d9.vrLaserMouseModeTiles", ""));

      // The controllers point at the menu panel with the game's cursor
      if ((gamepad.hidePad || gamepad.controllers) && VrGamepadHook::install(gamepad) && gamepad.controllers) {
        VrMenuCursor::install();
        VrGameHotKeys::muteHudGamepadWheel();
      }
    }

    bool weaponInHand = config.getOption<bool>("d3d9.vrWeaponInHand", true);
    bool headsetResolution = config.getOption<bool>("d3d9.vrHeadsetResolution", true);

    VrGameTimerConfig timer;
    timer.preciseStep   = config.getOption<bool>("d3d9.vrPreciseGameTimer", timer.preciseStep);
    timer.havokPerFrame = config.getOption<bool>("d3d9.vrHavokStepPerFrame", timer.havokPerFrame);

    VrRenderPassConfig passes;
    passes.shareShadows = config.getOption<bool>("d3d9.vrShareShadows", passes.shareShadows);
    passes.handsDepthTest = config.getOption<bool>("d3d9.vrHandsDepthTest", passes.handsDepthTest);
    passes.scopeResolution = uint32_t(std::max<int32_t>(0,
      config.getOption<int32_t>("d3d9.vrScopeResolution", int32_t(passes.scopeResolution))));
    passes.gpuTimings = config.getOption<bool>("d3d9.vrGpuTimings", passes.gpuTimings);
    passes.spikeLog   = config.getOption<bool>("d3d9.vrSpikeLog", passes.spikeLog);
    passes.cpuSamples = config.getOption<bool>("d3d9.vrCpuSamples", passes.cpuSamples);
    passes.foveationZones.fullDegrees = std::min(std::max(config.getOption<float>("d3d9.vrFoveationFullAngle",
      passes.foveationZones.fullDegrees), 1.0f), 89.0f);
    passes.foveationZones.halfDegrees = std::min(std::max(config.getOption<float>("d3d9.vrFoveationHalfAngle",
      passes.foveationZones.halfDegrees), passes.foveationZones.fullDegrees), 89.0f);
    passes.foveationTestGaze = config.getOption<bool>("d3d9.vrFoveationTestGaze", passes.foveationTestGaze);

    VrDeveloperConfig developer;
    developer.enabled = config.getOption<bool>("d3d9.vrDeveloperMode", developer.enabled);

    if (developer.enabled) {
      std::vector<std::string> unknown;
      developer.weaponTypes = vrParseWeaponTypes(config.getOption<std::string>("d3d9.vrDeveloperWeapons", ""), unknown);

      for (const auto& name : unknown)
        Logger::warn(str::format("VR: d3d9.vrDeveloperWeapons: '", name, "' is not a weapon type, it is ignored"));
    }

    // The head rises back by more than the hysteresis before standing
    VrCrouchConfig crouch;
    crouch.depth = std::min(std::max(config.getOption<float>("d3d9.vrCrouchDepth", crouch.depth),
      2.0f * crouch.hysteresis), 1.0f);

    VrSwingConfig swing;
    swing.hitSpeed = config.getOption<float>("d3d9.vrMeleeHitSpeed", swing.hitSpeed);
    swing.hitsPerSecond = std::min(std::max(config.getOption<float>("d3d9.vrMeleeHitsPerSecond",
      swing.hitsPerSecond), 1.0f), 30.0f);
    swing.powerCost.base = config.getOption<int32_t>("d3d9.vrPowerAttackApCost", swing.powerCost.base);
    swing.powerCost.max  = config.getOption<int32_t>("d3d9.vrPowerAttackApCostMax", swing.powerCost.max);
    swing.powerCost.weightMult = config.getOption<float>("d3d9.vrPowerAttackApWeightMult", swing.powerCost.weightMult);

    if (emulatedControllers)
      Logger::info("VR: The test channel is on: the emulator's controllers drive the game like a headset's");

    // The emulator has no compositor: its preview draws the panels and lasers itself
    VrPreviewWindow::setWidth(uint32_t(std::max(config.getOption<int32_t>("d3d9.vrPreviewWidth",
      int32_t(VrPreviewWindow::DefaultWidth)), 0)));

    bool previewPanels = showPreview && name == "emulator" && config.getOption<bool>("d3d9.vrPreviewPanels", true);
    VrPreviewWindow::setPanels(previewPanels);

    // The spectator window on the monitor, for people watching: the emulator
    // has its preview instead
    VrSpectatorConfig spectator;
    spectator.enabled = config.getOption<bool>("d3d9.vrSpectator", name != "emulator");
    spectator.eye = config.getOption<std::string>("d3d9.vrSpectatorEye", "") == "left" ? VrEye::Left : VrEye::Right;
    spectator.fov = std::clamp(config.getOption<float>("d3d9.vrSpectatorFov", spectator.fov), 0.0f, 170.0f);
    spectator.fullscreen = config.getOption<bool>("d3d9.vrSpectatorFullscreen", spectator.fullscreen);
    spectator.monitor = uint32_t(std::max(config.getOption<int32_t>("d3d9.vrSpectatorMonitor", 0), 0));
    spectator.windowWidth = uint32_t(std::max(config.getOption<int32_t>("d3d9.vrSpectatorWidth",
      int32_t(spectator.windowWidth)), 0));
    spectator.compassWidth = std::clamp(config.getOption<float>("d3d9.vrSpectatorCompassWidth",
      spectator.compassWidth), 0.1f, 1.0f);
    spectator.menuDim = std::clamp(config.getOption<float>("d3d9.vrSpectatorMenuDim", spectator.menuDim), 0.0f, 1.0f);

    std::string hud = config.getOption<std::string>("d3d9.vrSpectatorHud", "");

    if (!hud.empty() && !vrParseSpectatorHud(hud, spectator.hud))
      Logger::warn(str::format("VR: d3d9.vrSpectatorHud: '", hud, "' is not off, 2d or vr, the 2D HUD is used"));

    VrSpectatorWindow::configure(spectator);

    // Without the preview's or the spectator's window, a small window on the
    // desktop: the game's own is hidden. Its button can open the spectator
    bool hideGameWindow = !emulated && config.getOption<bool>("d3d9.vrHideGameWindow", true);
    VrStatusWindow::configure(vrStatusWindowWanted(config.getOption<bool>("d3d9.vrStatusWindow", true),
      hideGameWindow, showPreview, false));

    // The windows draw the panels and lasers themselves: they learn which
    // are shown from the backend's calls
    if (previewPanels || spectator.enabled || VrStatusWindow::enabled()) {
      VrPreviewPanels::enable();
      backend = std::make_unique<VrPanelTracker>(std::move(backend));
    }

    // Test tools drive VR input through a named pipe, off by default
    if (testChannel) {
      // String options come back empty, not as the fallback, when they are not set
      std::string pipeName = config.getOption<std::string>("d3d9.vrTestPipeName", "");
      float signalHold = std::min(std::max(config.getOption<float>("d3d9.vrTestSignalHold", 1.0f), 0.2f), 10.0f);
      backend = std::make_unique<VrTestBackend>(std::move(backend), pipeName.empty() ? "FNVVR-Test-VR" : pipeName,
        signalHold);
    }

    g_vrSystem.reset(new VrSystem(std::move(backend), showPreview, panel, turn, weaponInHand, headsetResolution,
      timer, passes, developer, swing));
    g_vrSystem->m_texts = vrReadTexts();
    g_vrSystem->m_pipBoyScale = options.pipBoyScale;
    g_vrSystem->m_pipBoyAngle = options.pipBoyAngle;
    g_vrSystem->m_pipBoyPanel = options.pipBoyPanel;
    g_vrSystem->m_pipBoyTouch = config.getOption<bool>("d3d9.vrPipBoyTouch", true);
    g_vrSystem->m_manualReload = options.manualReload;
    g_vrSystem->m_handPush = config.getOption<bool>("d3d9.vrHandPush", true);
    g_vrSystem->m_npcHandling = readNpcHandling(config);
    g_vrSystem->m_eyeAspect = config.getOption<bool>("d3d9.vrEyeAspect", true);
    g_vrSystem->m_asyncHandOff = config.getOption<bool>("d3d9.vrAsyncHandOff", true);
    g_vrSystem->m_asyncSubmit = config.getOption<bool>("d3d9.vrAsyncSubmit", false);
    g_vrSystem->m_postProcess = readPostProcess(config);
    g_vrSystem->m_occlusionCulling = config.getOption<bool>("d3d9.vrOcclusionCulling", true);
    g_vrSystem->m_scopes = options.scopeLens;
    g_vrSystem->m_roomscale = options.roomscale;
    g_vrSystem->m_foveation = options.foveation;
    g_vrSystem->m_immersiveMinigames = config.getOption<bool>("d3d9.vrImmersiveMinigames", true);
    auto share = [&config] (const char* name, float value) {
      return std::min(std::max(config.getOption<float>(name, value), 0.0f), 1.0f);
    };

    g_vrSystem->m_pipBoyCrop.left   = share("d3d9.vrPipBoyPanelCropLeft",   VrPipBoyPanelDefaultCrop.left);
    g_vrSystem->m_pipBoyCrop.top    = share("d3d9.vrPipBoyPanelCropTop",    VrPipBoyPanelDefaultCrop.top);
    g_vrSystem->m_pipBoyCrop.right  = share("d3d9.vrPipBoyPanelCropRight",  VrPipBoyPanelDefaultCrop.right);
    g_vrSystem->m_pipBoyCrop.bottom = share("d3d9.vrPipBoyPanelCropBottom", VrPipBoyPanelDefaultCrop.bottom);
    g_vrSystem->m_pipBoyFrame = std::min(share("d3d9.vrPipBoyPanelFrame", VrPipBoyPanelDefaultFrame), 0.2f);
    g_vrSystem->m_pipBoyCornerRadius = std::min(share("d3d9.vrPipBoyPanelCornerRadius",
      VrPipBoyPanelDefaultCornerRadius), 0.2f);
    g_vrSystem->m_sneakConfig.physical = options.physicalSneak;
    g_vrSystem->m_sneakConfig.crouch   = crouch;
    g_vrSystem->m_sprintConfig.enabled     = config.getOption<bool>("d3d9.vrSprint", true);
    g_vrSystem->m_sprintConfig.hold        = config.getOption<bool>("d3d9.vrSprintHold", false);
    g_vrSystem->m_sprintConfig.speedMult   = std::clamp(config.getOption<float>("d3d9.vrSprintSpeed", 1.75f), 1.0f, 3.0f);
    g_vrSystem->m_sprintConfig.apPerSecond = std::clamp(config.getOption<float>("d3d9.vrSprintApPerSecond", 10.0f), 0.0f, 100.0f);
    g_vrSystem->m_sprintConfig.minStartAp  = std::clamp(config.getOption<float>("d3d9.vrSprintMinAp", 10.0f), 0.0f, 100.0f);
    g_vrSystem->m_forceGameSettings = !emulated && config.getOption<bool>("d3d9.vrForceGameSettings", true);
    g_vrSystem->m_rewriteTutorials = !emulated && config.getOption<bool>("d3d9.vrTutorials", true);
    g_vrSystem->m_hideGameWindow = hideGameWindow;
    g_vrSystem->m_keepGameActive = g_vrSystem->m_hideGameWindow
      || (emulated && config.getOption<bool>("d3d9.vrEmulatorRunWithoutFocus", false));

    // From here on the game plays in VR: shown while it still loads. With the
    // spectator window on, only if that cannot be created
    if (!spectator.enabled)
      VrStatusWindow::start();

    DxvkInstance::registerExtensionProvider(g_vrSystem->m_extensionProvider.get());

    VrOptionsMenu::install(options, g_vrSystem->m_texts, [] (const VrOptions& changed) {
      if (g_vrSystem)
        g_vrSystem->applyOptions(changed);
    }, [] {
      VrGameConsole::requestOpen();
    }, [] {
      return g_vrSystem && g_vrSystem->m_stereoRenderer
        ? g_vrSystem->m_stereoRenderer->foveationSupport()
        : VrFoveationSupport::NoGpuSupport;
    });

    VrLargeAddress::install(g_vrSystem->m_texts);
    VrSoundFocus::install();
    if (config.getOption<bool>("d3d9.vrFastMath", true))
      VrFastMath::install();
    if (config.getOption<bool>("d3d9.vrLoaderQueueSkip", true))
      VrLoaderQueue::install();
    if (config.getOption<bool>("d3d9.vrEnginePatches", true))
      VrEnginePatches::install(config.getOption<std::string>("d3d9.vrEnginePatchGroups", "all"));
    if (config.getOption<bool>("d3d9.vrGameHeap", true))
      VrGameHeap::install();

    if (g_vrSystem->m_hideGameWindow)
      VrSoundFocus::keepPluginSound();

    VrLiveCasino::install(
      config.getOption<bool>("d3d9.vrRealTimeCasino", true),
      config.getOption<bool>("d3d9.vrRealTimeVigorTester", true),
      config.getOption<bool>("d3d9.vrRealTimeCaravan", true));
  }


  void VrSystem::onInterfaceCreated() {
    if (g_launcherOverlay)
      g_launcherOverlay->start();

    if (!g_vrSystem)
      return;

    g_vrSystem->chooseResolution();

    if (g_vrSystem->m_forceGameSettings) {
      g_vrSystem->m_forceGameSettings = false;
      VrGameSettings::apply();
    }

    if (g_vrSystem->m_rewriteTutorials) {
      g_vrSystem->m_rewriteTutorials = false;
      g_vrSystem->m_tutorials = VrTutorials::install(g_vrSystem->m_texts);
    }

    if (g_vrSystem->m_keepGameActive) {
      g_vrSystem->m_keepGameActive = false;
      VrGameSettings::keepActive();
    }
  }


  void VrSystem::chooseResolution() {
    if (!m_headsetResolution || m_resolutionChosen)
      return;

    m_resolutionChosen = true;

    // The headset's window is never 1280 wide
    VrInterfaceShape::fixRenderedMenuClipTest();

    VrExtent eye = m_backend->recommendedEyeExtent();

    if (!eye.width || !eye.height) {
      Logger::warn("VR: The headset reported no eye resolution, the game keeps its own");
      return;
    }

    // At the eye's aspect, the interface keeps its 4:3 layout and is
    // stretched over the narrower target; without that, the 4:3 target
    bool eyeAspect = m_eyeAspect && VrInterfaceShape::install();
    VrExtent size = vrComputeGameResolution(eye, eyeAspect ? 0.0f : VrInterfaceMinAspect);

    if (!m_resolution.apply(size)) {
      Logger::info("VR: The game's display settings were not found, the game keeps its own resolution");
      return;
    }

    Logger::info(str::format("VR: The game renders at ", size.width, "x", size.height,
      " in a window, for an eye resolution of ", eye.width, "x", eye.height));
  }


  void VrSystem::applyOptions(const VrOptions& options) {
    m_turnConfig.smooth      = options.smoothTurn;
    m_turnConfig.smoothSpeed = options.smoothTurnSpeed;

    m_pipBoyScale = options.pipBoyScale;
    m_pipBoyAngle = options.pipBoyAngle;
    m_pipBoyPanel = options.pipBoyPanel;
    m_manualReload = options.manualReload;
    m_sneakConfig.physical = options.physicalSneak;
    m_scopes = options.scopeLens;
    m_roomscale = options.roomscale;
    m_foveation = options.foveation;

    if (m_stereoRenderer) {
      m_stereoRenderer->setScopesEnabled(m_scopes);
      m_stereoRenderer->setRoomscale(m_roomscale);
      m_stereoRenderer->setFoveationEnabled(m_foveation);
      m_stereoRenderer->setTurnConfig(m_turnConfig);
      m_stereoRenderer->setPipBoyScale(m_pipBoyScale);
      m_stereoRenderer->setPipBoyAngle(m_pipBoyAngle);
      m_stereoRenderer->setPipBoyPanel(m_pipBoyPanel);
      m_stereoRenderer->setManualReload(m_manualReload);
      m_stereoRenderer->setSneakConfig(m_sneakConfig);
      m_stereoRenderer->setSprintConfig(m_sprintConfig);
    }

    VrOptionsFile::save(options);
  }


  VrSystem* VrSystem::get() {
    return g_vrSystem.get();
  }


  VrPresentMode VrSystem::onPresent(IDirect3DSwapChain9* swapchain) {
    // The preview's and spectator's own windows are not game frames
    if (VrOwnPresent::active())
      return VrPresentMode::Game;

    VrGameHeap::logStatsIfDue();

    // A yes to the question on the desktop: quit as the console's qqq does
    VrStatusWindow::applyQuit();

    if (!g_vrSystem || !g_vrSystem->m_stereoRenderer)
      return VrPresentMode::Game;

    VrPresentMode mode = g_vrSystem->m_stereoRenderer->onPresent(swapchain);

    if (!g_vrSystem->m_hideGameWindow || mode == VrPresentMode::Drop || !VrGameWindow::hide(swapchain))
      return mode;

    // Without a present, nothing else paces the frames the headset does not pace
    if (mode == VrPresentMode::Game)
      VrGameWindow::waitUnpacedFrame();

    return VrPresentMode::Hidden;
  }


  bool VrSystem::attachDevice(IDirect3DDevice9* device) {
    // The renderer has read the resolution by the time the device exists
    m_resolution.restoreSettings();

    if (m_hasSession)
      return true;

    VrGraphicsBinding binding;

    if (!VrD3D9Bridge::queryGraphicsBinding(device, binding)) {
      VrStatusWindow::stop();
      return false;
    }

    binding.asyncHandOff = m_asyncHandOff;

    logLoadedModules();

    VkPhysicalDevice preferred = m_backend->selectPhysicalDevice(binding.instance);

    if (preferred && preferred != binding.physicalDevice)
      Logger::warn("VR: The VR runtime prefers a different GPU than the one DXVK renders on");

    m_hasSession = m_backend->beginSession(binding);

    if (!m_hasSession) {
      Logger::err("VR: Failed to start the VR session");
      // The game plays in its own window
      VrStatusWindow::stop();
      return false;
    }

    m_stereoRenderer = VrStereoRenderer::install(*m_backend, device, m_showPreview, m_panelConfig, m_turnConfig,
      m_weaponInHand, m_timerConfig, m_passConfig, m_developerConfig, m_swingConfig, m_texts);

    if (m_stereoRenderer) {
      m_stereoRenderer->setPipBoyScale(m_pipBoyScale);
      m_stereoRenderer->setPipBoyAngle(m_pipBoyAngle);
      m_stereoRenderer->setPipBoyPanel(m_pipBoyPanel);
      m_stereoRenderer->setPipBoyTouch(m_pipBoyTouch);
      m_stereoRenderer->setMinigamesEnabled(m_immersiveMinigames);
      m_stereoRenderer->setPipBoyPanelCrop(m_pipBoyCrop, m_pipBoyFrame, m_pipBoyCornerRadius);
      m_stereoRenderer->setScopesEnabled(m_scopes);
      m_stereoRenderer->setManualReload(m_manualReload);
      m_stereoRenderer->setRoomscale(m_roomscale);
      m_stereoRenderer->setFoveationEnabled(m_foveation);
      m_stereoRenderer->setHandPush(m_handPush);
      m_stereoRenderer->setNpcHandling(m_npcHandling);
      m_stereoRenderer->setSneakConfig(m_sneakConfig);
      m_stereoRenderer->setSprintConfig(m_sprintConfig);
      m_stereoRenderer->setAsyncSubmit(m_asyncSubmit);
      m_stereoRenderer->setOcclusionCulling(m_occlusionCulling);
      m_stereoRenderer->setPostProcess(m_postProcess);
    } else {
      // Nothing hides the game's window then
      VrStatusWindow::stop();
    }

    return true;
  }


  void VrSystem::detachDevice() {
    if (!m_hasSession)
      return;

    // The eye textures belong to the device and must go before the session
    VrPreviewPanels::clear();
    m_stereoRenderer = nullptr;
    m_backend->endSession();
    m_hasSession = false;
  }

}
