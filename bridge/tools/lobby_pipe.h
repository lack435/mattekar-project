#pragma once
// The host's end of the lobby link (ADR 0054, shared/include/ac_lobby_link.h): the named pipe
// MattekarHost.exe creates for the UE app in lobby mode. One instance, local clients only, the
// current user alone. A reader thread queues each received frame's body and signals Arrived();
// the host's main thread takes them and writes replies. Overlapped I/O lets that write share the
// handle with the reader's pending read: on a synchronous handle the two would serialize and a
// write would wait behind the read forever. No frame is ever logged -- a login request carries
// the account password.
#include <windows.h>
#include <stdint.h>

#include <initializer_list>
#include <string>
#include <vector>

#include "lobby_login.h"

namespace native_launcher_login { struct Request; }

namespace lobby_pipe {

using LogFunction = void (*)(const char* Format, ...);

struct Field {
	uint8_t Key = 0;
	std::string Value;  // UTF-8
};

// \\.\pipe\Mattekar.Lobby.<HostPid>
std::wstring PipeName(DWORD HostPid);

// Creates the pipe; false (logged) when it cannot. Call once, before the rest.
bool Create(const std::wstring& Name, LogFunction Log);

// Waits for UE to open the pipe, then starts the reader. False when Ue exited first or the
// connect failed.
bool Connect(HANDLE Ue, bool bVerifyClient = false);

// Set while a received message waits or the link is broken; for WaitForMultipleObjects.
HANDLE Arrived();

// The link ended: UE closed it, a read or write failed, or UE sent a malformed frame.
bool IsBroken();

// The next received message's body and kind (bodies are already checked by AcLobby_Kind).
// False when none is waiting. Clears Arrived() once none is left and the link is not broken.
bool Take(std::vector<uint8_t>& OutBody, uint8_t& OutKind);

// Sends one message; false (and the link marked broken on a write failure) when it was not.
bool Send(uint8_t Kind, std::initializer_list<Field> Fields);

// One-shot native launcher handoff. The serialized credential buffer is scrubbed after sending.
bool SendLauncherLogin(const native_launcher_login::Request& Login);

// `Text` as UTF-8, cut to a whole character within one field.
std::string Text(const std::wstring& Text);

// A field of a received body decoded from UTF-8; an absent field reads as empty. False when it
// is present but not valid UTF-8.
bool ReadField(const std::vector<uint8_t>& Body, uint8_t Key, std::wstring& OutValue);

// A LOGIN body's fields, checked. Empty when the login can be attempted, else the sentence for
// the player. The password is registered with the crash-dump scrub before anything can refuse
// the request, and the decoded copy is zeroed either way. A login that asks for Decal is refused
// here when Decal cannot load (decal_inject::Locate); otherwise OutLogin.DecalInject names it.
std::wstring ReadLogin(const std::vector<uint8_t>& Body, lobby_login::Login& OutLogin,
                       std::wstring& OutServerName);

}  // namespace lobby_pipe
