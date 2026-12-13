/* Windows XP: functions the GCC runtime imports that XP's kernel32 lacks (GetThreadId, the condition-variable
   API). Defining the import pointers here makes the linker use these instead of kernel32's; each one calls the
   real function when Windows has it (Vista and later), decided once per process before any use. */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600 /* for the CONDITION_VARIABLE type */
#endif
#include <windows.h>

typedef DWORD(WINAPI* GetThreadIdFn)(HANDLE);
typedef LONG(WINAPI* QueryThreadFn)(HANDLE, int, PVOID, ULONG, PULONG);
typedef ULONG(WINAPI* NtStatusToDosFn)(LONG);
typedef VOID(WINAPI* CvInitFn)(PCONDITION_VARIABLE);
typedef BOOL(WINAPI* CvSleepFn)(PCONDITION_VARIABLE, PCRITICAL_SECTION, DWORD);
typedef VOID(WINAPI* CvWakeFn)(PCONDITION_VARIABLE);

/* the waiters of every emulated condition variable are guarded by one lock: the C++ runtime uses one variable */
static CRITICAL_SECTION g_lock;
static DWORD g_eventSlot = TLS_OUT_OF_INDEXES; /* per-thread wake event, made on first wait */

static struct {
    GetThreadIdFn getThreadId;
    QueryThreadFn queryThread;
    NtStatusToDosFn statusToDos;
    CvInitFn cvInit;
    CvSleepFn cvSleep;
    CvWakeFn cvWake, cvWakeAll;
    int cvNative; /* all four condition-variable functions exist */
} g_api;

static volatile LONG g_once; /* 0 not started, 1 running, 2 done */

static FARPROC sym(HMODULE m, const char* name) { return m ? GetProcAddress(m, name) : NULL; }

/* fills g_api once; other threads wait until it is complete (the interlocked calls are full barriers) */
static void setup(void) {
    if (InterlockedCompareExchange(&g_once, 0, 0) == 2) return;
    if (InterlockedCompareExchange(&g_once, 1, 0) == 0) {
        HMODULE k = GetModuleHandleA("kernel32.dll"), n = GetModuleHandleA("ntdll.dll");
        g_api.getThreadId = (GetThreadIdFn)(void*)sym(k, "GetThreadId");
        g_api.queryThread = (QueryThreadFn)(void*)sym(n, "NtQueryInformationThread");
        g_api.statusToDos = (NtStatusToDosFn)(void*)sym(n, "RtlNtStatusToDosError");
        g_api.cvInit = (CvInitFn)(void*)sym(k, "InitializeConditionVariable");
        g_api.cvSleep = (CvSleepFn)(void*)sym(k, "SleepConditionVariableCS");
        g_api.cvWake = (CvWakeFn)(void*)sym(k, "WakeConditionVariable");
        g_api.cvWakeAll = (CvWakeFn)(void*)sym(k, "WakeAllConditionVariable");
        g_api.cvNative = g_api.cvInit && g_api.cvSleep && g_api.cvWake && g_api.cvWakeAll;
        if (!g_api.cvNative) {
            InitializeCriticalSection(&g_lock);
            g_eventSlot = TlsAlloc();
        }
        InterlockedExchange(&g_once, 2);
        return;
    }
    while (InterlockedCompareExchange(&g_once, 2, 2) != 2) Sleep(0);
}

/* ---- GetThreadId ---- */

typedef struct {
    LONG ExitStatus;
    PVOID TebBaseAddress;
    HANDLE UniqueProcess, UniqueThread;
    ULONG_PTR AffinityMask;
    LONG Priority, BasePriority;
} ThreadBasicInformation;

static DWORD WINAPI xpGetThreadId(HANDLE h) {
    setup();
    if (g_api.getThreadId) return g_api.getThreadId(h);
    if (h == GetCurrentThread()) return GetCurrentThreadId();
    if (!g_api.queryThread) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return 0;
    }
    ThreadBasicInformation b;
    const LONG st = g_api.queryThread(h, 0 /* ThreadBasicInformation */, &b, sizeof b, NULL);
    if (st >= 0) return (DWORD)(ULONG_PTR)b.UniqueThread;
    SetLastError(g_api.statusToDos ? g_api.statusToDos(st) : ERROR_INVALID_HANDLE);
    return 0;
}

/* ---- condition variables ----
   Emulation: cv->Ptr is the head of a list of waiters; each waiter's record lives on its own stack while it
   waits and carries that thread's own auto-reset event, so a wake reaches exactly the threads that were waiting
   when it was made (no shared counter or semaphore that a later waiter could take). Nothing is allocated per
   variable: an idle variable has Ptr == NULL. */

typedef struct Waiter {
    struct Waiter* next;
    HANDLE event;
    int woken;
} Waiter;

static HANDLE threadEvent(void) {
    if (g_eventSlot == TLS_OUT_OF_INDEXES) return NULL;
    HANDLE e = (HANDLE)TlsGetValue(g_eventSlot);
    if (!e) {
        e = CreateEventA(NULL, FALSE, FALSE, NULL);
        if (e) TlsSetValue(g_eventSlot, e);
    }
    return e;
}

static VOID WINAPI xpInitCond(PCONDITION_VARIABLE cv) {
    setup();
    if (g_api.cvNative) g_api.cvInit(cv);
    else cv->Ptr = NULL;
}

static BOOL WINAPI xpSleepCond(PCONDITION_VARIABLE cv, PCRITICAL_SECTION cs, DWORD ms) {
    setup();
    if (g_api.cvNative) return g_api.cvSleep(cv, cs, ms);
    Waiter w;
    w.event = threadEvent();
    if (!w.event) {   /* the caller's lock is still held, as the API requires on failure */
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    w.woken = 0;
    EnterCriticalSection(&g_lock);
    w.next = (Waiter*)cv->Ptr;   /* order does not matter for correctness */
    cv->Ptr = &w;
    LeaveCriticalSection(&g_lock);

    LeaveCriticalSection(cs);
    DWORD r = WaitForSingleObject(w.event, ms);

    EnterCriticalSection(&g_lock);
    if (!w.woken) {   /* timed out (or failed) and nobody chose us: take our record off the list */
        Waiter** p = (Waiter**)&cv->Ptr;
        while (*p && *p != &w) p = &(*p)->next;
        if (*p) *p = w.next;
    } else if (r != WAIT_OBJECT_0) {
        /* chosen at the moment we timed out: the event is set; clear it and count this as a wake */
        WaitForSingleObject(w.event, 0);
        r = WAIT_OBJECT_0;
    }
    LeaveCriticalSection(&g_lock);
    EnterCriticalSection(cs);

    if (r == WAIT_OBJECT_0) return TRUE;
    SetLastError(r == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError());
    return FALSE;
}

static VOID WINAPI xpWakeCond(PCONDITION_VARIABLE cv) {
    setup();
    if (g_api.cvNative) {
        g_api.cvWake(cv);
        return;
    }
    EnterCriticalSection(&g_lock);
    Waiter* w = (Waiter*)cv->Ptr;
    if (w) {
        cv->Ptr = w->next;
        w->woken = 1;
        SetEvent(w->event);   /* w stays valid: its thread cannot leave before taking g_lock */
    }
    LeaveCriticalSection(&g_lock);
}

static VOID WINAPI xpWakeAllCond(PCONDITION_VARIABLE cv) {
    setup();
    if (g_api.cvNative) {
        g_api.cvWakeAll(cv);
        return;
    }
    EnterCriticalSection(&g_lock);
    Waiter* w = (Waiter*)cv->Ptr;
    cv->Ptr = NULL;
    while (w) {
        Waiter* next = w->next;
        w->woken = 1;
        SetEvent(w->event);
        w = next;
    }
    LeaveCriticalSection(&g_lock);
}

DWORD(WINAPI* xpImpGetThreadId)(HANDLE) __asm__("__imp__GetThreadId@4") = xpGetThreadId;
VOID(WINAPI* xpImpInitCond)(PCONDITION_VARIABLE) __asm__("__imp__InitializeConditionVariable@4") = xpInitCond;
BOOL(WINAPI* xpImpSleepCond)(PCONDITION_VARIABLE, PCRITICAL_SECTION, DWORD) __asm__("__imp__SleepConditionVariableCS@12") = xpSleepCond;
VOID(WINAPI* xpImpWakeCond)(PCONDITION_VARIABLE) __asm__("__imp__WakeConditionVariable@4") = xpWakeCond;
VOID(WINAPI* xpImpWakeAllCond)(PCONDITION_VARIABLE) __asm__("__imp__WakeAllConditionVariable@4") = xpWakeAllCond;
