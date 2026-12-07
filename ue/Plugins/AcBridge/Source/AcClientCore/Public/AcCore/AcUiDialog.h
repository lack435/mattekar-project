#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcUiPanel.h"

#include <cstdint>
#include <string>

// The client's modal dialogs (re/wire/ui-dialogs.md): their templates in the dialog layout, and how a dialog sizes its
// box to its text and stands at the screen's centre.
namespace AcCore
{
	constexpr uint32_t UiDialogLayoutId = 0x2100003Cu;
	// The templates' roots: a yes/no question and a message with one button.
	constexpr uint32_t UiConfirmationDialogRoot = 0x15u;
	constexpr uint32_t UiMessageDialogRoot = 0x24u;
	// Every dialog's box and text, and the templates' buttons.
	constexpr uint32_t UiDialogBox = 0x3Du;
	constexpr uint32_t UiDialogText = 0x3Eu;
	constexpr uint32_t UiDialogYes = 0x17u;
	constexpr uint32_t UiDialogNo = 0x19u;
	constexpr uint32_t UiDialogOk = 0x26u;

	// Dialog::UpdateDialogText then UpdatePopupSizeAndPosition: the text wrapped in its element, the box grown (never
	// shrunk) by what the text's height exceeds its element, and the box centred on the root. False when the panel
	// is not a dialog or the text's font does not load.
	AC_CORE_API bool SetUiDialogText(FUiPanel& Panel, const std::u16string& Text, const FUiPanelResources& Resources);
}
