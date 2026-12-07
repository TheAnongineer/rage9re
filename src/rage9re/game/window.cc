// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/window.h"

#include <xinput.h>

namespace rage9re {

namespace {
constexpr wchar_t kWindowClassName[] = L"Rage9ReWindow";

float Stick(SHORT value, int deadzone) {
  int magnitude = value < 0 ? -int(value) : int(value);
  if (magnitude <= deadzone) return 0;
  float amount = float(magnitude - deadzone) / float(32767 - deadzone);
  return value < 0 ? -std::min(1.0f, amount) : std::min(1.0f, amount);
}
}  // namespace

Window::Window(const std::wstring& title, int clientWidth, int clientHeight) {
  HINSTANCE instance = GetModuleHandleW(nullptr);
  WNDCLASSEXW windowClass{sizeof windowClass};
  windowClass.style = CS_HREDRAW | CS_VREDRAW;
  windowClass.lpfnWndProc = Procedure;
  windowClass.hInstance = instance;
  windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  windowClass.lpszClassName = kWindowClassName;
  RegisterClassExW(&windowClass);
  // Fit the requested client area on the primary monitor's work area.
  RECT work{};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  DWORD style = WS_OVERLAPPEDWINDOW;
  RECT frame{0, 0, clientWidth, clientHeight};
  AdjustWindowRect(&frame, style, FALSE);
  int width = std::min<int>(frame.right - frame.left, work.right - work.left);
  int height = std::min<int>(frame.bottom - frame.top, work.bottom - work.top);
  int x = work.left + (work.right - work.left - width) / 2,
      y = work.top + (work.bottom - work.top - height) / 2;
  hwnd = CreateWindowExW(0, kWindowClassName, title.c_str(), style, x, y, width,
                         height, nullptr, nullptr, instance, this);
  if (!hwnd)
    throw Error(Format("CreateWindow failed (error %lu)", GetLastError()));
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
}

Window::~Window() {
  if (hwnd) DestroyWindow(hwnd);
}

LRESULT CALLBACK Window::Procedure(HWND hwnd, UINT message, WPARAM wParam,
                                   LPARAM lParam) {
  if (message == WM_NCCREATE) {
    auto create = reinterpret_cast<CREATESTRUCTW*>(lParam);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    static_cast<Window*>(create->lpCreateParams)->hwnd = hwnd;
  }
  auto self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self) return self->handle(message, wParam, lParam);
  return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT Window::handle(UINT message, WPARAM wParam, LPARAM lParam) {
  switch (message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
      if (wParam < 256) {
        if (!keys[wParam]) pressed[wParam] = true;
        keys[wParam] = true;
      }
      if (message == WM_SYSKEYDOWN && wParam != VK_F4) return 0;
      break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
      if (wParam < 256) keys[wParam] = false;
      break;
    case WM_KILLFOCUS:
      memset(keys, 0, sizeof keys);
      break;
    case WM_SIZE:
      resized = true;
      break;
    case WM_ERASEBKGND:
      return 1;
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      hwnd = nullptr;
      return 0;
  }
  return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool Window::pump() {
  MSG message;
  while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  return hwnd != nullptr;
}

bool Window::takeResized() {
  bool value = resized;
  resized = false;
  return value;
}

bool Window::takePressed(int virtualKey) {
  if (virtualKey < 0 || virtualKey >= 256 || !pressed[virtualKey]) return false;
  pressed[virtualKey] = false;
  return true;
}

void Window::setTitle(const std::string& title) {
  if (!hwnd || title == currentTitle) return;
  currentTitle = title;
  SetWindowTextW(hwnd, Widen(title).c_str());
}

void Window::close() {
  if (hwnd) DestroyWindow(hwnd);
}

Pad Window::pollPad() {
  Pad pad;
  XINPUT_STATE state{};
  // The pad may be on any of the four XInput slots (player 2's controller, a
  // virtual pad, ...).
  bool connected = false;
  for (DWORD slot = 0; slot < 4 && !connected; ++slot)
    connected = XInputGetState(slot, &state) == ERROR_SUCCESS;
  // A pad keeps working when the window is not focused (a click on the desktop
  // must not take the controller away); keyboard input still follows focus
  // through its window messages.
  if (!connected) {
    padReady = false;
    previousButtons = 0;
    return pad;
  }
  pad.connected = true;
  // A controller must release its buttons once before it is read, like the
  // menus.
  if (!padReady) {
    padReady = state.Gamepad.wButtons == 0;
    return pad;
  }
  pad.buttons = state.Gamepad.wButtons;
  pad.pressed = u16(pad.buttons & ~previousButtons);
  previousButtons = pad.buttons;
  pad.leftX = Stick(state.Gamepad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
  pad.leftY = Stick(state.Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
  pad.rightX =
      Stick(state.Gamepad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
  pad.rightY =
      Stick(state.Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
  pad.leftTrigger = state.Gamepad.bLeftTrigger / 255.0f;
  pad.rightTrigger = state.Gamepad.bRightTrigger / 255.0f;
  return pad;
}

}  // namespace rage9re
