#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include <rex/platform.h>
#include <rex/platform/dynlib.h>
#include <rex/platform/process.h>

#include "base/library_name.h"
#include "base/message_box.h"

namespace rex::detail {

#if REX_PLATFORM_LINUX
namespace {

/** SDL_ShowSimpleMessageBox and the SDL_MESSAGEBOX_ flags, both fixed by the ABI of SDL 3. */
using ShowSimpleMessageBox = bool (*)(u32 flags, const char* title, const char* message,
                                      void* window);
constexpr u32 kSDLMessageBoxError = 0x10;
constexpr u32 kSDLMessageBoxWarning = 0x20;
constexpr u32 kSDLMessageBoxInformation = 0x40;

/**
 * Loads SDL3 at run time, as rexbase does not link it.
 *
 * @return True when the box was shown.
 */
bool ShowSDLMessageBox(MessageType type, const std::string& message) {
  // Never unloaded, as SDL may leave driver threads and handlers behind.
  static const platform::DynamicLibrary* const library = [] {
    auto* loaded = new platform::DynamicLibrary();
    std::vector<std::filesystem::path> folders;
    const std::filesystem::path found = FindLibraryFile("libSDL3.so.0", folders);
    loaded->Load(found.empty() ? "libSDL3.so.0" : found);
    return loaded;
  }();
  const auto show = library->GetSymbol<ShowSimpleMessageBox>("SDL_ShowSimpleMessageBox");
  u32 flags = kSDLMessageBoxInformation;
  if (type == MessageType::kError) {
    flags = kSDLMessageBoxError;
  } else if (type == MessageType::kWarning) {
    flags = kSDLMessageBoxWarning;
  }
  // A null parent centres the dialog on its own; the callers at startup run
  // before (or without) a game window, and the modal loop owns the screen
  // until the user closes it, which is what the Windows path does too.
  return show != nullptr && show(flags, "ReXGlue", message.c_str(), nullptr);
}

}  // namespace
#endif

// Shows a native message box and blocks until it is closed (the contract in
// rex/platform/process.h, which matches MessageBoxW on Windows).
//
// Linux uses SDL3's simple message box -- SDL is the SDK's windowing layer
// already, and SDL_ShowSimpleMessageBox initialises the video driver itself
// when it has not run yet, so the dialog works at the earliest startup hooks
// (before the game window exists). The stderr line comes first: it records the
// message when no display can be reached (the box returns false) and it is the
// whole implementation on other POSIX platforms, which have no message box yet.
void ShowNativeMessageBox(MessageType type, std::string_view message) {
  const char* level = "INFO";
  switch (type) {
    case MessageType::kInfo:
      level = "INFO";
      break;
    case MessageType::kWarning:
      level = "WARNING";
      break;
    case MessageType::kError:
      level = "ERROR";
      break;
  }
  std::fprintf(stderr, "[%s] %.*s\n", level, static_cast<int>(message.size()), message.data());
  std::fflush(stderr);
#if REX_PLATFORM_LINUX
  (void)ShowSDLMessageBox(type, std::string(message));
#endif
}

}  // namespace rex::detail
