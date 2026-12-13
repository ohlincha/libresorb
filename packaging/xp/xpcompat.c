/* Windows XP: functions the GCC runtime imports that XP's kernel32 lacks. Linked before kernel32, so these
   import pointers win; on Vista and later the real function is used. */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600 /* for the CONDITION_VARIABLE type */
#endif
#include <windows.h>

typedef LONG(WINAPI* QueryThread)(HANDLE, int, PVOID, ULONG, PULONG);
typedef struct {
    LONG ExitStatus;
    PVOID TebBaseAddress;
    HANDLE UniqueProcess, UniqueThread;
    ULONG_PTR AffinityMask;
    LONG Priority, BasePriority;
} ThreadBasicInformation;

static DWORD WINAPI xpGetThreadId(HANDLE h) {
    typedef DWORD(WINAPI * Real)(HANDLE);
    static Real real;
    static QueryThread query;
    static int looked;
    if (!looked) {
        real = (Real)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetThreadId");
        query = (QueryThread)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread");
        looked = 1;
    }
    if (real) return real(h);
    if (h == GetCurrentThread()) return GetCurrentThreadId();
    ThreadBasicInformation b;
    if (query && query(h, 0 /* ThreadBasicInformation */, &b, sizeof b, NULL) == 0)
        return (DWORD)(ULONG_PTR)b.UniqueThread;
    return 0;
}

DWORD(WINAPI* xpImpGetThreadId)(HANDLE) __asm__("__imp__GetThreadId@4") = xpGetThreadId;

/* Condition variables (Vista+), used by the C++ runtime (thread-safe static initialisation). On XP: a counted
   semaphore per variable, made on first use. Spurious wake-ups are possible, as the API allows. The choice
   between the real functions and these is made once per process. */
typedef struct {
    volatile LONG waiters;
    HANDLE sema;
} XpCond;

typedef VOID(WINAPI* CvInit)(PCONDITION_VARIABLE);
typedef BOOL(WINAPI* CvSleep)(PCONDITION_VARIABLE, PCRITICAL_SECTION, DWORD);
typedef VOID(WINAPI* CvWake)(PCONDITION_VARIABLE);
static CvInit realInit;
static CvSleep realSleep;
static CvWake realWake, realWakeAll;
static volatile LONG cvLooked;

static int cvReal(void) {
    if (!cvLooked) {
        HMODULE k = GetModuleHandleA("kernel32.dll");
        realInit = (CvInit)GetProcAddress(k, "InitializeConditionVariable");
        realSleep = (CvSleep)GetProcAddress(k, "SleepConditionVariableCS");
        realWake = (CvWake)GetProcAddress(k, "WakeConditionVariable");
        realWakeAll = (CvWake)GetProcAddress(k, "WakeAllConditionVariable");
        InterlockedExchange(&cvLooked, 1);
    }
    return realInit && realSleep && realWake && realWakeAll;
}

static XpCond* cvState(PCONDITION_VARIABLE cv) {
    XpCond* s = (XpCond*)cv->Ptr;
    if (s) return s;
    XpCond* n = (XpCond*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *n);
    n->sema = CreateSemaphoreA(NULL, 0, 0x7fffffff, NULL);
    s = (XpCond*)InterlockedCompareExchangePointer(&cv->Ptr, n, NULL);
    if (s) {   /* another thread was first */
        CloseHandle(n->sema);
        HeapFree(GetProcessHeap(), 0, n);
        return s;
    }
    return n;
}

static int takeWaiter(XpCond* s) {   /* decrement if positive */
    for (;;) {
        LONG w = s->waiters;
        if (w <= 0) return 0;
        if (InterlockedCompareExchange(&s->waiters, w - 1, w) == w) return 1;
    }
}

static VOID WINAPI xpInitCond(PCONDITION_VARIABLE cv) {
    if (cvReal()) realInit(cv);
    else cv->Ptr = NULL;
}

static BOOL WINAPI xpSleepCond(PCONDITION_VARIABLE cv, PCRITICAL_SECTION cs, DWORD ms) {
    if (cvReal()) return realSleep(cv, cs, ms);
    XpCond* s = cvState(cv);
    InterlockedIncrement(&s->waiters);
    LeaveCriticalSection(cs);
    DWORD r = WaitForSingleObject(s->sema, ms);
    EnterCriticalSection(cs);
    if (r == WAIT_OBJECT_0) return TRUE;
    takeWaiter(s);   /* timed out: no longer waiting (if a wake already counted us, a later wait wakes early) */
    SetLastError(ERROR_TIMEOUT);
    return FALSE;
}

static VOID WINAPI xpWakeCond(PCONDITION_VARIABLE cv) {
    if (cvReal()) { realWake(cv); return; }
    XpCond* s = cvState(cv);
    if (takeWaiter(s)) ReleaseSemaphore(s->sema, 1, NULL);
}

static VOID WINAPI xpWakeAllCond(PCONDITION_VARIABLE cv) {
    if (cvReal()) { realWakeAll(cv); return; }
    XpCond* s = cvState(cv);
    LONG n = InterlockedExchange(&s->waiters, 0);
    if (n > 0) ReleaseSemaphore(s->sema, n, NULL);
}

VOID(WINAPI* xpImpInitCond)(PCONDITION_VARIABLE) __asm__("__imp__InitializeConditionVariable@4") = xpInitCond;
BOOL(WINAPI* xpImpSleepCond)(PCONDITION_VARIABLE, PCRITICAL_SECTION, DWORD) __asm__("__imp__SleepConditionVariableCS@12") = xpSleepCond;
VOID(WINAPI* xpImpWakeCond)(PCONDITION_VARIABLE) __asm__("__imp__WakeConditionVariable@4") = xpWakeCond;
VOID(WINAPI* xpImpWakeAllCond)(PCONDITION_VARIABLE) __asm__("__imp__WakeAllConditionVariable@4") = xpWakeAllCond;
