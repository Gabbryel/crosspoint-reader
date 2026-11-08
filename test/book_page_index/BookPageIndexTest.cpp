#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "BookPageIndex.h"
#include "HalStorage.h"

namespace {

constexpr const char* kCache = "/.crosspoint/epub_1";
constexpr uint32_t kSig = 0xC0FFEE01;

class BookPageIndexTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fake::reset();
    Storage.mkdir("/.crosspoint");
    Storage.mkdir(kCache);
  }
};

TEST_F(BookPageIndexTest, StartsUnknownAndCountsEmptyChaptersAsKnown) {
  BookPageIndex index;
  index.reset(4, kSig);
  EXPECT_FALSE(index.complete());
  EXPECT_EQ(index.unknownCount(), 4);
  EXPECT_FALSE(index.dirty());

  index.set(0, 12);
  index.set(1, 0);  // an empty chapter is a real, known count
  EXPECT_TRUE(index.known(1));
  EXPECT_EQ(index.count(1), 0);
  EXPECT_EQ(index.count(0), 12);
  EXPECT_TRUE(index.dirty());
  EXPECT_EQ(index.unknownCount(), 2);
  EXPECT_EQ(index.knownPagesBefore(2), 12u);

  index.set(2, 30);
  index.set(3, 7);
  EXPECT_TRUE(index.complete());
  EXPECT_EQ(index.knownTotal(), 49u);
}

TEST_F(BookPageIndexTest, FailedSpinesAreSkippedButKeepTheBookIncomplete) {
  BookPageIndex index;
  index.reset(3, kSig);
  index.set(0, 5);
  index.markFailed(1);
  EXPECT_TRUE(index.failed(1));
  EXPECT_FALSE(index.known(1));
  EXPECT_EQ(index.nextUnknown(0), 2);
  EXPECT_EQ(index.nextUnknown(2), 2);
  index.set(2, 9);
  EXPECT_EQ(index.nextUnknown(0), -1);
  EXPECT_FALSE(index.complete());
}

TEST_F(BookPageIndexTest, NextUnknownWrapsAround) {
  BookPageIndex index;
  index.reset(5, kSig);
  index.set(3, 1);
  index.set(4, 1);
  EXPECT_EQ(index.nextUnknown(3), 0);
  EXPECT_EQ(index.nextUnknown(1), 1);
  EXPECT_EQ(index.nextUnknown(99), 0);  // out of range starts at the front
}

TEST_F(BookPageIndexTest, SaveAndLoadRoundTripForTheSameLayout) {
  BookPageIndex index;
  index.reset(3, kSig);
  index.set(0, 10);
  index.set(2, 0);
  ASSERT_TRUE(index.save(kCache));
  EXPECT_FALSE(index.dirty());
  EXPECT_TRUE(Storage.exists("/.crosspoint/epub_1/pageindex.bin"));
  EXPECT_FALSE(Storage.exists("/.crosspoint/epub_1/pageindex.bin.tmp"));

  BookPageIndex reloaded;
  reloaded.load(kCache, 3, kSig);
  EXPECT_EQ(reloaded.count(0), 10);
  EXPECT_FALSE(reloaded.known(1));
  EXPECT_TRUE(reloaded.known(2));
  EXPECT_EQ(reloaded.count(2), 0);
  EXPECT_FALSE(reloaded.dirty());
}

TEST_F(BookPageIndexTest, AnotherLayoutOrSpineCountStartsOver) {
  BookPageIndex index;
  index.reset(3, kSig);
  index.set(0, 10);
  ASSERT_TRUE(index.save(kCache));

  BookPageIndex otherLayout;
  otherLayout.load(kCache, 3, kSig + 1);
  EXPECT_EQ(otherLayout.unknownCount(), 3);
  EXPECT_EQ(otherLayout.signature(), kSig + 1);

  BookPageIndex otherBook;
  otherBook.load(kCache, 4, kSig);
  EXPECT_EQ(otherBook.unknownCount(), 4);
}

TEST_F(BookPageIndexTest, FailedMarksAreRetriedOnTheNextOpen) {
  BookPageIndex index;
  index.reset(2, kSig);
  index.set(0, 3);
  index.markFailed(1);
  ASSERT_TRUE(index.save(kCache));

  BookPageIndex reloaded;
  reloaded.load(kCache, 2, kSig);
  EXPECT_FALSE(reloaded.failed(1));
  EXPECT_EQ(reloaded.nextUnknown(0), 1);
}

TEST_F(BookPageIndexTest, TruncatedOrForeignFilesAreIgnored) {
  fake::add("/.crosspoint/epub_1/pageindex.bin", "BPI1");  // header cut short
  BookPageIndex index;
  index.load(kCache, 2, kSig);
  EXPECT_EQ(index.unknownCount(), 2);

  fake::add("/.crosspoint/epub_1/pageindex.bin", std::string("XXXX\x01\xEE\xFF\xC0\x02\x00\x02\x00\x02\x00", 14));
  index.load(kCache, 2, kSig);
  EXPECT_EQ(index.unknownCount(), 2);
}

TEST_F(BookPageIndexTest, ShortWriteKeepsTheOldTable) {
  BookPageIndex index;
  index.reset(2, kSig);
  index.set(0, 4);
  ASSERT_TRUE(index.save(kCache));

  index.set(1, 8);
  fake::shortWrite = 0;
  EXPECT_FALSE(index.save(kCache));
  EXPECT_TRUE(index.dirty());  // retried on the next save

  BookPageIndex reloaded;
  reloaded.load(kCache, 2, kSig);
  EXPECT_EQ(reloaded.count(0), 4);
  EXPECT_FALSE(reloaded.known(1));
}

TEST_F(BookPageIndexTest, LocateIsExactOnceEveryChapterIsCounted) {
  BookPageIndex index;
  index.reset(4, kSig);
  index.set(0, 1);  // cover
  index.set(1, 20);
  index.set(2, 35);  // current chapter
  index.set(3, 44);
  const std::vector<uint32_t> bytes = {300, 40000, 70000, 88000};

  // Page 5 (0-based 4) of chapter 2: 1 + 20 pages before it.
  const auto pos = index.locate(bytes, 2, 4, 35, true);
  EXPECT_FALSE(pos.estimated);
  EXPECT_EQ(pos.current, 1 + 20 + 5);
  EXPECT_EQ(pos.total, 100);

  const auto first = index.locate(bytes, 0, 0, 1, true);
  EXPECT_EQ(first.current, 1);
  const auto last = index.locate(bytes, 3, 43, 44, true);
  EXPECT_EQ(last.current, 100);
  EXPECT_EQ(last.total, 100);
}

TEST_F(BookPageIndexTest, LocateExtrapolatesUncountedChaptersAndSaysSo) {
  BookPageIndex index;
  index.reset(3, kSig);
  const std::vector<uint32_t> bytes = {10000, 20000, 501};

  // Only the open chapter (exact, 10 pages for 20000 bytes) is known: 0.0005 pages/byte.
  const auto pos = index.locate(bytes, 1, 0, 10, true);
  EXPECT_TRUE(pos.estimated);
  EXPECT_EQ(pos.current, 5 + 1);     // 10000 bytes -> 5 pages before
  EXPECT_EQ(pos.total, 5 + 10 + 1);  // a 501-byte chapter still takes a page

  // Counting the others removes the estimate.
  index.set(0, 6);
  index.set(2, 1);
  const auto exact = index.locate(bytes, 1, 0, 10, true);
  EXPECT_FALSE(exact.estimated);
  EXPECT_EQ(exact.current, 7);
  EXPECT_EQ(exact.total, 17);
}

TEST_F(BookPageIndexTest, LocatePrefersTheTableForAChapterStillBuilding) {
  BookPageIndex index;
  index.reset(2, kSig);
  index.set(0, 12);
  index.set(1, 30);
  const std::vector<uint32_t> bytes = {1000, 1000};

  // The open chapter is a partial (estimate 25), but the table counted it before: exact.
  const auto pos = index.locate(bytes, 1, 2, 25, false);
  EXPECT_FALSE(pos.estimated);
  EXPECT_EQ(pos.current, 15);
  EXPECT_EQ(pos.total, 42);

  // Not in the table either: the section's estimate is used and flagged.
  BookPageIndex fresh;
  fresh.reset(2, kSig);
  fresh.set(0, 12);
  const auto est = fresh.locate(bytes, 1, 2, 25, false);
  EXPECT_TRUE(est.estimated);
  EXPECT_EQ(est.total, 37);
}

TEST_F(BookPageIndexTest, LocateNeverReportsAPagePastTheTotal) {
  BookPageIndex index;
  index.reset(1, kSig);
  const std::vector<uint32_t> bytes = {1000};
  const auto pos = index.locate(bytes, 0, 9, 4, false);  // estimate lags behind the build
  EXPECT_EQ(pos.current, 10);
  EXPECT_EQ(pos.total, 10);
}

TEST_F(BookPageIndexTest, LocateRejectsMismatchedInput) {
  BookPageIndex index;
  index.reset(2, kSig);
  EXPECT_EQ(index.locate({1, 2, 3}, 0, 0, 1, true).total, -1);
  EXPECT_EQ(index.locate({1, 2}, 2, 0, 1, true).total, -1);
  EXPECT_EQ(index.locate({1, 2}, 0, -1, 1, true).total, -1);
}

}  // namespace
