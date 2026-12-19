/**
 * @file        rex/core/memory_switch2.cpp
 * @brief       Host memory on the Switch 2 under kaiHEN (libounce), in place of memory_switch.cpp and
 *              guest_memory_switch.cpp
 *
 * The Switch 1 layer reserves a guest window, maps the 360's physical views onto the same memory several times
 * (svcMapProcessMemory) and commits physical memory on first touch from the exception handler. kaiHEN allows
 * none of it: a homebrew gets one big heap, no way to map the same memory twice, and a CPU fault ends the
 * program. So, as in Trishula (the Asura's Wrath 360 port): the guest arena is one block from the heap
 * (Memory::Initialize, xmemory.cpp), already backed and read/write; "reserve" and "commit" inside it hand back
 * the address, "decommit" zeroes it, protection changes are accepted and do nothing, and file mappings are not
 * available. Allocations outside the arena (base_address == nullptr) come from the heap.
 *
 * The RexGm* statistics switch_perf.cpp prints are answered from the arena.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <rex/platform.h>
#if REX_PLATFORM_SWITCH2

#include <rex/memory/utils.h>

#include <cstdlib>
#include <cstring>

namespace rex::memory {

size_t page_size() { return 4096; }
size_t allocation_granularity() { return 4096; }  // no mappings: keeps 0xE0000000 at offset 0, as on Linux

bool IsWritableExecutableMemorySupported() { return false; }

void* GetFileMappingBase(FileMappingHandle /*handle*/) { return nullptr; }

void* AllocFixed(void* base_address, size_t length, AllocationType allocation_type,
                 PageAccess /*access*/) {
  if (length == 0) return nullptr;
  if (!base_address) {
    const size_t len = (length + allocation_granularity() - 1) & ~(allocation_granularity() - 1);
    void* p = std::aligned_alloc(allocation_granularity(), len);
    if (p && allocation_type != AllocationType::kReserve) std::memset(p, 0, len);
    return p;
  }
  // Inside the guest arena: the memory is there already.
  return base_address;
}

bool DeallocFixed(void* base_address, size_t length, DeallocationType deallocation_type) {
  if (!base_address) return false;
  if (deallocation_type == DeallocationType::kDecommit) {
    std::memset(base_address, 0, length);  // what a fresh commit would read
  }
  // kRelease of an arena range: nothing to give back (the arena is one block).
  return true;
}

bool Protect(void* /*base_address*/, size_t /*length*/, PageAccess /*access*/,
             PageAccess* out_old_access) {
  if (out_old_access) *out_old_access = PageAccess::kReadWrite;
  return true;
}

bool QueryProtect(void* /*base_address*/, size_t& /*length*/, PageAccess& access_out) {
  access_out = PageAccess::kReadWrite;
  return true;
}

FileMappingHandle CreateFileMappingHandle(const std::filesystem::path& /*path*/, size_t /*length*/,
                                          PageAccess /*access*/, bool /*commit*/) {
  return kFileMappingHandleInvalid;
}

void CloseFileMappingHandle(FileMappingHandle /*handle*/, const std::filesystem::path& /*path*/) {}

void* MapFileView(FileMappingHandle /*handle*/, void* /*base_address*/, size_t /*length*/,
                  PageAccess /*access*/, size_t /*file_offset*/) {
  return nullptr;
}

bool UnmapFileView(FileMappingHandle /*handle*/, void* /*base_address*/, size_t /*length*/) {
  return false;
}

}  // namespace rex::memory

// The guest arena, as Memory::Initialize took it (xmemory.cpp), for the statistics and the crash log.
extern "C" {
uint8_t* g_rex_switch2_arena_base = nullptr;
size_t g_rex_switch2_arena_size = 0;

uint8_t* RexGmBase(void) { return g_rex_switch2_arena_base; }
size_t RexGmSize(void) { return g_rex_switch2_arena_size; }
size_t RexGmCommittedBytes(void) { return g_rex_switch2_arena_size; }
size_t RexGmMappedBytes(void) { return g_rex_switch2_arena_size; }
size_t RexGmChunkCount(void) { return g_rex_switch2_arena_size ? 1 : 0; }
int RexGmProtectionMode(void) { return 0; }  // no page protection: write watches are not available
uint32_t RexGmLastResult(void) { return 0; }
// xmemory.cpp's guest crash report reads guest memory through this: the arena is always mapped.
void* RexGmShadowFor(uint64_t window_address) { return reinterpret_cast<void*>(window_address); }

// ff13 port: the rest of the Switch 1 layer's interface (guest_memory_switch.h), which fnxf_xiii's renderer calls for
// its GPU mapping of guest memory (guest_gpu_memory.cpp, fnxf_xiii_memexport_zero_copy) and for diagnostics
// (guest_gpu_probe.cpp, draw.cpp's CPU read watch). None of it exists here: each answers "not available" and the
// callers take their fallbacks (the export buffers; no watch). The access enum is an int in the ABI.
bool RexGmWindowToOffset(uint64_t, size_t*) { return false; }
bool RexGmCommit(size_t, size_t, int) { return true; }  // the arena is committed
bool RexGmDecommit(size_t, size_t) { return false; }
bool RexGmFaultIn(uint64_t) { return false; }
bool RexGmProtect(uint8_t*, size_t, int, int* out_old) {
  if (out_old) *out_old = 3;  // REX_GM_WRITE: everything stays read/write
  return false;
}
bool RexGmQueryProtect(uint8_t*, size_t*, int* out_access) {
  if (out_access) *out_access = 3;
  return true;
}
bool RexGmShadowFrom(size_t, size_t*, uint8_t**, size_t*) { return false; }
bool RexGmMapAllViews(size_t) { return false; }
uint8_t* RexGmContiguousShadow(size_t, size_t) { return nullptr; }
bool RexGmPremapViews(size_t, size_t, size_t* mapped_out) {
  if (mapped_out) *mapped_out = 0;
  return false;
}
bool RexGmPin(size_t, size_t, bool) { return false; }
bool RexGmIsPinned(uint64_t) { return false; }
}

#endif  // REX_PLATFORM_SWITCH2
