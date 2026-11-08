#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Per-book table of laid-out page counts, one entry per spine item, for the
// typography the book is currently rendered with. Sections are paginated lazily,
// so the whole-book "page X of Y" is only exact once every spine item has been
// built at the active ReaderRenderSpec; EpubReaderActivity fills the gaps in the
// background (see EpubReaderActivity::pageIndexTick) and this table remembers the results in
// <book cache>/pageindex.bin so the next open starts exact.
//
// Entries are stored as pages + 1 so an empty chapter (0 pages) is still a
// known value: 0 means "not known yet", kFailed marks a spine that could not be
// built so the indexer skips it instead of retrying forever (it still counts as
// unknown for completeness, so the display keeps its ~ marker; the mark is not
// persisted, so the next open retries it once).
class BookPageIndex {
 public:
  static constexpr uint16_t kFailed = 0xFFFF;
  static constexpr uint16_t kMaxPages = 0xFFFD;  // largest storable count (kFailed - 2)

  // Forget everything and size for `spineCount` items under `signature`
  // (readerRenderSpecSignature of the active spec).
  void reset(int spineCount, uint32_t signature);
  // Read pageindex.bin from `cacheDir`. On a missing file, a different signature
  // or a different spine count the table is reset (and the stale file ignored).
  void load(const std::string& cacheDir, int spineCount, uint32_t signature);
  // Write the table when something changed since the last save/load. Goes through a
  // temporary file and a rename, so a power cut never leaves a torn table behind.
  bool save(const std::string& cacheDir);
  bool dirty() const { return dirty_; }

  uint32_t signature() const { return signature_; }
  int spineCount() const { return static_cast<int>(counts_.size()); }

  void set(int spine, uint16_t pages);
  void markFailed(int spine) { set(spine, kFailed); }
  bool known(int spine) const;
  bool failed(int spine) const;
  // Pages of `spine` when known, else 0.
  uint16_t count(int spine) const;

  // Every spine known (failed ones excluded, so a failed build never reads as exact).
  bool complete() const;
  // Next spine >= `from` (wrapping) that is neither known nor failed; -1 when none.
  int nextUnknown(int from) const;
  // Sum of known pages of spines [0, spine); unknown ones contribute nothing.
  uint32_t knownPagesBefore(int spine) const;
  // Sum of all known pages.
  uint32_t knownTotal() const;
  // Spines strictly before `spine` that are unknown (for the estimate marker).
  int unknownBefore(int spine) const;
  int unknownCount() const;

  // Where the reader is in the whole book. `spineBytes` holds each spine's content size (it
  // must have spineCount() entries); the current chapter's figures come from the open Section,
  // which may know more than the table (currentExact: its layout is final). Chapters not
  // counted yet are extrapolated from the pages-per-byte of the ones that are, rounded up so
  // any chapter with content takes at least one page; `estimated` says whether that happened.
  struct Position {
    int current = -1;  // 1-based page in the whole book; -1 when unknown
    int total = -1;
    bool estimated = true;
  };
  Position locate(const std::vector<uint32_t>& spineBytes, int currentSpine, int currentPage, uint32_t currentPages,
                  bool currentExact) const;

 private:
  std::vector<uint16_t> counts_;
  uint32_t signature_ = 0;
  bool dirty_ = false;
};
