#pragma once
// The entry points for crash reports (crash_report.cpp): the host's for a crashed legacy client,
// and the front door's for crash dumps the host or the front door left.
#include <windows.h>

#include <functional>
#include <string>

#include "crash_report.h"

namespace crash_report {

using LogFunction = std::function<void(const std::string&)>;

// After client `ClientPid` (started at `ClientStarted`) exited: when the bridge wrote a minidump
// for it, ask the player whether to send it and, on yes, send it with the bridge's log, every
// copy of `Password` blanked first. Does nothing when there is no minidump, and offers nothing
// when the password is too short to blank safely or cannot be encoded for blanking.
void OfferClientCrashReport(const ReleaseIdentity& Release, unsigned long ClientPid,
	const FILETIME& ClientStarted, const std::wstring& Password, const LogFunction& Log);

// %USERPROFILE%\.mattekar\logs, where the bridge and crash_dump.h write dumps; empty without a
// profile.
std::wstring CrashDirectory();

// The front door at launch: when the host or the front door left crash dumps (crash_dump.h) from
// an earlier run, ask the player once whether to send them, tagged with each dump's version and
// `Channel`, then delete each one whatever the answer. Does nothing when there are none.
void OfferPendingCrashReports(const std::wstring& Channel, const LogFunction& Log);

}  // namespace crash_report
