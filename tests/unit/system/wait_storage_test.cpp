#include <catch2/catch_test_macros.hpp>

#include <memory>

#include "system/wait_storage.h"

using namespace rex::system;

TEST_CASE("Wait references survive dispatch, preserve order and unwind on failure", "[system]") {
  using WaitSet = wait_detail::WaitObjects<int, std::shared_ptr<int>>;
  for (uint32_t count : {1u, 2u, 8u, 9u, wait_detail::kMaxWaitObjects}) {
    for (uint32_t stop = 0; stop <= count; ++stop) {
      std::weak_ptr<int> first;
      {
        WaitSet set(count);
        CHECK(set.refs.is_inline() == (count <= 8));
        CHECK(set.objects.is_inline() == (count <= 8));
        uint32_t calls = 0;
        bool success = set.Resolve([&](uint32_t index) -> std::shared_ptr<int> {
          ++calls;
          if (index == stop)
            return nullptr;
          auto ref = std::make_shared<int>(index);
          if (!index)
            first = ref;
          return ref;
        });
        CHECK(success == (stop == count));
        CHECK(calls == std::min(count, stop + 1));
        CHECK(first.expired() == (stop == 0));
        for (uint32_t i = 0; i < stop; ++i) {
          REQUIRE(set.objects[i] == set.refs[i].get());
          CHECK(*set.objects[i] == int(i));
        }
      }
      CHECK(first.expired());
    }
  }
}

TEST_CASE("Guest wait deadlines stay finite across 100 ns conversion", "[system]") {
  using namespace wait_detail;
  constexpr uint64_t now = 133000000000000000ull;
  CHECK(TimeoutMillis(0, now) == 0);
  CHECK(TimeoutMillis(-9999, now) == 0);
  CHECK(TimeoutMillis(-20001, now) == 2);
  CHECK(TimeoutMillis(INT64_MIN, now) == UINT32_MAX - 1);
  CHECK(TimeoutMillis(now - 1, now) == 0);
  CHECK(TimeoutMillis(now, now) == 0);
  CHECK(TimeoutMillis(now + 1, now) == 1);
  CHECK(TimeoutMillis(now + 10000, now) == 1);
  CHECK(TimeoutMillis(now + 10001, now) == 2);
  CHECK(TimeoutMillis(INT64_MAX, now) == UINT32_MAX - 1);
  CHECK(FiniteMillis(UINT32_MAX) == UINT32_MAX - 1);
}
