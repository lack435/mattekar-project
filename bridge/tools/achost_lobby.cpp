// achost_lobby.cpp -- MattekarHost's lobby mode (ADR 0054): UE first, then a client per login
// UE sends over the lobby pipe, and back to the lobby when an attempt ends. Started by wmain
// (achost.cpp) when there is no launcher login to forward.

#include <windows.h>
#include <stdint.h>
#include <algorithm>
#include <initializer_list>
#include <string>
#include <vector>
#include "ac_bridge_protocol.h"
#include "ac_lobby_link.h"
#include "achost_internal.h"
#include "achost_launch.h"
#include "crash_report_offer.h"
#include "lobby_login.h"
#include "lobby_pipe.h"

namespace AcHostPrivate {

    // ---- lobby mode (ADR 0054) -------------------------------------------------
    static bool IsUeAlive() {
        return g_ue && WaitForSingleObject(g_ue, 0) != WAIT_OBJECT_0;
    }

    // Lobby mode's end of an attempt: close the client (WM_CLOSE only; hidden first, then shown
    // so the player can answer a native dialog) unless this thread's teardown already ran
    // (bTornDown), wait however long it takes to be gone, and re-arm. False when a console
    // shutdown owns the process now.
    static bool EndLobbyClient(const Config& cfg, bool bTornDown) {
        if (!bTornDown) {
            GracefulCloseClient(10000, cfg.hide);
        }
        while (g_child && !WaitForHostClientExit(g_child, g_childPid, 1000)) {
            if (LoadState(&g_shutdownRequested) != 0) {
                return false;
            }
        }
        return ResetChildForNextLogin();
    }

    // Takes waiting messages, zeroing each body (a login carries the password) once `Handle`
    // has seen it; `Handle` returns false to leave the rest queued.
    template <typename HandlerType>
    static void DrainLobby(HandlerType Handle) {
        std::vector<uint8_t> Body;
        uint8_t Kind = 0;
        while (lobby_pipe::Take(Body, Kind)) {
            const bool bMore = Handle(Kind, Body);
            std::fill(Body.begin(), Body.end(), static_cast<uint8_t>(0));
            if (!bMore) {
                return;
            }
        }
    }

    // Lobby mode: UE first, then a client per login request, until UE goes away.
    int RunLobby(const Config& cfg, const std::wstring& InstallRoot, const std::wstring& exedir,
                 const std::optional<crash_report::ReleaseIdentity>& Release,
                 const std::wstring& ClientSetting) {
        const std::wstring PipeName = lobby_pipe::PipeName(GetCurrentProcessId());
        if (!lobby_pipe::Create(PipeName, Log)) {
            return FailLaunch(L"Mattekar could not open its login link.");
        }
        if (!LaunchUe(cfg, InstallRoot, exedir, Release, L" -MattekarBackend=retail -MattekarLobby=" + PipeName)) {
            return FailLaunch(L"The Mattekar game could not be started.");
        }
        if (!lobby_pipe::Connect(g_ue)) {
            Log("[host] UE did not open the lobby link (it exited, or the connect failed)");
            CloseUe();
            return 0;
        }
        Log("[host] lobby link open; waiting for a login");
        lobby_pipe::Send(AC_LOBBY_HELLO, {{AC_LOBBY_FIELD_VERSION, std::to_string(AC_LOBBY_LINK_VERSION)}});
        for (;;) {
            // Idle: no client. Wait for a login, UE's exit, or the link breaking.
            HANDLE IdleWaits[2] = {g_ue, lobby_pipe::Arrived()};
            if (WaitForMultipleObjects(2, IdleWaits, FALSE, INFINITE) != WAIT_OBJECT_0 + 1 ||
                !IsUeAlive()) {
                Log("[host] UE client exited; no client to close");
                return 0;
            }
            bool bLogin = false;
            lobby_login::Login Login;
            std::wstring ServerName, Problem;
            DrainLobby([&](uint8_t Kind, const std::vector<uint8_t>& Body) {
                if (Kind != AC_LOBBY_LOGIN) {
                    Log("[host] lobby link: ignoring message %u with no client running", Kind);
                    return true;
                }
                bLogin = true;
                Problem = lobby_pipe::ReadLogin(Body, Login, ServerName);
                return false;
            });
            if (!bLogin) {
                if (lobby_pipe::IsBroken()) {
                    Log("[host] lobby link broken with UE running; closing UE");
                    CloseUe();
                    return 0;
                }
                continue;
            }
            if (!Problem.empty()) {
                Log("[host] lobby login refused: %s", Utf8(Problem).c_str());
                lobby_pipe::Send(AC_LOBBY_FAILED, {{AC_LOBBY_FIELD_TEXT, lobby_pipe::Text(Problem)}});
                continue;
            }
            const std::wstring Endpoint = lobby_login::Endpoint(Login);
            Log("[host] lobby login for server '%s' at %s (%s)", Utf8(ServerName).c_str(),
                Utf8(Endpoint).c_str(), Login.Kind == lobby_login::Emulator::Ace ? "ACE" : "GDLE");
            const std::wstring AccountScope = DerivePresentationScope(Endpoint, Login.Account, nullptr);
            SetPresentationScopes(Endpoint, Login.Account, std::wstring());

            // Calls the attempt off when UE goes, the link breaks, or UE asks to close.
            bool bCloseRequested = false;
            ClientStartHooks Hooks;
            Hooks.bFailWhenDisconnected = true;
            Hooks.DecalInject = Login.DecalInject;
            if (!Login.DatDirectory.empty()) Hooks.DatDirectory = Login.DatDirectory;
            Hooks.OnPhase = [](const char* Name, const char* Text) {
                lobby_pipe::Send(AC_LOBBY_STATUS, {{AC_LOBBY_FIELD_PHASE, Name}, {AC_LOBBY_FIELD_TEXT, Text}});
            };
            Hooks.IsCancelled = [&bCloseRequested]() {
                DrainLobby([&bCloseRequested](uint8_t Kind, const std::vector<uint8_t>&) {
                    if (Kind == AC_LOBBY_CLOSE_CLIENT) {
                        bCloseRequested = true;
                    } else {
                        Log("[host] lobby link: ignoring message %u during a login", Kind);
                    }
                    return true;
                });
                return bCloseRequested || lobby_pipe::IsBroken() || !IsUeAlive();
            };
            std::wstring Reason;
            const ClientStart Start = StartClient(cfg, lobby_login::ClientArguments(Login), "lobby",
                                                  ClientSetting, false, Hooks, Reason);
            enum class Outcome { Failed, ClientExited, CloseRequested, UeGone };
            Outcome Result = Outcome::Failed;
            if (Start == ClientStart::Ended && LoadState(&g_shutdownRequested) != 0) {
                return AwaitConsoleShutdown();
            }
            if (Start == ClientStart::Started) {
                lobby_pipe::Send(AC_LOBBY_READY, {{AC_LOBBY_FIELD_ACCOUNT_SCOPE, Utf8(AccountScope)}});
                Log("[host] running; monitoring client pid %lu + UE client", g_childPid);
                Result = Outcome::UeGone;  // also a failed wait
                for (bool bWatching = true; bWatching; ) {
                    HANDLE Waits[3] = {g_child, g_ue, lobby_pipe::Arrived()};
                    const DWORD Wait = WaitForMultipleObjects(3, Waits, FALSE, INFINITE);
                    bWatching = Wait == WAIT_OBJECT_0 + 2;
                    if (Wait == WAIT_OBJECT_0) {
                        Result = Outcome::ClientExited;
                    }
                    DrainLobby([&](uint8_t Kind, const std::vector<uint8_t>&) {
                        if (Kind == AC_LOBBY_CLOSE_CLIENT && bWatching) {
                            Result = Outcome::CloseRequested;
                            bWatching = false;
                        } else {
                            Log("[host] lobby link: ignoring message %u while a client runs", Kind);
                        }
                        return true;
                    });
                    if (bWatching && lobby_pipe::IsBroken()) {
                        bWatching = false;  // UE gone
                    }
                }
            }
            if (Result == Outcome::UeGone) {
                Log("[host] UE client exited or its link broke; closing acclient");
                GracefulCloseClient(10000, cfg.hide);
                CloseUe();
                return 0;
            }
            if (Result == Outcome::Failed && Start == ClientStart::Ended) {
                // Ended without a console shutdown is a failed resume, which this thread
                // already tore down (the frozen child is ended and reaped).
                Reason = L"The legacy client could not be started.";
            }
            if (Result == Outcome::Failed) {
                Log("[host] lobby login failed: %s", Utf8(Reason).c_str());
            } else if (Result == Outcome::ClientExited) {
                Log("[host] client exited; back to the lobby");
                // A player install offers to report a crash the bridge caught (never a developer's host).
                if (Release) {
                    FILETIME started{}, exited{}, kernel{}, user{};
                    GetProcessTimes(g_child, &started, &exited, &kernel, &user);
                    crash_report::OfferClientCrashReport(*Release, g_childPid, started, Login.Password,
                        [](const std::string& line) { Log("%s", line.c_str()); });
                }
            } else {
                Log("[host] UE asked to close the client; back to the lobby");
            }
            // For a client that exited, this claims the teardown the re-arm requires and posts
            // nothing (there is no window left).
            if (!EndLobbyClient(cfg, Start == ClientStart::Ended)) {
                return AwaitConsoleShutdown();
            }
            if (!IsUeAlive() || lobby_pipe::IsBroken()) {
                Log("[host] UE is gone; closing");
                CloseUe();
                return 0;
            }
            if (Result == Outcome::Failed) {
                lobby_pipe::Send(AC_LOBBY_FAILED, {{AC_LOBBY_FIELD_TEXT, lobby_pipe::Text(Reason)}});
            } else {
                lobby_pipe::Send(AC_LOBBY_CLIENT_CLOSED, {{AC_LOBBY_FIELD_TEXT, Result == Outcome::ClientExited
                    ? "The game client closed: the server connection ended or the client stopped."
                    : "Logged out."}});
            }
            Log("[host] waiting for a login");
        }
    }

} // namespace AcHostPrivate
