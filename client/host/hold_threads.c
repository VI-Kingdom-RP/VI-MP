// See hold_threads.h. Called while other threads are stopped: no allocation, no loader call, no lock.
#include "hold_threads.h"

typedef LONG(NTAPI* QueryFn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
static const ULONG kWin32StartAddress = 9;  // ThreadQuerySetWin32StartAddress

static ULONG_PTR g_low, g_high;
static QueryFn g_query;

void vimpHoldOnly(const void* base, SIZE_T size) {
    // Found here, before anything is stopped: GetProcAddress takes the loader's lock.
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    g_query = nt ? (QueryFn)(void*)GetProcAddress(nt, "NtQueryInformationThread") : NULL;
    g_low = g_query ? (ULONG_PTR)base : 0;
    g_high = g_low ? g_low + size : 0;
}

HANDLE WINAPI vimpOpenThreadToHold(DWORD access, BOOL inherit, DWORD id) {
    HANDLE thread = OpenThread(access, inherit, id);
    if (!thread || !g_low) return thread;
    ULONG_PTR start = 0;
    if (g_query(thread, kWin32StartAddress, &start, sizeof start, NULL) >= 0 && start >= g_low && start < g_high) return thread;
    CloseHandle(thread);
    return NULL;
}
