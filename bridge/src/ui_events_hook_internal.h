// ui_events_hook_internal.h -- the appraisal decoders ui_events_hook.cpp calls from its
// SetAppraiseInfo hook (ui_events_hook_appraisal.cpp), and the PStringBase layout both
// files read. Internal to the UI event hooks; the public surface is ui_events_hook.h.
#pragma once
#include <stdint.h>
#include "ac_bridge_protocol.h"

namespace UiEventsHookPrivate {
    const uint32_t PSTR_INLINE = 0x14; // PStringBase<char>: chars at (*arg)+0x14 (P0)

    // ui_events_hook_appraisal.cpp: copy a stack-owned AppraisalProfile synchronously,
    // inside SEH, into the pointer-free published records.
    void FillItemDetail(uint32_t iid, void* info, AcItemDetailRecord* out);
    void FillAppraisal(uint32_t iid, void* info, AcUiAppraisal* out);
}
