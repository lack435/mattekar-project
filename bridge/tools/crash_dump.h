#pragma once
// A crash dump for Mattekar's own native processes, the host and the front door (#3539). Arm()
// installs an unhandled-exception filter that writes a MiniDumpNormal dump to CrashDirectory() as
// <process>-<version>-<pid>-<date>-<time>.dmp, then blanks every copy of the account password in
// the file before anything else can read it. A dump on disk is therefore already clean, whichever
// account a later launch uses. The front door offers it on the next launch
// (OfferPendingCrashReports); nothing is sent without the player's yes.
#include <string>

namespace crash_dump {

// Arms the filter for `Process` (crash_report::kHostProcess or kFrontDoorProcess) running release
// `Version`, with the launch's `Password` (empty when there is none). Arms nothing when the
// password cannot be blanked safely (crash_report::BlankableForms) or there is no profile folder:
// the process then crashes as it would without this. Call once, early.
void Arm(const wchar_t* Process, const std::wstring& Version, const std::wstring& Password);

// Adds a password the process learned after Arm (a lobby login, ADR 0054) to the ones a dump is
// blanked of; the earlier ones stay, since copies of them may linger in freed memory. A password
// that cannot be blanked safely turns dumps off for the rest of the run. Does nothing unarmed.
void AddPassword(const std::wstring& Password);

}  // namespace crash_dump
