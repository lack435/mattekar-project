// dialog_log.h -- name every retail error dialog in the bridge log (#4079).
//
// Every retail error dialog goes through PlatformString::DisplayFinalString's `call [0x8373AC]`,
// the client's MessageBoxW pointer (its unicows-layer stub). A dialog freezes the client's frame
// until it is answered, and the display-reset dialogs then end in exit(1), whose stack is the
// same as a graceful close (re/offsets/display-reset.md). Without this the log shows only that
// frames stopped, then that the process exited (#3937 took a full dump to name the dialog).
//
// For the bridge's lifetime the slot holds a gate (memory the bridge never frees) that calls a
// logger: it writes the dialog's caption and text, the device and session state, and the client
// return addresses on the stack (which retail path raised it), then shows the dialog exactly as
// retail would. Eject points the gate and the slot back at the client's own pointer
// (present_hook.cpp's leaf table).
#pragma once

#include <windows.h>
#include <stdint.h>

// Install at attach. False (the call site or slot did not match this client) leaves dialogs
// unlogged and changes nothing.
bool AcBridge_InstallDialogLog();
// Restore the client's pointer under the eject park. Refuses (false) while any call is inside the
// gate (an open dialog), whatever its thread.
bool AcBridge_RemoveDialogLog(DWORD renderThreadId);
// Once a frame: a slot rebound past the gate (the client's unicows stub binding itself on a
// call that went straight to it, e.g. one that started during an unload later rolled back) is
// taken as the client's pointer and routed through the gate again.
void AcBridge_DialogLogTick();
// Bracket the bridge's own forced display change, so its dialogs say so (client_display.cpp).
void AcBridge_DialogLogNoteForcedChange(bool bActive);
// Hold the retail dialogs this thread raises until the matching end: each is logged and answered
// OK without being shown (retail discards the answer). The bridge's device rebuild calls retail's
// presentation setup, whose failures raise a modal Game Error that stops the client's frame until
// someone answers it (#4934); held, a failure is a log line and the rebuild backs out to retry.
// False (nothing held) when the logger is not installed.
bool AcBridge_DialogLogHoldBegin();
// Ends the hold; returns how many dialogs it held.
uint32_t AcBridge_DialogLogHoldEnd();
