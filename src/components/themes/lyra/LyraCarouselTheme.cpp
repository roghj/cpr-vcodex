#include "LyraCarouselTheme.h"

#include <Bitmap.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "FavoritesStore.h"
#include "ReadingStatsStore.h"
#include "RecentBooksStore.h"
#include "components/UITheme.h"
#include "components/icons/book.h"
#include "components/icons/book24.h"
#include "components/icons/cover.h"
#include "components/icons/file24.h"
#include "components/icons/folder.h"
#include "components/icons/folder24.h"
#include "components/icons/heart.h"
#include "components/icons/heart24.h"
#include "components/icons/hotspot.h"
#include "components/icons/image24.h"
#include "components/icons/library.h"
#include "components/icons/recent.h"
#include "components/icons/settings.h"
#include "components/icons/settings2.h"
#include "components/icons/text24.h"
#include "components/icons/transfer.h"
#include "components/icons/trophy.h"
#include "components/icons/trophy24.h"
#include "components/icons/wifi.h"
#include "fontIds.h"

namespace {
constexpr int kOverlap = 60;
constexpr int kCoverTopPad = 10;
constexpr int kTitleFontId = UI_12_FONT_ID;
constexpr int kDotSize = 8;
constexpr int kDotGap = 6;
constexpr int kCornerRadius = 6;
constexpr int kThinOutlineW = 1;
constexpr int kSelectionLineW = 3;
constexpr int kCenterOutlineW = 4;
constexpr int kProgressBadgePadX = 8;
constexpr int kProgressBadgePadY = 4;
constexpr int kProgressBadgeInset = 8;
constexpr int kProgressBadgeRadius = 4;
constexpr int kHighlightPad = 12;

int lastCarouselSelectorIndex = -1;

const uint8_t* iconForName(UIIcon icon, int size) {
  if (size == 24) {
    switch (icon) {
      case UIIcon::Folder:
        return Folder24Icon;
      case UIIcon::Text:
        return Text24Icon;
      case UIIcon::Image:
        return Image24Icon;
      case UIIcon::Book:
        return Book24Icon;
      case UIIcon::File:
        return File24Icon;
      case UIIcon::Trophy:
        return Trophy24Icon;
      case UIIcon::Heart:
        return Heart24Icon;
      default:
        return nullptr;
    }
  }

  if (size == 32) {
    switch (icon) {
      case UIIcon::Folder:
        return FolderIcon;
      case UIIcon::Book:
        return BookIcon;
      case UIIcon::Recent:
        return RecentIcon;
      case UIIcon::Settings:
        return Settings2Icon;
      case UIIcon::Apps:
        return SettingsIcon;
      case UIIcon::Transfer:
        return TransferIcon;
      case UIIcon::Library:
        return LibraryIcon;
      case UIIcon::Trophy:
        return TrophyIcon;
      case UIIcon::Wifi:
        return WifiIcon;
      case UIIcon::Hotspot:
        return HotspotIcon;
      case UIIcon::Heart:
        return HeartIcon;
      default:
        return nullptr;
    }
  }

  return nullptr;
}

void drawCarouselPlaceholder(GfxRenderer& renderer, int x, int y, int maxW, int maxH) {
  renderer.drawRoundedRect(x, y, maxW, maxH, 1, kCornerRadius, true);
  renderer.fillRoundedRect(x, y + maxH / 3, maxW, 2 * maxH / 3, kCornerRadius, false, false, true, true, Color::Black);
  renderer.drawIcon(CoverIcon, x + maxW / 2 - 16, y + 8, 32, 32);
}

uint8_t getProgressPercentFor(const std::string& bookId, const std::string& path) {
  const ReadingBookStats* stats = nullptr;
  if (!bookId.empty()) {
    stats = READING_STATS.findBook(bookId);
  }
  if (stats == nullptr) {
    stats = READING_STATS.findBook(path);
  }
  if (stats == nullptr) {
    return 0;
  }
  return std::min<uint8_t>(stats->lastProgressPercent, 100);
}

uint8_t getBookProgressPercent(const RecentBook& recentBook) {
  return getProgressPercentFor(recentBook.bookId, recentBook.path);
}

void drawProgressBadge(GfxRenderer& renderer, const RecentBook& book, const int coverX, const int coverY,
                       const int coverW, const int coverH) {
  const std::string progressText = std::to_string(getBookProgressPercent(book)) + "%";
  const int textW = renderer.getTextWidth(SMALL_FONT_ID, progressText.c_str(), EpdFontFamily::BOLD);
  const int textH = renderer.getLineHeight(SMALL_FONT_ID);
  const int badgeW = textW + 2 * kProgressBadgePadX;
  const int badgeH = textH + 2 * kProgressBadgePadY;
  const int badgeX = coverX + coverW - badgeW - kProgressBadgeInset;
  const int badgeY = coverY + coverH - badgeH - kProgressBadgeInset;

  renderer.fillRoundedRect(badgeX, badgeY, badgeW, badgeH, kProgressBadgeRadius, Color::Black);
  renderer.drawText(SMALL_FONT_ID, badgeX + kProgressBadgePadX, badgeY + kProgressBadgePadY - 1, progressText.c_str(),
                    false, EpdFontFamily::BOLD);
}

// Cover tiles: the framebuffer bytes of a cover already drawn at one carousel
// slot (center, left or right), stored next to the book's thumbnail. When the
// recent-books order changes (opening a side book moves it to the front),
// every carousel frame around it must be rebuilt; pasting tiles avoids
// decoding and dithering three thumbnail BMPs per frame, which is what made
// Home stall after returning from a side book.
constexpr uint32_t kTileMagic = 0x3154434C;  // "LCT1"

struct CoverTileHeader {
  uint32_t magic;
  uint32_t sourceBytes;  // size of the thumbnail the tile was drawn from
};

std::string coverTilePath(const GfxRenderer& renderer, const std::string& coverBmpPath, const int x, const int y,
                          const int w, const int h, const char* kind = "") {
  const size_t slash = coverBmpPath.rfind('/');
  if (slash == std::string::npos) return {};
  char name[96];
  std::snprintf(name, sizeof(name), "/carousel_tile%s_%d_%d_%dx%d_o%d%s.bin", kind, x, y, w, h,
                static_cast<int>(renderer.getOrientation()), renderer.isDarkMode() ? "d" : "");
  return coverBmpPath.substr(0, slash) + name;
}

bool loadCoverTile(const GfxRenderer& renderer, const std::string& tilePath, const uint32_t sourceBytes, const int x,
                   const int y, const int w, const int h) {
  if (tilePath.empty() || !Storage.exists(tilePath.c_str())) return false;
  HalFile file;
  if (!Storage.openFileForRead("HOME", tilePath, file)) return false;
  CoverTileHeader header{};
  const size_t expected = renderer.getRegionByteSize(x, y, w, h);
  bool ok = expected > 0 && file.size() == sizeof(header) + expected &&
            file.read(&header, sizeof(header)) == static_cast<int>(sizeof(header)) && header.magic == kTileMagic &&
            header.sourceBytes == sourceBytes;
  if (ok) {
    ok = renderer.readRegionRows(x, y, w, h, [&file](uint8_t* row, const size_t rowBytes) {
      return file.read(row, rowBytes) == static_cast<int>(rowBytes);
    });
    if (!ok) {
      // A partial paste leaves mixed bytes; clear the slot before the caller redraws it.
      renderer.fillRect(x, y, w, h, false);
    }
  }
  file.close();
  if (!ok) Storage.remove(tilePath.c_str());
  return ok;
}

void saveCoverTile(const GfxRenderer& renderer, const std::string& tilePath, const uint32_t sourceBytes, const int x,
                   const int y, const int w, const int h) {
  if (tilePath.empty()) return;
  HalFile file;
  if (!Storage.openFileForWrite("HOME", tilePath, file)) return;
  const CoverTileHeader header{kTileMagic, sourceBytes};
  bool ok = file.write(&header, sizeof(header)) == sizeof(header);
  if (ok) {
    ok = renderer.writeRegionRows(x, y, w, h, [&file](const uint8_t* row, const size_t rowBytes) {
      return file.write(row, rowBytes) == rowBytes;
    });
  }
  file.close();
  if (!ok) Storage.remove(tilePath.c_str());
}

// ---- Showcase ("Lyra Vitrine") -------------------------------------------
constexpr int kShowcaseTitleTopPad = 4;
constexpr int kShowcaseCoverGap = 8;  // author line -> centre cover
constexpr int kShowcaseSideGap = 6;   // centre cover <-> inner side cover
constexpr int kShowcaseInnerW = 62;   // angled cover widths (inner, outer)
constexpr int kShowcaseOuterW = 50;
constexpr int kShowcaseSideStep = 4;      // gap between inner and outer cover
constexpr int kShowcaseInnerInsetY = 18;  // side covers sit inside the centre cover's height
constexpr int kShowcaseOuterInsetY = 30;
constexpr int kShowcaseFarEdgePercent = 88;  // far edge height vs near edge (perspective)
constexpr int kShowcaseSectionGap = 6;       // progress row -> "Favorites"
constexpr int kShowcaseFavW = 130;
constexpr int kShowcaseFavH = 196;
constexpr int kShowcaseFavGap = 14;
constexpr int kProgressFontId = UI_10_FONT_ID;  // bold "47%" next to the bar
constexpr int kShowcaseProgressGap = 6;         // cover bottom -> progress row
constexpr int kShowcaseProgressTextGap = 8;     // bar -> percentage text
constexpr int kShowcaseProgressH = 10;
constexpr int kShowcaseFavProgressH = 8;

int favoriteFocus = -1;  // favourite under the selector (Showcase), -1 = none
constexpr int kShowcaseMaxAngledW = 96;

struct ShowcaseLayout {
  int titleY;
  int authorY;
  int coverX;
  int coverY;
  int progressY;
  int labelY;
  int favY;
};

ShowcaseLayout showcaseLayout(const GfxRenderer& renderer, const int rectY) {
  ShowcaseLayout l{};
  const int lineH = renderer.getLineHeight(kTitleFontId);
  l.titleY = rectY + kShowcaseTitleTopPad;
  l.authorY = l.titleY + lineH + 2;
  l.coverX = (renderer.getScreenWidth() - LyraCarouselTheme::kShowcaseCoverW) / 2;
  l.coverY = l.authorY + lineH + kShowcaseCoverGap;
  l.progressY = l.coverY + LyraCarouselTheme::kShowcaseCoverH + kShowcaseProgressGap;
  l.labelY = l.progressY + renderer.getLineHeight(kProgressFontId) + kShowcaseSectionGap;
  l.favY = l.labelY + lineH + 4;
  return l;
}

// Thumbnail to draw for a book: the Vitrine size, then the classic carousel
// size, then the legacy height-only thumb. Empty when none exists.
std::string findCarouselThumb(const std::string& coverBmpPath) {
  if (coverBmpPath.empty()) return {};
  const std::string candidates[] = {
      UITheme::getCoverThumbPath(coverBmpPath, LyraCarouselTheme::kShowcaseCoverW, LyraCarouselTheme::kShowcaseCoverH),
      UITheme::getCoverThumbPath(coverBmpPath, LyraCarouselTheme::kCenterCoverW, LyraCarouselTheme::kCenterCoverH),
      UITheme::getCoverThumbPath(coverBmpPath, LyraCarouselMetrics::values.homeCoverHeight)};
  for (const auto& path : candidates) {
    if (Storage.exists(path.c_str())) return path;
  }
  return {};
}

// Draws a BMP into columns [x, x + w): column c spans colH[c] pixels from
// colTop[c]. Each output pixel averages the source pixels that land on it and
// is re-dithered with a 4x4 Bayer matrix, so shrinking an already-dithered
// thumbnail keeps its shapes instead of turning into noise (nearest-neighbour
// sampling of a dithered image aliases badly). The source is cropped to
// [srcX0, srcX0 + srcCW) x [srcY0, srcY0 + srcCH). Streams one BMP row at a
// time; the only buffers are one source row and three ints per column.
bool drawResampledBitmap(GfxRenderer& renderer, const Bitmap& bitmap, const int x, const int w, const int* colTop,
                         const int* colH, const int srcX0, const int srcCW, const int srcY0, const int srcCH) {
  static constexpr uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  const int srcW = bitmap.getWidth();
  const int srcH = bitmap.getHeight();
  if (w <= 0 || srcCW <= 0 || srcCH <= 0) return false;
  const int outputRowSize = (srcW + 3) / 4;
  const size_t rowBytesSize = static_cast<size_t>(bitmap.getRowBytes());
  std::unique_ptr<uint8_t[]> rowScratch(new (std::nothrow) uint8_t[outputRowSize + rowBytesSize]);
  std::unique_ptr<int32_t[]> colScratch(new (std::nothrow) int32_t[static_cast<size_t>(w) * 3]);
  if (!rowScratch || !colScratch) return false;
  uint8_t* outputRow = rowScratch.get();
  uint8_t* rowBytes = rowScratch.get() + outputRowSize;
  int32_t* sum = colScratch.get();
  int32_t* count = sum + w;
  int32_t* curY = count + w;
  for (int c = 0; c < w; ++c) {
    sum[c] = 0;
    count[c] = 0;
    curY[c] = INT32_MIN;
  }

  // Plot one averaged pixel; mild contrast stretch so covers don't wash out.
  const auto plot = [&renderer](const int px, const int py, const int32_t darkSum, const int32_t n) {
    int32_t dark = darkSum * 1000 / (3 * n);  // 0 = white .. 1000 = black
    dark = std::clamp<int32_t>((dark - 80) * 1000 / 840, 0, 1000);
    const bool black = dark * 32 > (2 * kBayer[py & 3][px & 3] + 1) * 1000;
    renderer.drawPixel(px, py, black);
  };
  const auto flush = [&](const int c, const int nextY) {
    if (count[c] == 0) return;
    const int px = x + c;
    plot(px, curY[c], sum[c], count[c]);
    // Upscaling leaves rows between source rows; repeat the value there.
    if (nextY != INT32_MIN) {
      const int step = nextY > curY[c] ? 1 : -1;
      for (int fy = curY[c] + step; fy != nextY; fy += step) plot(px, fy, sum[c], count[c]);
    }
    sum[c] = 0;
    count[c] = 0;
  };

  for (int row = 0; row < srcH; ++row) {
    if (bitmap.readNextRow(outputRow, rowBytes) != BmpReaderError::Ok) return false;
    const int srcY = (bitmap.isTopDown() ? row : srcH - 1 - row) - srcY0;
    if (srcY < 0 || srcY >= srcCH) continue;
    for (int c = 0; c < w; ++c) {
      const int outY = colTop[c] + srcY * colH[c] / srcCH;
      if (outY != curY[c]) {
        flush(c, outY);
        curY[c] = outY;
      }
      const int sx0 = srcX0 + c * srcCW / w;
      const int sx1 = std::max(sx0 + 1, srcX0 + (c + 1) * srcCW / w);
      for (int sx = sx0; sx < sx1 && sx < srcW; ++sx) {
        const uint8_t val = (outputRow[sx / 4] >> (6 - ((sx * 2) % 8))) & 0x3;
        sum[c] += 3 - val;
        ++count[c];
      }
    }
  }
  for (int c = 0; c < w; ++c) flush(c, INT32_MIN);
  return true;
}

// Crop of the source that fills a w x h tile (centred, aspect kept).
void cropToFill(const Bitmap& bitmap, const int w, const int h, int& x0, int& cw, int& y0, int& ch) {
  const int srcW = bitmap.getWidth();
  const int srcH = bitmap.getHeight();
  x0 = 0;
  y0 = 0;
  cw = srcW;
  ch = srcH;
  if (static_cast<int64_t>(srcW) * h > static_cast<int64_t>(srcH) * w) {
    cw = std::max(1, static_cast<int>(static_cast<int64_t>(srcH) * w / h));
    x0 = (srcW - cw) / 2;
  } else {
    ch = std::max(1, static_cast<int>(static_cast<int64_t>(srcW) * h / w));
    y0 = (srcH - ch) / 2;
  }
}

// Flat cover (centre and favourites). A thumbnail of exactly the tile size is
// drawn as is; any other size is resampled (see drawResampledBitmap).
bool drawFlatCover(GfxRenderer& renderer, const std::string& coverBmpPath, const int x, const int y, const int w,
                   const int h) {
  const std::string thumbPath = findCarouselThumb(coverBmpPath);
  if (thumbPath.empty()) return false;
  HalFile file;
  if (!Storage.openFileForRead("HOME", thumbPath, file)) return false;
  bool drawn = false;
  const uint32_t sourceBytes = static_cast<uint32_t>(file.size());
  const std::string tilePath = coverTilePath(renderer, coverBmpPath, x, y, w, h, "_v2");
  if (sourceBytes > 0 && loadCoverTile(renderer, tilePath, sourceBytes, x, y, w, h)) {
    drawn = true;
  } else {
    Bitmap bitmap(file);
    if (bitmap.parseHeaders() == BmpReaderError::Ok && bitmap.getWidth() > 0 && bitmap.getHeight() > 0) {
      renderer.fillRect(x, y, w, h, false);
      if (bitmap.getWidth() == w && bitmap.getHeight() == h) {
        drawn = renderer.drawBitmap(bitmap, x, y, w, h, 0.0f, 0.0f);
      } else {
        std::unique_ptr<int[]> cols(new (std::nothrow) int[static_cast<size_t>(w) * 2]);
        if (cols) {
          for (int c = 0; c < w; ++c) {
            cols[c] = y;
            cols[w + c] = h;
          }
          int x0, cw, y0, ch;
          cropToFill(bitmap, w, h, x0, cw, y0, ch);
          drawn = drawResampledBitmap(renderer, bitmap, x, w, cols.get(), cols.get() + w, x0, cw, y0, ch);
        }
      }
      if (drawn) {
        renderer.maskRoundedRectOutsideCorners(x, y, w, h, kCornerRadius, Color::White);
        if (sourceBytes > 0) saveCoverTile(renderer, tilePath, sourceBytes, x, y, w, h);
      } else {
        renderer.fillRect(x, y, w, h, false);
      }
    }
  }
  file.close();
  return drawn;
}

// Reading progress row drawn under a cover: a thin outlined bar filled in
// black from the left, with the percentage in bold on its right. Drawn after
// the cover tile is pasted, so it is never baked into the tile cache.
void drawProgressRow(GfxRenderer& renderer, const int x, const int y, const int w, const int percent, const int barH) {
  const int pct = std::clamp(percent, 0, 100);
  const std::string text = std::to_string(pct) + "%";
  const int textW = renderer.getTextWidth(kProgressFontId, text.c_str(), EpdFontFamily::BOLD);
  const int lineH = renderer.getLineHeight(kProgressFontId);
  renderer.drawText(kProgressFontId, x + w - textW, y, text.c_str(), true, EpdFontFamily::BOLD);
  const int barW = w - textW - kShowcaseProgressTextGap;
  if (barW < 12) return;
  const int barY = y + (lineH - barH) / 2;
  renderer.drawRect(x, barY, barW, barH, true);
  const int fillW = (barW - 2) * pct / 100;
  if (fillW > 0) renderer.fillRect(x + 1, barY + 1, fillW, barH - 2, true);
}

void drawAngledOutline(GfxRenderer& renderer, const int x, const int w, const int* colTop, const int* colH) {
  for (int c = 0; c < w; ++c) {
    renderer.drawPixel(x + c, colTop[c], true);
    renderer.drawPixel(x + c, colTop[c] + colH[c] - 1, true);
  }
  renderer.drawLine(x, colTop[0], x, colTop[0] + colH[0] - 1, true);
  renderer.drawLine(x + w - 1, colTop[w - 1], x + w - 1, colTop[w - 1] + colH[w - 1] - 1, true);
}

// Side cover seen at an angle: the whole cover squeezed into a narrow strip,
// full height on one edge and shorter on the other. The Vitrine passes the
// outer edge as the tall one, so side covers turn towards the centre.
void drawAngledCover(GfxRenderer& renderer, const std::string& coverBmpPath, const int x, const int y, int w,
                     const int h, const bool nearEdgeOnRight) {
  w = std::min(w, kShowcaseMaxAngledW);
  const int farH = h * kShowcaseFarEdgePercent / 100;
  int colTop[kShowcaseMaxAngledW];
  int colH[kShowcaseMaxAngledW];
  for (int c = 0; c < w; ++c) {
    const int fromNear = nearEdgeOnRight ? (w - 1 - c) : c;
    colH[c] = h - (h - farH) * fromNear / std::max(1, w - 1);
    colTop[c] = y + (h - colH[c]) / 2;
  }

  renderer.fillRect(x, y, w, h, false);
  bool drawn = false;
  const std::string thumbPath = findCarouselThumb(coverBmpPath);
  HalFile file;
  if (!thumbPath.empty() && Storage.openFileForRead("HOME", thumbPath, file)) {
    const uint32_t sourceBytes = static_cast<uint32_t>(file.size());
    const std::string tilePath = coverTilePath(renderer, coverBmpPath, x, y, w, h, nearEdgeOnRight ? "_ar2" : "_al2");
    if (sourceBytes > 0 && loadCoverTile(renderer, tilePath, sourceBytes, x, y, w, h)) {
      file.close();
      return;  // the tile already carries the outline
    }
    Bitmap bitmap(file);
    if (bitmap.parseHeaders() == BmpReaderError::Ok && bitmap.getWidth() > 0 && bitmap.getHeight() > 0) {
      drawn = drawResampledBitmap(renderer, bitmap, x, w, colTop, colH, 0, bitmap.getWidth(), 0, bitmap.getHeight());
      if (drawn) {
        drawAngledOutline(renderer, x, w, colTop, colH);
        if (sourceBytes > 0) saveCoverTile(renderer, tilePath, sourceBytes, x, y, w, h);
      } else {
        renderer.fillRect(x, y, w, h, false);
      }
    }
    file.close();
  }
  if (!drawn) drawAngledOutline(renderer, x, w, colTop, colH);  // placeholder
}
}  // namespace

bool LyraCarouselTheme::showcaseSelected() { return SETTINGS.uiTheme == CrossPointSettings::LYRA_VITRINE; }

int LyraCarouselTheme::centerCoverW() { return showcaseSelected() ? kShowcaseCoverW : kCenterCoverW; }

int LyraCarouselTheme::centerCoverH() { return showcaseSelected() ? kShowcaseCoverH : kCenterCoverH; }

int LyraCarouselTheme::visibleMenuSlots() { return showcaseSelected() ? kShowcaseMenuSlots : kVisibleMenuSlots; }

void LyraCarouselTheme::drawShowcase(GfxRenderer& renderer, const Rect rect, const std::vector<RecentBook>& recentBooks,
                                     const int centerIdx) const {
  const int bookCount = static_cast<int>(recentBooks.size());
  const int screenW = renderer.getScreenWidth();
  const ShowcaseLayout l = showcaseLayout(renderer, rect.y);
  const RecentBook& center = recentBooks[centerIdx];

  // Title (bold) and author, centred on top.
  const int textMaxW = screenW - 40;
  const std::string title = renderer.truncatedText(kTitleFontId, center.title.c_str(), textMaxW, EpdFontFamily::BOLD);
  renderer.drawText(kTitleFontId,
                    (screenW - renderer.getTextWidth(kTitleFontId, title.c_str(), EpdFontFamily::BOLD)) / 2, l.titleY,
                    title.c_str(), true, EpdFontFamily::BOLD);
  const std::string author = renderer.truncatedText(kTitleFontId, center.author.c_str(), textMaxW);
  renderer.drawText(kTitleFontId, (screenW - renderer.getTextWidth(kTitleFontId, author.c_str())) / 2, l.authorY,
                    author.c_str(), true);

  // Two angled covers on each side (previous books on the left, next on the right),
  // taller at the screen edge and shorter next to the centre cover.
  const int innerH = kShowcaseCoverH - 2 * kShowcaseInnerInsetY;
  const int outerH = kShowcaseCoverH - 2 * kShowcaseOuterInsetY;
  const int innerY = l.coverY + kShowcaseInnerInsetY;
  const int outerY = l.coverY + kShowcaseOuterInsetY;
  const int leftInnerX = l.coverX - kShowcaseSideGap - kShowcaseInnerW;
  const int leftOuterX = leftInnerX - kShowcaseSideStep - kShowcaseOuterW;
  const int rightInnerX = l.coverX + kShowcaseCoverW + kShowcaseSideGap;
  const int rightOuterX = rightInnerX + kShowcaseInnerW + kShowcaseSideStep;
  const auto wrap = [bookCount](const int i) { return ((i % bookCount) + bookCount) % bookCount; };
  // Each neighbour appears once: with few books, the outer slots stay empty.
  if (bookCount >= 5) {
    drawAngledCover(renderer, recentBooks[wrap(centerIdx - 2)].coverBmpPath, leftOuterX, outerY, kShowcaseOuterW,
                    outerH, false);
  }
  if (bookCount >= 4) {
    drawAngledCover(renderer, recentBooks[wrap(centerIdx + 2)].coverBmpPath, rightOuterX, outerY, kShowcaseOuterW,
                    outerH, true);
  }
  if (bookCount >= 3) {
    drawAngledCover(renderer, recentBooks[wrap(centerIdx - 1)].coverBmpPath, leftInnerX, innerY, kShowcaseInnerW,
                    innerH, false);
  }
  if (bookCount >= 2) {
    drawAngledCover(renderer, recentBooks[wrap(centerIdx + 1)].coverBmpPath, rightInnerX, innerY, kShowcaseInnerW,
                    innerH, true);
  }

  if (!drawFlatCover(renderer, center.coverBmpPath, l.coverX, l.coverY, kShowcaseCoverW, kShowcaseCoverH)) {
    drawCarouselPlaceholder(renderer, l.coverX, l.coverY, kShowcaseCoverW, kShowcaseCoverH);
  }
  drawProgressRow(renderer, l.coverX, l.progressY, kShowcaseCoverW, getBookProgressPercent(center), kShowcaseProgressH);

  // Favorites: the first three, in the user's order.
  const auto& favorites = FAVORITES.getBooks();
  const int favCount = std::min<int>(static_cast<int>(favorites.size()), kShowcaseFavoriteCount);
  if (favCount <= 0) return;
  const char* label = tr(STR_FAVORITES);
  renderer.drawText(kTitleFontId, (screenW - renderer.getTextWidth(kTitleFontId, label)) / 2, l.labelY, label, true);
  const int rowW = favCount * kShowcaseFavW + (favCount - 1) * kShowcaseFavGap;
  int favX = (screenW - rowW) / 2;
  for (int i = 0; i < favCount; ++i) {
    if (!drawFlatCover(renderer, favorites[i].coverBmpPath, favX, l.favY, kShowcaseFavW, kShowcaseFavH)) {
      drawCarouselPlaceholder(renderer, favX, l.favY, kShowcaseFavW, kShowcaseFavH);
      const std::string favTitle = renderer.truncatedText(SMALL_FONT_ID, favorites[i].title.c_str(), kShowcaseFavW - 8);
      renderer.drawText(SMALL_FONT_ID, favX + 4, l.favY + 44, favTitle.c_str(), true);
    }
    drawProgressRow(renderer, favX, l.favY + kShowcaseFavH + kShowcaseProgressGap, kShowcaseFavW,
                    getProgressPercentFor(favorites[i].bookId, favorites[i].path), kShowcaseFavProgressH);
    favX += kShowcaseFavW + kShowcaseFavGap;
  }
}

void LyraCarouselTheme::setPreRenderIndex(int index) { lastCarouselSelectorIndex = index; }

void LyraCarouselTheme::setFavoriteFocus(const int index) { favoriteFocus = index; }

int LyraCarouselTheme::visibleFavoriteCount() {
  if (!showcaseSelected()) return 0;
  return std::min(FAVORITES.getCount(), kShowcaseFavoriteCount);
}

Rect LyraCarouselTheme::favoriteRect(const GfxRenderer& renderer, const int rectY, const int index, const int count) {
  const ShowcaseLayout l = showcaseLayout(renderer, rectY);
  const int rowW = count * kShowcaseFavW + (count - 1) * kShowcaseFavGap;
  const int x = (renderer.getScreenWidth() - rowW) / 2 + index * (kShowcaseFavW + kShowcaseFavGap);
  return Rect{x, l.favY, kShowcaseFavW, kShowcaseFavH};
}

Rect LyraCarouselTheme::menuBandRect(const GfxRenderer& renderer) {
  const int screenW = renderer.getScreenWidth();
  const int rowY = renderer.getScreenHeight() - LyraCarouselMetrics::values.buttonHintsHeight - kMenuTileHeight;
  return Rect{0, rowY, screenW, kMenuTileHeight};
}

int LyraCarouselTheme::menuWindowStart(const int buttonCount, const int selectedIndex) {
  if (buttonCount <= 0) return 0;
  const int visibleCount = std::min(buttonCount, visibleMenuSlots());
  const int maxWindowStart = std::max(0, buttonCount - visibleCount);
  if (selectedIndex < 0 || selectedIndex >= buttonCount) return 0;
  return std::clamp(selectedIndex - visibleCount / 2, 0, maxWindowStart);
}

int LyraCarouselTheme::coverColumnAt(const GfxRenderer& renderer, const int x) {
  const int coverW = centerCoverW();
  const int centerX = (renderer.getScreenWidth() - coverW) / 2;
  if (x < centerX) return -1;
  if (x >= centerX + coverW) return 1;
  return 0;
}

int LyraCarouselTheme::getMenuRowHeight(const GfxRenderer&) const { return kMenuTileHeight; }

void LyraCarouselTheme::drawRecentBookCover(GfxRenderer& renderer, Rect rect,
                                            const std::vector<RecentBook>& recentBooks, const int selectorIndex,
                                            bool& coverRendered, bool& coverBufferStored, bool& bufferRestored,
                                            std::function<bool()> storeCoverBuffer) const {
  (void)bufferRestored;
  if (recentBooks.empty()) {
    drawEmptyRecents(renderer, rect);
    return;
  }

  const int bookCount = static_cast<int>(recentBooks.size());
  const bool inCarouselRow = selectorIndex < bookCount;
  int centerIdx = inCarouselRow ? selectorIndex : (lastCarouselSelectorIndex >= 0 ? lastCarouselSelectorIndex : 0);
  centerIdx = std::max(0, std::min(centerIdx, bookCount - 1));
  if (centerIdx != lastCarouselSelectorIndex) {
    coverRendered = false;
    coverBufferStored = false;
  }

  const int screenW = renderer.getScreenWidth();
  const int centerTileY = rect.y + kCoverTopPad;
  const int sideTileY = centerTileY + (kCenterCoverH - kSideCoverH) / 2;
  const int centerX = (screenW - kCenterCoverW) / 2;
  const int leftX = centerX - kSideCoverW + kOverlap;
  const int rightX = centerX + kCenterCoverW - kOverlap;

  auto drawCover = [&](int bookIdx, int x, int y, int maxW, int maxH) -> bool {
    if (bookIdx < 0 || bookIdx >= bookCount) return false;
    const RecentBook& book = recentBooks[bookIdx];
    bool hasCover = false;
    if (!book.coverBmpPath.empty()) {
      std::string thumbPath = UITheme::getCoverThumbPath(book.coverBmpPath, maxW, maxH);
      const std::string centerThumbPath = UITheme::getCoverThumbPath(book.coverBmpPath, kCenterCoverW, kCenterCoverH);
      const std::string legacyThumbPath =
          UITheme::getCoverThumbPath(book.coverBmpPath, LyraCarouselMetrics::values.homeCoverHeight);
      if (!Storage.exists(thumbPath.c_str())) {
        if (Storage.exists(centerThumbPath.c_str())) {
          thumbPath = centerThumbPath;
        } else if (Storage.exists(legacyThumbPath.c_str())) {
          thumbPath = legacyThumbPath;
        }
      }
      HalFile file;
      if (Storage.openFileForRead("HOME", thumbPath, file)) {
        const uint32_t sourceBytes = static_cast<uint32_t>(file.size());
        const std::string tilePath = coverTilePath(renderer, book.coverBmpPath, x, y, maxW, maxH);
        if (sourceBytes > 0 && loadCoverTile(renderer, tilePath, sourceBytes, x, y, maxW, maxH)) {
          hasCover = true;
        } else {
          Bitmap bitmap(file);
          if (bitmap.parseHeaders() == BmpReaderError::Ok) {
            const float bmpRatio = static_cast<float>(bitmap.getWidth()) / static_cast<float>(bitmap.getHeight());
            const float tileRatio = static_cast<float>(maxW) / static_cast<float>(maxH);
            const float cropX = (bmpRatio > tileRatio) ? (1.0f - tileRatio / bmpRatio) : 0.0f;
            if (renderer.drawBitmap(bitmap, x, y, maxW, maxH, cropX, 0.0f)) {
              renderer.maskRoundedRectOutsideCorners(x, y, maxW, maxH, kCornerRadius, Color::White);
              hasCover = true;
              if (sourceBytes > 0) saveCoverTile(renderer, tilePath, sourceBytes, x, y, maxW, maxH);
            }
          }
        }
        file.close();
      }
    }
    if (!hasCover) {
      drawCarouselPlaceholder(renderer, x, y, maxW, maxH);
    }
    return true;
  };

  if (style == Style::Showcase) {
    if (!coverRendered) {
      lastCarouselSelectorIndex = centerIdx;
      renderer.fillRect(rect.x, rect.y, rect.width, rect.height, false);
      drawShowcase(renderer, rect, recentBooks, centerIdx);
      coverBufferStored = storeCoverBuffer();
      coverRendered = coverBufferStored;
    }
    const ShowcaseLayout l = showcaseLayout(renderer, rect.y);
    // Pre-rendered frames pass a selector outside the carousel row, so they
    // never carry the favourite's selection border.
    const bool favoriteFocused = inCarouselRow && favoriteFocus >= 0 && favoriteFocus < visibleFavoriteCount();
    renderer.drawRoundedRect(l.coverX, l.coverY, kShowcaseCoverW, kShowcaseCoverH,
                             inCarouselRow && !favoriteFocused ? kSelectionLineW : kThinOutlineW, kCornerRadius, true);
    if (favoriteFocused) {
      const Rect f = favoriteRect(renderer, rect.y, favoriteFocus, visibleFavoriteCount());
      renderer.drawRoundedRect(f.x, f.y, f.width, f.height, kSelectionLineW, kCornerRadius, true);
    }
    return;
  }

  if (!coverRendered) {
    lastCarouselSelectorIndex = centerIdx;
    renderer.fillRect(rect.x, rect.y, rect.width, rect.height, false);

    const int prevIdx = (centerIdx + bookCount - 1) % bookCount;
    const int nextIdx = (centerIdx + 1) % bookCount;
    if (bookCount >= 3 && drawCover(prevIdx, leftX, sideTileY, kSideCoverW, kSideCoverH)) {
      renderer.drawRoundedRect(leftX, sideTileY, kSideCoverW, kSideCoverH, 1, kCornerRadius, true);
    }
    if (bookCount >= 2 && drawCover(nextIdx, rightX, sideTileY, kSideCoverW, kSideCoverH)) {
      renderer.drawRoundedRect(rightX, sideTileY, kSideCoverW, kSideCoverH, 1, kCornerRadius, true);
    }

    renderer.fillRect(centerX - kCenterOutlineW, centerTileY - kCenterOutlineW, kCenterCoverW + 2 * kCenterOutlineW,
                      kCenterCoverH + 2 * kCenterOutlineW, false);
    drawCover(centerIdx, centerX, centerTileY, kCenterCoverW, kCenterCoverH);
    drawProgressBadge(renderer, recentBooks[centerIdx], centerX, centerTileY, kCenterCoverW, kCenterCoverH);

    const int dotsY = centerTileY + kCenterCoverH + 8;
    const int totalDotsW = bookCount * kDotSize + (bookCount - 1) * kDotGap;
    int dotX = centerX + (kCenterCoverW - totalDotsW) / 2;
    for (int i = 0; i < bookCount; ++i) {
      if (i == centerIdx) {
        renderer.fillRect(dotX, dotsY, kDotSize, kDotSize, true);
      } else {
        renderer.drawRect(dotX, dotsY, kDotSize, kDotSize, true);
      }
      dotX += kDotSize + kDotGap;
    }

    const int authorY = dotsY + kDotSize + 6;
    const std::string authorTrunc =
        renderer.truncatedText(kTitleFontId, recentBooks[centerIdx].author.c_str(), kCenterCoverW);
    const int authorW = renderer.getTextWidth(kTitleFontId, authorTrunc.c_str());
    renderer.drawText(kTitleFontId, centerX + (kCenterCoverW - authorW) / 2, authorY, authorTrunc.c_str(), true);

    const int titleY = authorY + renderer.getLineHeight(kTitleFontId) + 2;
    const std::string titleTrunc =
        renderer.truncatedText(kTitleFontId, recentBooks[centerIdx].title.c_str(), kCenterCoverW);
    const int titleW = renderer.getTextWidth(kTitleFontId, titleTrunc.c_str());
    renderer.drawText(kTitleFontId, centerX + (kCenterCoverW - titleW) / 2, titleY, titleTrunc.c_str(), true);

    coverBufferStored = storeCoverBuffer();
    coverRendered = coverBufferStored;
  }

  const int outlineW = inCarouselRow ? kSelectionLineW : kThinOutlineW;
  renderer.drawRoundedRect(centerX, centerTileY, kCenterCoverW, kCenterCoverH, outlineW, kCornerRadius, true);
}

void LyraCarouselTheme::drawCarouselBorder(GfxRenderer& renderer, Rect rect, bool inCarouselRow) const {
  // The pre-rendered frame already carries the thin outline. Only overlay the
  // thick selection border when the carousel row is actually focused; otherwise
  // there is nothing to do (e-ink pixels can only be set black, never cleared,
  // so drawing the same thin line again would be a no-op that wastes time).
  if (!inCarouselRow) return;
  if (style == Style::Showcase) {
    if (favoriteFocus >= 0 && favoriteFocus < visibleFavoriteCount()) {
      const Rect f = favoriteRect(renderer, rect.y, favoriteFocus, visibleFavoriteCount());
      renderer.drawRoundedRect(f.x, f.y, f.width, f.height, kSelectionLineW, kCornerRadius, true);
      return;
    }
    const ShowcaseLayout l = showcaseLayout(renderer, rect.y);
    renderer.drawRoundedRect(l.coverX, l.coverY, kShowcaseCoverW, kShowcaseCoverH, kSelectionLineW, kCornerRadius,
                             true);
    return;
  }
  const int centerTileY = rect.y + kCoverTopPad;
  const int centerX = (renderer.getScreenWidth() - kCenterCoverW) / 2;
  renderer.drawRoundedRect(centerX, centerTileY, kCenterCoverW, kCenterCoverH, kSelectionLineW, kCornerRadius, true);
}

void LyraCarouselTheme::drawButtonMenu(GfxRenderer& renderer, Rect rect, int buttonCount, int selectedIndex,
                                       const std::function<std::string(int index)>& buttonLabel,
                                       const std::function<UIIcon(int index)>& rowIcon,
                                       const std::function<std::string(int index)>& buttonSubtitle,
                                       const std::function<bool(int index)>& showAccessory) const {
  (void)rect;
  (void)buttonLabel;
  (void)buttonSubtitle;
  (void)showAccessory;
  if (buttonCount <= 0) return;

  const int visibleCount = std::min(buttonCount, visibleMenuSlots());
  const int safeSelectedIndex = (selectedIndex >= 0 && selectedIndex < buttonCount) ? selectedIndex : -1;
  const int windowStart = menuWindowStart(buttonCount, selectedIndex);

  // Same geometry HomeActivity hit-tests against (menuBandRect / tile width).
  const Rect band = menuBandRect(renderer);
  const int screenW = band.width;
  const int tileH = band.height;
  const int tileW = screenW / visibleCount;
  const int rowY = band.y;

  renderer.fillRect(0, rowY, screenW, tileH, false);

  for (int slot = 0; slot < visibleCount; ++slot) {
    const int i = windowStart + slot;
    const int tileX = slot * tileW;
    const int iconX = tileX + (tileW - kMenuIconSize) / 2;
    const int iconY = rowY + kMenuIconPad;

    if (safeSelectedIndex == i) {
      const int highlightSize = kMenuIconSize + 2 * kHighlightPad;
      const int highlightY = rowY + (tileH - highlightSize) / 2;
      renderer.fillRoundedRect(iconX - kHighlightPad, highlightY, highlightSize, highlightSize, kCornerRadius,
                               Color::Black);
    }

    if (rowIcon != nullptr) {
      const uint8_t* bmp = iconForName(rowIcon(i), kMenuIconSize);
      if (bmp != nullptr) {
        if (safeSelectedIndex == i) {
          if (renderer.isDarkMode()) {
            renderer.drawIconBlack(bmp, iconX, iconY, kMenuIconSize, kMenuIconSize);
          } else {
            renderer.drawIconInverted(bmp, iconX, iconY, kMenuIconSize, kMenuIconSize);
          }
        } else {
          renderer.drawIcon(bmp, iconX, iconY, kMenuIconSize, kMenuIconSize);
        }
      }
    }
  }

  if (buttonCount > visibleCount) {
    const int midY = rowY + tileH / 2;
    if (windowStart > 0) {
      renderer.drawLine(10, midY, 20, midY - 9, 2, true);
      renderer.drawLine(10, midY, 20, midY + 9, 2, true);
    }
    if (windowStart + visibleCount < buttonCount) {
      renderer.drawLine(screenW - 10, midY, screenW - 20, midY - 9, 2, true);
      renderer.drawLine(screenW - 10, midY, screenW - 20, midY + 9, 2, true);
    }
  }
}

void LyraCarouselTheme::drawList(const GfxRenderer& renderer, Rect rect, int itemCount, int selectedIndex,
                                 const std::function<std::string(int index)>& rowTitle,
                                 const std::function<std::string(int index)>& rowSubtitle,
                                 const std::function<UIIcon(int index)>& rowIcon,
                                 const std::function<std::string(int index)>& rowValue, bool highlightValue,
                                 const std::function<bool(int index)>& rowCompleted) const {
  LyraTheme::drawList(renderer, rect, itemCount, selectedIndex, rowTitle, rowSubtitle, rowIcon, rowValue,
                      highlightValue, rowCompleted);
}

void LyraCarouselTheme::drawTabBar(const GfxRenderer& renderer, Rect rect, const std::vector<TabInfo>& tabs,
                                   bool selected) const {
  LyraTheme::drawTabBar(renderer, rect, tabs, selected);
}
