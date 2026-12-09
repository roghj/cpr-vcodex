#pragma once

#include <HalStorage.h>
#include <Logging.h>

#include <cstring>
#include <string>

extern const char CPR_CROSSPOINT_VERSION[];

// A thumbnail path that holds this marker instead of a BMP records "this cover
// could not be decoded" so Home does not retry it on every visit. The marker
// names the firmware that wrote it: a failure recorded by an older firmware (or
// the legacy empty-file marker) is dropped so the cover is tried again with the
// current decoder and memory handling instead of staying blank for good.
namespace CoverSentinel {

constexpr char kMagic[] = "CPRNOCOVER ";
constexpr size_t kMagicLen = sizeof(kMagic) - 1;

inline void write(const std::string& path) {
  HalFile file;
  if (!Storage.openFileForWrite("COV", path, file)) return;
  file.write(reinterpret_cast<const uint8_t*>(kMagic), kMagicLen);
  file.write(reinterpret_cast<const uint8_t*>(CPR_CROSSPOINT_VERSION), strlen(CPR_CROSSPOINT_VERSION));
  file.close();
}

// Removes `path` when it is a failure marker that the current firmware did not
// write. A real BMP, a missing file and a current marker are left alone.
// Returns true when a stale marker was removed.
inline bool removeIfStale(const std::string& path) {
  if (path.empty() || !Storage.exists(path.c_str())) return false;
  HalFile file;
  if (!Storage.openFileForRead("COV", path, file)) return false;
  const size_t size = file.size();
  char head[96] = {};
  const size_t want = size < sizeof(head) - 1 ? size : sizeof(head) - 1;
  const size_t got = want > 0 ? static_cast<size_t>(file.read(reinterpret_cast<uint8_t*>(head), want)) : 0;
  file.close();

  if (got >= 2 && head[0] == 'B' && head[1] == 'M') return false;  // a real thumbnail
  if (got >= kMagicLen && memcmp(head, kMagic, kMagicLen) == 0 && size == kMagicLen + strlen(CPR_CROSSPOINT_VERSION) &&
      strcmp(head + kMagicLen, CPR_CROSSPOINT_VERSION) == 0) {
    return false;  // failure recorded by this firmware: keep suppressing retries
  }
  LOG_INF("COV", "Dropping stale cover marker (%u bytes): %s", static_cast<unsigned>(size), path.c_str());
  Storage.remove(path.c_str());
  return true;
}

}  // namespace CoverSentinel
