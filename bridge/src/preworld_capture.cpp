// preworld_capture.cpp -- ADR 0020 roster, entry, creation, and guarded delete.
//
// The roster snapshot, creation-proposal validation and the native character-generation
// driver live in preworld_capture_<concern>.cpp; this file keeps the operation mailbox,
// its native dispatch and terminal publication, and the public entry points.

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "diag_log.h"
#include "preworld_capture.h"
#include "preworld_capture_internal.h"
#include "preworld_creation.h"
#include "preworld_creation_mutation_policy.h"
#include "preworld_creation_policy.h"
#include "preworld_deletion_policy.h"
#include "preworld_publication_policy.h"
#include "preworld_recovery.h"
#include "window_hide.h"

namespace PreWorldCapturePrivate {
    struct FindWindowContext {
        DWORD pid;
        HWND hwnd;
    };

    BOOL CALLBACK FindGameWindowCallback(HWND hwnd, LPARAM value) {
        FindWindowContext* context =
            reinterpret_cast<FindWindowContext*>(value);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != context->pid) {
            return TRUE;
        }
        wchar_t class_name[64] = {};
        if (GetClassNameW(hwnd, class_name, 64) != 0 &&
                wcscmp(class_name, L"Turbine Device Class") == 0) {
            context->hwnd = hwnd;
            return FALSE;
        }
        return TRUE;
    }

    NativeDispatchOutcome RequestGracefulShutdown() {
        FindWindowContext context = { GetCurrentProcessId(), nullptr };
        EnumWindows(FindGameWindowCallback,
                    reinterpret_cast<LPARAM>(&context));
        if (context.hwnd == nullptr) {
            AcBridge_DiagLog("preworld: SHUTDOWN requested (hwnd found=0, shown=0, posted=0)");
            return NATIVE_DISPATCH_NOT_DISPATCHED;
        }
        // A hidden client closes on WM_CLOSE at the character list (verified live
        // 2026-09-28, #1939), so a client the hide policy owns is closed hidden: the
        // player who quit Mattekar never sees it. A client that does not exit is
        // still shown by the policy's owner: achost shows and re-closes it when UE
        // exits, and a watched requester's exit re-shows it. Any other client is
        // shown first, as before. This never terminates the process.
        const bool bShown = !AcBridge_WindowHidePolicyOwned();
        if (bShown) {
            ShowWindow(context.hwnd, SW_SHOWNORMAL);
        }
        const bool bPosted = PostMessageW(context.hwnd, WM_CLOSE, 0, 0) != FALSE;
        // The durable log otherwise shows only the clean EXIT that follows, with nothing
        // saying the exit was asked for through the pre-world mailbox (#2090).
        AcBridge_DiagLogf("preworld: SHUTDOWN requested (hwnd found=1, shown=%d, posted=%d)",
                          bShown ? 1 : 0, bPosted ? 1 : 0);
        return bPosted ? NATIVE_DISPATCHED : NATIVE_DISPATCH_NOT_DISPATCHED;
    }

    AcBridgeShared* g_shared = nullptr;
    HANDLE g_input_mutex = nullptr;
    uintptr_t g_base = 0;
    AcPreWorldSnapshot g_candidate{};
    AcPreWorldSnapshot g_last_good{};
    AcPreWorldSnapshot g_last_roster{};
    uint64_t g_generation = 0;
    bool g_have_last_good = false;
    bool g_have_last_roster = false;
    AcPreWorldPublicationPolicy g_publication_policy{};
    RecvVerificationFn g_original_recv_verification = nullptr;
    void* g_recv_verification_target = nullptr;
    volatile LONG g_verification_serial = 0;
    volatile LONG g_verification_response = 0;
    volatile LONG g_verification_armed = 0;
    volatile LONG g_verification_in_flight = 0;
    volatile LONG g_verification_shutting_down = 0;

    ActiveOperation g_active{};

    void __fastcall HookedRecvVerification(
            void* self, void*, uint32_t response) {
        InterlockedIncrement(&g_verification_in_flight);
        RecvVerificationFn original = g_original_recv_verification;
        if (InterlockedCompareExchange(
                &g_verification_shutting_down, 0, 0) == 0 &&
            InterlockedCompareExchange(
                &g_verification_armed, 0, 0) != 0) {
            InterlockedExchange(
                &g_verification_response,
                static_cast<LONG>(response));
            InterlockedIncrement(&g_verification_serial);
        }
        if (original) {
            original(self, response);
        }
        InterlockedDecrement(&g_verification_in_flight);
    }

    uint32_t NextNonzero(uint32_t value) {
        ++value;
        return value != 0u ? value : 1u;
    }

    uint64_t Join64(uint32_t lo, uint32_t hi) {
        return static_cast<uint64_t>(lo) |
            (static_cast<uint64_t>(hi) << 32);
    }

    void Split64(uint64_t value, uint32_t* lo, uint32_t* hi) {
        *lo = static_cast<uint32_t>(value);
        *hi = static_cast<uint32_t>(value >> 32);
    }

    uint64_t HashBytes(const void* data, size_t size) {
        const uint8_t* bytes = static_cast<const uint8_t*>(data);
        uint64_t hash = 1469598103934665603ull;
        for (size_t i = 0; i < size; ++i) {
            hash ^= bytes[i];
            hash *= 1099511628211ull;
        }
        return hash;
    }

    bool LockInput() {
        if (!g_input_mutex) return false;
        const DWORD wait = WaitForSingleObject(g_input_mutex, 0);
        return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    }

    void UnlockInput() {
        if (g_input_mutex) ReleaseMutex(g_input_mutex);
    }

    struct InputLock {
        bool held;
        InputLock() : held(LockInput()) {}
        ~InputLock() {
            if (held) UnlockInput();
        }
        void Release() {
            if (held) {
                UnlockInput();
                held = false;
            }
        }
    };

    NativeDispatchOutcome InvokeNative(
            void* ui, uint32_t operation, uint32_t target_gid) {
        __try {
            if (operation == AC_PREWORLD_OPERATION_SELECT) {
                reinterpret_cast<SelectCharacterFn>(
                    g_base + SELECT_CHARACTER_RVA)(ui, target_gid);
            } else if (operation == AC_PREWORLD_OPERATION_ENTER) {
                reinterpret_cast<SelectCharacterFn>(
                    g_base + SELECT_CHARACTER_RVA)(ui, target_gid);
                reinterpret_cast<EnterGameFn>(
                    g_base + ENTER_GAME_RVA)(ui);
            } else if (operation == AC_PREWORLD_OPERATION_SHUTDOWN) {
                return RequestGracefulShutdown();
            } else if (operation == AC_PREWORLD_OPERATION_DELETE) {
                void* player_system =
                    *reinterpret_cast<void**>(
                        g_base + PLAYER_SYSTEM_GLOBAL_RVA);
                if (!player_system) {
                    return NATIVE_DISPATCH_NOT_DISPATCHED;
                }
                reinterpret_cast<DeleteCharacterFn>(
                    g_base + DELETE_CHARACTER_RVA)(
                        player_system, target_gid);
            } else if (operation ==
                    AC_PREWORLD_OPERATION_BEGIN_CREATE) {
                reinterpret_cast<QueueUiModeFn>(
                    g_base + QUEUE_UI_MODE_RVA)(
                        UI_MODE_CHARACTER_GENERATION);
            } else if (operation ==
                    AC_PREWORLD_OPERATION_RANDOMIZE) {
                void* creation_ui = nullptr;
                void* state = nullptr;
                void* page = nullptr;
                uint32_t error = ValidateCreationDispatchObject(
                    operation, &creation_ui, &state, &page);
                if (error != AC_PREWORLD_ERROR_NONE) {
                    g_active.creation_error = error;
                } else {
                    reinterpret_cast<RandomizeCharacterFn>(
                        g_base + RANDOMIZE_CHARACTER_RVA)(
                            state, 0u);
                    if (!UpdateCreationView(page)) {
                        g_active.creation_error =
                            AC_PREWORLD_ERROR_NATIVE_NOT_READY;
                    }
                }
            } else if (operation ==
                    AC_PREWORLD_OPERATION_APPLY_PROPOSAL) {
                void* creation_ui = nullptr;
                void* state = nullptr;
                void* page = nullptr;
                uint32_t error = ValidateCreationDispatchObject(
                    operation, &creation_ui, &state, &page);
                if (error != AC_PREWORLD_ERROR_NONE) {
                    g_active.creation_error = error;
                } else if (g_active.basic_creation_mutation ==
                        AC_PREWORLD_BASIC_MUTATION_NONE) {
                    return NATIVE_DISPATCH_NOT_DISPATCHED;
                } else if (!ApplyCreationProposal(
                        state, page,
                        g_active.creation_request.proposal,
                        g_active.basic_creation_mutation)) {
                    g_active.creation_error =
                        AC_PREWORLD_ERROR_NATIVE_REJECTED;
                } else {
                    AcPreWorldCreationProposal expected{};
                    const bool captured =
                        CaptureExpectedCreationEcho(
                            state, &expected);
                    const bool target_matches =
                        g_active.basic_creation_mutation !=
                                AC_PREWORLD_BASIC_MUTATION_OTHER
                                ? AcPreWorldBasicCreationMutationTargetMatches(
                                      g_active.basic_creation_mutation,
                                      g_active.creation_request.proposal,
                                    expected)
                              : ProposalEchoMatches(
                                    g_active.creation_request.proposal,
                                    expected, false);
                    if (!captured || !target_matches) {
                        return NATIVE_DISPATCH_EXCEPTION;
                    }
                    g_active.expected_creation_echo = expected;
                    g_active.expected_creation_echo_valid = true;
                }
            } else if (operation ==
                    AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
                       operation ==
                    AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) {
                if (!PrepareNativeSubmit(ui)) {
                    g_active.creation_error =
                        AC_PREWORLD_ERROR_NATIVE_NOT_READY;
                }
            } else if (operation ==
                    AC_PREWORLD_OPERATION_CANCEL_CREATE) {
                reinterpret_cast<QueueUiModeFn>(
                    g_base + QUEUE_UI_MODE_RVA)(
                        UI_MODE_CHARACTER_LIST);
            } else {
                return NATIVE_DISPATCH_NOT_DISPATCHED;
            }
            return NATIVE_DISPATCHED;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return NATIVE_DISPATCH_EXCEPTION;
        }
    }

    uint32_t ValidateDispatchObject(void** out_ui) {
        *out_ui = nullptr;
        __try {
            void* flow = *reinterpret_cast<void**>(
                g_base + UI_FLOW_GLOBAL_RVA);
            if (!flow) {
                return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
            }
            const uintptr_t flow_address =
                reinterpret_cast<uintptr_t>(flow);
            const uint32_t mode = *reinterpret_cast<uint32_t*>(
                flow_address + 0x8Cu);
            void* ui = *reinterpret_cast<void**>(
                flow_address + 0x94u);
            const uintptr_t vftable = ui
                ? *reinterpret_cast<uintptr_t*>(ui)
                : 0u;
            if (mode != UI_MODE_CHARACTER_LIST) {
                return AC_PREWORLD_ERROR_MODE_CHANGED;
            }
            if (!ui ||
                vftable !=
                    g_base + CHARACTER_MANAGEMENT_VFTABLE_RVA) {
                return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
            }
            *out_ui = ui;
            return AC_PREWORLD_ERROR_NONE;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            *out_ui = nullptr;
            return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
        }
    }

      void PublishTerminal(uint32_t terminal, uint32_t error) {
          InterlockedExchange(&g_verification_armed, 0);
          AcPreWorldExtension& extension = g_shared->preworld_extension;
        AcPreWorldOperationResultControl& control =
            extension.result_control;
        const uint32_t result_seq = NextNonzero(
            control.result_publish_seq);
        AcPreWorldOperationResult next{};
        next.request_seq = g_active.request_seq;
        next.request_id_lo = g_active.request.request_id_lo;
        next.request_id_hi = g_active.request.request_id_hi;
        next.submitted_bridge_epoch =
            g_active.request.bridge_epoch;
        next.observed_generation_lo =
            extension.snapshot.header.generation_lo;
        next.observed_generation_hi =
            extension.snapshot.header.generation_hi;
        next.operation = g_active.request.operation;
        next.target_gid = g_active.request.target_gid;
        next.terminal_state = terminal;
        next.error_code = error;
          next.native_result = g_active.native_result;
          next.observed_mode = extension.snapshot.header.mode;
          next.observed_selected_gid =
              extension.snapshot.header.selected_gid;
          AcPreWorldCreationResultDetail creation_detail{};
          creation_detail.schema =
              AC_PREWORLD_CREATION_RESULT_SCHEMA;
          if (IsCreationOperation(
                  g_active.request.operation)) {
              creation_detail.flags =
                  AC_PREWORLD_CREATION_RESULT_VALID;
              creation_detail.request_id_lo =
                  g_active.request.request_id_lo;
              creation_detail.request_id_hi =
                  g_active.request.request_id_hi;
              creation_detail.verification_response =
                  g_active.verification_response;
              creation_detail.result_gid =
                  g_active.result_gid;
              if (AcPreWorldCreationShouldPublishReturnedName(
                      terminal, g_active.request.operation,
                      g_active.result_gid,
                      HasTerminatedName(
                          g_active.returned_name))) {
                  memcpy(
                      creation_detail.returned_name,
                      g_active.returned_name,
                      sizeof(creation_detail.returned_name));
                  creation_detail.flags |=
                      AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID;
              }
            if (AcPreWorldCreationShouldFlagAutomaticEntry(
                    terminal, g_active.request.operation,
                    g_active.entered_in_world)) {
                  creation_detail.flags |=
                      AC_PREWORLD_CREATION_RESULT_AUTOMATIC_ENTRY;
              }
          }
          AcBridge_PreWorldResultBegin(&control);
        control.schema = AC_PREWORLD_RESULT_SCHEMA;
        control.flags = AC_PREWORLD_RESULT_TERMINAL;
          control.bridge_epoch = extension.header.bridge_epoch;
          extension.creation.result = creation_detail;
          extension.result = next;
        _ReadWriteBarrier();
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(
                &extension.result.published_seq),
            static_cast<long>(result_seq));
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(
                &control.result_publish_seq),
            static_cast<long>(result_seq));
        AcBridge_PreWorldResultEnd(&control);
        extension.mailbox.terminal_request_seq =
            g_active.request_seq;
        extension.mailbox.terminal_result_seq = result_seq;
        extension.mailbox.terminal_state = terminal;
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_TERMINAL;
        g_active = ActiveOperation{};
    }

    bool DispatchOutcomeIsTerminal() {
        return g_active.dispatched &&
            (g_active.request.operation ==
                   AC_PREWORLD_OPERATION_SHUTDOWN ||
               g_active.creation_error !=
                   AC_PREWORLD_ERROR_NONE ||
               g_active.dispatch_outcome != NATIVE_DISPATCHED);
    }

    void PublishDispatchOutcomeTerminal() {
        if (g_active.creation_error !=
                AC_PREWORLD_ERROR_NONE) {
            uint32_t terminal = AC_PREWORLD_TERMINAL_UNAVAILABLE;
            if (g_active.creation_error ==
                    AC_PREWORLD_ERROR_INVALID_PROPOSAL) {
                terminal = AC_PREWORLD_TERMINAL_INVALID_REQUEST;
            } else if (g_active.creation_error ==
                        AC_PREWORLD_ERROR_NATIVE_REJECTED ||
                       g_active.creation_error ==
                           AC_PREWORLD_ERROR_CREDIT_CONFIRMATION_REQUIRED) {
                terminal = AC_PREWORLD_TERMINAL_REJECTED;
            }
            PublishTerminal(
                terminal, g_active.creation_error);
        } else if (g_active.dispatch_outcome ==
                NATIVE_DISPATCH_NOT_DISPATCHED) {
            PublishTerminal(
                AC_PREWORLD_TERMINAL_CANCELLED_BEFORE_DISPATCH,
                AC_PREWORLD_ERROR_NATIVE_NOT_READY);
        } else if (g_active.dispatch_outcome ==
                       NATIVE_DISPATCH_EXCEPTION) {
            PublishTerminal(
                AC_PREWORLD_TERMINAL_INDETERMINATE,
                AC_PREWORLD_ERROR_NATIVE_EXCEPTION);
        } else if (g_active.dispatch_outcome ==
                       NATIVE_DISPATCHED) {
            // Success means the exact client window accepted the bounded close
            // message. UE waits for the authoritative bridge disconnect before
            // exiting its own process.
            PublishTerminal(
                AC_PREWORLD_TERMINAL_SUCCEEDED,
                AC_PREWORLD_ERROR_NONE);
        } else {
            PublishTerminal(
                AC_PREWORLD_TERMINAL_INDETERMINATE,
                AC_PREWORLD_ERROR_NATIVE_EXCEPTION);
          }
      }

      bool IdentityNameMatches(
              const AcPreWorldIdentity& identity,
              const char* expected) {
          if (!HasTerminatedName(expected)) return false;
          const char* actual =
              (identity.flags &
                   AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID) != 0u
                  ? identity.display_name
                  : identity.raw_name;
          if (actual[0] == '+') ++actual;
          return strcmp(actual, expected) == 0;
      }

      bool ObserveCreationOperation() {
          AcPreWorldExtension& extension =
              g_shared->preworld_extension;
          const uint32_t operation =
              g_active.request.operation;
          const AcPreWorldCreationState& state =
              extension.creation.state;
          if (operation ==
                  AC_PREWORLD_OPERATION_BEGIN_CREATE) {
              if (extension.snapshot.header.mode ==
                      AC_PREWORLD_MODE_CREATING &&
                  CreationStateValid(state)) {
                  PublishTerminal(
                      AC_PREWORLD_TERMINAL_SUCCEEDED,
                      AC_PREWORLD_ERROR_NONE);
                  return true;
              }
              return false;
          }
          if (operation ==
                  AC_PREWORLD_OPERATION_CANCEL_CREATE) {
              if (extension.snapshot.header.mode ==
                      AC_PREWORLD_MODE_CHARACTER_LIST) {
                  PublishTerminal(
                      AC_PREWORLD_TERMINAL_SUCCEEDED,
                      AC_PREWORLD_ERROR_NONE);
                  return true;
              }
              return false;
          }
          if (operation ==
                  AC_PREWORLD_OPERATION_RANDOMIZE) {
              if (CreationStateValid(state) &&
                  Join64(
                      state.header.state_generation_lo,
                      state.header.state_generation_hi) !=
                      g_active.initial_creation_generation) {
                  PublishTerminal(
                      AC_PREWORLD_TERMINAL_SUCCEEDED,
                      AC_PREWORLD_ERROR_NONE);
                  return true;
              }
              return false;
          }
            if (operation ==
                    AC_PREWORLD_OPERATION_APPLY_PROPOSAL) {
                  const uint64_t observed_generation = Join64(
                      state.header.state_generation_lo,
                      state.header.state_generation_hi);
                  if (CreationStateValid(state) &&
                      g_active.expected_creation_echo_valid &&
                      AcPreWorldCreationGenerationAdvanced(
                          g_active.initial_creation_generation,
                          observed_generation) &&
                        AcPreWorldCreationNativeEchoMatches(
                            g_active.expected_creation_echo,
                            state.echo)) {
                CopyReturnedName(
                    state.echo.requested_name,
                    AC_PREWORLD_NAME_MAX);
                  PublishTerminal(
                      AC_PREWORLD_TERMINAL_SUCCEEDED,
                      AC_PREWORLD_ERROR_NONE);
                  return true;
              }
              return false;
          }
          if (operation !=
                  AC_PREWORLD_OPERATION_SUBMIT_CREATE &&
              operation !=
                  AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) {
              return false;
          }

          const LONG serial = InterlockedCompareExchange(
              &g_verification_serial, 0, 0);
          if (serial !=
                  g_active.initial_verification_serial) {
              MemoryBarrier();
              const uint32_t response =
                  static_cast<uint32_t>(
                      InterlockedCompareExchange(
                          &g_verification_response, 0, 0));
                g_active.verification_response = response;
                if (response != 1u) {
                    PublishTerminal(
                        AC_PREWORLD_TERMINAL_REJECTED,
                        response == 3u
                            ? AC_PREWORLD_ERROR_NAME_REJECTED
                            : AC_PREWORLD_ERROR_VERIFICATION_REJECTED);
                    return true;
                }
          }
          if (g_active.verification_response != 1u) {
              return false;
          }
          const AcBridgeFrame& frame = g_shared->buffers[
              g_shared->control.active_index & 1u];
        if ((frame.header.flags & AC_FRAME_IN_WORLD) != 0u &&
            frame.header.player_object_id != 0u &&
            g_have_last_roster) {
            for (uint32_t index = 0u;
                 index < g_last_roster.header.identity_count;
                 ++index) {
                const AcPreWorldIdentity& identity =
                    g_last_roster.identities[index];
                if (AcPreWorldCreationIdentityMatches(
                        identity, frame.header.player_object_id,
                        g_active.returned_name)) {
                    g_active.result_gid = identity.gid;
                    g_active.entered_in_world = true;
                    PublishTerminal(
                        AC_PREWORLD_TERMINAL_SUCCEEDED,
                        AC_PREWORLD_ERROR_NONE);
                    return true;
                }
            }
          }
          if (extension.snapshot.header.mode ==
                  AC_PREWORLD_MODE_CHARACTER_LIST) {
              for (uint32_t index = 0u;
                   index <
                       extension.snapshot.header.identity_count;
                   ++index) {
                  const AcPreWorldIdentity& identity =
                      extension.snapshot.identities[index];
                  if (IdentityNameMatches(
                          identity,
                          g_active.returned_name)) {
                      g_active.result_gid = identity.gid;
                      PublishTerminal(
                          AC_PREWORLD_TERMINAL_SUCCEEDED,
                          AC_PREWORLD_ERROR_NONE);
                      return true;
                  }
              }
          }
          return false;
      }

      void TickOperation(bool allow_dispatch) {
        InputLock lock;
        if (!lock.held) return;
        AcPreWorldExtension& extension = g_shared->preworld_extension;
        AcPreWorldOperationMailbox& mailbox = extension.mailbox;
        const AcPreWorldAcknowledgedResultDisposition ack_disposition =
            AcPreWorldConsumeAcknowledgedResult(
                extension, extension.header.bridge_epoch);
        if (ack_disposition ==
                AC_PREWORLD_ACKNOWLEDGED_RESULT_RECONCILED) {
            // The exact orphaned result was acknowledged before its slot was
            // replaced by the conservative terminal for the accepted request.
            g_active = ActiveOperation{};
        }
        if (g_active.occupied) {
            if (DispatchOutcomeIsTerminal()) {
                PublishDispatchOutcomeTerminal();
                return;
            }
            if (!g_active.dispatched) {
                  void* ui = nullptr;
                  uint32_t dispatch_error = AC_PREWORLD_ERROR_NONE;
                  // #877: every dispatch below calls INTO the client (QueueUiMode,
                  // SelectCharacter/EnterGame, DeleteCharacter, RandomizeCharacter,
                  // submit_create). Doing that mid-scene destroys the render state the
                  // in-flight EndScene is about to finish and kills the client, so a caller
                  // that cannot prove it is off the EndScene stack gets a clean terminal
                  // instead. The roster/catalog publishing above stays fully live.
                  if (!allow_dispatch) {
                      dispatch_error = AC_PREWORLD_ERROR_NATIVE_NOT_READY;
                  } else if (g_active.request.operation !=
                          AC_PREWORLD_OPERATION_SHUTDOWN) {
                      if (IsCreationOperation(
                              g_active.request.operation)) {
                          void* state = nullptr;
                          void* page = nullptr;
                          dispatch_error =
                              ValidateCreationDispatchObject(
                                  g_active.request.operation,
                                  &ui, &state, &page);
                      } else {
                          dispatch_error =
                              ValidateDispatchObject(&ui);
                      }
                }
                if (dispatch_error != AC_PREWORLD_ERROR_NONE) {
                    PublishTerminal(
                        AC_PREWORLD_TERMINAL_UNAVAILABLE,
                        dispatch_error);
                    return;
                }
                if (g_active.request.operation ==
                        AC_PREWORLD_OPERATION_DELETE) {
                    const uint32_t deletion_error =
                        AcPreWorldDeletionValidateEnvelope(
                            extension.snapshot,
                            extension.header.bridge_epoch,
                            g_active.request,
                            g_active.deletion_request);
                    if (deletion_error !=
                            AC_PREWORLD_ERROR_NONE) {
                        PublishTerminal(
                            deletion_error ==
                                    AC_PREWORLD_ERROR_NOT_ELIGIBLE
                                ? AC_PREWORLD_TERMINAL_REJECTED
                                : deletion_error ==
                                      AC_PREWORLD_ERROR_SNAPSHOT_UNAVAILABLE
                                    ? AC_PREWORLD_TERMINAL_UNAVAILABLE
                                    : AC_PREWORLD_TERMINAL_INVALID_REQUEST,
                            deletion_error);
                        return;
                    }
                }
                extension.mailbox.dispatch_state =
                    AC_PREWORLD_DISPATCH_DISPATCHED_AWAITING;
                  g_active.dispatched = true;
                  uint64_t timeout = SELECT_OPERATION_TIMEOUT_MS;
                  if (g_active.request.operation ==
                          AC_PREWORLD_OPERATION_ENTER) {
                      timeout = ENTER_OPERATION_TIMEOUT_MS;
                  } else if (g_active.request.operation ==
                                 AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
                             g_active.request.operation ==
                                 AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) {
                      timeout = SUBMIT_OPERATION_TIMEOUT_MS;
                  } else if (IsCreationOperation(
                                 g_active.request.operation)) {
                      timeout = CREATE_OPERATION_TIMEOUT_MS;
                  } else if (g_active.request.operation ==
                                 AC_PREWORLD_OPERATION_DELETE) {
                      timeout = DELETE_OPERATION_TIMEOUT_MS;
                  }
                  g_active.deadline =
                      GetTickCount64() + timeout;
                lock.Release();
                g_active.dispatch_outcome = InvokeNative(
                    ui, g_active.request.operation,
                    g_active.request.target_gid);
                if (g_active.dispatch_outcome ==
                        NATIVE_DISPATCHED) {
                    g_active.native_result = 1u;
                }
                  if (g_active.request.operation ==
                          AC_PREWORLD_OPERATION_SHUTDOWN ||
                      g_active.creation_error !=
                          AC_PREWORLD_ERROR_NONE ||
                      g_active.dispatch_outcome !=
                        NATIVE_DISPATCHED) {
                    InputLock terminal_lock;
                    if (!terminal_lock.held) {
                        return;
                    }
                    PublishDispatchOutcomeTerminal();
                }
                  return;
              }
              if ((g_active.request.operation ==
                       AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
                   g_active.request.operation ==
                       AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) &&
                  g_active.creation_stage == 1u) {
                  // #877: stage 1 CONTINUES a submit, and SafeAdvanceNativeSubmit below calls
                  // native UI methods (SetNativeText, listeners, DoFinish). That is a dispatch
                  // into the client, so it must not run from the EndScene fallback either.
                  // Report INDETERMINATE rather than UNAVAILABLE: stage 0 already ran, so the
                  // create is partially applied and we cannot claim it never started.
                  if (!allow_dispatch) {
                      PublishTerminal(
                          AC_PREWORLD_TERMINAL_INDETERMINATE,
                          AC_PREWORLD_ERROR_NATIVE_NOT_READY);
                      return;
                  }
                  lock.Release();
                  const uint32_t submit_error =
                      SafeAdvanceNativeSubmit();
                  InputLock submit_lock;
                  if (!submit_lock.held) return;
                if (submit_error != AC_PREWORLD_ERROR_NONE &&
                    submit_error !=
                        AC_PREWORLD_ERROR_NATIVE_NOT_READY) {
                    if (AcPreWorldCreationExceptionIsIndeterminate(
                            submit_error,
                            g_active.creation_stage)) {
                        PublishTerminal(
                            AC_PREWORLD_TERMINAL_INDETERMINATE,
                            submit_error);
                        return;
                    }
                    g_active.creation_error = submit_error;
                      PublishDispatchOutcomeTerminal();
                      return;
                  }
                  if (g_active.creation_stage == 1u) {
                      if (GetTickCount64() >=
                              g_active.deadline) {
                          PublishTerminal(
                              AC_PREWORLD_TERMINAL_INDETERMINATE,
                              AC_PREWORLD_ERROR_TIMEOUT);
                      }
                      return;
                  }
              }
              if (IsCreationOperation(
                      g_active.request.operation)) {
                  if (ObserveCreationOperation()) return;
              } else if (g_active.request.operation ==
                             AC_PREWORLD_OPERATION_DELETE) {
                  if (AcPreWorldDeletionSucceeded(
                          extension.snapshot,
                          g_active.submitted_generation,
                          g_active.request.target_gid)) {
                      PublishTerminal(
                          AC_PREWORLD_TERMINAL_SUCCEEDED,
                          AC_PREWORLD_ERROR_NONE);
                      return;
                  }
              } else if (g_active.request.operation ==
                        AC_PREWORLD_OPERATION_SELECT &&
                extension.snapshot.header.selected_gid ==
                    g_active.request.target_gid) {
                PublishTerminal(
                    AC_PREWORLD_TERMINAL_SUCCEEDED,
                    AC_PREWORLD_ERROR_NONE);
            } else if (g_active.request.operation ==
                    AC_PREWORLD_OPERATION_ENTER) {
                const AcBridgeFrame& frame = g_shared->buffers[
                    g_shared->control.active_index & 1u];
                if ((frame.header.flags & AC_FRAME_IN_WORLD) != 0u &&
                    frame.header.player_object_id ==
                        g_active.request.target_gid) {
                    PublishTerminal(
                        AC_PREWORLD_TERMINAL_SUCCEEDED,
                        AC_PREWORLD_ERROR_NONE);
                }
            }
            if (g_active.occupied &&
                GetTickCount64() >= g_active.deadline) {
                PublishTerminal(
                    AC_PREWORLD_TERMINAL_INDETERMINATE,
                    AC_PREWORLD_ERROR_TIMEOUT);
            }
            return;
        }
        const uint32_t expected = NextNonzero(mailbox.accepted_seq);
        if (mailbox.publish_seq == 0u ||
            mailbox.publish_seq != expected ||
            mailbox.dispatch_state != AC_PREWORLD_DISPATCH_NONE ||
            extension.result.published_seq !=
                mailbox.terminal_ack_seq) {
            return;
        }
        AcPreWorldOperationMailbox request = mailbox;
        mailbox.accepted_seq = mailbox.publish_seq;
        mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_ACCEPTED_NOT_DISPATCHED;
        if (request.request_id_lo == 0u &&
            request.request_id_hi == 0u) {
            // Never publish an unacknowledgeable terminal. Consume a malformed
            // sequence without dispatching or retaining any request payload.
            AcPreWorldRecoveryClearMailbox(
                mailbox, extension.header.bridge_epoch);
            return;
        }
        const uint64_t generation = Join64(
            extension.snapshot.header.generation_lo,
            extension.snapshot.header.generation_hi);
        const bool snapshot_valid =
            (extension.snapshot.header.flags &
                (AC_PREWORLD_SNAPSHOT_VALID |
                 AC_PREWORLD_SNAPSHOT_COMPLETE |
                 AC_PREWORLD_SNAPSHOT_STALE)) ==
                (AC_PREWORLD_SNAPSHOT_VALID |
                 AC_PREWORLD_SNAPSHOT_COMPLETE);
          uint32_t terminal = AC_PREWORLD_TERMINAL_NONE;
          uint32_t error = AC_PREWORLD_ERROR_NONE;
          const bool operation_valid =
              request.operation >= AC_PREWORLD_OPERATION_SELECT &&
              request.operation <=
                  AC_PREWORLD_OPERATION_DELETE;
          const bool creation_operation =
              IsCreationOperation(request.operation);
          const bool proposal_operation =
              request.operation ==
                      AC_PREWORLD_OPERATION_APPLY_PROPOSAL ||
                  request.operation ==
                      AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
                  request.operation ==
                      AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES;
          const uint32_t required_availability =
              request.operation == AC_PREWORLD_OPERATION_SELECT
                  ? AC_PREWORLD_AVAILABLE_SELECT
                  : request.operation == AC_PREWORLD_OPERATION_ENTER
                      ? AC_PREWORLD_AVAILABLE_ENTER
                      : request.operation ==
                              AC_PREWORLD_OPERATION_SHUTDOWN
                          ? AC_PREWORLD_AVAILABLE_SHUTDOWN
                          : request.operation ==
                                  AC_PREWORLD_OPERATION_DELETE
                              ? AC_PREWORLD_AVAILABLE_DELETE
                              : AC_PREWORLD_AVAILABLE_CREATE;
          bool mode_allows_request = false;
          if (request.operation ==
                  AC_PREWORLD_OPERATION_SELECT ||
              request.operation ==
                  AC_PREWORLD_OPERATION_ENTER ||
              request.operation ==
                  AC_PREWORLD_OPERATION_BEGIN_CREATE ||
              request.operation ==
                  AC_PREWORLD_OPERATION_DELETE) {
              mode_allows_request =
                  extension.snapshot.header.mode ==
                      AC_PREWORLD_MODE_CHARACTER_LIST;
          } else if (request.operation ==
                         AC_PREWORLD_OPERATION_SHUTDOWN) {
              mode_allows_request =
                  extension.snapshot.header.mode ==
                      AC_PREWORLD_MODE_CHARACTER_LIST ||
                  extension.snapshot.header.mode ==
                      AC_PREWORLD_MODE_CREATING;
          } else if (creation_operation) {
              mode_allows_request =
                  extension.snapshot.header.mode ==
                      AC_PREWORLD_MODE_CREATING;
          }
        if (request.bridge_epoch != extension.header.bridge_epoch) {
            terminal = AC_PREWORLD_TERMINAL_INVALID_REQUEST;
            error = AC_PREWORLD_ERROR_STALE_BRIDGE_EPOCH;
        } else if (Join64(request.expected_generation_lo,
                          request.expected_generation_hi) != generation) {
            terminal = AC_PREWORLD_TERMINAL_INVALID_REQUEST;
            error = AC_PREWORLD_ERROR_STALE_GENERATION;
        } else if (!operation_valid) {
            terminal = AC_PREWORLD_TERMINAL_INVALID_REQUEST;
            error = AC_PREWORLD_ERROR_INVALID_OPERATION;
          } else if (!snapshot_valid || !mode_allows_request ||
                   (extension.snapshot.header.availability &
                        required_availability) == 0u) {
              terminal = AC_PREWORLD_TERMINAL_UNAVAILABLE;
              error = AC_PREWORLD_ERROR_SNAPSHOT_UNAVAILABLE;
          } else if (creation_operation &&
                     request.target_gid != 0u) {
              terminal = AC_PREWORLD_TERMINAL_INVALID_REQUEST;
              error = AC_PREWORLD_ERROR_INVALID_TARGET;
          } else if (request.operation ==
                         AC_PREWORLD_OPERATION_BEGIN_CREATE &&
                     extension.snapshot.header.active_count >=
                         extension.snapshot.header.allowed_characters) {
              terminal = AC_PREWORLD_TERMINAL_REJECTED;
              error = AC_PREWORLD_ERROR_ROSTER_FULL;
          } else if (request.operation ==
                         AC_PREWORLD_OPERATION_RANDOMIZE &&
                     (!CreationStateValid(
                          extension.creation.state) ||
                      !CreationCatalogValid(
                          extension.creation.catalog))) {
              terminal = AC_PREWORLD_TERMINAL_UNAVAILABLE;
              error = AC_PREWORLD_ERROR_CATALOG_UNAVAILABLE;
          } else if ((request.operation ==
                          AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
                      request.operation ==
                          AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) &&
                     g_original_recv_verification == nullptr) {
              terminal = AC_PREWORLD_TERMINAL_UNAVAILABLE;
              error = AC_PREWORLD_ERROR_NATIVE_NOT_READY;
          } else if (proposal_operation) {
              const AcPreWorldCreationRequest&
                  creation_request =
                      extension.creation.request;
              if (creation_request.request_id_lo !=
                      request.request_id_lo ||
                  creation_request.request_id_hi !=
                      request.request_id_hi) {
                  terminal =
                      AC_PREWORLD_TERMINAL_INVALID_REQUEST;
                  error =
                      AC_PREWORLD_ERROR_INVALID_PROPOSAL;
              } else {
                  error = ValidateCreationProposal(
                      creation_request,
                      extension.creation.catalog,
                      extension.creation.state,
                      request.operation !=
                          AC_PREWORLD_OPERATION_APPLY_PROPOSAL);
                  if (error != AC_PREWORLD_ERROR_NONE) {
                      terminal =
                          AC_PREWORLD_TERMINAL_INVALID_REQUEST;
                  } else if (request.operation !=
                                 AC_PREWORLD_OPERATION_APPLY_PROPOSAL &&
                             !ProposalEchoMatches(
                                 creation_request.proposal,
                                 extension.creation.state.echo,
                                 true)) {
                      terminal =
                          AC_PREWORLD_TERMINAL_INVALID_REQUEST;
                      error =
                          AC_PREWORLD_ERROR_INVALID_PROPOSAL;
                  } else if (request.operation ==
                                 AC_PREWORLD_OPERATION_SUBMIT_CREATE &&
                             extension.creation.state.header.
                                 remaining_attribute_credits != 0u) {
                      terminal = AC_PREWORLD_TERMINAL_REJECTED;
                      error =
                          AC_PREWORLD_ERROR_CREDIT_CONFIRMATION_REQUIRED;
                  } else if (request.operation ==
                                 AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES &&
                             extension.creation.state.header.
                                 remaining_attribute_credits == 0u) {
                      terminal = AC_PREWORLD_TERMINAL_REJECTED;
                      error =
                          AC_PREWORLD_ERROR_CREDIT_CONFIRMATION_REQUIRED;
                  }
              }
          } else if (request.operation ==
                         AC_PREWORLD_OPERATION_SELECT ||
                     request.operation ==
                         AC_PREWORLD_OPERATION_ENTER) {
              const AcPreWorldIdentity* identity =
                  FindIdentity(request.target_gid);
            if (!identity) {
                terminal = AC_PREWORLD_TERMINAL_INVALID_REQUEST;
                error = AC_PREWORLD_ERROR_INVALID_TARGET;
            } else if ((identity->flags &
                        AC_PREWORLD_IDENTITY_ENTER_ELIGIBLE) == 0u) {
                terminal = AC_PREWORLD_TERMINAL_REJECTED;
                error = AC_PREWORLD_ERROR_NOT_ELIGIBLE;
            }
        } else if (request.operation ==
                       AC_PREWORLD_OPERATION_DELETE) {
            error = AcPreWorldDeletionValidateEnvelope(
                extension.snapshot,
                extension.header.bridge_epoch, request,
                extension.deletion_request);
            if (error != AC_PREWORLD_ERROR_NONE) {
                terminal =
                    error == AC_PREWORLD_ERROR_NOT_ELIGIBLE
                        ? AC_PREWORLD_TERMINAL_REJECTED
                        : AC_PREWORLD_TERMINAL_INVALID_REQUEST;
            }
        }
        g_active = ActiveOperation{};
        g_active.occupied = true;
          g_active.request_seq = request.publish_seq;
          g_active.request = request;
          g_active.initial_verification_serial =
              InterlockedCompareExchange(
                  &g_verification_serial, 0, 0);
          InterlockedExchange(&g_verification_armed, 1);
          g_active.initial_creation_generation = Join64(
              extension.creation.state.header.
                  state_generation_lo,
              extension.creation.state.header.
                  state_generation_hi);
            if (proposal_operation) {
                g_active.creation_request =
                    extension.creation.request;
                g_active.basic_creation_mutation =
                    request.operation ==
                            AC_PREWORLD_OPERATION_APPLY_PROPOSAL
                        ? AcPreWorldClassifyBasicCreationMutation(
                              g_active.creation_request.proposal,
                              extension.creation.state.echo)
                        : AC_PREWORLD_BASIC_MUTATION_OTHER;
            }
          if (request.operation ==
                  AC_PREWORLD_OPERATION_DELETE) {
              g_active.deletion_request =
                  extension.deletion_request;
              g_active.submitted_generation = generation;
          }
        if (terminal != AC_PREWORLD_TERMINAL_NONE) {
            PublishTerminal(terminal, error);
        }
    }
}

bool AcBridge_InstallPreWorldHooks() {
    using namespace PreWorldCapturePrivate;
    HMODULE module = AcClientModule();
    if (!module || g_original_recv_verification) {
        return module != nullptr;
    }
    g_recv_verification_target = reinterpret_cast<void*>(
        reinterpret_cast<uintptr_t>(module) +
        RECV_VERIFICATION_RVA);
    InterlockedExchange(&g_verification_shutting_down, 0);
    InterlockedExchange(&g_verification_in_flight, 0);
    if (MH_CreateHook(
            g_recv_verification_target, &HookedRecvVerification,
            reinterpret_cast<LPVOID*>(
                &g_original_recv_verification)) != MH_OK) {
        g_original_recv_verification = nullptr;
        g_recv_verification_target = nullptr;
        return false;
    }
    if (MH_EnableHook(g_recv_verification_target) != MH_OK) {
        MH_RemoveHook(g_recv_verification_target);
        g_original_recv_verification = nullptr;
        g_recv_verification_target = nullptr;
        return false;
    }
    return true;
}

void AcBridge_PreWorldInitialize(
        AcBridgeShared* shared, HANDLE input_mutex) {
    using namespace PreWorldCapturePrivate;
    if (!shared || !input_mutex) return;
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_base = reinterpret_cast<uintptr_t>(
        AcClientModule());
    g_candidate = AcPreWorldSnapshot{};
    g_last_good = AcPreWorldSnapshot{};
    g_last_roster = AcPreWorldSnapshot{};
    g_generation = 0u;
    g_have_last_good = false;
    g_have_last_roster = false;
    g_publication_policy = AcPreWorldPublicationPolicy{};
    g_active = ActiveOperation{};
    InterlockedExchange(&g_verification_armed, 0);

    InputLock lock;
    if (!lock.held) return;
    AcPreWorldExtension& extension =
        shared->preworld_extension;
    const bool retained =
        extension.header.magic ==
            AC_PREWORLD_EXTENSION_MAGIC &&
        extension.header.schema ==
            AC_PREWORLD_EXTENSION_SCHEMA &&
        extension.header.byte_size ==
            sizeof(AcPreWorldExtension) &&
        extension.mailbox.schema ==
            AC_PREWORLD_MAILBOX_SCHEMA &&
        extension.result_control.schema ==
            AC_PREWORLD_RESULT_SCHEMA;
    const uint32_t previous_epoch = retained
        ? extension.header.bridge_epoch : 0u;
    if (!retained) {
        memset(&extension, 0, sizeof(extension));
    }
    uint32_t bridge_epoch =
        shared->inventory_extension.header.bridge_epoch;
    if (bridge_epoch == 0u) {
        bridge_epoch = NextNonzero(previous_epoch);
    }
    extension.header.magic =
        AC_PREWORLD_EXTENSION_MAGIC;
    extension.header.schema =
        AC_PREWORLD_EXTENSION_SCHEMA;
    extension.header.byte_size =
        sizeof(AcPreWorldExtension);
    extension.header.bridge_epoch = bridge_epoch;
    extension.header.snapshot_offset =
        offsetof(AcPreWorldExtension, snapshot);
    extension.header.snapshot_size =
        sizeof(AcPreWorldSnapshot);
    extension.header.mailbox_offset =
        offsetof(AcPreWorldExtension, mailbox);
    extension.header.mailbox_size =
        sizeof(AcPreWorldOperationMailbox);
    extension.header.result_control_offset =
        offsetof(AcPreWorldExtension, result_control);
    extension.header.result_control_size =
        sizeof(AcPreWorldOperationResultControl);
    extension.header.result_offset =
        offsetof(AcPreWorldExtension, result);
    extension.header.result_size =
        sizeof(AcPreWorldOperationResult);
    extension.mailbox.schema =
        AC_PREWORLD_MAILBOX_SCHEMA;
    extension.result_control.schema =
        AC_PREWORLD_RESULT_SCHEMA;
    extension.result_control.bridge_epoch =
        bridge_epoch;
    AcPreWorldRecoverRetainedTransport(
        extension, bridge_epoch);

    AcPreWorldSnapshot unavailable{};
    unavailable.header.schema =
        AC_PREWORLD_SNAPSHOT_SCHEMA;
    unavailable.header.bridge_epoch = bridge_epoch;
    unavailable.header.mode =
        AC_PREWORLD_MODE_UNAVAILABLE;
    unavailable.header.invalid_reason =
        AC_PREWORLD_INVALID_SOURCE_UNAVAILABLE;
    if ((extension.snapshot.header.seq & 1u) != 0u) {
        _InterlockedIncrement(
            reinterpret_cast<long volatile*>(
                &extension.snapshot.header.seq));
    }
    AcBridge_PreWorldSnapshotBegin(
        &extension.snapshot);
    memcpy(
        reinterpret_cast<uint8_t*>(
            &extension.snapshot) + sizeof(uint32_t),
        reinterpret_cast<const uint8_t*>(
            &unavailable) + sizeof(uint32_t),
        sizeof(AcPreWorldSnapshot) - sizeof(uint32_t));
    AcBridge_PreWorldSnapshotEnd(
        &extension.snapshot);
    AcBridge_PreWorldCreationInitialize(
        shared, g_base, bridge_epoch);
}

void AcBridge_TickPreWorld(AcBridgeShared* shared, bool allow_dispatch) {
    using namespace PreWorldCapturePrivate;
    if (!shared || shared != g_shared || !g_base) return;
    PublishCandidate(GatherSnapshot());
    AcBridge_TickPreWorldCreation();
    TickOperation(allow_dispatch);
}

void AcBridge_PreWorldShutdown() {
    using namespace PreWorldCapturePrivate;
    AcBridge_PreWorldCreationShutdown();
    InterlockedExchange(&g_verification_armed, 0);
    InterlockedExchange(&g_verification_shutting_down, 1);
    if (g_recv_verification_target) {
        MH_DisableHook(g_recv_verification_target);
        while (InterlockedCompareExchange(
                   &g_verification_in_flight, 0, 0) != 0) {
            Sleep(1);
        }
        MH_RemoveHook(g_recv_verification_target);
    }
    g_original_recv_verification = nullptr;
    g_recv_verification_target = nullptr;
    g_active = ActiveOperation{};
    g_shared = nullptr;
    g_input_mutex = nullptr;
    g_base = 0u;
}
