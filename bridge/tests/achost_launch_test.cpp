// Native regression tests for launcher readiness, output capture and dialog cleanup.
#include "../tools/achost_launch.h"
#include <cassert>
#include <cstdarg>
#include <cstdio>
#pragma comment(lib, "user32.lib")

static std::string Captured;
static void Capture(const char* Format, ...) {
    char Buffer[1024]{};
    va_list Arguments;
    va_start(Arguments, Format);
    vsnprintf(Buffer, sizeof(Buffer), Format, Arguments);
    va_end(Arguments);
    Captured += Buffer;
    Captured += '\n';
}

static INT_PTR CALLBACK ErrorDialog(HWND Window, UINT Message, WPARAM Word, LPARAM) {
    if (Message == WM_COMMAND && LOWORD(Word) == IDCANCEL) {
        DestroyWindow(Window);
        PostQuitMessage(0);
        return TRUE;
    }
    return FALSE;
}

static HWND CreateErrorFixture(const wchar_t* Label = L"OK", bool bConfirmation = false) {
    // A hidden native #32770 error window and its OK button: no OS focus or cursor changes.
    struct {
        DLGTEMPLATE Dialog;
        WORD Menu;
        WORD Class;
        WORD Title;
    } Template{};
    Template.Dialog.style = WS_POPUP;
    HWND Dialog = CreateDialogIndirectParamW(GetModuleHandleW(nullptr), &Template.Dialog,
                                            nullptr, ErrorDialog, 0);
    assert(Dialog);
    assert(CreateWindowW(L"BUTTON", Label, WS_CHILD, 0, 0, 60, 20, Dialog,
                         reinterpret_cast<HMENU>(IDCANCEL), GetModuleHandleW(nullptr), nullptr));
    if (bConfirmation) {
        assert(CreateWindowW(L"BUTTON", L"Yes", WS_CHILD, 0, 0, 60, 20, Dialog,
                             reinterpret_cast<HMENU>(IDYES), GetModuleHandleW(nullptr), nullptr));
    }
    return Dialog;
}

static int RunDialogFixture() {
    CreateErrorFixture();
    MSG Message{};
    while (GetMessageW(&Message, nullptr, 0, 0) > 0) {
        DispatchMessageW(&Message);
    }
    return 0;
}

int wmain(int Count, wchar_t** Arguments) {
    if (Count == 2 && wcscmp(Arguments[1], L"--output") == 0) {
        for (int Index = 0; Index < 200; ++Index) {
            printf("stdout fixture line %d: enough output to fill the pipe before exit\n", Index);
        }
        fprintf(stderr, "stderr fixture: remote loader timed out\n");
        return 1;
    }
    if (Count == 2 && wcscmp(Arguments[1], L"--dialog") == 0) {
        return RunDialogFixture();
    }
    AcBridgeControl Control{};
    Control.magic = AC_BRIDGE_MAGIC;
    Control.version = AC_BRIDGE_PROTOCOL_VERSION;
    Control.writer_pid = 123;
    Control.status = 0x0b;
    assert(IsHostBridgeReady(Control, 123));
    assert(!IsHostBridgeReady(Control, 456));
    --Control.version;
    assert(!IsHostBridgeReady(Control, 123));
    ++Control.version;
    Control.status = 1; // mapped but not publishing
    assert(!IsHostBridgeReady(Control, 123));
    Control.status = 0x0f; // hook failure
    assert(!IsHostBridgeReady(Control, 123));
    Control.status = 0x0b;
    Control.magic = 0;
    assert(!IsHostBridgeReady(Control, 123));

    wchar_t Exe[MAX_PATH]{};
    assert(GetModuleFileNameW(nullptr, Exe, MAX_PATH));
    const std::wstring Command = L"\"" + std::wstring(Exe) + L"\"";
    const DWORD InjectorResult = RunHostInjector(Command + L" --output", Capture);
    assert(InjectorResult == 1);
    assert(Captured.find("stdout fixture line 199") != std::string::npos);
    assert(Captured.find("stderr fixture: remote loader timed out") != std::string::npos);
    // A nonzero injector is advisory: the validated bridge still accepts the launch.
    Control.magic = AC_BRIDGE_MAGIC;
    assert(IsHostBridgeReady(Control, 123));
    Captured.clear();
    assert(RunHostInjector(L"Z:\\missing-host-injector.exe", Capture) != 0);
    assert(Captured.find("CreateProcess(injector) failed") != std::string::npos);

    HWND Cancel = CreateErrorFixture(L"Cancel");
    AcknowledgeHostClientError(Cancel, GetCurrentProcessId());
    assert(IsWindow(Cancel));
    DestroyWindow(Cancel);
    HWND Confirmation = CreateErrorFixture(L"OK", true);
    AcknowledgeHostClientError(Confirmation, GetCurrentProcessId());
    assert(IsWindow(Confirmation));
    DestroyWindow(Confirmation);
    HWND Foreign = CreateErrorFixture();
    AcknowledgeHostClientError(Foreign, GetCurrentProcessId() + 1);
    assert(IsWindow(Foreign));
    DestroyWindow(Foreign);

    std::wstring DialogCommand = Command + L" --dialog";
    STARTUPINFOW Startup{};
    Startup.cb = sizeof(Startup);
    PROCESS_INFORMATION Child{};
    assert(CreateProcessW(nullptr, DialogCommand.data(), nullptr, nullptr, FALSE,
                          CREATE_NO_WINDOW, nullptr, nullptr, &Startup, &Child));
    CloseHandle(Child.hThread);
    assert(WaitForHostClientExit(Child.hProcess, Child.dwProcessId, 5000));
    DWORD ExitCode = 1;
    assert(GetExitCodeProcess(Child.hProcess, &ExitCode));
    assert(ExitCode == 0);
    CloseHandle(Child.hProcess);

    // A client that exits before its window appears (#1899): the text names the path started,
    // its exit code (a crash's NTSTATUS in hex) and the setting that chooses the client.
    const std::wstring Setting = L"acclient= in C:\\Games\\Mattekar\\MattekarHost.cfg";
    const std::wstring Early = ClientExitedEarlyReason(
        L"C:\\Games\\AC\\acclient.exe", 1, Setting);
    assert(Early.find(L"The legacy client C:\\Games\\AC\\acclient.exe exited before its window "
                      L"appeared (exit code 1).") == 0);
    assert(Early.find(L"set " + Setting + L" to the full path of acclient.exe.") !=
           std::wstring::npos);
    assert(ClientExitedEarlyReason(L"x.exe", 0xC0000135, Setting)
               .find(L"(exit code 0xC0000135)") != std::wstring::npos);
    assert(ClientExitedEarlyReason(L"x.exe", 0, Setting).find(L"(exit code 0)") !=
           std::wstring::npos);
    puts("achost launch tests passed");
    return 0;
}
