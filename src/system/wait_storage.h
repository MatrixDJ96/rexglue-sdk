// Shared by the kernel wait entry points and the native handle adapter.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace rex::system::wait_detail {

// Match the maximum supported by the native multiple-object wait.
constexpr uint32_t kMaxWaitObjects = 64;

constexpr uint32_t FiniteMillis(uint32_t scaled) {
  return std::min(scaled, UINT32_MAX - 1);
}

// Avoid per-call heap traffic for small job fences. Larger sets retain
// their original order and use a single allocation per array.
template <class T, size_t Inline = 8>
class WaitArray {
 public:
  explicit WaitArray(size_t count) {
    if (count > Inline) {
      large_ = std::make_unique<T[]>(count);
    }
  }
  T* data() { return large_ ? large_.get() : small_.data(); }
  T& operator[](size_t i) { return data()[i]; }
  bool is_inline() const { return !large_; }

 private:
  std::array<T, Inline> small_;
  std::unique_ptr<T[]> large_;
};

// Keep references alive until wait callbacks and APC delivery have completed.
// An array of object_ref is not an array of raw pointers.
template <class T, class Ref>
struct WaitObjects {
  explicit WaitObjects(uint32_t count) : refs(count), objects(count), count_(count) {}

  template <class Lookup>
  bool Resolve(Lookup lookup) {
    for (uint32_t i = 0; i < count_; ++i) {
      refs[i] = lookup(i);
      if (!refs[i])
        return false;
      objects[i] = refs[i].get();
    }
    return true;
  }

  WaitArray<Ref> refs;
  WaitArray<T*> objects;

 private:
  uint32_t count_;
};

// Kernel times use 100 ns units. Preserve the existing relative polling
// granularity. Round future absolute deadlines up to the next millisecond.
// No finite wait may turn into Win32 INFINITE by truncation.
constexpr uint32_t TimeoutMillis(int64_t ticks, uint64_t now) {
  constexpr uint64_t kMaxFinite = UINT32_MAX - 1;
  if (ticks > 0) {
    const auto deadline = static_cast<uint64_t>(ticks);
    if (deadline <= now)
      return 0;
    return static_cast<uint32_t>(std::min(kMaxFinite, 1 + (deadline - now - 1) / 10000));
  }
  const uint64_t magnitude = uint64_t{0} - static_cast<uint64_t>(ticks);
  return static_cast<uint32_t>(std::min(kMaxFinite, magnitude / 10000));
}

}  // namespace rex::system::wait_detail
