/**
 * @file        base/pgo.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <rex/pgo.h>

#include <dlfcn.h>
#include <link.h>

#include <set>
#include <string>
#include <vector>

#include <rex/platform/file.h>

namespace rex::pgo {

u32 WriteProfiles() {
  // %m gives each library its own file, and each write is merged into it.
  static const std::string filename =
      (rex::platform::GetExecutableFolder() / "rex-pgo-%m.profraw").string();

  // The names first: dl_iterate_phdr holds a lock of the loader during its callback.
  std::vector<std::string> libraries;
  dl_iterate_phdr(
      [](dl_phdr_info* info, size_t, void* names) {
        if (info->dlpi_name && *info->dlpi_name) {
          static_cast<std::vector<std::string>*>(names)->emplace_back(info->dlpi_name);
        }
        return 0;
      },
      &libraries);

  using WriteModuleProfile = bool(const char*);
  // dlsym also finds the function of a library that this one depends on.
  std::set<WriteModuleProfile*> written;
  u32 saved = 0;
  for (const std::string& library : libraries) {
    void* handle = dlopen(library.c_str(), RTLD_LAZY | RTLD_NOLOAD);
    if (!handle) {
      continue;
    }
    auto* write =
        reinterpret_cast<WriteModuleProfile*>(dlsym(handle, "rex_pgo_write_module_profile"));
    if (write && written.insert(write).second && write(filename.c_str())) {
      ++saved;
    }
    dlclose(handle);
  }
  return saved;
}

}  // namespace rex::pgo
