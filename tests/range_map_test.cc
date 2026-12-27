// Copyright 2016 Google Inc. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "range_map.h"

#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

#include "gtest/gtest.h"

namespace bloaty {

int verbose_level = 0;

class RangeMapTest : public ::testing::Test {
 protected:
  void CheckConsistencyFor(const bloaty::RangeMap& map) {
    uint64_t last_end = 0;
    for (auto it = map.mappings_.begin(); it != map.mappings_.end(); ++it) {
      ASSERT_GE(it->first, last_end);
      last_end = map.RangeEnd(it);
    }
  }

  void CheckConsistency() {
    CheckConsistencyFor(map_);
    CheckConsistencyFor(map2_);
    CheckConsistencyFor(map3_);
  }

  struct Row {
    std::vector<std::string> keys;
    uint64_t start;
    uint64_t end;
  };

  void AssertRollupEquals(const std::vector<const RangeMap*> maps,
                          const std::vector<Row>& rows) {
    int i = 0;
    RangeMap::ComputeRollup(
        maps, [&i, &rows](const std::vector<std::string>& keys, uint64_t start,
                          uint64_t end) {
          ASSERT_LT(i, rows.size());
          const auto& row = rows[i];
          ASSERT_EQ(row.keys, keys);
          ASSERT_EQ(row.start, start);
          ASSERT_EQ(row.end, end);
          i++;
        });
    ASSERT_EQ(rows.size(), i);
  }

  struct Entry {
    uint64_t addr;
    uint64_t end;
    uint64_t other_start;
    std::string label;
  };

  void AssertMapEquals(const bloaty::RangeMap& map,
                       const std::vector<Entry>& entries) {
    auto iter = map.mappings_.begin();
    size_t i = 0;
    for (; i < entries.size() && iter != map.mappings_.end(); ++i, ++iter) {
      const auto& entry = entries[i];
      ASSERT_EQ(entry.addr, iter->first) << i;
      ASSERT_EQ(entry.end, map.RangeEnd(iter)) << i;
      ASSERT_EQ(entry.other_start, iter->second.other_start) << i;
      ASSERT_EQ(entry.label, iter->second.label) << i;
    }
    ASSERT_EQ(i, entries.size());
    ASSERT_EQ(iter, map.mappings_.end());

    // Also test that ComputeRollup yields the same thing.
    i = 0;
    RangeMap::ComputeRollup({&map},
                            [&i, &entries](const std::vector<std::string>& keys,
                                           uint64_t start, uint64_t end) {
                              ASSERT_LT(i, entries.size());
                              const auto& entry = entries[i];
                              ASSERT_EQ(entry.addr, start);
                              ASSERT_EQ(entry.end, end);
                              ASSERT_EQ(entry.label, keys[0]);
                              i++;
                            });
    ASSERT_EQ(entries.size(), i);
  }

  void AssertMainMapEquals(const std::vector<Entry>& entries) {
    AssertMapEquals(map_, entries);
  }

  bloaty::RangeMap map_;
  bloaty::RangeMap map2_;
  bloaty::RangeMap map3_;

  const uint64_t kNoTranslation = RangeMap::kNoTranslation;
  const uint64_t kUnknownSize = RangeMap::kUnknownSize;
};

TEST_F(RangeMapTest, AddRange) {
  CheckConsistency();
  AssertMainMapEquals({});

  map_.AddRange(4, 3, "foo");
  CheckConsistency();
  AssertMainMapEquals({{4, 7, kNoTranslation, "foo"}});

  map_.AddRange(30, 5, "bar");
  CheckConsistency();
  AssertMainMapEquals(
      {{4, 7, kNoTranslation, "foo"}, {30, 35, kNoTranslation, "bar"}});

  map_.AddRange(50, 0, "baz");  // No-op due to 0 size.
  CheckConsistency();
  AssertMainMapEquals(
      {{4, 7, kNoTranslation, "foo"}, {30, 35, kNoTranslation, "bar"}});

  map_.AddRange(20, 5, "baz");
  map_.AddRange(25, 5, "baz2");
  map_.AddRange(40, 5, "quux");
  CheckConsistency();
  AssertMainMapEquals({{4, 7, kNoTranslation, "foo"},
                       {20, 25, kNoTranslation, "baz"},
                       {25, 30, kNoTranslation, "baz2"},
                       {30, 35, kNoTranslation, "bar"},
                       {40, 45, kNoTranslation, "quux"}});

  map_.AddRange(21, 25, "overlapping");
  CheckConsistency();
  AssertMainMapEquals({{4, 7, kNoTranslation, "foo"},
                       {20, 25, kNoTranslation, "baz"},
                       {25, 30, kNoTranslation, "baz2"},
                       {30, 35, kNoTranslation, "bar"},
                       {35, 40, kNoTranslation, "overlapping"},
                       {40, 45, kNoTranslation, "quux"},
                       {45, 46, kNoTranslation, "overlapping"}});

  map_.AddRange(21, 25, "overlapping no-op");
  CheckConsistency();
  AssertMainMapEquals({{4, 7, kNoTranslation, "foo"},
                       {20, 25, kNoTranslation, "baz"},
                       {25, 30, kNoTranslation, "baz2"},
                       {30, 35, kNoTranslation, "bar"},
                       {35, 40, kNoTranslation, "overlapping"},
                       {40, 45, kNoTranslation, "quux"},
                       {45, 46, kNoTranslation, "overlapping"}});

  map_.AddRange(0, 100, "overlap everything");
  CheckConsistency();
  AssertMainMapEquals({
      {0, 4, kNoTranslation, "overlap everything"},
      {4, 7, kNoTranslation, "foo"},
      {7, 20, kNoTranslation, "overlap everything"},
      {20, 25, kNoTranslation, "baz"},
      {25, 30, kNoTranslation, "baz2"},
      {30, 35, kNoTranslation, "bar"},
      {35, 40, kNoTranslation, "overlapping"},
      {40, 45, kNoTranslation, "quux"},
      {45, 46, kNoTranslation, "overlapping"},
      {46, 100, kNoTranslation, "overlap everything"},
  });
}

TEST_F(RangeMapTest, UnknownSize) {
  map_.AddRange(5, kUnknownSize, "foo");
  CheckConsistency();
  AssertMainMapEquals({{5, UINT64_MAX, kNoTranslation, "foo"}});

  map_.AddRange(100, 15, "bar");
  map_.AddRange(200, kUnknownSize, "baz");
  CheckConsistency();
  AssertMainMapEquals({{5, 100, kNoTranslation, "foo"},
                       {100, 115, kNoTranslation, "bar"},
                       {200, UINT64_MAX, kNoTranslation, "baz"}});

  map2_.AddRange(5, 110, "base0");
  map2_.AddRange(200, 50, "base1");

  AssertRollupEquals({&map2_, &map_}, {
                                          {{"base0", "foo"}, 5, 100},
                                          {{"base0", "bar"}, 100, 115},
                                          {{"base1", "baz"}, 200, 250},
                                      });
}

TEST_F(RangeMapTest, UnknownSize2) {
  // This case is slightly weird, but we do consider the "100" below to be a
  // hard fact even if the size is unknown, so the "[95, 105]: bar" range
  // doesn't override it.
  map_.AddRange(100, kUnknownSize, "foo");
  map_.AddRange(95, 10, "bar");
  AssertMainMapEquals({
      {95, 100, kNoTranslation, "bar"},
      {100, 105, kNoTranslation, "foo"},
  });
}

TEST_F(RangeMapTest, UnknownSize3) {
  map_.AddRange(100, kUnknownSize, "foo");
  map_.AddRange(150, kUnknownSize, "bar");
  // This tells us the ultimate size of "foo", and we keep the "foo" label even
  // though the new label is "baz".
  map_.AddRange(100, 100, "baz");
  AssertMainMapEquals({
      {100, 150, kNoTranslation, "foo"},
      {150, 200, kNoTranslation, "bar"},
  });
}

TEST_F(RangeMapTest, UnknownSize4) {
  map_.AddRange(100, kUnknownSize, "foo");
  map_.AddRange(150, 100, "bar");
  // This tells us the ultimate size of "foo", and we keep the "foo" label even
  // though the new label is "baz".
  map_.AddRange(100, 100, "baz");
  AssertMainMapEquals({
      {100, 150, kNoTranslation, "foo"},
      {150, 250, kNoTranslation, "bar"},
  });
}

TEST_F(RangeMapTest, Bug1) {
  map_.AddRange(100, 20, "foo");
  map_.AddRange(120, 20, "bar");
  map_.AddRange(100, 15, "baz");
  AssertMainMapEquals({
      {100, 120, kNoTranslation, "foo"},
      {120, 140, kNoTranslation, "bar"},
  });
}

TEST_F(RangeMapTest, Bug2) {
  map_.AddRange(100, kUnknownSize, "foo");
  map_.AddRange(200, 50, "bar");
  map_.AddRange(150, 10, "baz");
  AssertMainMapEquals({
      {100, 150, kNoTranslation, "foo"},
      {150, 160, kNoTranslation, "baz"},
      {200, 250, kNoTranslation, "bar"},
  });
}

TEST_F(RangeMapTest, Bug3) {
  map_.AddRange(100, kUnknownSize, "foo");
  map_.AddRange(200, kUnknownSize, "bar");
  map_.AddRange(150, 10, "baz");
  AssertMainMapEquals({
      {100, 150, kNoTranslation, "foo"},
      {150, 160, kNoTranslation, "baz"},
      {200, UINT64_MAX, kNoTranslation, "bar"},
  });
}

TEST_F(RangeMapTest, GetLabel) {
  map_.AddRange(100, kUnknownSize, "foo");
  map_.AddRange(200, 50, "bar");
  map_.AddRange(150, 10, "baz");
  AssertMainMapEquals({
      {100, 150, kNoTranslation, "foo"},
      {150, 160, kNoTranslation, "baz"},
      {200, 250, kNoTranslation, "bar"},
  });

  std::string label;

  ASSERT_TRUE(map_.TryGetLabel(100, &label));
  ASSERT_EQ(label, "foo");
  ASSERT_TRUE(map_.TryGetLabel(155, &label));
  ASSERT_EQ(label, "baz");
  ASSERT_TRUE(map_.TryGetLabel(249, &label));
  ASSERT_EQ(label, "bar");
  ASSERT_FALSE(map_.TryGetLabel(250, &label));

  ASSERT_TRUE(map_.TryGetLabelForRange(100, 10, &label));
  ASSERT_EQ(label, "foo");
  ASSERT_TRUE(map_.TryGetLabelForRange(155, 3, &label));
  ASSERT_EQ(label, "baz");
  ASSERT_TRUE(map_.TryGetLabelForRange(200, 50, &label));
  ASSERT_EQ(label, "bar");
  ASSERT_FALSE(map_.TryGetLabelForRange(200, 51, &label));
}

TEST_F(RangeMapTest, TryGetLabelForRangeEdgeCases) {
  // Contiguous same-label entries (not compressed), followed by a different
  // label, a middle mismatch, and a gap between same-label entries.
  map_.AddRange(100, 10, "a");
  map_.AddRange(110, 10, "a");
  map_.AddRange(120, 10, "a");
  map_.AddRange(130, 10, "b");
  map_.AddRange(200, 10, "a");
  map_.AddRange(210, 10, "b");
  map_.AddRange(220, 10, "a");
  map_.AddRange(300, 10, "a");
  map_.AddRange(320, 10, "a");
  CheckConsistency();

  std::string label;

  // Single entry, zero-size query, and out-of-range start.
  EXPECT_TRUE(map_.TryGetLabelForRange(100, 10, &label));
  EXPECT_EQ(label, "a");
  EXPECT_TRUE(map_.TryGetLabelForRange(105, 0, &label));
  EXPECT_EQ(label, "a");
  EXPECT_FALSE(map_.TryGetLabelForRange(99, 0, &label));
  EXPECT_FALSE(map_.TryGetLabelForRange(99, 5, &label));
  EXPECT_FALSE(map_.TryGetLabelForRange(140, 0, &label));

  // 2- and 3-entry contiguous same-label ranges.
  EXPECT_TRUE(map_.TryGetLabelForRange(100, 20, &label));
  EXPECT_EQ(label, "a");
  EXPECT_TRUE(map_.TryGetLabelForRange(100, 30, &label));
  EXPECT_EQ(label, "a");
  EXPECT_TRUE(map_.TryGetLabelForRange(105, 20, &label));
  EXPECT_EQ(label, "a");

  // Final-entry label mismatch must fail without clobbering label.
  label = "keep";
  EXPECT_FALSE(map_.TryGetLabelForRange(120, 11, &label));
  EXPECT_EQ(label, "keep");
  EXPECT_FALSE(map_.TryGetLabelForRange(120, 20, &label));
  EXPECT_FALSE(map_.TryGetLabelForRange(100, 40, &label));

  // Middle-entry label mismatch must fail.
  EXPECT_FALSE(map_.TryGetLabelForRange(200, 30, &label));

  // Gaps between same-label entries must fail (ending in or spanning the gap).
  EXPECT_FALSE(map_.TryGetLabelForRange(300, 15, &label));
  EXPECT_FALSE(map_.TryGetLabelForRange(300, 20, &label));
  EXPECT_FALSE(map_.TryGetLabelForRange(300, 25, &label));

  // Range extending past the end of the map.
  EXPECT_FALSE(map_.TryGetLabelForRange(320, 11, &label));
  EXPECT_FALSE(map_.TryGetLabelForRange(130, 15, &label));

  // kUnknownSize query size is rejected even at address 0.
  map2_.AddRange(0, kUnknownSize, "all");
  EXPECT_FALSE(map2_.TryGetLabelForRange(0, kUnknownSize, &label));
  EXPECT_FALSE(map2_.TryGetLabelForRange(10, kUnknownSize, &label));
  EXPECT_TRUE(map2_.TryGetLabelForRange(0, 100, &label));
  EXPECT_EQ(label, "all");
  EXPECT_TRUE(map2_.TryGetLabelForRange(100, 50, &label));
  EXPECT_EQ(label, "all");

  // kUnknownSize entry at non-zero address must not wrap addr + kUnknownSize.
  map3_.AddRange(500, kUnknownSize, "open");
  EXPECT_TRUE(map3_.TryGetLabelForRange(500, 50, &label));
  EXPECT_EQ(label, "open");
  EXPECT_TRUE(map3_.TryGetLabelForRange(500, UINT64_MAX - 500, &label));
  EXPECT_EQ(label, "open");

  map3_.AddRange(600, 20, "closed");
  EXPECT_TRUE(map3_.TryGetLabelForRange(500, 100, &label));
  EXPECT_EQ(label, "open");
  EXPECT_FALSE(map3_.TryGetLabelForRange(500, 101, &label));

  map3_.AddRange(700, kUnknownSize, "same");
  map3_.AddRange(750, 20, "same");
  EXPECT_TRUE(map3_.TryGetLabelForRange(700, 70, &label));
  EXPECT_EQ(label, "same");
  EXPECT_FALSE(map3_.TryGetLabelForRange(700, 71, &label));

  // Near-UINT64_MAX concrete entries and addr + size overflow.
  RangeMap high_map;
  high_map.AddRange(UINT64_MAX - 20, 10, "hi");
  high_map.AddRange(UINT64_MAX - 10, 10, "hi");
  CheckConsistencyFor(high_map);
  EXPECT_TRUE(high_map.TryGetLabelForRange(UINT64_MAX - 20, 20, &label));
  EXPECT_EQ(label, "hi");
  EXPECT_TRUE(high_map.TryGetLabelForRange(UINT64_MAX - 10, 10, &label));
  EXPECT_EQ(label, "hi");
  EXPECT_FALSE(high_map.TryGetLabelForRange(UINT64_MAX - 20, 21, &label));
  EXPECT_FALSE(high_map.TryGetLabelForRange(UINT64_MAX, 1, &label));
  EXPECT_FALSE(high_map.TryGetLabelForRange(UINT64_MAX, 0, &label));

  RangeMap high_mismatch;
  high_mismatch.AddRange(UINT64_MAX - 20, 10, "hi");
  high_mismatch.AddRange(UINT64_MAX - 10, 10, "other");
  CheckConsistencyFor(high_mismatch);
  EXPECT_FALSE(high_mismatch.TryGetLabelForRange(UINT64_MAX - 20, 20, &label));
}

TEST_F(RangeMapTest, Translation) {
  map_.AddDualRange(20, 5, 120, "foo");
  CheckConsistency();
  AssertMainMapEquals({{20, 25, 120, "foo"}});

  ASSERT_TRUE(map2_.AddRangeWithTranslation(20, 5, "translate me", map_, false,
                                            &map3_));

  CheckConsistency();
  AssertMapEquals(map2_, {{20, 25, kNoTranslation, "translate me"}});
  AssertMapEquals(map3_, {{120, 125, kNoTranslation, "translate me"}});

  map_.AddDualRange(1000, 30, 1100, "bar");
  ASSERT_TRUE(map2_.AddRangeWithTranslation(1000, 5, "translate me2", map_,
                                            false, &map3_));
  AssertMapEquals(map2_, {{20, 25, kNoTranslation, "translate me"},
                          {1000, 1005, kNoTranslation, "translate me2"}});
  AssertMapEquals(map3_, {{120, 125, kNoTranslation, "translate me"},
                          {1100, 1105, kNoTranslation, "translate me2"}});

  // Starts before base map.
  ASSERT_FALSE(map2_.AddRangeWithTranslation(15, 8, "translate me", map_, false,
                                             &map3_));

  // Extends past base map.
  ASSERT_FALSE(map2_.AddRangeWithTranslation(22, 15, "translate me", map_,
                                             false, &map3_));

  // Starts and ends in base map, but skips range in the middle.
  ASSERT_FALSE(map2_.AddRangeWithTranslation(20, 1000, "translate me", map_,
                                             false, &map3_));
}

TEST_F(RangeMapTest, Translation2) {
  map_.AddRange(5, 5, "foo");
  map_.AddDualRange(20, 5, 120, "bar");
  map_.AddRange(25, 5, "baz");
  map_.AddDualRange(30, 5, 130, "quux");
  CheckConsistency();
  AssertMainMapEquals({{5, 10, kNoTranslation, "foo"},
                       {20, 25, 120, "bar"},
                       {25, 30, kNoTranslation, "baz"},
                       {30, 35, 130, "quux"}});

  ASSERT_TRUE(map2_.AddRangeWithTranslation(20, 15, "translate me", map_, false,
                                            &map3_));
  CheckConsistency();
  AssertMapEquals(map2_, {{20, 25, kNoTranslation, "translate me"},
                          {25, 30, kNoTranslation, "translate me"},
                          {30, 35, kNoTranslation, "translate me"}});
  AssertMapEquals(map3_, {{120, 125, kNoTranslation, "translate me"},
                          {130, 135, kNoTranslation, "translate me"}});
}

TEST_F(RangeMapTest, TranslationNoOvershootAcrossEntries) {
  // Two adjacent untranslated entries; range ends mid-way through the second.
  RangeMap untrans_base;
  untrans_base.AddRange(100, 20, "segA");
  untrans_base.AddRange(120, 80, "segB");

  RangeMap merged_dst;
  RangeMap split_dst;
  ASSERT_TRUE(merged_dst.AddRangeWithTranslation(105, 25, "x", untrans_base,
                                                 false, nullptr));
  ASSERT_TRUE(split_dst.AddRangeWithTranslation(105, 15, "x", untrans_base,
                                                false, nullptr));
  ASSERT_TRUE(split_dst.AddRangeWithTranslation(120, 10, "x", untrans_base,
                                                false, nullptr));
  AssertMapEquals(merged_dst, {{105, 120, kNoTranslation, "x"},
                               {120, 130, kNoTranslation, "x"}});
  EXPECT_EQ(merged_dst.DebugString(), split_dst.DebugString());

  // Adjacent translated entries, mixed untranslated/translated entries, and a
  // gap-spanning range all stop at orig_end rather than iter->first + size.
  RangeMap mixed_base;
  mixed_base.AddDualRange(100, 20, 1000, "tA");
  mixed_base.AddDualRange(120, 80, 2000, "tB");
  mixed_base.AddRange(300, 20, "uA");
  mixed_base.AddDualRange(320, 80, 3000, "tC");
  mixed_base.AddDualRange(500, 10, 5000, "gA");
  mixed_base.AddDualRange(550, 100, 6000, "gB");

  RangeMap main_merged;
  RangeMap other_merged;
  RangeMap main_split;
  RangeMap other_split;
  ASSERT_TRUE(main_merged.AddRangeWithTranslation(105, 25, "a", mixed_base,
                                                  false, &other_merged));
  ASSERT_TRUE(main_split.AddRangeWithTranslation(105, 15, "a", mixed_base,
                                                 false, &other_split));
  ASSERT_TRUE(main_split.AddRangeWithTranslation(120, 10, "a", mixed_base,
                                                 false, &other_split));

  ASSERT_TRUE(main_merged.AddRangeWithTranslation(310, 25, "b", mixed_base,
                                                  false, &other_merged));
  ASSERT_TRUE(main_split.AddRangeWithTranslation(310, 10, "b", mixed_base,
                                                 false, &other_split));
  ASSERT_TRUE(main_split.AddRangeWithTranslation(320, 15, "b", mixed_base,
                                                 false, &other_split));

  // Spans gap [510, 550) and ends at 560 inside [550, 650).
  ASSERT_FALSE(main_merged.AddRangeWithTranslation(500, 60, "c", mixed_base,
                                                   false, &other_merged));
  ASSERT_TRUE(main_split.AddRangeWithTranslation(500, 10, "c", mixed_base,
                                                 false, &other_split));
  ASSERT_TRUE(main_split.AddRangeWithTranslation(550, 10, "c", mixed_base,
                                                 false, &other_split));

  AssertMapEquals(main_merged, {{105, 120, kNoTranslation, "a"},
                                {120, 130, kNoTranslation, "a"},
                                {310, 320, kNoTranslation, "b"},
                                {320, 335, kNoTranslation, "b"},
                                {500, 510, kNoTranslation, "c"},
                                {550, 560, kNoTranslation, "c"}});
  AssertMapEquals(other_merged, {{1005, 1020, kNoTranslation, "a"},
                                 {2000, 2010, kNoTranslation, "a"},
                                 {3000, 3015, kNoTranslation, "b"},
                                 {5000, 5010, kNoTranslation, "c"},
                                 {6000, 6010, kNoTranslation, "c"}});
  EXPECT_EQ(main_merged.DebugString(), main_split.DebugString());
  EXPECT_EQ(other_merged.DebugString(), other_split.DebugString());

  // Multi-entry ranges near and reaching UINT64_MAX without overshoot or wrap.
  RangeMap high_base;
  high_base.AddDualRange(UINT64_MAX - 30, 10, 7000, "hA");
  high_base.AddDualRange(UINT64_MAX - 20, 20, 8000, "hB");
  RangeMap high_main;
  RangeMap high_other;
  ASSERT_TRUE(high_main.AddRangeWithTranslation(UINT64_MAX - 25, 15, "h",
                                                high_base, false, &high_other));
  AssertMapEquals(high_main,
                  {{UINT64_MAX - 25, UINT64_MAX - 20, kNoTranslation, "h"},
                   {UINT64_MAX - 20, UINT64_MAX - 10, kNoTranslation, "h"}});
  AssertMapEquals(high_other, {{7005, 7010, kNoTranslation, "h"},
                               {8000, 8010, kNoTranslation, "h"}});

  RangeMap high_max_main;
  RangeMap high_max_other;
  ASSERT_TRUE(high_max_main.AddRangeWithTranslation(
      UINT64_MAX - 25, 25, "m", high_base, false, &high_max_other));
  AssertMapEquals(high_max_main,
                  {{UINT64_MAX - 25, UINT64_MAX - 20, kNoTranslation, "m"},
                   {UINT64_MAX - 20, UINT64_MAX, kNoTranslation, "m"}});
  AssertMapEquals(high_max_other, {{7005, 7010, kNoTranslation, "m"},
                                   {8000, 8020, kNoTranslation, "m"}});
}

TEST_F(RangeMapTest, UnknownTranslation) {
  map_.AddDualRange(20, 10, 120, "foo");
  CheckConsistency();
  AssertMainMapEquals({{20, 30, 120, "foo"}});

  map2_.AddRangeWithTranslation(25, kUnknownSize, "translate me", map_, false,
                                &map3_);
  CheckConsistency();
  AssertMapEquals(map2_, {{25, UINT64_MAX, kNoTranslation, "translate me"}});
  AssertMapEquals(map3_, {{125, UINT64_MAX, kNoTranslation, "translate me"}});

  map2_.AddRange(20, 10, "fallback");

  AssertRollupEquals({&map_, &map2_}, {
                                          {{"foo", "fallback"}, 20, 25},
                                          {{"foo", "translate me"}, 25, 30},
                                      });
}

TEST_F(RangeMapTest, TryGetSize) {
  map_.AddRange(100, 20, "exact");
  map_.AddRange(150, 30, "[__TEXT,__const]");
  map_.AddRange(200, kUnknownSize, "sparse_unknown");
  map_.AddRange(250, 10, "after_gap");
  map_.AddRange(300, kUnknownSize, "trailing_unknown");

  uint64_t size = 0;
  ASSERT_TRUE(map_.TryGetSize(100, &size));
  ASSERT_EQ(size, 20);
  ASSERT_FALSE(map_.TryGetSize(105, &size));
  ASSERT_FALSE(map_.TryGetSize(120, &size));

  // Fallback entries must not be returned as concrete symbol sizes.
  ASSERT_FALSE(map_.TryGetSize(150, &size));

  // Unknown-size entries must neither leak kUnknownSize nor fabricate a size
  // spanning an unmapped gap up to the next entry.
  ASSERT_FALSE(map_.TryGetSize(200, &size));
  ASSERT_FALSE(map_.TryGetSize(300, &size));

  ASSERT_TRUE(map_.TryGetSize(250, &size));
  ASSERT_EQ(size, 10);

  // Once a covering fallback range resolves an unknown-size entry, TryGetSize
  // returns the resolved concrete size while rejecting the fallback gap.
  map_.AddRange(190, 40, "[section_fallback]");
  ASSERT_FALSE(map_.TryGetSize(190, &size));
  ASSERT_TRUE(map_.TryGetSize(200, &size));
  ASSERT_EQ(size, 30);

  // When a covering range extends past a subsequent entry, the resolved size
  // is clamped at the next entry's start.
  map_.AddRange(400, kUnknownSize, "clamped_unknown");
  map_.AddRange(425, 15, "next_entry");
  ASSERT_FALSE(map_.TryGetSize(400, &size));
  map_.AddRange(400, 100, "[wide_fallback]");
  ASSERT_TRUE(map_.TryGetSize(400, &size));
  ASSERT_EQ(size, 25);
}

TEST_F(RangeMapTest, EntryDebugStringHexFormatting) {
  EXPECT_EQ(RangeMap::EntryDebugString(0, 0x1a, UINT64_MAX, "zero"),
            "[0, 1a] (size=1a): zero");
  EXPECT_EQ(RangeMap::EntryDebugString(0x100, kUnknownSize, 0x2b, "unk"),
            "[100, ?] (size=ffffffffffffffff): unk, other_start=2b");
}

TEST_F(RangeMapTest, CompressKeepsUnknownSizeEntries) {
  // Folding an unknown-size entry into its neighbour adds kUnknownSize to that
  // neighbour's size, which wraps it and drops the entry.
  map_.AddRange(0, 16, "foo");
  map_.AddRange(16, kUnknownSize, "foo");
  map_.Compress();
  CheckConsistency();
  AssertMapEquals(map_, {{0, 16, kNoTranslation, "foo"},
                         {16, UINT64_MAX, kNoTranslation, "foo"}});

  // A one-byte neighbour wraps all the way to a zero-size entry.
  map2_.AddRange(0, 1, "bar");
  map2_.AddRange(1, kUnknownSize, "bar");
  map2_.Compress();
  CheckConsistencyFor(map2_);
  AssertMapEquals(map2_, {{0, 1, kNoTranslation, "bar"},
                          {1, UINT64_MAX, kNoTranslation, "bar"}});

  // Adjacent entries with known sizes and the same label still compress.
  map3_.AddRange(0, 16, "baz");
  map3_.AddRange(16, 16, "baz");
  map3_.Compress();
  CheckConsistencyFor(map3_);
  AssertMapEquals(map3_, {{0, 32, kNoTranslation, "baz"}});
}

}  // namespace bloaty
