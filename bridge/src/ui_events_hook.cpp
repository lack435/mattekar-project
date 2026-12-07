// ui_events_hook.cpp -- capture client combat notifications, magic combat text,
// and the selected-target health push (ADR 0013 Phase 7 UI, protocol v28+).
//
// Read-only arg-capture hooks (same MinHook mechanism + __try/__except + POD
// pattern as playscript_hook / input_apply): capture the args, push a typed
// AcUiEvent onto a local ring (drained into the shared AcUiEvents ring on the
// publish tick), and call the original. RVAs live-verified by the ADR 0013 P0
// spike (#267, re/offsets/ui-semantic-events.md):
//
//   HandleAttackerNotificationEvent 0x16C160 thiscall
//     (this; PStringBase<char>* target_name, DAMAGE_TYPE dtype, double php,
//      int hp, int critical, __int64 conditions)             -- YOU hit them
//   HandleDefenderNotificationEvent 0x16D670 thiscall
//     (this; PStringBase<char>* attacker_name, DAMAGE_TYPE dtype, double php,
//      int hp, int part, int critical, __int64 conditions)   -- they hit YOU
//   HandleEvasionAttackerNotificationEvent 0x16D4F0 thiscall (this; name) -- they evaded you
//   HandleEvasionDefenderNotificationEvent 0x16D370 thiscall (this; name) -- you evaded them
//   Handle_Combat__QueryHealthResponse    0x16B2A0 thiscall
//     (this; uint target, float health) -> uint            -- selected-target health push
//   ClientUISystem::Handle_Item_QueryItemManaResponse 0x164D80 thiscall
//     (this; uint iid, float mana_fraction, int success) -> uint -- selected-item mana (v186)
//
// The notification handlers pass a PStringBase<char>* (a smart pointer): the inline
// name bytes are at (*arg)+0x14 (P0 cracked this layout). other_iid stays 0 -- these
// leaves carry a NAME, not an iid. SetAppraiseInfo is the pinned cdecl two-argument
// appraisal receive leaf; v29 copies its typed AppraisalProfile synchronously into a
// pointer-free semantic record (profile/property layout live-verified 2026-07-12). The
// AppraisalProfile decoders it calls live in ui_events_hook_appraisal.cpp.

#include <windows.h>
#include "client_module.h"
#include "examine_text_capture.h"
#include "item_examine_capture.h"
#include "item_use_capture.h"
#include "item_lines_capture.h"
#include "inscription_capture.h"
#include <stdint.h>
#include <string.h>
#include <intrin.h>
#pragma intrinsic(_ReturnAddress)
#include "MinHook.h"
#include "combat_text_wire.h"
#include "diag_log.h"
#include "system_text_wire.h"
#include "magic_combat_text.h"
#include "vital_text.h"
#include "object_walk.h"
#include "present_hook.h"
#include "ui_events_hook.h"
#include "ui_events_hook_internal.h"
#include "spell_hit_target.h"

namespace {
    const uint32_t ATTACKER_NOTIFY_RVA  = 0x16C160;
    const uint32_t DEFENDER_NOTIFY_RVA  = 0x16D670;
    const uint32_t EVASION_ATTACKER_RVA = 0x16D4F0;
    const uint32_t EVASION_DEFENDER_RVA = 0x16D370;
    const uint32_t VICTIM_NOTIFY_RVA    = 0x16D160;
    // v109: HandleVictimNotificationEvent's two callers in the game-event dispatch (live,
    // re/offsets/chat.md): the killer notification returns to 0x15C7CB ("<name>'s last strength
    // withers before you!"), the victim notification to 0x15C7B2 ("The force of <name>'s assault
    // flattens you!").
    const uint32_t KILLER_NOTIFY_RETURN_RVA = 0x15C7CB;
    const uint32_t QUERY_HEALTH_RVA     = 0x16B2A0;
    // v186 (#5403): ClientUISystem::Handle_Item_QueryItemManaResponse, game event 0x0264's handler
    // (CM_Item::DispatchUI_QueryItemManaResponse calls it). thiscall(this, uint iid, float fraction,
    // int success) -> 0, `ret 0x0C`; it only forwards to CM_Item::SendNotice_UpdateItemMana. The
    // prologue is the first two loads of its stack arguments (re/offsets/ui-semantic-events.md).
    const uint32_t QUERY_ITEM_MANA_RVA  = 0x164D80;
    const uint8_t QUERY_ITEM_MANA_PROLOGUE[] = { 0x8B, 0x54, 0x24, 0x0C, 0x8B, 0x4C, 0x24, 0x08 }; // mov edx,[esp+C]; mov ecx,[esp+8]
    const uint32_t SET_APPRAISE_RVA     = 0x2B05B0;
    const uint32_t HEAR_SPEECH_RVA      = 0x172070;
    const uint32_t HEAR_DIRECT_RVA      = 0x172370;
    const uint32_t TEXTBOX_STRING_RVA   = 0x181570;
    // v105: ClientSystem::AddTextToScroll, the sink every line the client shows passes through
    // (chat window and, for chat type 0x1A, the centre-screen gmSpewBoxUI). Proved live by
    // re/tools/frida/screen_text_probe.js: thiscall(this, PStringBase<ushort>* text, uint chat_type,
    // bool toPlugin, uint windowId), `ret 0x10`; the PStringBase's one word points at the UTF-16 text.
    const uint32_t ADD_TEXT_TO_SCROLL_RVA = 0x1649F0;
    const uint8_t ADD_TEXT_TO_SCROLL_PROLOGUE[] = { 0x81, 0xEC, 0x48, 0x09, 0x00, 0x00 }; // sub esp,0x948
    // v120 (#2261): gmCCommunicationSystem::uiChatInterfaceProvider::OnSendToRoom, the TurbineChat room
    // receive (called from the chat DLL on the render thread; its one AddTextToScroll call returns to
    // 0x18B55B). Proved live by re/tools/frida/room_sender_probe.js: __stdcall, six stack words
    // (provider, room id, wchar* sender name, wchar* text, 0x0C, pointer to the sender id), `ret 0x18`;
    // the prologue overwrites ECX before reading it, so no register argument.
    const uint32_t ON_SEND_TO_ROOM_RVA = 0x18B3C0;
    const uint8_t ON_SEND_TO_ROOM_PROLOGUE[] = { 0x83, 0xEC, 0x1C, 0x8B, 0x4C, 0x24, 0x34 }; // sub esp,1C; mov ecx,[esp+34]
    // v124 (#2330): ClientCommunicationSystem::Handle_Communication__HearEmote, the emote receive (its one
    // AddTextToScroll call, type 0x0C, returns to 0x17DD69). Proved live by re/tools/frida/emote_sender_probe.js:
    // thiscall(this, uint32 sender id, AC1Legacy::PStringBase<char>* sender name, AC1Legacy::PStringBase<char>*
    // text), `ret 0x0C`; each string is one word pointing at its ref buffer, the text at +0x14.
    const uint32_t HEAR_EMOTE_RVA = 0x17D9B0;
    const uint8_t HEAR_EMOTE_PROLOGUE[] = { 0x83, 0xEC, 0x20, 0x8B, 0x44, 0x24, 0x24 }; // sub esp,20; mov eax,[esp+24]
    const uint32_t LEGACY_STRING_TEXT_OFFSET = 0x14;
    const uint32_t SYSTEM_TEXT_MAX_UNITS = 2048; // v109: AC_UI_SYSTEM_TEXT_MAX bytes can hold at most this many
    const uint32_t CHAT_TYPE_MAGIC      = 0x07;

    CRITICAL_SECTION g_cs;
    bool g_csInit = false;

    // Local capture ring (bounded; drops oldest under burst, same as the play-script ring).
    const uint32_t CAP = 256;
    AcUiEvent g_buf[CAP];
    uint32_t g_head = 0, g_count = 0;

    // ADR 0017 P9b1 item-detail capture queue. Separate from the UI-event ring because
    // the records are 1 KiB each; 32 is ample for a burst of retail examines between two
    // render ticks. Drop-OLDEST so a burst cannot starve the newest record, and every
    // drop is counted -- an unobservable drop is indistinguishable from an appraisal
    // that never happened.
    const uint32_t DETAIL_CAP = 32;
    AcItemDetailRecord g_detailBuf[DETAIL_CAP];
    AcItemExamineRecord g_examineBuf[DETAIL_CAP];
    AcItemUseRecord g_useBuf[DETAIL_CAP]; // v157 (#3832), beside each detail record
    AcItemInscriptionRecord g_inscriptionBuf[DETAIL_CAP]; // v161 (#4010), likewise
    AcItemLinesRecord g_linesBuf[DETAIL_CAP]; // v164 (#4641), likewise
    uint32_t g_detailHead = 0, g_detailCount = 0, g_detailDropped = 0;

    // Latest selected-target health push (target iid + fraction), for the selection channel.
    uint32_t g_healthTarget = 0;
    float    g_health = 0.0f;
    bool     g_healthValid = false;

    // Latest item-mana answer (v186): its iid, fraction and success, for the selection channel.
    uint32_t g_manaItem = 0;
    float    g_mana = 0.0f;
    bool     g_manaSucceeded = false;
    bool     g_manaValid = false; // an answer has been captured

    // Copy a PStringBase<char>* argument's inline text into dst as UTF-8 (v109: the client's bytes are
    // the server's Windows-1252), NUL-terminated and cut before a character that would not fit whole.
    // Every source byte yields at least one output byte, so the read stops within cap source bytes.
    // SEH-guarded: a mid-transition string leaves dst empty.
    void CopyPName(void* namePtr, char* dst, uint32_t cap) {
        if (cap == 0) return;
        dst[0] = 0;
        if (!namePtr) return;
        __try {
            uintptr_t block = *reinterpret_cast<uintptr_t*>(namePtr);
            if (!block) return;
            const char* src = reinterpret_cast<const char*>(block + UiEventsHookPrivate::PSTR_INLINE);
            AcCombatTextWire::CopyCp1252ToUtf8(src, cap, dst, cap);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            dst[0] = 0;
        }
    }

    void CopyText(const char* src, char* dst, uint32_t cap) {
        if (cap == 0) return;
        dst[0] = 0;
        if (!src) return;
        // src is UTF-8 (a parsed name from CopyPName's output): copy whole characters only.
        uint32_t i = 0;
        while (src[i]) {
            const uint8_t lead = static_cast<uint8_t>(src[i]);
            const uint32_t length = lead >= 0xF0u ? 4u : lead >= 0xE0u ? 3u : lead >= 0xC0u ? 2u : 1u;
            if (i + length > cap - 1) break;
            uint32_t byte = 0;
            for (; byte < length && src[i + byte]; ++byte) dst[i + byte] = src[i + byte];
            if (byte < length) break;
            i += length;
        }
        dst[i] = 0;
    }

    // Guard the client-owned packet read. The pure decoder validates bounds and is unit-tested.
    bool CopyPackedText(void* packed, uint32_t available, char* dst, uint32_t cap) {
        if (cap == 0) return false;
        dst[0] = 0;
        if (!packed || available < 2) return false;
        __try {
            return AcCombatTextWire::Copy(packed, available, dst, cap);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            dst[0] = 0;
            return false;
        }
    }

    void PushEvent(const AcUiEvent* ev) {
        if (!g_csInit) return;
        EnterCriticalSection(&g_cs);
        g_buf[(g_head + g_count) % CAP] = *ev;
        if (g_count < CAP) ++g_count; else g_head = (g_head + 1) % CAP;
        LeaveCriticalSection(&g_cs);
    }

    void PushDetail(const AcItemDetailRecord* rec, const AcItemExamineRecord* examine, const AcItemUseRecord* use,
                    const AcItemInscriptionRecord* inscription, const AcItemLinesRecord* lines) {
        if (!g_csInit) return;
        EnterCriticalSection(&g_cs);
        g_detailBuf[(g_detailHead + g_detailCount) % DETAIL_CAP] = *rec;
        g_examineBuf[(g_detailHead + g_detailCount) % DETAIL_CAP] = *examine;
        g_useBuf[(g_detailHead + g_detailCount) % DETAIL_CAP] = *use;
        g_inscriptionBuf[(g_detailHead + g_detailCount) % DETAIL_CAP] = *inscription;
        g_linesBuf[(g_detailHead + g_detailCount) % DETAIL_CAP] = *lines;
        if (g_detailCount < DETAIL_CAP) {
            ++g_detailCount;
        } else {
            g_detailHead = (g_detailHead + 1) % DETAIL_CAP;
            ++g_detailDropped;
        }
        LeaveCriticalSection(&g_cs);
    }


    // Build + push a combat record. `part` is -1 when absent (attacker/evasion paths).
    // `conditions` is the handler's attack-condition word (AcUiCombatConditions, v110).
    void PushCombat(uint32_t flags, void* namePtr, uint32_t dtype, double php,
                    int hp, int part, uint32_t conditions = 0u) {
        AcUiEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = AC_UI_EVENT_COMBAT;
        ev.flags = flags;
        ev.u.combat.other_iid = 0; // notification handlers pass a name, not an iid
        ev.u.combat.attack_conditions = conditions & AC_UI_COMBAT_CONDITION_MASK;
        if (flags & AC_UI_COMBAT_EVASION) {
            // Evasion carries no damage: dtype/amount/fraction zeroed, hit_part absent (-1).
            ev.u.combat.damage_type = 0;
            ev.u.combat.amount = 0;
            ev.u.combat.health_fraction = 0.0f;
            ev.u.combat.hit_part = -1;
        } else {
            ev.u.combat.damage_type = dtype;
            ev.u.combat.amount = hp;
            float f = static_cast<float>(php);
            if (f < 0.0f) f = 0.0f; else if (f > 1.0f) f = 1.0f;
            ev.u.combat.health_fraction = f;
            ev.u.combat.hit_part = part;
        }
        CopyPName(namePtr, ev.u.combat.name, AC_UI_NAME_MAX);
        PushEvent(&ev);
    }

    // A magic line's record. v129 (#2409): the damage type its verb names, and your hit waits for its
    // projectile to say which creature it was (spell_hit_target.h).
    void PushResolvedCombat(uint32_t flags, const char* name, uint32_t damageType,
                            uint32_t amount, float healthFraction, uint32_t conditions) {
        AcUiEvent ev{};
        ev.type = AC_UI_EVENT_COMBAT;
        ev.flags = flags;
        ev.u.combat.damage_type = damageType;
        ev.u.combat.amount = static_cast<int32_t>(amount);
        ev.u.combat.health_fraction = healthFraction;
        ev.u.combat.hit_part = -1;
        ev.u.combat.attack_conditions = conditions & AC_UI_COMBAT_CONDITION_MASK;
        CopyText(name, ev.u.combat.name, AC_UI_NAME_MAX);
        if (flags & AC_UI_COMBAT_OUTGOING) {
            AcBridge_QueueSpellHit(ev);
        } else {
            PushEvent(&ev);
        }
    }

    // v129 (#2409): the killer's line waits, like a spell hit, for a projectile to name the victim; a
    // melee kill has none and publishes by itself when due.
    void PushPackedCombatText(uint32_t flags, void* packed, uint32_t available) {
        AcUiEvent ev{};
        ev.type = AC_UI_EVENT_COMBAT;
        ev.flags = flags | AC_UI_COMBAT_TEXT;
        ev.u.combat.hit_part = -1;
        if (CopyPackedText(packed, available, ev.u.combat.text, AC_UI_COMBAT_TEXT_MAX)) {
            if (flags & AC_UI_COMBAT_OUTGOING) {
                AcBridge_QueueSpellHit(ev);
            } else {
                PushEvent(&ev);
            }
        }
    }



    // thiscall hooks via the __fastcall trick (self in ECX, dummy edx, rest on the
    // stack); forward every original arg so the callee-cleaned stack stays balanced.
    typedef void(__fastcall* AttackerFn)(void*, void*, void*, uint32_t, double, int, int, int64_t);
    typedef void(__fastcall* DefenderFn)(void*, void*, void*, uint32_t, double, int, int, int, int64_t);
    typedef void(__fastcall* EvasionFn)(void*, void*, void*);
    typedef uint32_t(__fastcall* QueryHealthFn)(void*, void*, uint32_t, float);
    typedef uint32_t(__fastcall* QueryItemManaFn)(void*, void*, uint32_t, float, int);
    typedef uint32_t(__fastcall* TextboxStringFn)(void*, void*, void*, uint32_t);
    typedef uint32_t(__fastcall* CombatTextFn)(void*, void*, void*, uint32_t);

    AttackerFn    g_origAttacker = nullptr;
    DefenderFn    g_origDefender = nullptr;
    EvasionFn     g_origEvAtk = nullptr;
    EvasionFn     g_origEvDef = nullptr;
    QueryHealthFn g_origHealth = nullptr;
    QueryItemManaFn g_origItemMana = nullptr;
    TextboxStringFn g_origTextboxString = nullptr;
    CombatTextFn g_origVictimNotify = nullptr;

    typedef void(__fastcall* HearSpeechFn)(void*, void*, void*, void*, uint32_t, uint32_t);
    typedef void(__fastcall* HearDirectFn)(void*, void*, void*, void*, uint32_t, uint32_t,
                                           uint32_t, uint32_t);
    HearSpeechFn g_origHearSpeech = nullptr;
    HearDirectFn g_origHearDirect = nullptr;

    typedef uint32_t(__fastcall* AddTextToScrollFn)(void*, void*, void*, uint32_t, uint32_t, uint32_t);
    AddTextToScrollFn g_origAddTextToScroll = nullptr;
    void* g_fnAddTextToScroll = nullptr;
    // Published screen lines (chat type 0x1A) so far; an inventory operation compares it against the
    // baseline it took when it went to the game (AC_INVENTORY_RESULT_GAME_SCREEN_TEXT).
    volatile LONG g_screenTextSeq = 0;
    // Detour depth and thread attribution for the removal under the render-thread park (the #532
    // leaf pattern): the park proves the render thread is not in the entry gap; these prove no
    // callback is mid-detour and no other thread ever called it.
    volatile LONG g_addTextDepth = 0;
    volatile LONG g_addTextForeignThreadSeen = 0;
    volatile LONG g_addTextUnattributedThreadId = 0;

    // v120: the same for the OnSendToRoom detour, which comes out with the text hook; v124: and HearEmote's.
    volatile LONG g_roomDepth = 0;
    volatile LONG g_emoteDepth = 0;

    // Records the calling thread for either system-text detour: a second thread, or one that is not the
    // render thread, refuses the parked removal.
    void NoteSystemTextThread() {
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        const DWORD renderTid = AcBridge_GetRenderThreadId();
        if (renderTid == 0u) {
            const LONG first = InterlockedCompareExchange(&g_addTextUnattributedThreadId, tid, 0);
            if (first != 0 && first != tid) InterlockedExchange(&g_addTextForeignThreadSeen, 1);
        } else if (tid != static_cast<LONG>(renderTid)) {
            InterlockedExchange(&g_addTextForeignThreadSeen, 1);
        }
    }

    void EnterAddText() {
        InterlockedIncrement(&g_addTextDepth);
        NoteSystemTextThread();
    }

    bool PrologueMatches(uintptr_t at, const uint8_t* signature, size_t length) {
        __try {
            const uint8_t* bytes = reinterpret_cast<const uint8_t*>(at);
            for (size_t index = 0; index < length; ++index) {
                if (bytes[index] != signature[index]) return false;
            }
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    // Copies the client's UTF-16 line; SEH-guarded, a bad pointer leaves out empty.
    bool CopySystemText(void* text, char* out, uint32_t cap) {
        out[0] = 0;
        __try {
            if (!text) return false;
            const uint16_t* units = *reinterpret_cast<const uint16_t* const*>(text);
            return AcSystemTextWire::CopyUtf16ToUtf8Trimmed(units, SYSTEM_TEXT_MAX_UNITS, out, cap);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            out[0] = 0;
            return false;
        }
    }

    // Lines the client prints while the bridge replays one of its own UI steps (AcBridge_BeginQuietSystemText),
    // on the thread that began the scope only: a line another thread prints meanwhile is the game's own.
    volatile LONG g_quietSystemTextDepth = 0;
    volatile LONG g_quietSystemTextThreadId = 0;
    // v108: lines the client prints inside HearSpeech / HearDirectSpeech (live: the "You say" and "You
    // think" lines, and by the same path ACE's spell words and speech emotes) already reached the ring as
    // that call's AC_UI_EVENT_CHAT record, so they are not published again as system text.
    // Per thread (sound_hook.cpp's precedent), so a speech call on one thread never hides another's lines.
    __declspec(thread) uint32_t t_speechTextDepth = 0;

    // #4694: the first line the client prints inside the speech call running on this thread, so its chat record
    // can show what retail showed: retail's garble replaces the words when the speaker is an Olthoi and the
    // listener is not, or the reverse (AcSystemTextWire::FindGarbledSpeech). Lives in the detour's frame.
    struct SpeechLineCapture {
        bool bPrinted = false;
        char line[AC_UI_SYSTEM_TEXT_MAX] = {};
    };
    __declspec(thread) SpeechLineCapture* t_speechLine = nullptr;

    // Raised around the client's speech call only; the detours undo it in __finally, so an SEH exception
    // that leaves the call cannot keep the depth raised or t_speechLine pointing into a dead frame.
    SpeechLineCapture* EnterSpeechText(SpeechLineCapture* capture) {
        SpeechLineCapture* const previous = t_speechLine;
        ++t_speechTextDepth;
        t_speechLine = capture;
        return previous;
    }

    void LeaveSpeechText(SpeechLineCapture* previous) {
        t_speechLine = previous;
        --t_speechTextDepth;
    }
    // v109: lines the client prints inside a hooked combat notification handler (live: the hit and evasion
    // lines, and the killer/victim sentence as type 0x00) already reached the ring as that call's
    // AC_UI_EVENT_COMBAT record, so none of them is published again as system text. Per thread, raised
    // around the original call only (the detours below, __finally so an exception cannot leave it raised
    // and hide every later line on the thread).
    __declspec(thread) uint32_t t_combatTextDepth = 0;
    // v120 (#2261): the sender of the OnSendToRoom call running on this thread (inactive outside one), so
    // the room line it prints publishes the real sender id. Per thread, set around the original call only.
    __declspec(thread) AcSystemTextWire::AcRoomSender t_roomSender;
    // v124 (#2330): the actor of the HearEmote call running on this thread (inactive outside one), so the
    // emote line it prints publishes the actor's name as its speaker, with the actor's id.
    __declspec(thread) AcSystemTextWire::AcEmoteActor t_emoteActor;

    void PushSystemText(void* text, uint32_t chatType) {
        if (t_speechTextDepth != 0u) {
            // Already that speech call's chat record; #4694: which keeps the line to show retail's words.
            if (t_speechLine && !t_speechLine->bPrinted) {
                t_speechLine->bPrinted = CopySystemText(text, t_speechLine->line, sizeof(t_speechLine->line));
            }
            return;
        }
        const bool bInsideCombatHandler = t_combatTextDepth != 0u;
        if (!AcSystemTextWire::ShouldPublish(chatType, false, bInsideCombatHandler)) return;
        if (InterlockedCompareExchange(&g_quietSystemTextDepth, 0, 0) != 0 &&
            InterlockedCompareExchange(&g_quietSystemTextThreadId, 0, 0) ==
                static_cast<LONG>(GetCurrentThreadId())) {
            return;
        }
        AcUiEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = AC_UI_EVENT_SYSTEM_TEXT;
        ev.u.system_text.chat_type = chatType;
        if (!CopySystemText(text, ev.u.system_text.text, AC_UI_SYSTEM_TEXT_MAX)) return;
        AcSystemTextWire::AcTellSpeaker speaker{};
        AcSystemTextWire::StripTellMarkup(ev.u.system_text.text, &speaker);
        if (ev.u.system_text.text[0] == 0) return;
        bool parsedAsMagicCombat = false;
        if (chatType == AcSystemTextWire::CHAT_TYPE_MAGIC) {
            AcMagicCombatText parsed{};
            parsedAsMagicCombat = AcMagicCombatTextParse::Parse(ev.u.system_text.text, &parsed);
        }
        if (!AcSystemTextWire::ShouldPublish(chatType, parsedAsMagicCombat, bInsideCombatHandler)) return;
        if (AcSystemTextWire::IsScreenType(chatType)) {
            ev.flags = AC_UI_SYSTEM_TEXT_SCREEN;
            InterlockedIncrement(&g_screenTextSeq);
        } else if (speaker.bFound ||
                   (chatType == AcSystemTextWire::CHAT_TYPE_EMOTE &&
                    AcSystemTextWire::FindEmoteActor(ev.u.system_text.text, &t_emoteActor, &speaker))) {
            // v118: the room line's speaker (a centre-screen line never carries one); v120: with the
            // real sender id when the line is printed inside OnSendToRoom for that sender. v124: an emote
            // line's actor, its leading name, with the id HearEmote was handed.
            ev.flags = AC_UI_SYSTEM_TEXT_SPEAKER;
            ev.u.system_text.speaker_iid = AcSystemTextWire::ResolveSpeakerIid(speaker, &t_roomSender);
            ev.u.system_text.speaker_offset = static_cast<uint16_t>(speaker.offset);
            ev.u.system_text.speaker_length = static_cast<uint16_t>(speaker.length);
            memcpy(ev.u.system_text.speaker_name, speaker.name, sizeof(ev.u.system_text.speaker_name));
        }
        PushEvent(&ev);
    }

    uint32_t __fastcall HookedAddTextToScroll(void* self, void* edx, void* text, uint32_t chatType,
                                              uint32_t toPlugin, uint32_t windowId) {
        EnterAddText();
        uint32_t result = 0u;
        __try {
            PushSystemText(text, chatType);
            result = g_origAddTextToScroll(self, edx, text, chatType, toPlugin, windowId);
        } __finally {
            InterlockedDecrement(&g_addTextDepth);
        }
        return result;
    }

    typedef void(__stdcall* OnSendToRoomFn)(void*, uint32_t, const uint16_t*, const uint16_t*, uint32_t,
                                           const uint32_t*);
    OnSendToRoomFn g_origOnSendToRoom = nullptr;
    void* g_fnOnSendToRoom = nullptr;

    // Reads the sender id and name OnSendToRoom was handed; SEH-guarded, a bad pointer leaves it inactive.
    // Live, word 4 is 0x0C and word 5 points at 12 bytes whose first dword is the sender's iid.
    AcSystemTextWire::AcRoomSender ReadRoomSender(const uint16_t* senderName, uint32_t senderBlobSize,
                                                  const uint32_t* senderBlob) {
        AcSystemTextWire::AcRoomSender sender{};
        __try {
            if (senderName && senderBlob && senderBlobSize >= sizeof(uint32_t)) {
                sender.iid = *senderBlob;
                sender.bActive = sender.iid != 0u &&
                    AcSystemTextWire::CopyUtf16ToUtf8Trimmed(senderName, AC_UI_CHAT_NAME_MAX, sender.name,
                                                             sizeof(sender.name));
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            sender = AcSystemTextWire::AcRoomSender{};
        }
        if (!sender.bActive) sender = AcSystemTextWire::AcRoomSender{};
        return sender;
    }

    void __stdcall HookedOnSendToRoom(void* provider, uint32_t roomId, const uint16_t* senderName,
                                      const uint16_t* text, uint32_t senderBlobSize, const uint32_t* senderBlob) {
        InterlockedIncrement(&g_roomDepth);
        NoteSystemTextThread();
        const AcSystemTextWire::AcRoomSender previous = t_roomSender;
        t_roomSender = ReadRoomSender(senderName, senderBlobSize, senderBlob);
        __try {
            g_origOnSendToRoom(provider, roomId, senderName, text, senderBlobSize, senderBlob);
        } __finally {
            t_roomSender = previous;
            InterlockedDecrement(&g_roomDepth);
        }
    }

    typedef uint32_t(__fastcall* HearEmoteFn)(void*, void*, uint32_t, void*, void*);
    HearEmoteFn g_origHearEmote = nullptr;
    void* g_fnHearEmote = nullptr;

    // Reads the actor id and name HearEmote was handed; SEH-guarded, a bad pointer leaves it inactive.
    AcSystemTextWire::AcEmoteActor ReadEmoteActor(uint32_t senderIid, void* senderName) {
        AcSystemTextWire::AcEmoteActor actor{};
        __try {
            if (senderIid != 0u && senderName) {
                const char* buffer = *reinterpret_cast<const char* const*>(senderName);
                if (buffer) {
                    actor.iid = senderIid;
                    actor.bActive = AcSystemTextWire::CopyEmoteNameToUtf8(buffer + LEGACY_STRING_TEXT_OFFSET,
                                                                          AC_UI_CHAT_NAME_MAX * 2u, actor.name);
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            actor = AcSystemTextWire::AcEmoteActor{};
        }
        if (!actor.bActive) actor = AcSystemTextWire::AcEmoteActor{};
        return actor;
    }

    uint32_t __fastcall HookedHearEmote(void* self, void* edx, uint32_t senderIid, void* senderName, void* text) {
        InterlockedIncrement(&g_emoteDepth);
        NoteSystemTextThread();
        const AcSystemTextWire::AcEmoteActor previous = t_emoteActor;
        t_emoteActor = ReadEmoteActor(senderIid, senderName);
        uint32_t result = 0u;
        __try {
            result = g_origHearEmote(self, edx, senderIid, senderName, text);
        } __finally {
            t_emoteActor = previous;
            InterlockedDecrement(&g_emoteDepth);
        }
        return result;
    }

    // #4694: a garbled speech or tell line publishes as retail printed it ("Baby Olthoi hisses some kind of
    // threat."), a system line of the call's chat type naming its speaker as an emote line does, in place of
    // the chat record whose words retail hid. False when the line is not the garble.
    bool PushGarbledSpeech(const SpeechLineCapture& printed, const char* name, uint32_t marker, uint32_t sender,
                           uint32_t chatType) {
        if (!printed.bPrinted) return false;
        AcSystemTextWire::AcTellSpeaker speaker{};
        if (!AcSystemTextWire::FindGarbledSpeech(printed.line, name, marker, sender, &speaker)) return false;
        AcUiEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = AC_UI_EVENT_SYSTEM_TEXT;
        ev.flags = AC_UI_SYSTEM_TEXT_SPEAKER;
        ev.u.system_text.chat_type = chatType;
        memcpy(ev.u.system_text.text, printed.line, sizeof(ev.u.system_text.text));
        ev.u.system_text.speaker_iid = speaker.iid;
        ev.u.system_text.speaker_offset = static_cast<uint16_t>(speaker.offset);
        ev.u.system_text.speaker_length = static_cast<uint16_t>(speaker.length);
        memcpy(ev.u.system_text.speaker_name, speaker.name, sizeof(ev.u.system_text.speaker_name));
        PushEvent(&ev);
        return true;
    }

    // After the client's own call, so the line it printed (printed) is known. The sender name loses retail's
    // trailing speaker marker (#4694: "Baby Olthoi&" is "Baby Olthoi").
    void PushChat(uint32_t flags, void* message, void* name, uint32_t sender,
                  uint32_t target, uint32_t chatType, uint32_t secretFlags, const SpeechLineCapture& printed) {
        AcUiEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = AC_UI_EVENT_CHAT;
        ev.flags = flags;
        ev.u.chat.sender_iid = sender;
        ev.u.chat.target_iid = target;
        ev.u.chat.chat_type = chatType;
        ev.u.chat.secret_flags = secretFlags;
        CopyPName(name, ev.u.chat.sender_name, AC_UI_CHAT_NAME_MAX);
        const uint32_t marker = AcSystemTextWire::StripSpeakerMarker(ev.u.chat.sender_name);
        if (PushGarbledSpeech(printed, ev.u.chat.sender_name, marker, sender, chatType)) return;
        CopyPName(message, ev.u.chat.text, AC_UI_CHAT_TEXT_MAX);
        if (ev.u.chat.text[0]) PushEvent(&ev);
    }

    void __fastcall HookedHearSpeech(void* self, void* edx, void* message, void* name,
                                     uint32_t sender, uint32_t chatType) {
        SpeechLineCapture printed;
        SpeechLineCapture* const previous = EnterSpeechText(&printed);
        __try {
            g_origHearSpeech(self, edx, message, name, sender, chatType);
        } __finally {
            LeaveSpeechText(previous);
        }
        PushChat(AC_UI_CHAT_NONE, message, name, sender, 0, chatType, 0, printed);
    }

    void __fastcall HookedHearDirect(void* self, void* edx, void* message, void* name,
                                     uint32_t sender, uint32_t target, uint32_t chatType,
                                     uint32_t secretFlags) {
        SpeechLineCapture printed;
        SpeechLineCapture* const previous = EnterSpeechText(&printed);
        __try {
            g_origHearDirect(self, edx, message, name, sender, target, chatType, secretFlags);
        } __finally {
            LeaveSpeechText(previous);
        }
        uint32_t flags = AC_UI_CHAT_DIRECT | (secretFlags ? AC_UI_CHAT_SECRET : 0u);
        PushChat(flags, message, name, sender, target, chatType, secretFlags, printed);
    }

    uint32_t __fastcall HookedTextboxString(void* self, void* edx, void* message,
                                            uint32_t chatType) {
        if (AcVitalTextParse::IsVitalChatType(chatType)) {
            // The same length PushSystemText parses the Magic line at, so both sides agree on a parse.
            char text[AC_UI_SYSTEM_TEXT_MAX] = {};
            CopyPName(message, text, sizeof(text));
            AcMagicCombatText parsed{};
            AcVitalText vital{};
            if (chatType == CHAT_TYPE_MAGIC && AcMagicCombatTextParse::Parse(text, &parsed)) {
                AcUiEvent resist{};
                if (AcMagicCombatTextParse::BuildResistEvent(text, parsed, &resist)) {
                    PushEvent(&resist);
                } else if (!parsed.evasion) {
                    uint32_t flags = parsed.outgoing ? AC_UI_COMBAT_OUTGOING : 0u;
                    if (parsed.critical) flags |= AC_UI_COMBAT_CRITICAL;
                    // v126 (#2376): a stamina or mana drain says so.
                    flags |= AcMagicCombatTextParse::DrainedVitalFlags(parsed.vital);
                    PushResolvedCombat(flags, parsed.name, parsed.damage_type, parsed.amount, 0.0f,
                                       parsed.conditions);
                }
            } else if (AcVitalTextParse::Parse(text, chatType, &vital)) {
                // v126 (#2341 S3): a heal, restore or periodic tick. The line still publishes as system
                // text through AddTextToScroll, so Chat shows retail's words unchanged.
                AcUiEvent ev = AcVitalTextParse::BuildEvent(vital);
                PushEvent(&ev);
            }
        }
        return g_origTextboxString(self, edx, message, chatType);
    }

    void __fastcall HookedAttacker(void* self, void* edx, void* name, uint32_t dtype,
                                   double php, int hp, int critical, int64_t cond) {
        uint32_t flags = AC_UI_COMBAT_OUTGOING | (critical ? AC_UI_COMBAT_CRITICAL : 0u);
        PushCombat(flags, name, dtype, php, hp, -1, static_cast<uint32_t>(cond));
        ++t_combatTextDepth;
        __try {
            g_origAttacker(self, edx, name, dtype, php, hp, critical, cond);
        } __finally {
            --t_combatTextDepth;
        }
    }

    void __fastcall HookedDefender(void* self, void* edx, void* name, uint32_t dtype,
                                   double php, int hp, int part, int critical, int64_t cond) {
        uint32_t flags = critical ? AC_UI_COMBAT_CRITICAL : 0u; // incoming: OUTGOING clear
        PushCombat(flags, name, dtype, php, hp, part, static_cast<uint32_t>(cond));
        ++t_combatTextDepth;
        __try {
            g_origDefender(self, edx, name, dtype, php, hp, part, critical, cond);
        } __finally {
            --t_combatTextDepth;
        }
    }

    void __fastcall HookedEvasionAttacker(void* self, void* edx, void* name) {
        // You attacked; the target evaded -> outgoing evasion.
        PushCombat(AC_UI_COMBAT_OUTGOING | AC_UI_COMBAT_EVASION, name, 0, 0.0, 0, -1);
        ++t_combatTextDepth;
        __try {
            g_origEvAtk(self, edx, name);
        } __finally {
            --t_combatTextDepth;
        }
    }

    void __fastcall HookedEvasionDefender(void* self, void* edx, void* name) {
        // They attacked; you evaded -> incoming evasion.
        PushCombat(AC_UI_COMBAT_EVASION, name, 0, 0.0, 0, -1);
        ++t_combatTextDepth;
        __try {
            g_origEvDef(self, edx, name);
        } __finally {
            --t_combatTextDepth;
        }
    }

    uintptr_t g_killerNotifyReturn = 0;

    uint32_t __fastcall HookedVictimNotify(void* self, void* edx, void* packed,
                                           uint32_t available) {
        // v109: the same handler shows the killer's line and the victim's; only the killer's is outgoing.
        const bool bKiller = g_killerNotifyReturn != 0u &&
            reinterpret_cast<uintptr_t>(_ReturnAddress()) == g_killerNotifyReturn;
        PushPackedCombatText(bKiller ? AC_UI_COMBAT_OUTGOING : 0u, packed, available);
        uint32_t result = 0u;
        ++t_combatTextDepth;
        __try {
            result = g_origVictimNotify(self, edx, packed, available);
        } __finally {
            --t_combatTextDepth;
        }
        return result;
    }

    uint32_t __fastcall HookedQueryHealth(void* self, void* edx, uint32_t target, float health) {
        if (g_csInit) {
            EnterCriticalSection(&g_cs);
            g_healthTarget = target;
            g_health = health;
            g_healthValid = true;
            LeaveCriticalSection(&g_cs);
        }
        return g_origHealth(self, edx, target, health);
    }

    uint32_t __fastcall HookedQueryItemMana(void* self, void* edx, uint32_t iid, float fraction, int success) {
        if (g_csInit) {
            EnterCriticalSection(&g_cs);
            g_manaItem = iid;
            g_mana = fraction;
            g_manaSucceeded = success != 0;
            g_manaValid = true;
            LeaveCriticalSection(&g_cs);
        }
        return g_origItemMana(self, edx, iid, fraction, success);
    }

    // CM_Examine::SendNotice_SetAppraiseInfo (0x2B05B0). PINNED cdecl, 2 args (iid, info),
    // returns bool; ecx is scratch, not an implicit this (re/offsets/ui-semantic-events.md).
    typedef int(__cdecl* SetAppraiseFn)(uint32_t iid, void* info);
    SetAppraiseFn g_origAppraise = nullptr;

    int __cdecl HookedAppraise(uint32_t iid, void* info) {
        AcUiEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = AC_UI_EVENT_APPRAISAL;
        ev.flags = 0;
        UiEventsHookPrivate::FillAppraisal(iid, info, &ev.u.appraisal);
        // ADR 0017 P9b1: capture the detail half from the SAME profile, synchronously,
        // because it is stack-owned by the caller and gone the moment we return. The
        // hook only queues -- publication happens on the render thread so the shared
        // region keeps exactly one writer.
        AcItemDetailRecord detail;
        UiEventsHookPrivate::FillItemDetail(iid, info, &detail);
        AcItemExamineRecord examine{};
        FillItemExamine(iid, info, detail, &examine);
        AcItemUseRecord use{};
        FillItemUse(iid, info, &use);
        AcItemInscriptionRecord inscription{};
        AcBridge_FillItemInscription(iid, info, &inscription);
        static AcItemLinesRecord lines; // the appraisal hook's thread only; kept off the stack beside the rest
        FillItemLines(iid, info, &lines);
        PushDetail(&detail, &examine, &use, &inscription, &lines);
        // v156 (#3804): the notice runs the examine panel's fill synchronously, so the appraisal goes out
        // after it, carrying the words the player or creature panel set (examine_text_capture.h).
        int result = 0;
        AcBridge_BeginExamineText(&ev.u.appraisal);
        __try {
            result = g_origAppraise(iid, info);
        } __finally {
            AcBridge_EndExamineText();
        }
        PushEvent(&ev);
        return result;
    }

    // Install one leaf; on any failure leave g_fn null so remove skips it. Best-effort:
    // a failed leaf simply never publishes its events.
    bool InstallOne(uintptr_t addr, LPVOID detour, LPVOID* orig) {
        void* target = reinterpret_cast<void*>(addr);
        if (MH_CreateHook(target, detour, orig) != MH_OK) return false;
        if (MH_EnableHook(target) != MH_OK) { MH_RemoveHook(target); return false; }
        return true;
    }

    void* g_fnAttacker = nullptr;
    void* g_fnDefender = nullptr;
    void* g_fnEvAtk = nullptr;
    void* g_fnEvDef = nullptr;
    void* g_fnVictimNotify = nullptr;
    void* g_fnHealth = nullptr;
    void* g_fnItemMana = nullptr;
    void* g_fnAppraise = nullptr;
    void* g_fnHearSpeech = nullptr;
    void* g_fnHearDirect = nullptr;
    void* g_fnTextboxString = nullptr;

    bool RemoveOne(void*& fn) {
        if (!fn) return true;
        const MH_STATUS removed = MH_RemoveHook(fn);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) return false;
        fn = nullptr;
        return true;
    }

    // v120 (#2261): only beside the text hook, which consumes what it records. A stale address would run
    // on every room line, so an unexpected prologue hooks nothing and says so: room speakers keep the
    // link's iid (0) and Select stays off on them.
    void InstallRoomSenderHook(uintptr_t base) {
        if (g_fnOnSendToRoom) return;
        if (!PrologueMatches(base + ON_SEND_TO_ROOM_RVA, ON_SEND_TO_ROOM_PROLOGUE,
                             sizeof(ON_SEND_TO_ROOM_PROLOGUE))) {
            OutputDebugStringA("acbridge: OnSendToRoom prologue mismatch; room speakers keep the link's iid\n");
            AcBridge_DiagLog("ui_events: OnSendToRoom prologue mismatch; room sender id not hooked");
            return;
        }
        if (!InstallOne(base + ON_SEND_TO_ROOM_RVA, &HookedOnSendToRoom,
                        reinterpret_cast<LPVOID*>(&g_origOnSendToRoom))) {
            AcBridge_DiagLog("ui_events: OnSendToRoom hook install failed; room sender id not hooked");
            return;
        }
        g_fnOnSendToRoom = reinterpret_cast<void*>(base + ON_SEND_TO_ROOM_RVA);
    }

    // v124 (#2330): as the room hook, only beside the text hook. A mismatch hooks nothing and says so: emote
    // lines then publish no speaker, and the actor's name does not act.
    void InstallEmoteActorHook(uintptr_t base) {
        if (g_fnHearEmote) return;
        if (!PrologueMatches(base + HEAR_EMOTE_RVA, HEAR_EMOTE_PROLOGUE, sizeof(HEAR_EMOTE_PROLOGUE))) {
            OutputDebugStringA("acbridge: HearEmote prologue mismatch; emote lines carry no speaker\n");
            AcBridge_DiagLog("ui_events: HearEmote prologue mismatch; emote actor not hooked");
            return;
        }
        if (!InstallOne(base + HEAR_EMOTE_RVA, &HookedHearEmote, reinterpret_cast<LPVOID*>(&g_origHearEmote))) {
            AcBridge_DiagLog("ui_events: HearEmote hook install failed; emote actor not hooked");
            return;
        }
        g_fnHearEmote = reinterpret_cast<void*>(base + HEAR_EMOTE_RVA);
    }

    void InstallSpeakerHooks(uintptr_t base) {
        InstallRoomSenderHook(base);
        InstallEmoteActorHook(base);
    }
}

bool AcBridge_InstallUiEventHooks() {
    HMODULE base = AcClientModule();
    if (!base) return false;
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    uintptr_t b = reinterpret_cast<uintptr_t>(base);
    g_killerNotifyReturn = b + KILLER_NOTIFY_RETURN_RVA;

    if (InstallOne(b + ATTACKER_NOTIFY_RVA, &HookedAttacker,
                   reinterpret_cast<LPVOID*>(&g_origAttacker)))
        g_fnAttacker = reinterpret_cast<void*>(b + ATTACKER_NOTIFY_RVA);
    if (InstallOne(b + DEFENDER_NOTIFY_RVA, &HookedDefender,
                   reinterpret_cast<LPVOID*>(&g_origDefender)))
        g_fnDefender = reinterpret_cast<void*>(b + DEFENDER_NOTIFY_RVA);
    if (InstallOne(b + EVASION_ATTACKER_RVA, &HookedEvasionAttacker,
                   reinterpret_cast<LPVOID*>(&g_origEvAtk)))
        g_fnEvAtk = reinterpret_cast<void*>(b + EVASION_ATTACKER_RVA);
    if (InstallOne(b + EVASION_DEFENDER_RVA, &HookedEvasionDefender,
                   reinterpret_cast<LPVOID*>(&g_origEvDef)))
        g_fnEvDef = reinterpret_cast<void*>(b + EVASION_DEFENDER_RVA);
    if (InstallOne(b + VICTIM_NOTIFY_RVA, &HookedVictimNotify,
                   reinterpret_cast<LPVOID*>(&g_origVictimNotify)))
        g_fnVictimNotify = reinterpret_cast<void*>(b + VICTIM_NOTIFY_RVA);
    if (InstallOne(b + QUERY_HEALTH_RVA, &HookedQueryHealth,
                   reinterpret_cast<LPVOID*>(&g_origHealth)))
        g_fnHealth = reinterpret_cast<void*>(b + QUERY_HEALTH_RVA);
    // v186: a stale address would run on every mana answer, so an unexpected prologue hooks nothing and
    // says so: the selection then never carries an item's mana and no mana meter shows.
    if (!PrologueMatches(b + QUERY_ITEM_MANA_RVA, QUERY_ITEM_MANA_PROLOGUE, sizeof(QUERY_ITEM_MANA_PROLOGUE))) {
        AcBridge_DiagLog("ui_events: QueryItemManaResponse prologue mismatch; item mana not hooked");
    } else if (InstallOne(b + QUERY_ITEM_MANA_RVA, &HookedQueryItemMana,
                          reinterpret_cast<LPVOID*>(&g_origItemMana))) {
        g_fnItemMana = reinterpret_cast<void*>(b + QUERY_ITEM_MANA_RVA);
    }
    if (InstallOne(b + SET_APPRAISE_RVA, &HookedAppraise,
                   reinterpret_cast<LPVOID*>(&g_origAppraise))) {
        g_fnAppraise = reinterpret_cast<void*>(b + SET_APPRAISE_RVA);
        AcBridge_InstallExamineTextHooks(b);
    }
    if (InstallOne(b + HEAR_SPEECH_RVA, &HookedHearSpeech,
                   reinterpret_cast<LPVOID*>(&g_origHearSpeech)))
        g_fnHearSpeech = reinterpret_cast<void*>(b + HEAR_SPEECH_RVA);
    if (InstallOne(b + HEAR_DIRECT_RVA, &HookedHearDirect,
                   reinterpret_cast<LPVOID*>(&g_origHearDirect)))
        g_fnHearDirect = reinterpret_cast<void*>(b + HEAR_DIRECT_RVA);
    if (InstallOne(b + TEXTBOX_STRING_RVA, &HookedTextboxString,
                   reinterpret_cast<LPVOID*>(&g_origTextboxString)))
        g_fnTextboxString = reinterpret_cast<void*>(b + TEXTBOX_STRING_RVA);
    // v129 (#2409): AcBridge_InstallSystemTextHook also installs the spell-hit hook (best-effort;
    // without it your spell lines publish by name, as before).
    AcBridge_InstallSystemTextHook();

    // Success if at least the combat notifications installed (health/appraisal are bonus channels).
    return g_fnAttacker != nullptr || g_fnDefender != nullptr;
}

bool AcBridge_InstallSystemTextHook() {
    HMODULE base = AcClientModule();
    if (!base) return false;
    // v129: the spell-hit hook (SmartBox::HandlePlayScriptType) runs on the render thread like the text
    // sink, so it comes out under the same park and is re-armed here after a refused unload.
    AcBridge_InstallSpellHitTargetHook();
    if (g_fnAddTextToScroll) {
        InstallSpeakerHooks(reinterpret_cast<uintptr_t>(base));
        return true;
    }
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    const uintptr_t b = reinterpret_cast<uintptr_t>(base);
    // A stale address here would run on every line the client prints, so an unexpected prologue
    // hooks nothing: the game's own lines simply never publish.
    if (!PrologueMatches(b + ADD_TEXT_TO_SCROLL_RVA, ADD_TEXT_TO_SCROLL_PROLOGUE,
                         sizeof(ADD_TEXT_TO_SCROLL_PROLOGUE))) {
        OutputDebugStringA("acbridge: AddTextToScroll prologue mismatch; system text not hooked\n");
        return false;
    }
    if (!InstallOne(b + ADD_TEXT_TO_SCROLL_RVA, &HookedAddTextToScroll,
                    reinterpret_cast<LPVOID*>(&g_origAddTextToScroll))) {
        return false;
    }
    g_fnAddTextToScroll = reinterpret_cast<void*>(b + ADD_TEXT_TO_SCROLL_RVA);
    InstallSpeakerHooks(b);
    return true;
}

bool AcBridge_RemoveSystemTextHook(DWORD renderThreadId) {
    const bool bTextHooked = g_fnAddTextToScroll || g_fnOnSendToRoom || g_fnHearEmote;
    const LONG unattributed = InterlockedCompareExchange(&g_addTextUnattributedThreadId, 0, 0);
    if (bTextHooked && (renderThreadId == 0u || InterlockedCompareExchange(&g_addTextDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_roomDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_emoteDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_addTextForeignThreadSeen, 0, 0) != 0 ||
        (unattributed != 0 && unattributed != static_cast<LONG>(renderThreadId)))) {
        return false;
    }
    // v129: the spell-hit hook after the text gates passed, so a refusal there leaves both in.
    if (!AcBridge_RemoveSpellHitTargetHook(renderThreadId)) return false;
    if (!bTextHooked) return true;
    // v120: the room detour first (v124: and the emote one). If the text hook then cannot come out, the
    // refusal rolls back without re-arming (present_hook.cpp re-arms only a removal that succeeded), so
    // the speaker detours go back in here, still under the park, beside the text hook that stays.
    const bool bSpeakersOut = RemoveOne(g_fnOnSendToRoom) && RemoveOne(g_fnHearEmote);
    if (bSpeakersOut && RemoveOne(g_fnAddTextToScroll)) return true;
    if (g_fnAddTextToScroll) {
        if (HMODULE base = AcClientModule()) {
            InstallSpeakerHooks(reinterpret_cast<uintptr_t>(base));
        }
    }
    AcBridge_InstallSpellHitTargetHook();
    return false;
}

bool AcBridge_RemoveUiEventHooks() {
    bool removedAll = true;
    removedAll = RemoveOne(g_fnAttacker) && removedAll;
    removedAll = RemoveOne(g_fnDefender) && removedAll;
    removedAll = RemoveOne(g_fnEvAtk) && removedAll;
    removedAll = RemoveOne(g_fnEvDef) && removedAll;
    removedAll = RemoveOne(g_fnVictimNotify) && removedAll;
    removedAll = RemoveOne(g_fnHealth) && removedAll;
    removedAll = RemoveOne(g_fnItemMana) && removedAll;
    removedAll = AcBridge_RemoveExamineTextHooks() && removedAll;
    removedAll = RemoveOne(g_fnAppraise) && removedAll;
    removedAll = RemoveOne(g_fnHearSpeech) && removedAll;
    removedAll = RemoveOne(g_fnHearDirect) && removedAll;
    removedAll = RemoveOne(g_fnTextboxString) && removedAll;
    // The text hook comes out earlier, under the render-thread park (AcBridge_RemoveSystemTextHook);
    // one still installed here was never parked for, so refuse rather than free it unparked.
    removedAll = !g_fnAddTextToScroll && !g_fnOnSendToRoom && !g_fnHearEmote &&
        !AcBridge_IsSpellHitTargetHookInstalled() && removedAll;
    if (removedAll && g_csInit) {
        EnterCriticalSection(&g_cs);
        g_head = g_count = 0;
        g_healthValid = false;
        g_manaValid = false;
        LeaveCriticalSection(&g_cs);
    }
    return removedAll;
}

void AcBridge_PushUiEvent(const AcUiEvent* event) {
    if (event) PushEvent(event);
}

void AcBridge_PublishUiEvents(AcUiEvents* ring) {
    if (!g_csInit || !ring) return;
    // v129: the spell lines whose projectile never came go out now (outside g_cs: the pending lock
    // is always taken first).
    AcBridge_FlushSpellHits(false);
    EnterCriticalSection(&g_cs);
    for (uint32_t i = 0; i < g_count; ++i) {
        AcBridge_UiEventsPush(ring, &g_buf[(g_head + i) % CAP]);
    }
    g_head = g_count = 0;
    LeaveCriticalSection(&g_cs);
}

void AcBridge_PublishItemDetails(AcItemDetailSnapshot* snap, AcItemExamineTail* examine, AcItemUseTail* use,
                                 AcItemInscriptionTail* inscription, AcItemLinesTail* lines, uint32_t playerEpoch) {
    if (!g_csInit || !snap) return;
    AcItemDetailRecord staged[DETAIL_CAP];
    AcItemExamineRecord stagedExamine[DETAIL_CAP];
    static AcItemUseRecord stagedUse[DETAIL_CAP]; // render thread only; too large for the stack beside the rest
    static AcItemInscriptionRecord stagedInscription[DETAIL_CAP];
    static AcItemLinesRecord stagedLines[DETAIL_CAP];
    uint32_t staged_count = 0, dropped = 0;
    EnterCriticalSection(&g_cs);
    for (uint32_t i = 0; i < g_detailCount; ++i) {
        staged[staged_count] = g_detailBuf[(g_detailHead + i) % DETAIL_CAP];
        stagedUse[staged_count] = g_useBuf[(g_detailHead + i) % DETAIL_CAP];
        stagedInscription[staged_count] = g_inscriptionBuf[(g_detailHead + i) % DETAIL_CAP];
        stagedLines[staged_count] = g_linesBuf[(g_detailHead + i) % DETAIL_CAP];
        stagedExamine[staged_count++] = g_examineBuf[(g_detailHead + i) % DETAIL_CAP];
    }
    // CONSUME the drop tally: the flag reflects drops since the PREVIOUS publish, not a
    // sticky bit that latches on forever after the first drop (which would also make the
    // reader's per-ingest overflow counter meaningless).
    dropped = g_detailDropped;
    g_detailDropped = 0;
    g_detailHead = g_detailCount = 0;
    LeaveCriticalSection(&g_cs);

    // Nothing to publish and nothing dropped: leave the snapshot and its seq untouched so
    // the reader's edge-detect stays quiet. A drop with no staged records still publishes
    // (below) so the loss is observable -- an unobservable drop is indistinguishable from
    // an appraisal that never happened.
    if (!staged_count && !dropped) return;

    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&snap->seq)); // odd: writing
    snap->schema = AC_ITEM_DETAIL_SCHEMA;
    snap->byte_size = sizeof(AcItemDetailSnapshot);
    snap->player_epoch = playerEpoch;
    // Published INSIDE the seqlock (between the odd and even increments) so a reader
    // performing the seqlock read cannot observe the flag change without the seq moving.
    snap->flags = dropped ? AC_ITEM_DETAIL_SNAPSHOT_OVERFLOW : 0u;

    for (uint32_t i = 0; i < staged_count; ++i) {
        AcItemDetailRecord& rec = staged[i];
        rec.player_epoch = playerEpoch;
        rec.detail_generation = ++snap->generation;

        // Replace in place when this iid is already cached, otherwise fill a free slot,
        // otherwise evict the LEAST RECENTLY published record. detail_generation is a
        // monotonic stamp, so "oldest" is simply the smallest -- no separate LRU list.
        uint32_t target = AC_ITEM_DETAIL_MAX;
        for (uint32_t s = 0; s < snap->count; ++s) {
            if (snap->records[s].iid == rec.iid) { target = s; break; }
        }
        if (target == AC_ITEM_DETAIL_MAX) {
            if (snap->count < AC_ITEM_DETAIL_MAX) {
                target = snap->count++;
            } else {
                uint32_t oldest = 0;
                for (uint32_t s = 1; s < AC_ITEM_DETAIL_MAX; ++s) {
                    if (snap->records[s].detail_generation <
                        snap->records[oldest].detail_generation) {
                        oldest = s;
                    }
                }
                target = oldest;
            }
        }
        snap->records[target] = rec;
        stagedExamine[i].player_epoch = rec.player_epoch;
        stagedExamine[i].detail_generation = rec.detail_generation;
        examine->records[target] = stagedExamine[i];
        stagedUse[i].player_epoch = rec.player_epoch;
        stagedUse[i].detail_generation = rec.detail_generation;
        use->records[target] = stagedUse[i];
        stagedInscription[i].player_epoch = rec.player_epoch;
        stagedInscription[i].detail_generation = rec.detail_generation;
        inscription->records[target] = stagedInscription[i];
        stagedLines[i].player_epoch = rec.player_epoch;
        stagedLines[i].detail_generation = rec.detail_generation;
        lines->records[target] = stagedLines[i];
    }
    snap->declared_count = snap->count;

    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&snap->seq)); // even: stable
}

void AcBridge_ResetItemDetails(AcItemDetailSnapshot* snap, AcItemExamineTail* examine, AcItemUseTail* use,
                               AcItemInscriptionTail* inscription, AcItemLinesTail* lines) {
    if (g_csInit) {
        EnterCriticalSection(&g_cs);
        g_detailHead = g_detailCount = g_detailDropped = 0;
        LeaveCriticalSection(&g_cs);
    }
    if (!snap) return;
    // Clear THROUGH the seqlock, not with a bare memset: dllmain's blanket buffer memset
    // fires only for a new writer process, while a DLL reload keeps the PID and a reader
    // may be mid-copy. The generation deliberately keeps advancing so a stale cached
    // record can never be mistaken for a fresh one after the reload.
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&snap->seq));
    snap->count = 0;
    snap->declared_count = 0;
    snap->flags = 0;
    snap->player_epoch = 0;
    ++snap->generation;
    memset(snap->records, 0, sizeof(snap->records));
    memset(examine, 0, sizeof(*examine));
    memset(use, 0, sizeof(*use));
    memset(inscription, 0, sizeof(*inscription));
    memset(lines, 0, sizeof(*lines));
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&snap->seq));
}

void AcBridge_BeginQuietSystemText() {
    // One scope at a time, on the dispatching (render) thread; nesting on that thread is allowed.
    InterlockedExchange(&g_quietSystemTextThreadId, static_cast<LONG>(GetCurrentThreadId()));
    InterlockedIncrement(&g_quietSystemTextDepth);
}

void AcBridge_EndQuietSystemText() {
    if (InterlockedDecrement(&g_quietSystemTextDepth) == 0) {
        InterlockedExchange(&g_quietSystemTextThreadId, 0);
    }
}

uint32_t AcBridge_ReadScreenTextSeq() {
    return static_cast<uint32_t>(InterlockedCompareExchange(&g_screenTextSeq, 0, 0));
}

bool AcBridge_GetTargetHealth(uint32_t* target, float* health) {
    if (!g_csInit) return false;
    bool valid;
    EnterCriticalSection(&g_cs);
    valid = g_healthValid;
    if (valid) {
        if (target) *target = g_healthTarget;
        if (health) *health = g_health;
    }
    LeaveCriticalSection(&g_cs);
    return valid;
}

bool AcBridge_GetItemMana(uint32_t* iid, float* fraction, bool* succeeded) {
    if (!g_csInit) return false;
    bool valid;
    EnterCriticalSection(&g_cs);
    valid = g_manaValid;
    if (valid) {
        if (iid) *iid = g_manaItem;
        if (fraction) *fraction = g_mana;
        if (succeeded) *succeeded = g_manaSucceeded;
    }
    LeaveCriticalSection(&g_cs);
    return valid;
}
