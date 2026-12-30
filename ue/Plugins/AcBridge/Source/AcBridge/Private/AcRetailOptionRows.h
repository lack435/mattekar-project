#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcRetailWindowSurface;

struct FAcRetailOptionPresentation
{
	FText Label;
	FText Tooltip;
	bool bEnabled = true;
	/** Drawn with its state as an enabled control, but a click changes nothing (an option this client cannot write). */
	bool bReadOnly = false;
};

struct FAcRetailOptionRange
{
	float Minimum = 0.0f;
	float Maximum = 1.0f;
	float Step = 0.0f;
	FText MinimumLabel;
	FText MaximumLabel;
};

struct FAcRetailOptionChoice
{
	int32 Value = 0;
	FText Label;
};

struct FAcRetailOptionFlag
{
	uint64 Mask = 0;
	FAcRetailOptionPresentation Presentation;
};

enum class EAcRetailOptionEdit : uint8
{
	Drag,
	Commit,
};

/** Presents a page's own setting values from the installed runtime layout templates. */
class FAcRetailOptionRows final : public TSharedFromThis<FAcRetailOptionRows>
{
public:
	using FOnChecked = TFunction<void(bool)>;
	using FOnSliderChanged = TFunction<void(float, EAcRetailOptionEdit)>;
	using FOnChoiceChanged = TFunction<void(int32)>;
	using FOnFlagChanged = TFunction<void(uint64, bool)>;

	void Reset();
	void AddHeader(const FText& Label);
	void AddSeparator();
	void AddCheckBox(FName Id, FAcRetailOptionPresentation Presentation, bool bChecked, FOnChecked OnChecked);
	void AddSlider(FName Id, FAcRetailOptionPresentation Presentation, FAcRetailOptionRange Range,
		float Value, FOnSliderChanged OnValue);
	void AddCheckBoxSlider(FName Id, FAcRetailOptionPresentation Presentation, bool bChecked,
		FAcRetailOptionRange Range, float Value, FOnChecked OnChecked, FOnSliderChanged OnValue);
	void AddMenu(FName Id, FAcRetailOptionPresentation Presentation, TArray<FAcRetailOptionChoice> Choices,
		int32 Value, FOnChoiceChanged OnChoice);
	void AddFlags(FName Id, FAcRetailOptionPresentation Presentation, TArray<FAcRetailOptionFlag> Flags,
		uint64 Mask, FOnFlagChanged OnFlag);

	// Refreshes are silent. The page owner decides which edits it applies or saves.
	void SetChecked(FName Id, bool bChecked);
	void SetValue(FName Id, float Value);
	void SetMenuValue(FName Id, int32 Value);
	void SetMask(FName Id, uint64 Mask);
	void SetEnabled(FName Id, bool bEnabled);
	void SetReadOnly(FName Id, bool bReadOnly);

	void Present(IAcOriginalViewRetailWindow& Window, uint32 ListId);
	bool BeginSlider(const IAcOriginalViewRetailWindow& Window, uint32 ListId, const FIntPoint& Pixel);
	void MoveSlider(const FIntPoint& Pixel);
	void EndSlider(bool bCancelled);
	/** While a slider is held its rows show the drag, not the page's refreshes. */
	bool IsSliderHeld() const { return SliderDrag.IsSet(); }
	bool Click(const IAcOriginalViewRetailWindow& Window, uint32 ListId, const FIntPoint& Pixel,
		UAcRetailWindowSurface& Surface, const IAcOriginalViewUiAppearance& Appearance);
	bool CloseMenu();

private:
	enum class ERowType : uint8
	{
		Header,
		Separator,
		CheckBox,
		Slider,
		CheckBoxSlider,
		Menu,
		Flags,
	};

	struct FRow
	{
		FName Id;
		ERowType Type = ERowType::Header;
		FAcRetailOptionPresentation Presentation;
		bool bChecked = false;
		FAcRetailOptionRange Range;
		float Value = 0.0f;
		TArray<FAcRetailOptionChoice> Choices;
		int32 ChoiceValue = 0;
		TArray<FAcRetailOptionFlag> Flags;
		uint64 Mask = 0;
		FOnChecked OnChecked;
		FOnSliderChanged OnValue;
		FOnChoiceChanged OnChoice;
		FOnFlagChanged OnFlag;
	};

	struct FVisibleRow
	{
		int32 RowIndex = INDEX_NONE;
		int32 FlagIndex = INDEX_NONE;
	};

	struct FSliderDrag
	{
		FName Id;
		FIntRect Track;
		int32 ThumbWidth = 0;
		float InitialValue = 0.0f;
	};

	FRow& AddRow(FName Id, ERowType Type, FAcRetailOptionPresentation Presentation);
	FRow* Find(FName Id);
	const FVisibleRow* HitRow(const IAcOriginalViewRetailWindow& Window, uint32 ListId,
		const FIntPoint& Pixel, int32& OutRowIndex) const;
	bool OpenMenu(FRow& Row, const FIntRect& MenuBox, UAcRetailWindowSurface& Surface,
		const IAcOriginalViewUiAppearance& Appearance);
	void Choose(FName Id, int32 Index);

	TArray<FRow> Rows;
	TArray<FVisibleRow> VisibleRows;
	TOptional<FSliderDrag> SliderDrag;
	FName OpenMenuId;
	TWeakObjectPtr<UAcRetailWindowSurface> PopupOwner;
	const IAcOriginalViewRetailWindow* PresentedWindow = nullptr;
	uint32 PresentedList = 0;
	bool bDirty = true;
};
