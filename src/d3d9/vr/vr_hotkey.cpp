#include "vr_hotkey.h"

#include <cctype>
#include <cstring>

namespace dxvk {

  bool vrParseKeyName(const std::string& name, int& key) {
    key = 0;
    std::string n;
    for (char c : name) {
      if (!std::isspace(static_cast<unsigned char>(c)))
        n += char(std::tolower(static_cast<unsigned char>(c)));
    }
    if (n.empty() || n == "none" || n == "off")
      return true;

    struct Named { const char* name; int key; };
    static const Named names[] = {
      { "space", 0x20 }, { "backspace", 0x08 }, { "tab", 0x09 }, { "enter", 0x0D }, { "insert", 0x2D },
      { "delete", 0x2E }, { "home", 0x24 }, { "end", 0x23 }, { "pageup", 0x21 }, { "pagedown", 0x22 },
      { "pause", 0x13 },
    };
    for (const Named& entry : names) {
      if (n == entry.name) {
        key = entry.key;
        return true;
      }
    }

    // F1 .. F12 (VK_F1 = 0x70)
    if (n.size() >= 2 && n.size() <= 3 && n[0] == 'f') {
      int number = 0;
      for (size_t i = 1; i < n.size(); i++) {
        if (!std::isdigit(static_cast<unsigned char>(n[i])))
          return false;
        number = number * 10 + (n[i] - '0');
      }
      if (number < 1 || number > 12)
        return false;
      key = 0x70 + number - 1;
      return true;
    }

    // A single letter or digit: its virtual-key code is the upper-case character
    if (n.size() == 1 && (std::isalpha(static_cast<unsigned char>(n[0])) || std::isdigit(static_cast<unsigned char>(n[0])))) {
      key = std::toupper(static_cast<unsigned char>(n[0]));
      return true;
    }
    return false;
  }

}
