#include "ReaderFontSizes.h"

#include <algorithm>
#include <cstdio>
#include <iterator>

std::vector<uint8_t> readerFontPointSizes(const SdCardFontRegistry* registry, const char* sdFamilyName) {
  if (registry && sdFamilyName && sdFamilyName[0] != '\0') {
    if (const auto* family = registry->findFamily(sdFamilyName)) {
      if (family->vector) {
        return {std::begin(VECTOR_READER_POINT_SIZES), std::end(VECTOR_READER_POINT_SIZES)};
      }
      auto sizes = family->availableSizes();
      if (!sizes.empty()) return sizes;
    }
  }
  return {std::begin(BUILTIN_READER_POINT_SIZES), std::end(BUILTIN_READER_POINT_SIZES)};
}

std::vector<uint8_t> readerFontHalfPointSizes(const SdCardFontRegistry* registry, const char* sdFamilyName) {
  if (registry && sdFamilyName && sdFamilyName[0] != '\0') {
    if (const auto* family = registry->findFamily(sdFamilyName)) {
      if (family->vector) {
        std::vector<uint8_t> half;
        const uint8_t lo = VECTOR_READER_POINT_SIZES[0];
        const uint8_t hi = VECTOR_READER_POINT_SIZES[std::size(VECTOR_READER_POINT_SIZES) - 1];
        half.reserve((hi - lo) * 2 + 1);
        for (uint8_t h = lo * 2; h <= hi * 2; ++h) half.push_back(h);
        return half;
      }
    }
  }
  const std::vector<uint8_t> points = readerFontPointSizes(registry, sdFamilyName);
  std::vector<uint8_t> half(points.size());
  std::transform(points.begin(), points.end(), half.begin(),
                 [](const uint8_t pt) { return static_cast<uint8_t>(pt * 2); });
  return half;
}

void formatHalfPointSize(char* buf, const size_t bufSize, const uint8_t halfPts) {
  if (halfPts & 1) {
    snprintf(buf, bufSize, "%u.5 pt", static_cast<unsigned>(halfPts / 2));
  } else {
    snprintf(buf, bufSize, "%u pt", static_cast<unsigned>(halfPts / 2));
  }
}

uint8_t snapToNearestPointSize(const uint8_t* sizes, const size_t count, const uint8_t pt) {
  if (!sizes || count == 0) return pt;

  uint8_t best = sizes[0];
  uint8_t bestDelta = best > pt ? best - pt : pt - best;
  for (size_t i = 1; i < count; i++) {
    const uint8_t delta = sizes[i] > pt ? sizes[i] - pt : pt - sizes[i];
    // Strictly-less keeps the smaller size on a tie, since `sizes` is ascending.
    if (delta < bestDelta) {
      best = sizes[i];
      bestDelta = delta;
    }
  }
  return best;
}
