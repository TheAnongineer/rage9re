// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/movie_player.h"

#include <atomic>
#include <mferror.h>
#include <mfplay.h>

namespace rage9re {

namespace {

// MFPlay reports playback through this callback, on the window thread (while
// messages pump).
class PlaybackEvents final : public IMFPMediaPlayerCallback {
 public:
  std::atomic<bool> ended{false};
  std::atomic<HRESULT> status{S_OK};

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    if (!out) return E_POINTER;
    if (id == __uuidof(IUnknown) || id == __uuidof(IMFPMediaPlayerCallback)) {
      *out = static_cast<IMFPMediaPlayerCallback*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG left = --references;
    if (!left) delete this;
    return left;
  }
  void STDMETHODCALLTYPE OnMediaPlayerEvent(MFP_EVENT_HEADER* event) override {
    if (FAILED(event->hrEvent)) {
      status = event->hrEvent;
      ended = true;
    } else if (event->eEventType == MFP_EVENT_TYPE_PLAYBACK_ENDED) {
      ended = true;
    }
  }

 private:
  std::atomic<ULONG> references{1};
};

LRESULT CALLBACK PaneProc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
  if (message == WM_ERASEBKGND) {
    RECT r{};
    GetClientRect(hwnd, &r);
    FillRect(HDC(w), &r, HBRUSH(GetStockObject(BLACK_BRUSH)));
    return 1;
  }
  return DefWindowProcW(hwnd, message, w, l);
}

}  // namespace

MovieResult PlayMovie(Window& window, const std::wstring& path,
                      const std::function<bool()>& skip, std::string& error) {
  static bool registered = false;
  if (!registered) {
    WNDCLASSW pane{};
    pane.lpfnWndProc = PaneProc;
    pane.hInstance = GetModuleHandleW(nullptr);
    pane.lpszClassName = L"RageMoviePane";
    pane.hbrBackground = HBRUSH(GetStockObject(BLACK_BRUSH));
    RegisterClassW(&pane);
    registered = true;
  }
  HWND parent = window.handle();
  RECT client{};
  GetClientRect(parent, &client);
  // A disabled child: the video draws in it while keys and the mouse stay with
  // the game window.
  HWND child = CreateWindowExW(
      0, L"RageMoviePane", L"",
      WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_CLIPSIBLINGS, 0, 0, client.right,
      client.bottom, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!child) {
    error = "could not create the movie pane";
    return MovieResult::Failed;
  }
  PlaybackEvents* events = new PlaybackEvents;
  IMFPMediaPlayer* player = nullptr;
  HRESULT hr =
      MFPCreateMediaPlayer(path.c_str(), FALSE, 0, events, child, &player);
  MovieResult result = MovieResult::Ended;
  if (FAILED(hr) || !player) {
    error = Format("Media Foundation could not open the movie (0x%08X)",
                   unsigned(hr));
    result = MovieResult::Failed;
  } else {
    player->Play();
    SetFocus(parent);
    ULONGLONG started = GetTickCount64();
    for (;;) {
      if (!window.pump()) {
        result = MovieResult::Closed;
        break;
      }
      if (events->ended) {
        if (FAILED(events->status)) {
          error = Format("Media Foundation stopped playback (0x%08X)",
                         unsigned(HRESULT(events->status)));
          result = MovieResult::Failed;
        }
        break;
      }
      if (skip && skip()) {
        result = MovieResult::Skipped;
        break;
      }
      if (window.takeResized()) {
        GetClientRect(parent, &client);
        MoveWindow(child, 0, 0, client.right, client.bottom, TRUE);
        player->UpdateVideo();
      }
      if (GetTickCount64() - started > 10 * 60 * 1000) break;  // a stuck player
      MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    player->Stop();
    player->Shutdown();
    player->Release();
  }
  events->Release();
  DestroyWindow(child);
  return result;
}

bool ConvertBinkToMp4(const std::wstring& radVideo, const std::wstring& source,
                      const std::wstring& target, std::string& error) {
  if (GetFileAttributesW(radVideo.c_str()) == INVALID_FILE_ATTRIBUTES) {
    error = "radvideo64.exe (RAD Video Tools) is not beside the package";
    return false;
  }
  std::wstring partial = target.substr(0, target.size() - 4) + L".part.mp4";
  DeleteFileW(partial.c_str());
  std::wstring command = L"\"" + radVideo + L"\" binkconv \"" + source +
                         L"\" \"" + partial +
                         L"\" /Scale1920,1080 /O /AutoClose";
  STARTUPINFOW startup{sizeof startup};
  startup.dwFlags = STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE,
                      CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
    error = "radvideo64.exe did not start";
    return false;
  }
  DWORD wait = WaitForSingleObject(process.hProcess, 5 * 60 * 1000);
  DWORD code = 1;
  if (wait != WAIT_OBJECT_0)
    TerminateProcess(process.hProcess, 1);
  else
    GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  if (wait != WAIT_OBJECT_0) {
    error = "the conversion timed out";
    return false;
  }
  // An MP4 starts with its ftyp box.
  char header[8] = {};
  HANDLE file = CreateFileW(partial.c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, 0, nullptr);
  DWORD got = 0;
  if (file != INVALID_HANDLE_VALUE) {
    ReadFile(file, header, 8, &got, nullptr);
    CloseHandle(file);
  }
  if (code != 0 || got != 8 || memcmp(header + 4, "ftyp", 4) != 0) {
    DeleteFileW(partial.c_str());
    error = Format("radvideo64.exe did not produce an MP4 (exit %lu)", code);
    return false;
  }
  DeleteFileW(target.c_str());
  if (!MoveFileW(partial.c_str(), target.c_str())) {
    error = "could not move the converted movie into the cache";
    return false;
  }
  return true;
}

}  // namespace rage9re
