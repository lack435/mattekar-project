#include "AcOriginalViewRetailArt.h"

// A retail window's tooltips (re/wire/ui-tooltips.md): the one under its pointer, its template drawn from the same art,
// and a template's text laid out and fitted.

static std::u16string ToTooltipCodeUnits(const FString& Text)
{
	std::u16string CodeUnits;
	CodeUnits.reserve(Text.Len());
	for (const TCHAR Character : Text)
	{
		CodeUnits.push_back(static_cast<char16_t>(Character));
	}
	return CodeUnits;
}

// A tooltip template's root names its text element (enum property 0x4A; UIElementManager::StartTooltip).
static constexpr uint32 GAcTooltipTextProperty = 0x4Au;

bool FAcRetailWindow::SetTooltipText(uint32 ElementId, const FString& Text)
{
	const uint32 Label = ElementId != 0u ? ElementId
		: Panel.FindElementWord(Source.Root.Id, GAcTooltipTextProperty).value_or(AcCore::UiTooltipTextId);
	const bool bSet = bBuilt && Panel.SetFittedTooltipText(Label, ToTooltipCodeUnits(Text), Resources);
	bDirty |= bSet;
	return bSet;
}

void FAcRetailWindow::SetElementTooltip(uint32 ElementId, const FString& Text)
{
	if (const FString* Last = ElementTooltips.Find(ElementId); Last && Last->Equals(Text, ESearchCase::CaseSensitive))
	{
		return;
	}
	ElementTooltips.Add(ElementId, Text);
	Panel.SetTooltip(ElementId, ToTooltipCodeUnits(Text));
}

bool FAcRetailWindow::FindPointerTooltip(FAcRetailTooltip& OutTooltip) const
{
	AcCore::FUiTooltip Found;
	if (!bBuilt || !Panel.FindPointerTooltip(Resources, Found))
	{
		return false;
	}
	OutTooltip = FAcRetailTooltip();
	OutTooltip.Text.Reserve(static_cast<int32>(Found.Text.size()));
	for (const char16_t Unit : Found.Text)
	{
		OutTooltip.Text.AppendChar(static_cast<TCHAR>(Unit));
	}
	OutTooltip.TemplateLayoutId = Found.TemplateLayoutId;
	OutTooltip.TemplateElementId = Found.TemplateElementId;
	OutTooltip.OwnerElementId = Found.OwnerElementId;
	OutTooltip.OwnerBox = FIntRect(Found.OwnerBox.Left, Found.OwnerBox.Top, Found.OwnerBox.Right, Found.OwnerBox.Bottom);
	if (Found.HoverDelay)
	{
		OutTooltip.HoverDelay = *Found.HoverDelay;
	}
	return true;
}

TSharedPtr<IAcOriginalViewRetailWindow> FAcRetailWindow::CreateTooltipWindow(uint32 LayoutId, uint32 RootKey) const
{
	return Source.CreateWindow ? Source.CreateWindow(LayoutId, RootKey) : nullptr;
}
