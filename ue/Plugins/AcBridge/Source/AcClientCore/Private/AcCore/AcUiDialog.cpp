#include "AcCore/AcUiDialog.h"

#include <optional>

namespace AcCore
{
	bool SetUiDialogText(FUiPanel& Panel, const std::u16string& Text, const FUiPanelResources& Resources)
	{
		FUiRect TextRect;
		FUiRect BoxRect;
		if (!Panel.FindElementRect(UiDialogText, TextRect) || !Panel.FindElementRect(UiDialogBox, BoxRect) ||
			!Panel.SetWrappedText(UiDialogText, Text, Resources))
		{
			return false;
		}
		const int32_t TextHeight = TextRect.Bottom - TextRect.Top;
		const int32_t BoxHeight = BoxRect.Bottom - BoxRect.Top;
		const std::optional<int32_t> Scrollable = Panel.GetTextScrollHeight(UiDialogText);
		const int32_t Grown = Scrollable.value_or(TextHeight) - TextHeight + BoxHeight;
		if (BoxHeight < Grown)
		{
			Panel.ResizeElement(UiDialogBox, BoxRect.Right - BoxRect.Left, Grown);
		}
		const FUiRect Root = Panel.GetScreenRect();
		Panel.CenterElementAt(UiDialogBox, (Root.Right - Root.Left) / 2, (Root.Bottom - Root.Top) / 2);
		return true;
	}
}
