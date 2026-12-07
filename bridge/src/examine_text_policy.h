#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

// v156 (#3804): pack one entry of retail's player or creature examine panel into the appraisal's
// examine_text: kind, tone, the label and the value, each string UTF-8 and NUL-terminated (an empty
// label for a headline kind). An entry that does not fit whole is left out and marks the record
// AC_APPRAISAL_EXAMINE_TRUNCATED, and so is every entry after it: a reader sees a whole prefix of the
// panel, never half a row or a row out of order. Pure: the capture converts the client's UTF-16
// before calling this.
static inline bool AcBridge_AppendExamineEntry(AcUiAppraisal& Out, uint8_t Kind, uint8_t Tone,
                                               const char* Label, const char* Value)
{
    if (Out.flags & AC_APPRAISAL_EXAMINE_TRUNCATED) {
        return false;
    }
    if (!Label) {
        Label = "";
    }
    if (!Value) {
        Value = "";
    }
    uint32_t LabelLength = 0;
    while (Label[LabelLength]) {
        ++LabelLength;
    }
    uint32_t ValueLength = 0;
    while (Value[ValueLength]) {
        ++ValueLength;
    }
    const uint32_t Used = Out.examine_bytes;
    const uint32_t Needed = 2u + LabelLength + 1u + ValueLength + 1u;
    if (Used > AC_UI_EXAMINE_TEXT_MAX || Needed > AC_UI_EXAMINE_TEXT_MAX - Used) {
        Out.flags |= AC_APPRAISAL_EXAMINE_TRUNCATED;
        return false;
    }
    char* Write = Out.examine_text + Used;
    *Write++ = static_cast<char>(Kind);
    *Write++ = static_cast<char>(Tone);
    for (uint32_t Index = 0; Index <= LabelLength; ++Index) {
        *Write++ = Label[Index];
    }
    for (uint32_t Index = 0; Index <= ValueLength; ++Index) {
        *Write++ = Value[Index];
    }
    Out.examine_bytes = Used + Needed;
    ++Out.examine_count;
    Out.flags |= AC_APPRAISAL_HAS_EXAMINE_TEXT;
    return true;
}

// Append Staged's entries to Out in order, by the same rule, and carry Staged's own truncation: the
// panel's misc rows are staged during its fill and follow its headlines, which are read after it.
static inline void AcBridge_AppendExamineEntries(AcUiAppraisal& Out, const AcUiAppraisal& Staged)
{
    const uint32_t Used = Staged.examine_bytes < AC_UI_EXAMINE_TEXT_MAX ? Staged.examine_bytes : AC_UI_EXAMINE_TEXT_MAX;
    const char* Text = Staged.examine_text;
    uint32_t At = 0;
    for (uint32_t Index = 0; Index < Staged.examine_count && At + 2u <= Used; ++Index) {
        const uint32_t LabelAt = At + 2u;
        uint32_t ValueAt = LabelAt;
        while (ValueAt < Used && Text[ValueAt]) {
            ++ValueAt;
        }
        ++ValueAt;
        uint32_t End = ValueAt;
        while (End < Used && Text[End]) {
            ++End;
        }
        if (End >= Used) {
            break;
        }
        AcBridge_AppendExamineEntry(Out, static_cast<uint8_t>(Text[At]), static_cast<uint8_t>(Text[At + 1u]),
            Text + LabelAt, Text + ValueAt);
        At = End + 1u;
    }
    if (Staged.flags & AC_APPRAISAL_EXAMINE_TRUNCATED) {
        Out.flags |= AC_APPRAISAL_EXAMINE_TRUNCATED;
    }
}

// The tone of a misc-info row from the flag retail passed AddLineToMiscInfo; an unknown flag is plain.
static inline uint8_t AcBridge_ExamineTone(int32_t Flag)
{
    return Flag == AC_UI_EXAMINE_TONE_OWN_SOCIETY || Flag == AC_UI_EXAMINE_TONE_RIVAL_SOCIETY
        ? static_cast<uint8_t>(Flag) : static_cast<uint8_t>(AC_UI_EXAMINE_TONE_PLAIN);
}
