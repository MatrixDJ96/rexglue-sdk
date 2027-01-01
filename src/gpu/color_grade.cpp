/**
 * @file        gpu/color_grade.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <rex/gpu/color_grade.h>

#include <mutex>

namespace rex::gpu {

namespace {

std::mutex g_grade_mutex;
SwapColorGrade g_grade;

}  // namespace

void SetSwapColorGrade(const SwapColorGrade& grade) {
  std::lock_guard lock(g_grade_mutex);
  g_grade = grade;
}

std::optional<SwapColorGrade> GetSwapColorGrade() {
  std::lock_guard lock(g_grade_mutex);
  return g_grade.enabled ? std::optional(g_grade) : std::nullopt;
}

}  // namespace rex::gpu
