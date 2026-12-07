// spell_endowment.cpp -- v146 (#3209): retail's spell-bar endowment (re/offsets/action-bar.md "Endowment").
// gmSpellcastingUI shows one more icon beside the open tab's favorites while the player wields a caster
// whose Use casts a spell: UpdateEndowmentIcon finds the held-slot caster with a PublicWeenieDesc._spellID
// and keeps it in m_endowmentItemID / m_endowmentSpellID; each SpellCastSubMenu remembers whether the
// endowment is its selection (m_endowmentSelected; a favorite's SetSelected clears it, and retail selects
// the endowment on a tab with nothing selected). Retail's click on the icon sets that flag on the open
// tab and clears the favorite selection; its Cast with the flag set calls ItemHolder::UseObject(item, 1, 1),
// which skips the worn-item check (a double-click's Use takes a worn item off) and sends a targeted spell
// at the selected object. The bridge publishes the endowment and makes those same calls for UE.

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "action_bar_capture.h"
#include "spell_endowment.h"
#include "spell_endowment_policy.h"

// gmSpellcastingUI and SpellCastSubMenu (live-verified 2026-10-18, re/offsets/action-bar.md).
static const uint32_t SPELL_UI_ENDOWMENT_ITEM = 0x620u;   // m_endowmentItemID
static const uint32_t SPELL_UI_ENDOWMENT_SPELL = 0x624u;  // m_endowmentSpellID
static const uint32_t SPELL_UI_SUBMENUS = 0x628u;
static const uint32_t SUBMENU_SIZE = 28u;
static const uint32_t SUBMENU_ENDOWMENT_SELECTED = 0x18u; // bool m_endowmentSelected

static const uint32_t SET_SELECTED_RVA = 0x0C66F0u;           // SpellCastSubMenu::SetSelected
static const uint32_t UPDATE_ENDOWMENT_ICON_RVA = 0x0C6D10u;  // gmSpellcastingUI::UpdateEndowmentIcon
static const uint32_t UPDATE_CAST_TOOLTIP_RVA = 0x0C7620u;    // gmSpellcastingUI::UpdateCastButtonTooltip
static const uint32_t USE_OBJECT_RVA = 0x1898B0u;             // ItemHolder::UseObject (cdecl)

static const uint8_t SET_SELECTED_PROLOGUE[] = {
    0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x04, 0x8B, 0x88, 0x10, 0x06, 0x00, 0x00, 0x57};
static const uint8_t UPDATE_ENDOWMENT_ICON_PROLOGUE[] = {
    0x81, 0xEC, 0x30, 0x01, 0x00, 0x00, 0x55, 0x56, 0x8B, 0xF1};
static const uint8_t UPDATE_CAST_TOOLTIP_PROLOGUE[] = {
    0x81, 0xEC, 0xA8, 0x00, 0x00, 0x00, 0x56, 0x8B, 0xF1};
// sub esp, 9Ch; push ebx; push ebp (live 2026-10-18).
static const uint8_t USE_OBJECT_PROLOGUE[] = {
    0x81, 0xEC, 0x9C, 0x00, 0x00, 0x00, 0x53, 0x55};

typedef void(__thiscall* SetSelectedFn)(void* submenu, uint32_t spellId);
typedef void(__cdecl* UseObjectFn)(uint32_t iid, int32_t useOnSelection, int32_t skipWornCheck);

static AcBridgeShared* g_shared = nullptr;
static HANDLE g_input_mutex = nullptr;
static int g_calls = 0;  // 0 unchecked, 1 on, -1 off for this session (a prologue mismatch or a fault)
static AcSpellEndowmentState g_value{};
static AcSpellEndowmentState g_last{};
static bool g_published = false;

static bool PrologueMatches(uintptr_t address, const uint8_t* expected, size_t size) {
    __try {
        return memcmp(reinterpret_cast<const void*>(address), expected, size) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool CallsAvailable(uintptr_t base) {
    if (g_calls == 0) {
        g_calls = PrologueMatches(base + SET_SELECTED_RVA, SET_SELECTED_PROLOGUE, sizeof(SET_SELECTED_PROLOGUE)) &&
            PrologueMatches(base + UPDATE_ENDOWMENT_ICON_RVA, UPDATE_ENDOWMENT_ICON_PROLOGUE,
                sizeof(UPDATE_ENDOWMENT_ICON_PROLOGUE)) &&
            PrologueMatches(base + UPDATE_CAST_TOOLTIP_RVA, UPDATE_CAST_TOOLTIP_PROLOGUE,
                sizeof(UPDATE_CAST_TOOLTIP_PROLOGUE)) &&
            PrologueMatches(base + USE_OBJECT_RVA, USE_OBJECT_PROLOGUE, sizeof(USE_OBJECT_PROLOGUE)) ? 1 : -1;
        if (g_calls < 0) {
            OutputDebugStringA("acbridge: spell endowment call prologue mismatch; the endowment stays in the client\n");
        }
    }
    return g_calls > 0;
}

static void CallSpellUiRefresh(uintptr_t fn, uintptr_t spellUi) {
    volatile uint32_t savedEsp = 0;
    __asm {
        mov  savedEsp, esp
        mov  ecx, spellUi
        call fn
        mov  esp, savedEsp
    }
}

static uint32_t BridgeEpoch() {
    return g_shared ? g_shared->inventory_extension.header.bridge_epoch : 0u;
}

// Retail's click on the endowment icon (gmSpellcastingUI::ListenToElementMessage, element 0x100000B1
// message 7) on the open tab. false: a fault.
static bool ApplySelect(uintptr_t base, uintptr_t spellUi, uint32_t tab) {
    __try {
        const uintptr_t submenu = spellUi + SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE;
        *reinterpret_cast<uint8_t*>(submenu + SUBMENU_ENDOWMENT_SELECTED) = 1u;
        reinterpret_cast<SetSelectedFn>(base + SET_SELECTED_RVA)(reinterpret_cast<void*>(submenu), 0u);
        CallSpellUiRefresh(base + UPDATE_ENDOWMENT_ICON_RVA, spellUi);
        CallSpellUiRefresh(base + UPDATE_CAST_TOOLTIP_RVA, spellUi);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Retail's Cast with the endowment selected (gmSpellcastingUI::Cast). false: a fault.
static bool ApplyCast(uintptr_t base, uint32_t itemIid) {
    __try {
        reinterpret_cast<UseObjectFn>(base + USE_OBJECT_RVA)(itemIid, 1, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The endowment the bar holds now into value (PRESENT with its item, spell and per-tab selection).
static void Gather(uintptr_t spellUi, AcSpellEndowmentState& value) {
    uint32_t itemIid = 0u;
    uint32_t spellId = 0u;
    bool selected[AC_ACTION_BAR_TAB_COUNT]{};
    __try {
        itemIid = *reinterpret_cast<uint32_t*>(spellUi + SPELL_UI_ENDOWMENT_ITEM);
        spellId = *reinterpret_cast<uint32_t*>(spellUi + SPELL_UI_ENDOWMENT_SPELL);
        for (uint32_t tab = 0u; tab < AC_ACTION_BAR_TAB_COUNT; ++tab) {
            selected[tab] = *reinterpret_cast<uint8_t*>(
                spellUi + SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE + SUBMENU_ENDOWMENT_SELECTED) != 0u;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (!itemIid || !spellId) {
        return;
    }
    // Its metadata as a favorite's; a spell the table does not read publishes its id alone (no METADATA_VALID).
    AcBridge_ReadSpellMetadata(spellId, &value.spell);
    value.flags |= AC_SPELL_ENDOWMENT_PRESENT;
    value.item_iid = itemIid;
    value.selected_tabs = AcSpellEndowment_SelectedTabs(selected, itemIid);
}

static void Publish(const AcSpellEndowmentState& value) {
    AcSpellEndowmentState& state = g_shared->spell_endowment.state;
    if (g_published && memcmp(reinterpret_cast<const uint8_t*>(&value) + 4,
                              reinterpret_cast<const uint8_t*>(&g_last) + 4, sizeof(value) - 4) == 0) {
        return;
    }
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&state.seq));
    _ReadWriteBarrier();
    memcpy(reinterpret_cast<uint8_t*>(&state) + 4, reinterpret_cast<const uint8_t*>(&value) + 4, sizeof(state) - 4);
    _ReadWriteBarrier();
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&state.seq));
    g_last = value;
    g_published = true;
}

void AcBridge_SpellEndowmentInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_published = false;
    g_last = AcSpellEndowmentState{};
    if (!shared) {
        return;
    }
    const DWORD locked = input_mutex ? WaitForSingleObject(input_mutex, 1000u) : WAIT_FAILED;
    if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
        AcSpellEndowmentRequest& request = shared->spell_endowment.request;
        request.schema = AC_SPELL_ENDOWMENT_SCHEMA;
        request.accepted_seq = request.publish_seq;
        ReleaseMutex(input_mutex);
    }
}

void AcBridge_TickSpellEndowment(AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared || shared != g_shared) {
        return;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
    AcSpellEndowmentState& value = g_value;
    memset(&value, 0, sizeof(value));
    value.schema = AC_SPELL_ENDOWMENT_SCHEMA;
    value.bridge_epoch = BridgeEpoch();
    value.last_request_seq = g_last.last_request_seq;
    value.last_result = g_last.last_result;
    value.last_refusal = g_last.last_refusal;

    uintptr_t spellUi = 0u;
    uint32_t openTab = 0u;
    const bool bSpellBar = base && player_iid && CallsAvailable(base) && AcBridge_FindSpellBar(&spellUi, &openTab);
    AcSpellEndowmentFacts facts{};
    facts.bSpellBar = bSpellBar;
    facts.BridgeEpoch = value.bridge_epoch;
    facts.OpenTab = openTab;
    if (bSpellBar) {
        value.flags |= AC_SPELL_ENDOWMENT_VALID;
        Gather(spellUi, value);
        facts.ItemIid = value.item_iid;
    }

    // UE's request: taken whatever it is; applied only when it is current.
    const DWORD locked = g_input_mutex ? WaitForSingleObject(g_input_mutex, 0) : WAIT_FAILED;
    if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
        AcSpellEndowmentRequest& channel = shared->spell_endowment.request;
        const bool bPending = channel.publish_seq != channel.accepted_seq;
        const AcSpellEndowmentRequest request = channel;
        if (bPending) {
            channel.accepted_seq = channel.publish_seq;
        }
        ReleaseMutex(g_input_mutex);
        if (bPending) {
            uint32_t refusal = AcSpellEndowment_CheckRequest(request, facts);
            uint32_t result = AC_SPELL_ENDOWMENT_RESULT_REFUSED;
            if (refusal == AC_SPELL_ENDOWMENT_REFUSAL_NONE) {
                const bool bApplied = request.operation == AC_SPELL_ENDOWMENT_OP_SELECT
                    ? ApplySelect(base, spellUi, request.tab) : ApplyCast(base, request.item_iid);
                if (bApplied) {
                    result = AC_SPELL_ENDOWMENT_RESULT_SENT;
                } else {
                    g_calls = -1;  // never call into a bar this channel no longer understands
                    refusal = AC_SPELL_ENDOWMENT_REFUSAL_UNAVAILABLE;
                }
            }
            value.last_request_seq = request.publish_seq;
            value.last_result = result;
            value.last_refusal = result == AC_SPELL_ENDOWMENT_RESULT_REFUSED ? refusal : AC_SPELL_ENDOWMENT_REFUSAL_NONE;
            if (result == AC_SPELL_ENDOWMENT_RESULT_SENT && request.operation == AC_SPELL_ENDOWMENT_OP_SELECT) {
                // This frame publishes the selection just made (the action bar's capture follows this tick).
                value.selected_tabs = 0u;
                Gather(spellUi, value);
            }
        }
    }
    Publish(value);
}
