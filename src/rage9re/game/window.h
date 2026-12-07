// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The game window and its input: keyboard state from window messages and the
// first Xbox controller through XInput.
#ifndef RAGE9RE_GAME_WINDOW_H_
#define RAGE9RE_GAME_WINDOW_H_
#include "rage9re/core/common.h"

namespace rage9re {

struct Pad {
  bool connected = false;
  u16 buttons = 0, pressed = 0;  // pressed: went down since the previous poll
  float leftX = 0, leftY = 0, rightX = 0, rightY = 0, leftTrigger = 0,
        rightTrigger = 0;
};

class Window {
 public:
  Window(const std::wstring& title, int clientWidth, int clientHeight);
  ~Window();
  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;

  HWND handle() const { return hwnd; }
  // Processes pending messages; false once the window has been closed.
  bool pump();
  bool open() const { return hwnd != nullptr; }
  bool focused() const { return GetForegroundWindow() == hwnd; }
  bool minimized() const { return hwnd && IsIconic(hwnd); }
  bool takeResized();
  bool down(int virtualKey) const {
    return virtualKey >= 0 && virtualKey < 256 && keys[virtualKey];
  }
  // True once per key press.
  bool takePressed(int virtualKey);
  void setTitle(const std::string& title);
  void close();
  Pad pollPad();

 private:
  static LRESULT CALLBACK Procedure(HWND hwnd, UINT message, WPARAM wParam,
                                    LPARAM lParam);
  LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

  HWND hwnd = nullptr;
  bool keys[256]{};
  bool pressed[256]{};
  bool resized = false;
  bool padReady = false;
  u16 previousButtons = 0;
  std::string currentTitle;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_WINDOW_H_
