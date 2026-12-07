// force_crash.js -- deliberately crash the live acclient to exercise the bridge's
// unhandled-exception filter (bridge/src/exit_watch.cpp) and its minidump path (#1488).
//
// RE / crash-handler TESTING ONLY. This KILLS the client (ungraceful death -> the usual
// ~5s account cooldown if it was in-world; run it pre-world to avoid that). It exists so we
// can verify end to end that a crash now produces a .dmp beside the diag log, instead of the
// silent "minidump: (none)" that lost us the #1473 stack.
//
// Why a dedicated thread and not a JS fault: an access violation raised inside a Frida
// Interceptor/RPC callback is caught by Frida's own runtime and never reaches the process
// top-level filter, so it would not test anything. A fresh native thread that faults with no
// frame-based __except above it unwinds through RtlUserThreadStart straight into the process
// UnhandledExceptionFilter -- which is exactly the filter exit_watch.cpp installed -- so it
// reaches WriteMiniDump the same way a real crash does, regardless of the client's own SEH.

'use strict';

// A 6-byte stub: `mov eax, ds:[0]` (A1 00000000) then `ret` (C3). Executing it reads address
// 0 -> EXCEPTION_ACCESS_VIOLATION (0xC0000005), reading from 0x00000000. The ret is never
// reached. The stub lives in bridge-allocated memory (no module), so the epitaph will report
// the faulting address as a bare 0x........ rather than acclient+RVA -- expected for a probe.
const stub = Memory.alloc(Process.pageSize);
Memory.protect(stub, Process.pageSize, 'rwx');
stub.writeByteArray([0xA1, 0x00, 0x00, 0x00, 0x00, 0xC3]);

// Frida 17 removed the static Module.getExportByName(mod, name); resolve through the
// module instance instead.
const CreateThread = new NativeFunction(
    Process.getModuleByName('kernel32.dll').getExportByName('CreateThread'),
    'pointer', ['pointer', 'uint', 'pointer', 'pointer', 'uint', 'pointer']);

send({ event: 'arming', stub: stub.toString(),
       note: 'spawning a thread that faults at 0x0 to reach the top-level filter' });

// Give the send() above a moment to flush before the process dies.
const handle = CreateThread(ptr(0), 0, stub, ptr(0), 0, ptr(0));

if (handle.isNull()) {
    // Fail loudly: without the thread nothing crashes, so a caller must not read the
    // run as a successful dump test.
    send({ event: 'error', reason: 'CreateThread returned NULL',
           note: 'no crash thread started -- client NOT crashed, no dump expected' });
} else {
    send({ event: 'thread_created', handle: handle.toString(),
           note: 'client should fault momentarily; check ~/.mattekar/logs for the .dmp' });
}
