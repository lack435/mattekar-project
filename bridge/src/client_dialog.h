// client_dialog.h -- v149 (#3326): the client's own yes/no questions (DialogFactory callback dialogs:
// @die, @house abandon, the PK altars, ...), found and answered on the game thread for the dialog ring
// (server_dialog.cpp publishes them). re/offsets/client-dialogs.md has the evidence.
#pragma once

#include <stdint.h>

// The context of the callback dialog the client shows now (DialogFactory's current dialog of the
// default type, a ConfirmationDialog raised through MakeCallbackDialogInCurrentUI), or 0.
uint32_t AcBridge_ShownClientDialog();
// That dialog's text (property 0xC5 through the client's StringInfo::GetString) as UTF-8 in out,
// cut to capacity; outFullLength is the whole text's UTF-8 length. False when it can't be read.
bool AcBridge_ReadClientDialogText(uint32_t context, char* out, uint32_t capacity, uint32_t* outFullLength);
// Press the shown dialog's Yes or No (ConfirmationDialog::ListenToElementMessage, as a click does),
// when it is still the one with this context. False when it is not shown, the press faulted, or the
// dialog did not take the click (it returns lrStopProcessing, 2, when it did).
bool AcBridge_AnswerClientDialog(uint32_t context, bool yes);
bool AcBridge_InstallClientDialogHook();
bool AcBridge_RemoveClientDialogHook();
