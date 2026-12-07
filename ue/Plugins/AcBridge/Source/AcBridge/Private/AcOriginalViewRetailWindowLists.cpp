#include "AcOriginalViewRetailArt.h"

void FAcRetailWindow::SetTextList(uint32 ListElementId, uint32 EntryLayoutId, uint32 EntryKey,
	const TArray<FString>& Entries, int32 Selected)
{
	FTextList Edit;
	Edit.LayoutId = EntryLayoutId;
	Edit.EntryKey = EntryKey;
	Edit.Texts = Entries;
	Edit.Selected = Selected;
	const FTextList* Previous = TextLists.Find(ListElementId);
	if (Previous && *Previous == Edit)
	{
		return;
	}
	const bool bFirst = Previous == nullptr;
	TextLists.Add(ListElementId, Edit);
	// The core fills a list once, so a list that changes takes a fresh panel.
	if (bFirst && bBuilt)
	{
		ApplyTextList(ListElementId, Edit);
		bDirty = true;
	}
	else
	{
		Rebuild();
	}
}

void FAcRetailWindow::ApplyTextList(uint32 ListElementId, const FTextList& List)
{
	const AcCore::FUiLayoutElement* Template = Source.FindTemplate ? Source.FindTemplate(List.LayoutId, List.EntryKey) : nullptr;
	if (!Template)
	{
		return;
	}
	std::vector<std::u16string> Entries;
	Entries.reserve(List.Texts.Num());
	for (const FString& Text : List.Texts)
	{
		Entries.push_back(ToCodeUnits(Text));
	}
	Panel.SetTextList(ListElementId, *Template, Entries, List.Selected);
}

void FAcRetailWindow::SetLayoutList(uint32 ListElementId, uint32 EntryLayoutId,
	const TArray<FAcRetailListRow>& Rows, int32 Selected)
{
	FLayoutList Edit{EntryLayoutId, Rows, Selected};
	const FLayoutList* Previous = LayoutLists.Find(ListElementId);
	if (Previous && *Previous == Edit)
	{
		return;
	}
	const bool bFirst = !Previous;
	const bool bUpdatedFields = bBuilt && Previous && UpdateLayoutListFields(ListElementId, *Previous, Edit);
	const FLayoutList& Stored = LayoutLists.Add(ListElementId, MoveTemp(Edit));
	if (bUpdatedFields)
	{
		bDirty = true;
	}
	else if (bFirst && bBuilt)
	{
		ApplyLayoutList(ListElementId, Stored);
		bDirty = true;
	}
	else
	{
		Rebuild();
	}
}

bool FAcRetailWindow::ApplyListRowControl(uint32 ListElementId, int32 RowIndex,
	const FAcRetailListField& Field)
{
	AcCore::FUiListRowControl Control;
	if (Field.bHighlighted)
	{
		Control.Highlighted = *Field.bHighlighted;
	}
	if (Field.bGhosted)
	{
		Control.Ghosted = *Field.bGhosted;
	}
	if (Field.SliderPosition)
	{
		Control.SliderPosition = *Field.SliderPosition;
	}
	if (Field.Tooltip)
	{
		Control.Tooltip = ToCodeUnits(*Field.Tooltip);
	}
	if (Field.OverrideSurfaceId)
	{
		Control.ImageOverride = *Field.OverrideSurfaceId && Resources.FindImage
			? Resources.FindImage(*Field.OverrideSurfaceId) : nullptr;
	}
	return !(Control.Highlighted || Control.Ghosted || Control.SliderPosition || Control.Tooltip || Control.ImageOverride) ||
		Panel.SetListRowControl(ListElementId, RowIndex, Field.ElementId, Control);
}

bool FAcRetailWindow::UpdateLayoutListFields(uint32 ListElementId, const FLayoutList& Previous, const FLayoutList& Updated)
{
	if (Previous.LayoutId != Updated.LayoutId || Previous.Selected != Updated.Selected ||
		Previous.Rows.Num() != Updated.Rows.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Updated.Rows.Num(); ++Index)
	{
		const FAcRetailListRow& Before = Previous.Rows[Index];
		const FAcRetailListRow& After = Updated.Rows[Index];
		if (Before.TemplateKey != After.TemplateKey || Before.State != After.State || Before.Fields.Num() != After.Fields.Num() ||
			Before.bFitText || After.bFitText)
		{
			return false;
		}
		for (int32 FieldIndex = 0; FieldIndex < After.Fields.Num(); ++FieldIndex)
		{
			const FAcRetailListField& BeforeField = Before.Fields[FieldIndex];
			const FAcRetailListField& Field = After.Fields[FieldIndex];
			if (BeforeField == Field)
			{
				continue;
			}
			FAcRetailListField Comparable = BeforeField;
			Comparable.Text = Field.Text;
			Comparable.bHighlighted = Field.bHighlighted;
			Comparable.bGhosted = Field.bGhosted;
			Comparable.SliderPosition = Field.SliderPosition;
			Comparable.Tooltip = Field.Tooltip;
			Comparable.OverrideSurfaceId = Field.OverrideSurfaceId;
			if (Comparable != Field || (BeforeField.Text && !Field.Text) ||
				(BeforeField.bHighlighted && !Field.bHighlighted) || (BeforeField.bGhosted && !Field.bGhosted) ||
				(BeforeField.SliderPosition && !Field.SliderPosition) || (BeforeField.Tooltip && !Field.Tooltip) ||
				(BeforeField.OverrideSurfaceId && !Field.OverrideSurfaceId) ||
				(Field.Text && Field.Text != BeforeField.Text &&
					!Panel.SetListRowText(ListElementId, Index, Field.ElementId, ToCodeUnits(*Field.Text))) ||
				!ApplyListRowControl(ListElementId, Index, Field))
			{
				// SetLayoutList rebuilds from Updated on any failure, including after a partial edit.
				return false;
			}
		}
	}
	return true;
}

void FAcRetailWindow::ApplyListFields(AcCore::FUiLayoutElement& Element, const TArray<FAcRetailListField>& Fields)
{
	constexpr uint32 TextProperty = 0x17;
	constexpr uint32 FontColorsProperty = 0x1B;
	constexpr uint32 HiddenProperty = 0x3B;
	constexpr uint32 MeterValueProperty = 0x69;
	for (const FAcRetailListField& Field : Fields)
	{
		if (Field.ElementId != Element.Id)
		{
			continue;
		}
		if (Field.Text)
		{
			AcCore::FUiLayoutProperty Text;
			Text.Name = TextProperty;
			Text.Type = AcCore::EUiPropertyType::String;
			Text.InlineText = ToCodeUnits(*Field.Text);
			Element.BaseState.Properties.insert(Element.BaseState.Properties.begin(), MoveTemp(Text));
		}
		if (Field.TextColor)
		{
			AcCore::FUiLayoutProperty Colors;
			Colors.Name = FontColorsProperty;
			Colors.Type = AcCore::EUiPropertyType::Array;
			Colors.Words.push_back(*Field.TextColor);
			// The runtime text tint also takes precedence when a named DAT state defines its own palette.
			for (AcCore::FUiLayoutState& State : Element.States)
			{
				State.Properties.insert(State.Properties.begin(), Colors);
			}
			Element.BaseState.Properties.insert(Element.BaseState.Properties.begin(), MoveTemp(Colors));
		}
		if (Field.SurfaceId)
		{
			Element.BaseState.Media.clear();
			Element.BaseState.Images = {{*Field.SurfaceId, 3}};
		}
		if (Field.bVisible)
		{
			AcCore::FUiLayoutProperty Hidden;
			Hidden.Name = HiddenProperty;
			Hidden.Type = AcCore::EUiPropertyType::Bool;
			Hidden.Word = *Field.bVisible ? 0u : 1u;
			Element.BaseState.Properties.insert(Element.BaseState.Properties.begin(), MoveTemp(Hidden));
		}
		if (Field.DefaultState)
		{
			Element.DefaultState = *Field.DefaultState;
		}
		if (Field.MeterValue)
		{
			AcCore::FUiLayoutProperty Value;
			Value.Name = MeterValueProperty;
			Value.Type = AcCore::EUiPropertyType::Float;
			Value.Float = *Field.MeterValue;
			Element.BaseState.Properties.insert(Element.BaseState.Properties.begin(), MoveTemp(Value));
		}
	}
	for (AcCore::FUiLayoutElement& Child : Element.Children)
	{
		ApplyListFields(Child, Fields);
	}
}

void FAcRetailWindow::ApplyLayoutList(uint32 ListElementId, const FLayoutList& List)
{
	if (!Source.FindTemplate)
	{
		return;
	}
	std::vector<AcCore::FUiLayoutElement> Entries;
	Entries.reserve(List.Rows.Num());
	bool bFitText = false;
	for (const FAcRetailListRow& Row : List.Rows)
	{
		const AcCore::FUiLayoutElement* Template = Source.FindTemplate(List.LayoutId, Row.TemplateKey);
		if (!Template)
		{
			// A partially filled list would report different indices to the binder.
			return;
		}
		Entries.push_back(*Template);
		if (Row.State)
		{
			Entries.back().DefaultState = *Row.State;
		}
		ApplyListFields(Entries.back(), Row.Fields);
		if (Row.bFitText)
		{
			constexpr uint32 FitTextProperty = 0x29;
			auto& Properties = Entries.back().BaseState.Properties;
			Properties.insert(Properties.begin(), { .Name = FitTextProperty, .Type = AcCore::EUiPropertyType::Bool, .Word = 1u });
			bFitText = true;
		}
	}
	if (!Panel.SetLayoutList(ListElementId, Entries, List.Selected, bFitText ? &Resources : nullptr))
	{
		return;
	}
	for (int32 RowIndex = 0; RowIndex < List.Rows.Num(); ++RowIndex)
	{
		for (const FAcRetailListField& Field : List.Rows[RowIndex].Fields)
		{
			ApplyListRowControl(ListElementId, RowIndex, Field);
			if (Field.ItemIcon && Source.FindItemIcon)
			{
				if (const AcCore::FUiSurface* Icon = Source.FindItemIcon(ToRetailItemIcon(*Field.ItemIcon, false)))
				{
					Panel.SetListRowImage(ListElementId, RowIndex, Field.ElementId, *Icon);
				}
			}
		}
	}
}
