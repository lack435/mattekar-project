// examine_text_capture.cpp -- v156 (#3804): see examine_text_capture.h. Addresses are the 2015
// acclient.exe (no ASLR; VA = 0x400000 + RVA), from the panel fills' disassembly and proved live by
// re/tools/frida/char_examine_probe.js (re/offsets/ui-semantic-events.md "Player and creature examine
// text").

#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "MinHook.h"
#include "diag_log.h"
#include "examine_text_capture.h"
#include "examine_text_policy.h"
#include "system_text_wire.h"

namespace {
    // CharExamineUI::SetAppraiseInfo and CreatureExamineUI::SetAppraiseInfo (vtable slot 1 of
    // 0x7B0574 / 0x7B0568): thiscall(this, 2 words), `ret 8`.
    const uint32_t CHAR_FILL_RVA = 0x0B4EF0;
    const uint8_t CHAR_FILL_PROLOGUE[] = { 0x81, 0xEC, 0x2C, 0x01, 0x00, 0x00, 0x53, 0x55 };
    const uint32_t CREATURE_FILL_RVA = 0x0B4690;
    const uint8_t CREATURE_FILL_PROLOGUE[] = { 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00, 0x53, 0x55 };
    // BasicCreatureExamineUI::AddLineToMiscInfo: thiscall(this, PStringBase<ushort>* label,
    // PStringBase<ushort>* value, int flag), `ret 0xC`. The flag colors the row (nonzero only on Society).
    const uint32_t ADD_MISC_LINE_RVA = 0x0ABF30;
    const uint8_t ADD_MISC_LINE_PROLOGUE[] = { 0x8B, 0x89, 0x8C, 0x00, 0x00, 0x00, 0x85, 0xC9 };
    // UIElement_Text::GetText: thiscall(this, PStringBase<ushort>* out) -> out, `ret 4`; the out holds a
    // reference the caller releases with PStringBase<ushort>'s destructor.
    const uint32_t TEXT_GET_RVA = 0x066830;
    const uint8_t TEXT_GET_PROLOGUE[] = { 0x51, 0xA1, 0x40, 0x83, 0x81, 0x00, 0x53, 0x56 };
    // The text reset UIElement_Text::SetText runs before it sets (thiscall(this)); the char fill also
    // runs it on the allegiance field before it decides whether to set one.
    const uint32_t TEXT_CLEAR_RVA = 0x067AE0;
    const uint8_t TEXT_CLEAR_PROLOGUE[] = { 0x56, 0x8B, 0xF1, 0xE8 };
    const uint32_t PSTRING_WIDE_DTOR_RVA = 0x0011B0;
    const uint8_t PSTRING_WIDE_DTOR_PROLOGUE[] = { 0x56, 0x8B, 0x31, 0x83, 0xEE, 0x14 };

    // CharExamineUI's text fields (its constructor finds them by element id: 0x10000150 heritage, 0x10000151
    // profession, 0x10000152 PK status, 0x1000053A allegiance), and the panel title its fill sets on its owner
    // (0x4B55DA: [[this+0x70]+0x610]).
    const uint32_t CHAR_HERITAGE = 0x90, CHAR_PROFESSION = 0x94, CHAR_PK_STATUS = 0x98, CHAR_ALLEGIANCE = 0x9C;
    const uint32_t PANEL_OWNER = 0x70, OWNER_TITLE = 0x610;
    // CreatureExamineUI's creature-type field (0x4B4725).
    const uint32_t CREATURE_SPECIES = 0x90;

    const uint32_t TEXT_MAX_UNITS = 512;
    const uint32_t LABEL_MAX = 64;
    const uint32_t VALUE_MAX = 256;

    typedef void(__fastcall* FillFn)(void* self, void* edx, uint32_t a0, uint32_t a1);
    typedef void(__fastcall* AddMiscLineFn)(void* self, void* edx, void* label, void* value, int32_t flag);
    typedef void*(__thiscall* TextGetFn)(void* self, uintptr_t* out);
    typedef void(__thiscall* TextClearFn)(void* self);
    typedef void(__thiscall* PStringWideDtorFn)(uintptr_t* self);

    uintptr_t g_base = 0;
    FillFn g_origCharFill = nullptr;
    FillFn g_origCreatureFill = nullptr;
    AddMiscLineFn g_origAddMiscLine = nullptr;
    void* g_fnCharFill = nullptr;
    void* g_fnCreatureFill = nullptr;
    void* g_fnAddMiscLine = nullptr;

    // The capture the current appraisal notice opened on this thread, or none.
    __declspec(thread) AcUiAppraisal* t_capture = nullptr;

    bool PrologueMatches(uintptr_t at, const uint8_t* signature, size_t length) {
        __try {
            return memcmp(reinterpret_cast<const void*>(at), signature, length) == 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    uintptr_t ReadField(uintptr_t object, uint32_t offset) {
        if (!object) return 0;
        __try {
            return *reinterpret_cast<const uintptr_t*>(object + offset);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
    }

    // A PStringBase<ushort>* argument's text as UTF-8 (empty when it has none).
    void CopyWide(void* pstring, char* out, uint32_t capacity) {
        out[0] = 0;
        if (!pstring) return;
        __try {
            const uint16_t* units = *reinterpret_cast<const uint16_t* const*>(pstring);
            AcSystemTextWire::CopyUtf16ToUtf8Trimmed(units, TEXT_MAX_UNITS, out, capacity);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            out[0] = 0;
        }
    }

    void ClearText(uintptr_t element) {
        if (!element) return;
        __try {
            reinterpret_cast<TextClearFn>(g_base + TEXT_CLEAR_RVA)(reinterpret_cast<void*>(element));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    // What a text field shows, through the client's own GetText, as UTF-8 (empty when it shows nothing).
    void ReadText(uintptr_t element, char* out, uint32_t capacity) {
        out[0] = 0;
        if (!element) return;
        uintptr_t text = 0;
        bool bHeld = false;
        __try {
            __try {
                reinterpret_cast<TextGetFn>(g_base + TEXT_GET_RVA)(reinterpret_cast<void*>(element), &text);
                bHeld = true;
                CopyWide(&text, out, capacity);
            } __finally {
                if (bHeld) {
                    reinterpret_cast<PStringWideDtorFn>(g_base + PSTRING_WIDE_DTOR_RVA)(&text);
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            out[0] = 0;
        }
    }

    void AppendField(AcUiAppraisal& capture, uint8_t kind, uintptr_t element) {
        char text[VALUE_MAX];
        ReadText(element, text, sizeof(text));
        if (text[0]) {
            AcBridge_AppendExamineEntry(capture, kind, AC_UI_EXAMINE_TONE_PLAIN, "", text);
        }
    }

    // The fills set a headline only when they have one, so each is cleared first: what it shows after the
    // fill is this examine's, never the last one's. The misc rows the fill adds are staged and follow the
    // headlines read after it, so the packed entries keep the panel's order and a full record loses its
    // last rows, never its headlines.
    void __fastcall HookedCharFill(void* self, void* edx, uint32_t a0, uint32_t a1) {
        AcUiAppraisal* capture = t_capture;
        if (!capture) {
            g_origCharFill(self, edx, a0, a1);
            return;
        }
        const uintptr_t panel = reinterpret_cast<uintptr_t>(self);
        const uintptr_t heritage = ReadField(panel, CHAR_HERITAGE);
        const uintptr_t profession = ReadField(panel, CHAR_PROFESSION);
        const uintptr_t pkStatus = ReadField(panel, CHAR_PK_STATUS);
        const uintptr_t allegiance = ReadField(panel, CHAR_ALLEGIANCE);
        ClearText(heritage);
        ClearText(profession);
        ClearText(pkStatus);
        ClearText(allegiance);
        AcUiAppraisal rows{};
        t_capture = &rows;
        g_origCharFill(self, edx, a0, a1);
        t_capture = capture;
        AppendField(*capture, AC_UI_EXAMINE_TITLE, ReadField(ReadField(panel, PANEL_OWNER), OWNER_TITLE));
        AppendField(*capture, AC_UI_EXAMINE_HERITAGE, heritage);
        AppendField(*capture, AC_UI_EXAMINE_PROFESSION, profession);
        AppendField(*capture, AC_UI_EXAMINE_PK_STATUS, pkStatus);
        AppendField(*capture, AC_UI_EXAMINE_ALLEGIANCE, allegiance);
        AcBridge_AppendExamineEntries(*capture, rows);
    }

    void __fastcall HookedCreatureFill(void* self, void* edx, uint32_t a0, uint32_t a1) {
        AcUiAppraisal* capture = t_capture;
        if (!capture) {
            g_origCreatureFill(self, edx, a0, a1);
            return;
        }
        const uintptr_t species = ReadField(reinterpret_cast<uintptr_t>(self), CREATURE_SPECIES);
        ClearText(species);
        AcUiAppraisal rows{};
        t_capture = &rows;
        g_origCreatureFill(self, edx, a0, a1);
        t_capture = capture;
        AppendField(*capture, AC_UI_EXAMINE_SPECIES, species);
        AcBridge_AppendExamineEntries(*capture, rows);
    }

    void __fastcall HookedAddMiscLine(void* self, void* edx, void* label, void* value, int32_t flag) {
        if (AcUiAppraisal* capture = t_capture) {
            char labelText[LABEL_MAX];
            char valueText[VALUE_MAX];
            CopyWide(label, labelText, sizeof(labelText));
            CopyWide(value, valueText, sizeof(valueText));
            AcBridge_AppendExamineEntry(*capture, AC_UI_EXAMINE_LINE, AcBridge_ExamineTone(flag), labelText,
                valueText);
        }
        g_origAddMiscLine(self, edx, label, value, flag);
    }

    bool InstallOne(uintptr_t addr, LPVOID detour, LPVOID* orig) {
        void* target = reinterpret_cast<void*>(addr);
        if (MH_CreateHook(target, detour, orig) != MH_OK) return false;
        if (MH_EnableHook(target) != MH_OK) { MH_RemoveHook(target); return false; }
        return true;
    }

    bool RemoveOne(void*& fn) {
        if (!fn) return true;
        const MH_STATUS removed = MH_RemoveHook(fn);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) return false;
        fn = nullptr;
        return true;
    }
}

void AcBridge_InstallExamineTextHooks(uintptr_t base) {
    if (g_fnCharFill || g_fnCreatureFill || g_fnAddMiscLine) return;
    // A stale address would corrupt the client's examine panel, so every leaf and every client call
    // the detours make must match, or nothing is hooked: an appraisal then simply carries no text.
    if (!PrologueMatches(base + CHAR_FILL_RVA, CHAR_FILL_PROLOGUE, sizeof(CHAR_FILL_PROLOGUE)) ||
        !PrologueMatches(base + CREATURE_FILL_RVA, CREATURE_FILL_PROLOGUE, sizeof(CREATURE_FILL_PROLOGUE)) ||
        !PrologueMatches(base + ADD_MISC_LINE_RVA, ADD_MISC_LINE_PROLOGUE, sizeof(ADD_MISC_LINE_PROLOGUE)) ||
        !PrologueMatches(base + TEXT_GET_RVA, TEXT_GET_PROLOGUE, sizeof(TEXT_GET_PROLOGUE)) ||
        !PrologueMatches(base + TEXT_CLEAR_RVA, TEXT_CLEAR_PROLOGUE, sizeof(TEXT_CLEAR_PROLOGUE)) ||
        !PrologueMatches(base + PSTRING_WIDE_DTOR_RVA, PSTRING_WIDE_DTOR_PROLOGUE,
                         sizeof(PSTRING_WIDE_DTOR_PROLOGUE))) {
        AcBridge_DiagLog("examine_text: prologue mismatch; examine panel text not hooked");
        return;
    }
    g_base = base;
    if (InstallOne(base + CHAR_FILL_RVA, &HookedCharFill, reinterpret_cast<LPVOID*>(&g_origCharFill))) {
        g_fnCharFill = reinterpret_cast<void*>(base + CHAR_FILL_RVA);
    }
    if (InstallOne(base + CREATURE_FILL_RVA, &HookedCreatureFill, reinterpret_cast<LPVOID*>(&g_origCreatureFill))) {
        g_fnCreatureFill = reinterpret_cast<void*>(base + CREATURE_FILL_RVA);
    }
    if (InstallOne(base + ADD_MISC_LINE_RVA, &HookedAddMiscLine, reinterpret_cast<LPVOID*>(&g_origAddMiscLine))) {
        g_fnAddMiscLine = reinterpret_cast<void*>(base + ADD_MISC_LINE_RVA);
    }
    if (!g_fnCharFill || !g_fnCreatureFill || !g_fnAddMiscLine) {
        AcBridge_DiagLog("examine_text: a hook failed to install; examine panel text is partial");
    }
}

bool AcBridge_RemoveExamineTextHooks() {
    bool removedAll = RemoveOne(g_fnCharFill);
    removedAll = RemoveOne(g_fnCreatureFill) && removedAll;
    removedAll = RemoveOne(g_fnAddMiscLine) && removedAll;
    return removedAll;
}

void AcBridge_BeginExamineText(AcUiAppraisal* Out) {
    t_capture = Out;
}

void AcBridge_EndExamineText() {
    t_capture = nullptr;
}
