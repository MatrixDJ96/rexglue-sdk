/**
 * @file        base/pgo_module.cpp
 * @brief       Built into each SDK library of a REXGLUE_PGO=GENERATE build, see rex/pgo.h
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

// The profile runtime of clang. Its symbols are hidden, so these are the library's own copy.
extern "C" {
int __llvm_profile_write_file(void);
void __llvm_profile_reset_counters(void);
void __llvm_profile_set_filename(const char* pattern);
}

extern "C" __attribute__((visibility("default"))) bool rex_pgo_write_module_profile(
    const char* filename) {
  static bool named = false;
  if (!named) {
    named = true;
    __llvm_profile_set_filename(filename);
  }
  if (__llvm_profile_write_file() != 0) {
    return false;
  }
  __llvm_profile_reset_counters();
  return true;
}
