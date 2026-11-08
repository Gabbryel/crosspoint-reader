#include "BookPageIndex.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr const char* kTag = "BPI";
constexpr char kMagic[4] = {'B', 'P', 'I', '1'};
constexpr size_t kHeaderSize = 4 + 4 + 2;  // magic, signature, spine count
constexpr int kMaxSpines = 4096;           // sanity bound for a corrupt file

std::string indexPath(const std::string& cacheDir) { return cacheDir + "/pageindex.bin"; }

uint32_t rd32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}
uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
void wr32(uint8_t* p, uint32_t v) {
  p[0] = v & 0xFF;
  p[1] = (v >> 8) & 0xFF;
  p[2] = (v >> 16) & 0xFF;
  p[3] = (v >> 24) & 0xFF;
}
void wr16(uint8_t* p, uint16_t v) {
  p[0] = v & 0xFF;
  p[1] = (v >> 8) & 0xFF;
}
}  // namespace

void BookPageIndex::reset(int spineCount, uint32_t signature) {
  counts_.assign(spineCount > 0 ? static_cast<size_t>(spineCount) : 0, 0);
  signature_ = signature;
  dirty_ = false;
}

void BookPageIndex::load(const std::string& cacheDir, int spineCount, uint32_t signature) {
  reset(spineCount, signature);
  if (spineCount <= 0 || spineCount > kMaxSpines) return;

  HalFile f;
  if (!Storage.openFileForRead(kTag, indexPath(cacheDir), f)) return;

  uint8_t header[kHeaderSize];
  const int got = f.read(header, sizeof(header));
  if (got != static_cast<int>(sizeof(header)) || memcmp(header, kMagic, sizeof(kMagic)) != 0) {
    f.close();
    return;
  }
  const uint32_t fileSignature = rd32(header + 4);
  const uint16_t fileSpines = rd16(header + 8);
  if (fileSignature != signature || fileSpines != static_cast<uint16_t>(spineCount)) {
    // Different typography or a changed book: the stale table is useless, start
    // over (it is overwritten by the next save).
    f.close();
    return;
  }

  std::vector<uint8_t> raw(static_cast<size_t>(spineCount) * 2);
  const int body = f.read(raw.data(), raw.size());
  f.close();
  if (body != static_cast<int>(raw.size())) return;

  for (int i = 0; i < spineCount; i++) {
    const uint16_t v = rd16(raw.data() + static_cast<size_t>(i) * 2);
    // A "failed" mark is not persisted as permanent: a later firmware or a
    // freed-up heap may well build the section, so retry it on the next open.
    counts_[static_cast<size_t>(i)] = (v == kFailed) ? 0 : v;  // stored as pages + 1
  }
  LOG_DBG(kTag, "Loaded page index: %d spines, %d unknown", spineCount, unknownCount());
}

bool BookPageIndex::save(const std::string& cacheDir) {
  if (!dirty_ || counts_.empty()) return true;

  const std::string path = indexPath(cacheDir);
  const std::string tmpPath = path + ".tmp";
  std::vector<uint8_t> raw(kHeaderSize + counts_.size() * 2);
  memcpy(raw.data(), kMagic, sizeof(kMagic));
  wr32(raw.data() + 4, signature_);
  wr16(raw.data() + 8, static_cast<uint16_t>(counts_.size()));
  for (size_t i = 0; i < counts_.size(); i++) {
    wr16(raw.data() + kHeaderSize + i * 2, counts_[i]);
  }

  {
    HalFile f;
    if (!Storage.openFileForWrite(kTag, tmpPath, f)) {
      LOG_ERR(kTag, "Could not open %s for write", tmpPath.c_str());
      return false;
    }
    const size_t written = f.write(raw.data(), raw.size());
    f.flush();
    f.close();
    if (written != raw.size()) {
      LOG_ERR(kTag, "Short write to %s (%u/%u)", tmpPath.c_str(), static_cast<unsigned>(written),
              static_cast<unsigned>(raw.size()));
      Storage.remove(tmpPath.c_str());
      return false;
    }
  }
  // SdFat's rename does not overwrite: drop the old table first (a cut in between reads as
  // "no table yet", never as a wrong one), as ProgressFile::writeAtomic does.
  Storage.remove(path.c_str());
  if (!Storage.rename(tmpPath.c_str(), path.c_str())) {
    LOG_ERR(kTag, "Could not rename %s into place", tmpPath.c_str());
    return false;
  }
  dirty_ = false;
  return true;
}

void BookPageIndex::set(int spine, uint16_t pages) {
  if (spine < 0 || spine >= spineCount()) return;
  // Stored as pages + 1 (see the class comment); kFailed passes through as-is.
  const uint16_t stored = pages == kFailed ? kFailed : static_cast<uint16_t>(std::min(pages, kMaxPages) + 1);
  if (counts_[static_cast<size_t>(spine)] == stored) return;
  counts_[static_cast<size_t>(spine)] = stored;
  dirty_ = true;
}

bool BookPageIndex::known(int spine) const {
  if (spine < 0 || spine >= spineCount()) return false;
  const uint16_t v = counts_[static_cast<size_t>(spine)];
  return v != 0 && v != kFailed;
}

bool BookPageIndex::failed(int spine) const {
  if (spine < 0 || spine >= spineCount()) return false;
  return counts_[static_cast<size_t>(spine)] == kFailed;
}

uint16_t BookPageIndex::count(int spine) const {
  return known(spine) ? static_cast<uint16_t>(counts_[static_cast<size_t>(spine)] - 1) : 0;
}

bool BookPageIndex::complete() const {
  if (counts_.empty()) return false;
  for (size_t i = 0; i < counts_.size(); i++) {
    if (!known(static_cast<int>(i))) return false;
  }
  return true;
}

int BookPageIndex::nextUnknown(int from) const {
  const int n = spineCount();
  if (n == 0) return -1;
  if (from < 0 || from >= n) from = 0;
  for (int k = 0; k < n; k++) {
    const int i = (from + k) % n;
    if (counts_[static_cast<size_t>(i)] == 0) return i;
  }
  return -1;
}

uint32_t BookPageIndex::knownPagesBefore(int spine) const {
  const int end = std::min(spine, spineCount());
  uint32_t sum = 0;
  for (int i = 0; i < end; i++) sum += count(i);
  return sum;
}

uint32_t BookPageIndex::knownTotal() const { return knownPagesBefore(spineCount()); }

int BookPageIndex::unknownBefore(int spine) const {
  const int end = std::min(spine, spineCount());
  int n = 0;
  for (int i = 0; i < end; i++) {
    if (!known(i)) n++;
  }
  return n;
}

int BookPageIndex::unknownCount() const { return unknownBefore(spineCount()); }

BookPageIndex::Position BookPageIndex::locate(const std::vector<uint32_t>& spineBytes, const int currentSpine,
                                              const int currentPage, const uint32_t currentPagesIn,
                                              const bool currentExact) const {
  Position out;
  const int spines = spineCount();
  if (currentSpine < 0 || currentSpine >= spines || spineBytes.size() != counts_.size() || currentPage < 0) {
    return out;
  }

  const bool currentKnown = currentExact || known(currentSpine);
  const uint32_t currentPages = currentExact          ? currentPagesIn
                                : known(currentSpine) ? count(currentSpine)
                                                      : currentPagesIn;

  // Pages per content byte over the chapters counted so far (the current one included).
  uint64_t sampledPages = currentPages;
  uint64_t sampledBytes = spineBytes[static_cast<size_t>(currentSpine)];
  for (int i = 0; i < spines; i++) {
    if (i != currentSpine && known(i)) {
      sampledPages += count(i);
      sampledBytes += spineBytes[static_cast<size_t>(i)];
    }
  }
  const float pagesPerByte =
      sampledBytes > 0 ? static_cast<float>(sampledPages) / static_cast<float>(sampledBytes) : 0.0f;

  uint32_t before = 0;
  uint32_t after = 0;
  bool estimated = !currentKnown;
  for (int i = 0; i < spines; i++) {
    if (i == currentSpine) continue;
    uint32_t pages;
    if (known(i)) {
      pages = count(i);
    } else {
      pages = static_cast<uint32_t>(std::ceil(static_cast<float>(spineBytes[static_cast<size_t>(i)]) * pagesPerByte));
      estimated = true;
    }
    (i < currentSpine ? before : after) += pages;
  }

  out.current = static_cast<int>(before) + currentPage + 1;
  out.total = std::max(out.current, static_cast<int>(before + currentPages + after));
  out.estimated = estimated;
  return out;
}
