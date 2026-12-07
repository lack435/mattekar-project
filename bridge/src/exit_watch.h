// exit_watch.h -- tell a clean client exit apart from a crash, and from a disappearance (#1443).
//
// Today all three look identical from outside the process: acclient is simply gone, and
// preflight reports an orphaned shared section. They have completely different causes, so
// the post-mortem has to start by guessing. This module makes the process state WHICH one
// happened, into the durable log (diag_log.h), using three signals that between them cover
// every way a Win32 process can end:
//
//   CLEAN      DllMain gets DLL_PROCESS_DETACH with lpvReserved != NULL. That is the
//              documented "the process is exiting" case -- somebody called ExitProcess,
//              i.e. the client CHOSE to go. We capture the call stack there, so the log
//              names the acclient RVA that decided to exit, not just the fact of it.
//   CRASH      An unhandled exception reaches our filter. We record the exception code,
//              the faulting address as module+RVA, the registers, a best-effort frame
//              walk, and -- because the client writes no crash dump -- we ATTEMPT our own
//              minidump next to the log (the rich flags first, then a bare-normal retry).
//              An in-process dump can still fail on a corrupted heap/stack; when it does we
//              log the reason on a "minidump error:" line rather than failing silently, so
//              the log at least says why the stack is missing (see #1488).
//   VANISHED   Neither fired. The log simply stops, with the heartbeat bounding how
//              recently the loop was alive. That is TerminateProcess from outside (task
//              kill, a debugger, the OS) rather than anything the client did.
//
// Deliberately NO hooks. An earlier draft detoured kernel32!ExitProcess with MinHook; that
// buys the caller RVA a few instructions earlier, at the price of patching a kernel32
// export in a process we are forbidden to lose (a botched patch kills the client, which
// locks the account server-side), and of an ordering dependency on the present hook, which
// owns MH_Initialize and may itself have failed. The DllMain signal costs nothing and is
// available from the moment we are loaded.
#pragma once

#include <windows.h>

// Install the unhandled-exception filter (chaining whatever was there) and pre-load
// dbghelp so the crash path never has to touch the loader. Call after AcBridge_DiagStart.
void AcBridge_StartExitWatch();
// Restore the previous filter. Called from the unload path so an ejected bridge leaves
// nothing behind pointing into memory that is about to be freed.
void AcBridge_StopExitWatch();

// Called from DllMain's DLL_PROCESS_DETACH when lpvReserved != NULL (process exiting).
// Runs under the loader lock, so it only writes to the already-open log handle -- no
// CreateFile, no LoadLibrary, no thread work.
void AcBridge_NoteProcessExit();
