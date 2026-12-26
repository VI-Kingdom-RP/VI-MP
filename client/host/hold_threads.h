// Which threads a hook may stop while MinHook writes it. MinHook stops every thread of the process, one by one, each
// time a hook is put in or taken out. Under WinMac that is not safe: its source (crates/winmac-hle/src/modules/
// kernel.rs, SuspendThread) found that one of its own threads stopped while Wine holds its virtual memory lock can
// leave that lock held for good, and then every thread that allocates waits for ever. So WinMac stops only the
// threads that start in the game's image, and so do our hooks there. Everywhere else nothing changes.
//
// The build puts this file in front of MinHook's hook.c (client/CMakeLists.txt), whose OpenThread is then ours: a
// thread it does not get is neither stopped nor started again. A thread left running could be inside the few bytes
// being written; the game's threads, the only ones that run its natives, are still stopped.
#pragma once
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

// From now on, hooks stop only the threads that start in [base, base + size); base null: every thread, as MinHook does.
void vimpHoldOnly(const void* base, SIZE_T size);
HANDLE WINAPI vimpOpenThreadToHold(DWORD access, BOOL inherit, DWORD id);

#ifdef __cplusplus
}
#endif

#ifdef VIMP_MINHOOK_SOURCE
#define OpenThread vimpOpenThreadToHold
#endif
