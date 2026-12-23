#include "test.h"

#include "../vr_hotkey.h"

using namespace dxvk;


TEST_CASE(hotkey_names_parse_to_virtual_keys) {
  int key = -1;
  CHECK(vrParseKeyName("Space", key) && key == 0x20);
  CHECK(vrParseKeyName(" space ", key) && key == 0x20);
  CHECK(vrParseKeyName("F5", key) && key == 0x74);
  CHECK(vrParseKeyName("f1", key) && key == 0x70);
  CHECK(vrParseKeyName("F12", key) && key == 0x7B);
  CHECK(vrParseKeyName("k", key) && key == 'K');
  CHECK(vrParseKeyName("7", key) && key == '7');
  CHECK(vrParseKeyName("PageDown", key) && key == 0x22);
}


TEST_CASE(hotkey_empty_or_off_means_none) {
  int key = -1;
  CHECK(vrParseKeyName("", key) && key == 0);
  CHECK(vrParseKeyName("off", key) && key == 0);
  CHECK(vrParseKeyName("None", key) && key == 0);
}


TEST_CASE(hotkey_unknown_names_are_refused) {
  int key = -1;
  CHECK(!vrParseKeyName("F13", key) && key == 0);
  CHECK(!vrParseKeyName("F0", key));
  CHECK(!vrParseKeyName("Spacebar", key));
  CHECK(!vrParseKeyName("ctrl", key));
  CHECK(!vrParseKeyName("Fx", key));
}


TEST_CASE(hotkey_counts_each_press_once) {
  VrHotkey key(0x20);
  CHECK(key.enabled());
  CHECK(!key.update(false));
  CHECK(key.update(true));
  CHECK(!key.update(true));
  CHECK(!key.update(true));
  CHECK(!key.update(false));
  CHECK(key.update(true));

  // A key held when FNVVR starts counts once
  VrHotkey held(0x74);
  CHECK(held.update(true));
  CHECK(!held.update(true));

  // No key: never pressed
  VrHotkey none;
  CHECK(!none.enabled());
  CHECK(!none.update(true));
}
