#include "examine_text_policy.h"
#include <assert.h>
#include <string.h>

int main()
{
    AcUiAppraisal Appraisal{};
    assert(AcBridge_AppendExamineEntry(Appraisal, AC_UI_EXAMINE_HERITAGE, 0, nullptr, "Male Sho"));
    assert(AcBridge_AppendExamineEntry(Appraisal, AC_UI_EXAMINE_LINE, AcBridge_ExamineTone(2), "Society:",
        "Celestial Hand ~ Adept"));
    // Retail's blank spacer row: an entry with an empty label and value.
    assert(AcBridge_AppendExamineEntry(Appraisal, AC_UI_EXAMINE_LINE, 0, "", ""));
    assert(Appraisal.flags & AC_APPRAISAL_HAS_EXAMINE_TEXT);
    assert(!(Appraisal.flags & AC_APPRAISAL_EXAMINE_TRUNCATED));
    assert(Appraisal.examine_count == 3);
    const char* Text = Appraisal.examine_text;
    assert(Text[0] == AC_UI_EXAMINE_HERITAGE && Text[1] == 0 && Text[2] == 0);
    assert(strcmp(Text + 3, "Male Sho") == 0);
    const char* Second = Text + 3 + 9;
    assert(Second[0] == AC_UI_EXAMINE_LINE && Second[1] == AC_UI_EXAMINE_TONE_RIVAL_SOCIETY);
    assert(strcmp(Second + 2, "Society:") == 0);
    assert(strcmp(Second + 2 + 9, "Celestial Hand ~ Adept") == 0);
    const char* Third = Second + 2 + 9 + 23;
    assert(Third[0] == AC_UI_EXAMINE_LINE && Third[2] == 0 && Third[3] == 0);
    assert(Appraisal.examine_bytes == static_cast<uint32_t>(Third + 4 - Text));

    // An unknown flag is plain.
    assert(AcBridge_ExamineTone(7) == AC_UI_EXAMINE_TONE_PLAIN);
    assert(AcBridge_ExamineTone(-1) == AC_UI_EXAMINE_TONE_PLAIN);

    // The fill's staged rows follow the headlines read after it, in order, tones kept.
    AcUiAppraisal Rows{};
    assert(AcBridge_AppendExamineEntry(Rows, AC_UI_EXAMINE_LINE, 0, "", ""));
    assert(AcBridge_AppendExamineEntry(Rows, AC_UI_EXAMINE_LINE, 1, "Society:", "Celestial Hand ~ Knight"));
    AcUiAppraisal Panel{};
    assert(AcBridge_AppendExamineEntry(Panel, AC_UI_EXAMINE_HERITAGE, 0, "", "Male Sho"));
    AcBridge_AppendExamineEntries(Panel, Rows);
    assert(Panel.examine_count == 3);
    assert(Panel.examine_bytes == 2 + 1 + 9 + Rows.examine_bytes);
    assert(memcmp(Panel.examine_text + 2 + 1 + 9, Rows.examine_text, Rows.examine_bytes) == 0);
    assert(!(Panel.flags & AC_APPRAISAL_EXAMINE_TRUNCATED));
    // Rows that were cut while staged leave the record marked cut.
    Rows.flags |= AC_APPRAISAL_EXAMINE_TRUNCATED;
    AcUiAppraisal Cut{};
    AcBridge_AppendExamineEntries(Cut, Rows);
    assert(Cut.examine_count == 2 && (Cut.flags & AC_APPRAISAL_EXAMINE_TRUNCATED));
    // A malformed staged record (a row without its value's terminator) yields what came before it.
    AcUiAppraisal Torn = Rows;
    Torn.flags = 0;
    Torn.examine_bytes -= 1;
    AcUiAppraisal FromTorn{};
    AcBridge_AppendExamineEntries(FromTorn, Torn);
    assert(FromTorn.examine_count == 1);

    // Filling up: the entry that does not fit whole is left out and the record says so; what fit
    // stays intact.
    AcUiAppraisal Full{};
    char Value[100];
    memset(Value, 'x', sizeof(Value) - 1);
    Value[sizeof(Value) - 1] = 0;
    uint32_t Appended = 0;
    while (AcBridge_AppendExamineEntry(Full, AC_UI_EXAMINE_LINE, 0, "Label:", Value)) {
        ++Appended;
    }
    const uint32_t EntryBytes = 2 + 7 + 100;
    assert(Appended == AC_UI_EXAMINE_TEXT_MAX / EntryBytes);
    assert(Full.examine_count == Appended);
    assert(Full.examine_bytes == Appended * EntryBytes);
    assert(Full.flags & AC_APPRAISAL_EXAMINE_TRUNCATED);
    // A later row that would fit is left out too, so the list stays a prefix of the panel.
    assert(!AcBridge_AppendExamineEntry(Full, AC_UI_EXAMINE_LINE, 0, "", ""));
    assert(Full.examine_count == Appended);
    return 0;
}
