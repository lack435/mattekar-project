#include "AcRetailOptionRows.h"

#include "AcOriginalViewUiAppearance.h"
#include "AcRetailWindowSurface.h"
#include "Engine/World.h"
#include "Math/UnrealMathUtility.h"

namespace AcRetailOptionLayout
{
	static constexpr uint32 Layout = 0x2100002Bu;
	static constexpr uint32 Header = 0x10000216u;
	static constexpr uint32 Separator = 0x10000217u;
	static constexpr uint32 CheckBox = 0x10000218u;
	static constexpr uint32 Toggle = 0x10000219u;
	static constexpr uint32 SliderRow = 0x1000021Au;
	static constexpr uint32 SliderLabel = 0x1000021Bu;
	static constexpr uint32 Slider = 0x1000021Cu;
	static constexpr uint32 LabeledSlider = 0x1000021Du;
	static constexpr uint32 MinimumLabel = 0x1000021Eu;
	static constexpr uint32 MaximumLabel = 0x1000021Fu;
	static constexpr uint32 CheckBoxSlider = 0x10000220u;
	static constexpr uint32 LabeledCheckBoxSlider = 0x10000221u;
	static constexpr uint32 MenuRow = 0x10000222u;
	static constexpr uint32 MenuLabel = 0x10000223u;
	static constexpr uint32 Menu = 0x10000224u;
	static constexpr uint32 FlagChild = 0x10000521u;
	static constexpr uint32 CheckMark = 0x10000328u;
	static constexpr uint32 PartlyCheckedMark = 0x06004D19u;
	static constexpr uint32 MenuLayout = 0x21000043u;
	static constexpr uint32 MenuDisplay = 0x10000355u;
	static constexpr uint32 MenuArrow = 0x10000356u;
	static constexpr uint32 MenuPopup = 0x10000357u;
	static constexpr uint32 MenuList = 0x10000358u;
	static constexpr uint32 MenuChoice = 0x1000035Au;
}

static FAcRetailListField AcOptionRowText(uint32 Element, const FText& Text)
{
	FAcRetailListField Field;
	Field.ElementId = Element;
	Field.Text = Text.ToString();
	return Field;
}

static FAcRetailListField AcOptionRowToggle(const FAcRetailOptionPresentation& Presentation, bool bChecked)
{
	FAcRetailListField Field = AcOptionRowText(AcRetailOptionLayout::Toggle, Presentation.Label);
	Field.bHighlighted = bChecked;
	Field.bGhosted = !Presentation.bEnabled;
	Field.Tooltip = Presentation.Tooltip.ToString();
	return Field;
}

void FAcRetailOptionRows::Reset()
{
	CloseMenu();
	SliderDrag.Reset();
	Rows.Reset();
	VisibleRows.Reset();
	bDirty = true;
}

FAcRetailOptionRows::FRow& FAcRetailOptionRows::AddRow(FName Id, ERowType Type,
	FAcRetailOptionPresentation Presentation)
{
	FRow& Row = Rows.AddDefaulted_GetRef();
	Row.Id = Id;
	Row.Type = Type;
	Row.Presentation = MoveTemp(Presentation);
	bDirty = true;
	return Row;
}

FAcRetailOptionRows::FRow* FAcRetailOptionRows::Find(FName Id)
{
	return Rows.FindByPredicate([Id](const FRow& Row) { return Row.Id == Id; });
}

void FAcRetailOptionRows::AddHeader(const FText& Label)
{
	AddRow(NAME_None, ERowType::Header, {Label, {}, true});
}

void FAcRetailOptionRows::AddSeparator()
{
	AddRow(NAME_None, ERowType::Separator, {});
}

void FAcRetailOptionRows::AddCheckBox(FName Id, FAcRetailOptionPresentation Presentation, bool bChecked, FOnChecked OnChecked)
{
	FRow& Row = AddRow(Id, ERowType::CheckBox, MoveTemp(Presentation));
	Row.bChecked = bChecked;
	Row.OnChecked = MoveTemp(OnChecked);
}

void FAcRetailOptionRows::AddSlider(FName Id, FAcRetailOptionPresentation Presentation, FAcRetailOptionRange Range,
	float Value, FOnSliderChanged OnValue)
{
	FRow& Row = AddRow(Id, ERowType::Slider, MoveTemp(Presentation));
	Row.Range = MoveTemp(Range);
	Row.Value = FMath::Clamp(Value, Row.Range.Minimum, Row.Range.Maximum);
	Row.OnValue = MoveTemp(OnValue);
}

void FAcRetailOptionRows::AddCheckBoxSlider(FName Id, FAcRetailOptionPresentation Presentation, bool bChecked,
	FAcRetailOptionRange Range, float Value, FOnChecked OnChecked, FOnSliderChanged OnValue)
{
	AddSlider(Id, MoveTemp(Presentation), MoveTemp(Range), Value, MoveTemp(OnValue));
	FRow& Row = Rows.Last();
	Row.Type = ERowType::CheckBoxSlider;
	Row.bChecked = bChecked;
	Row.OnChecked = MoveTemp(OnChecked);
}

void FAcRetailOptionRows::AddMenu(FName Id, FAcRetailOptionPresentation Presentation,
	TArray<FAcRetailOptionChoice> Choices, int32 Value, FOnChoiceChanged OnChoice)
{
	FRow& Row = AddRow(Id, ERowType::Menu, MoveTemp(Presentation));
	Row.Choices = MoveTemp(Choices);
	Row.ChoiceValue = Value;
	Row.OnChoice = MoveTemp(OnChoice);
}

void FAcRetailOptionRows::AddFlags(FName Id, FAcRetailOptionPresentation Presentation,
	TArray<FAcRetailOptionFlag> Flags, uint64 Mask, FOnFlagChanged OnFlag)
{
	FRow& Row = AddRow(Id, ERowType::Flags, MoveTemp(Presentation));
	Row.Flags = MoveTemp(Flags);
	Row.Mask = Mask;
	Row.OnFlag = MoveTemp(OnFlag);
}

void FAcRetailOptionRows::SetChecked(FName Id, bool bChecked)
{
	if (FRow* Row = Find(Id); Row && Row->bChecked != bChecked)
	{
		Row->bChecked = bChecked;
		bDirty = true;
	}
}

void FAcRetailOptionRows::SetValue(FName Id, float Value)
{
	if (FRow* Row = Find(Id))
	{
		const float Clamped = FMath::Clamp(Value, Row->Range.Minimum, Row->Range.Maximum);
		if (Row->Value != Clamped)
		{
			Row->Value = Clamped;
			bDirty = true;
		}
	}
}

void FAcRetailOptionRows::SetMenuValue(FName Id, int32 Value)
{
	if (FRow* Row = Find(Id); Row && Row->ChoiceValue != Value)
	{
		Row->ChoiceValue = Value;
		bDirty = true;
	}
}

void FAcRetailOptionRows::SetMask(FName Id, uint64 Mask)
{
	if (FRow* Row = Find(Id); Row && Row->Mask != Mask)
	{
		Row->Mask = Mask;
		bDirty = true;
	}
}

void FAcRetailOptionRows::SetEnabled(FName Id, bool bEnabled)
{
	if (FRow* Row = Find(Id); Row && Row->Presentation.bEnabled != bEnabled)
	{
		Row->Presentation.bEnabled = bEnabled;
		bDirty = true;
	}
}

void FAcRetailOptionRows::SetReadOnly(FName Id, bool bReadOnly)
{
	if (FRow* Row = Find(Id))
	{
		Row->Presentation.bReadOnly = bReadOnly;
	}
}

void FAcRetailOptionRows::Present(IAcOriginalViewRetailWindow& Window, uint32 ListId)
{
	if (!bDirty && PresentedWindow == &Window && PresentedList == ListId)
	{
		return;
	}
	PresentedWindow = &Window;
	PresentedList = ListId;
	bDirty = false;
	VisibleRows.Reset();
	TArray<FAcRetailListRow> Entries;
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		const FRow& Row = Rows[Index];
		if (Row.Type == ERowType::Flags)
		{
			for (int32 FlagIndex = 0; FlagIndex < Row.Flags.Num(); ++FlagIndex)
			{
				const FAcRetailOptionFlag& Flag = Row.Flags[FlagIndex];
				FAcRetailOptionPresentation FlagPresentation = Flag.Presentation;
				FlagPresentation.bEnabled &= Row.Presentation.bEnabled && Flag.Mask != 0u;
				const uint64 Checked = Row.Mask & Flag.Mask;
				FAcRetailListRow& FlagEntry = Entries.AddDefaulted_GetRef();
				FlagEntry.TemplateKey = AcRetailOptionLayout::FlagChild;
				FlagEntry.Fields.Add(AcOptionRowToggle(FlagPresentation, Checked != 0u));
				FAcRetailListField& Mark = FlagEntry.Fields.AddDefaulted_GetRef();
				Mark.ElementId = AcRetailOptionLayout::CheckMark;
				Mark.OverrideSurfaceId = Checked != 0u && Checked != Flag.Mask ? AcRetailOptionLayout::PartlyCheckedMark : 0u;
				VisibleRows.Add({Index, FlagIndex});
			}
			continue;
		}
		FAcRetailListRow& Entry = Entries.AddDefaulted_GetRef();
		VisibleRows.Add({Index, INDEX_NONE});
		switch (Row.Type)
		{
		case ERowType::Header:
			Entry.TemplateKey = AcRetailOptionLayout::Header;
			Entry.Fields.Add(AcOptionRowText(Entry.TemplateKey, Row.Presentation.Label));
			break;
		case ERowType::Separator:
			Entry.TemplateKey = AcRetailOptionLayout::Separator;
			break;
		case ERowType::CheckBox:
			Entry.TemplateKey = AcRetailOptionLayout::CheckBox;
			Entry.Fields.Add(AcOptionRowToggle(Row.Presentation, Row.bChecked));
			break;
		case ERowType::Slider:
		case ERowType::CheckBoxSlider:
		{
			const bool bHasCheckBox = Row.Type == ERowType::CheckBoxSlider;
			const bool bHasLabels = !Row.Range.MinimumLabel.IsEmpty() || !Row.Range.MaximumLabel.IsEmpty();
			Entry.TemplateKey = bHasCheckBox ? (bHasLabels ? AcRetailOptionLayout::LabeledCheckBoxSlider : AcRetailOptionLayout::CheckBoxSlider)
				: (bHasLabels ? AcRetailOptionLayout::LabeledSlider : AcRetailOptionLayout::SliderRow);
			Entry.Fields.Add(bHasCheckBox ? AcOptionRowToggle(Row.Presentation, Row.bChecked) :
				AcOptionRowText(AcRetailOptionLayout::SliderLabel, Row.Presentation.Label));
			FAcRetailListField& Slider = Entry.Fields.AddDefaulted_GetRef();
			Slider.ElementId = AcRetailOptionLayout::Slider;
			Slider.SliderPosition = Row.Range.Maximum > Row.Range.Minimum
				? (Row.Value - Row.Range.Minimum) / (Row.Range.Maximum - Row.Range.Minimum) : 0.0f;
			Slider.bGhosted = !Row.Presentation.bEnabled;
			Slider.Tooltip = Row.Presentation.Tooltip.ToString();
			if (bHasLabels)
			{
				Entry.Fields.Add(AcOptionRowText(AcRetailOptionLayout::MinimumLabel, Row.Range.MinimumLabel));
				Entry.Fields.Add(AcOptionRowText(AcRetailOptionLayout::MaximumLabel, Row.Range.MaximumLabel));
			}
			break;
		}
		case ERowType::Menu:
		{
			Entry.TemplateKey = AcRetailOptionLayout::MenuRow;
			Entry.Fields.Add(AcOptionRowText(AcRetailOptionLayout::MenuLabel, Row.Presentation.Label));
			const FAcRetailOptionChoice* Selected = Row.Choices.FindByPredicate(
				[&Row](const FAcRetailOptionChoice& Choice) { return Choice.Value == Row.ChoiceValue; });
			Entry.Fields.Add(AcOptionRowText(AcRetailOptionLayout::MenuDisplay, Selected ? Selected->Label : FText::GetEmpty()));
			FAcRetailListField& Menu = Entry.Fields.AddDefaulted_GetRef();
			Menu.ElementId = AcRetailOptionLayout::Menu;
			Menu.bGhosted = !Row.Presentation.bEnabled;
			Menu.Tooltip = Row.Presentation.Tooltip.ToString();
			FAcRetailListField& Arrow = Entry.Fields.AddDefaulted_GetRef();
			Arrow.ElementId = AcRetailOptionLayout::MenuArrow;
			Arrow.DefaultState = OpenMenuId == Row.Id ? 6u : 1u;
			break;
		}
		case ERowType::Flags:
			break;
		}
	}
	Window.SetLayoutList(ListId, AcRetailOptionLayout::Layout, Entries, INDEX_NONE);
}

const FAcRetailOptionRows::FVisibleRow* FAcRetailOptionRows::HitRow(const IAcOriginalViewRetailWindow& Window,
	uint32 ListId, const FIntPoint& Pixel, int32& OutRowIndex) const
{
	uint32 HitList = 0;
	return Window.FindItemSlotAt(Pixel, HitList, OutRowIndex) && HitList == ListId && VisibleRows.IsValidIndex(OutRowIndex)
		? &VisibleRows[OutRowIndex] : nullptr;
}

bool FAcRetailOptionRows::BeginSlider(const IAcOriginalViewRetailWindow& Window, uint32 ListId, const FIntPoint& Pixel)
{
	int32 HitIndex = INDEX_NONE;
	const FVisibleRow* Hit = HitRow(Window, ListId, Pixel, HitIndex);
	if (!Hit)
	{
		return false;
	}
	FRow& Row = Rows[Hit->RowIndex];
	FIntRect Track(0, 0, 0, 0);
	if ((Row.Type != ERowType::Slider && Row.Type != ERowType::CheckBoxSlider) || !Row.Presentation.bEnabled ||
		Row.Presentation.bReadOnly ||
		!Window.FindListRowFieldRect(ListId, HitIndex, AcRetailOptionLayout::Slider, Track) || !Track.Contains(Pixel))
	{
		return false;
	}
	FIntRect Thumb(0, 0, 0, 0);
	const int32 ThumbWidth = Window.FindListRowFieldRect(ListId, HitIndex, 1u, Thumb) && Thumb.Width() < Track.Width()
		? Thumb.Width() : 0;
	CloseMenu();
	SliderDrag = FSliderDrag{Row.Id, Track, ThumbWidth, Row.Value};
	MoveSlider(Pixel);
	return true;
}

void FAcRetailOptionRows::MoveSlider(const FIntPoint& Pixel)
{
	FRow* Row = SliderDrag ? Find(SliderDrag->Id) : nullptr;
	if (!Row)
	{
		return;
	}
	// Retail's scrollbar point-to-position (re/wire/ui-options-chat-config.md, "Slider track clicks"): the pointer less
	// half the thumb, over the thumb's travel less one. The thumb's left edge then lands at the travel times the
	// position, so a click centres the thumb under the pointer. #6968: insetting the track by half the thumb at each
	// end divided an odd thumb's travel by one pixel too many, and the thumb fell a pixel or two short.
	const FIntRect& Track = SliderDrag->Track;
	const int32 Span = Track.Width() - SliderDrag->ThumbWidth - 1;
	const float Unit = Span > 0
		? static_cast<float>(FMath::Clamp(Pixel.X - Track.Min.X - SliderDrag->ThumbWidth / 2, 0, Span)) / Span : 0.0f;
	const FAcRetailOptionRange& Range = Row->Range;
	float Value = FMath::Lerp(Range.Minimum, Range.Maximum, Unit);
	if (Range.Step > 0.0f && Unit > 0.0f && Unit < 1.0f)
	{
		Value = FMath::Clamp(Range.Minimum + FMath::RoundToFloat((Value - Range.Minimum) / Range.Step) * Range.Step,
			Range.Minimum, Range.Maximum);
	}
	if (Value != Row->Value)
	{
		SetValue(Row->Id, Value);
		const FOnSliderChanged OnValue = Row->OnValue;
		if (OnValue)
		{
			OnValue(Value, EAcRetailOptionEdit::Drag);
		}
	}
}

void FAcRetailOptionRows::EndSlider(bool bCancelled)
{
	if (!SliderDrag)
	{
		return;
	}
	const FSliderDrag Drag = *SliderDrag;
	SliderDrag.Reset();
	if (FRow* Row = Find(Drag.Id))
	{
		const bool bChanged = Row->Value != Drag.InitialValue;
		if (bCancelled)
		{
			SetValue(Drag.Id, Drag.InitialValue);
		}
		const FOnSliderChanged OnValue = Row->OnValue;
		if (OnValue && (!bCancelled || bChanged))
		{
			OnValue(Row->Value, bCancelled ? EAcRetailOptionEdit::Drag : EAcRetailOptionEdit::Commit);
		}
	}
}

bool FAcRetailOptionRows::Click(const IAcOriginalViewRetailWindow& Window, uint32 ListId, const FIntPoint& Pixel,
	UAcRetailWindowSurface& Surface, const IAcOriginalViewUiAppearance& Appearance)
{
	int32 HitIndex = INDEX_NONE;
	const FVisibleRow* Hit = HitRow(Window, ListId, Pixel, HitIndex);
	const FName PreviousMenu = OpenMenuId;
	const bool bClosedMenu = CloseMenu();
	if (!Hit)
	{
		return bClosedMenu;
	}
	FRow& Row = Rows[Hit->RowIndex];
	if (!Row.Presentation.bEnabled || Row.Presentation.bReadOnly)
	{
		return true;
	}
	const auto Hits = [&](uint32 Field, FIntRect& Out)
	{
		return Window.FindListRowFieldRect(ListId, HitIndex, Field, Out) && Out.Contains(Pixel);
	};
	FIntRect Control(0, 0, 0, 0);
	if (Row.Type == ERowType::Menu && Hits(AcRetailOptionLayout::Menu, Control))
	{
		return PreviousMenu == Row.Id || OpenMenu(Row, Control, Surface, Appearance);
	}
	if (!Hits(AcRetailOptionLayout::Toggle, Control))
	{
		return true;
	}
	if (Row.Flags.IsValidIndex(Hit->FlagIndex))
	{
		const FAcRetailOptionFlag& Flag = Row.Flags[Hit->FlagIndex];
		const FOnFlagChanged OnFlag = Row.OnFlag;
		if (Flag.Presentation.bEnabled && Flag.Mask && OnFlag)
		{
			const uint64 Mask = Flag.Mask;
			const bool bSet = (Row.Mask & Mask) == 0u;
			SetMask(Row.Id, bSet ? Row.Mask | Mask : Row.Mask & ~Mask);
			OnFlag(Mask, bSet);
		}
	}
	else if (const FOnChecked OnChecked = Row.OnChecked)
	{
		const bool bChecked = !Row.bChecked;
		SetChecked(Row.Id, bChecked);
		OnChecked(bChecked);
	}
	return true;
}

bool FAcRetailOptionRows::OpenMenu(FRow& Row, const FIntRect& MenuBox, UAcRetailWindowSurface& Surface,
	const IAcOriginalViewUiAppearance& Appearance)
{
	UWorld* World = Surface.GetWorld();
	if (!World || Row.Choices.IsEmpty())
	{
		return false;
	}
	const TSharedPtr<IAcOriginalViewRetailWindow> Window =
		Appearance.CreateRetailWindow(AcRetailOptionLayout::MenuLayout, AcRetailOptionLayout::MenuPopup);
	if (!Window)
	{
		return false;
	}
	UAcRetailWindowSurface* Popup = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
	if (!Popup)
	{
		return false;
	}
	TArray<FString> Labels;
	Labels.Reserve(Row.Choices.Num());
	for (const FAcRetailOptionChoice& Choice : Row.Choices)
	{
		Labels.Add(Choice.Label.ToString());
	}
	const int32 Selected = Row.Choices.IndexOfByPredicate(
		[&Row](const FAcRetailOptionChoice& Choice) { return Choice.Value == Row.ChoiceValue; });
	const FName Id = Row.Id;
	const TWeakPtr<FAcRetailOptionRows> WeakRows = AsShared();
	Popup->OnSlotClicked = [WeakRows, Id](uint32 ListId, int32 Index)
	{
		if (const TSharedPtr<FAcRetailOptionRows> OptionRows = WeakRows.Pin(); OptionRows && ListId == AcRetailOptionLayout::MenuList)
		{
			OptionRows->Choose(Id, Index);
		}
	};
	const int32 Height = FMath::Min(Row.Choices.Num() * 18, 300);
	Window->ResizeRoot(FIntPoint(120, Height));
	Window->SetTextList(AcRetailOptionLayout::MenuList, AcRetailOptionLayout::MenuLayout,
		AcRetailOptionLayout::MenuChoice, Labels, Selected);
	Popup->Bind(Window);
	Surface.SetPopup(Popup, FIntPoint(MenuBox.Min.X, MenuBox.Max.Y - 1));
	OpenMenuId = Id;
	PopupOwner = &Surface;
	bDirty = true;
	return true;
}

bool FAcRetailOptionRows::CloseMenu()
{
	if (OpenMenuId.IsNone())
	{
		return false;
	}
	OpenMenuId = NAME_None;
	if (UAcRetailWindowSurface* Owner = PopupOwner.Get())
	{
		Owner->SetPopup(nullptr, FIntPoint::ZeroValue);
	}
	PopupOwner.Reset();
	bDirty = true;
	return true;
}

void FAcRetailOptionRows::Choose(FName Id, int32 Index)
{
	FRow* Row = Find(Id);
	if (OpenMenuId != Id || !Row || !Row->Choices.IsValidIndex(Index))
	{
		return;
	}
	CloseMenu();
	const int32 Value = Row->Choices[Index].Value;
	const FOnChoiceChanged OnChoice = Row->OnChoice;
	if (Value != Row->ChoiceValue && OnChoice)
	{
		SetMenuValue(Id, Value);
		OnChoice(Value);
	}
}
