#pragma once

struct FAcNativeAppraisal;
struct FAcUiAppraisalEvent;

/** Add the native reply's character or creature text in the retail examination entry format. */
void AcProjectNativeActorExamine(const FAcNativeAppraisal& Source, FAcUiAppraisalEvent& Out);
