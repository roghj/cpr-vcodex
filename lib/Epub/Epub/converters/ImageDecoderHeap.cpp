// Kept apart from ImageToFramebufferDecoder.cpp, which host tests link without
// the firmware heap and MemoryManager shims.
#include <Logging.h>
#include <MemoryBudget.h>
#include <MemoryManager.h>

#include "ImageToFramebufferDecoder.h"

bool ImageToFramebufferDecoder::reserveDecoderHeap(const char* tag, const char* decoderName,
                                                   const uint32_t decoderApproxBytes) {
  if (MemoryBudget::hasHeapForImageDecoder(tag, decoderName, decoderApproxBytes)) return true;
  const auto before = MemoryBudget::snapshot();
  freeink::MemoryManager::instance().clearCaches();
  const auto after = MemoryBudget::snapshot();
  LOG_INF(tag, "Cleared caches for %s decoder: free=%u->%u maxAlloc=%u->%u", decoderName, before.freeHeap,
          after.freeHeap, before.maxAllocHeap, after.maxAllocHeap);
  return MemoryBudget::hasHeapForImageDecoder(tag, decoderName, decoderApproxBytes);
}
