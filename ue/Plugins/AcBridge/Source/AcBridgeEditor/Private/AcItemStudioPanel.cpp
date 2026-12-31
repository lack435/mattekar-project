#include "AcItemStudioPanel.h"

#include "AcItemStudio.h"

#include "Editor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "ImageCore.h"
#include "Misc/DefaultValueHelper.h"
#include "RHITypes.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "AcItemStudioPanel"

static const FName GAcItemStudioTabName(TEXT("AcItemStudio"));
/** Preview edge per side while dragging and at rest; a saved shot renders at full size. */
static constexpr int32 GAcItemStudioDragSize = 720;
static constexpr int32 GAcItemStudioRestSize = 720;
static constexpr int32 GAcItemStudioShotSize = 1024;
/** At most this often while the view changes, so dragging stays responsive. */
static constexpr double GAcItemStudioRenderInterval = 1.0 / 30.0;
/** The batch list's first entry: every registered item. */
static const TCHAR* GAcItemStudioAllItems = TEXT("all items");
/** The palette list's first entry: the item's default palette. */
static const TCHAR* GAcItemStudioDefaultPalette = TEXT("default");

namespace
{
/** The studio picture: drag to orbit, right or middle drag to slide along the item, wheel to zoom. */
class SAcItemStudioView final : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_ThreeParams(FOnDrag, const FVector2D& /*Delta*/, const FVector2D& /*Size*/, bool /*bSlide*/);
	DECLARE_DELEGATE_OneParam(FOnZoom, float /*Steps*/);
	DECLARE_DELEGATE(FOnEvent);
	DECLARE_DELEGATE_RetVal_OneParam(bool, FOnKey, const FKey& /*Key*/);
	DECLARE_DELEGATE_OneParam(FOnMark, const FVector2D& /*ImagePoint*/);
	DECLARE_DELEGATE_OneParam(FOnUnmark, const FVector2D& /*ImagePoint*/);

	SLATE_BEGIN_ARGS(SAcItemStudioView) {}
		SLATE_ARGUMENT(const FSlateBrush*, Brush)
		SLATE_EVENT(FOnDrag, OnDrag)
		SLATE_EVENT(FOnZoom, OnZoom)
		SLATE_EVENT(FOnEvent, OnReset)
		SLATE_EVENT(FOnEvent, OnDragEnd)
		SLATE_EVENT(FOnKey, OnKey)
		SLATE_EVENT(FOnMark, OnMark)
		SLATE_EVENT(FOnUnmark, OnUnmark)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		OnDrag = InArgs._OnDrag;
		OnZoom = InArgs._OnZoom;
		OnReset = InArgs._OnReset;
		OnDragEnd = InArgs._OnDragEnd;
		OnKey = InArgs._OnKey;
		OnMark = InArgs._OnMark;
		OnUnmark = InArgs._OnUnmark;
		Brush = InArgs._Brush;
		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Black")))
			.Padding(0.0f)
			[
				SNew(SScaleBox)
				.Stretch(EStretch::ScaleToFit)
				[
					SNew(SImage).Image(InArgs._Brush)
				]
			]
		];
	}

	bool SupportsKeyboardFocus() const override
	{
		return true;
	}

	FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		const FKey Button = Event.GetEffectingButton();
		if (Event.IsShiftDown() && (Button == EKeys::LeftMouseButton || Button == EKeys::RightMouseButton))
		{
			const FVector2D ImagePoint = ToImagePoint(Geometry, Event);
			if (Button == EKeys::LeftMouseButton)
			{
				OnMark.ExecuteIfBound(ImagePoint);
			}
			else
			{
				OnUnmark.ExecuteIfBound(ImagePoint);
			}
			return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse);
		}
		if (Button != EKeys::LeftMouseButton && Button != EKeys::RightMouseButton && Button != EKeys::MiddleMouseButton)
		{
			return FReply::Unhandled();
		}
		DragButton = Button;
		LastPosition = Event.GetScreenSpacePosition();
		return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
	}

	FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		if (!HasMouseCapture() || Event.GetEffectingButton() != DragButton)
		{
			return FReply::Unhandled();
		}
		DragButton = EKeys::Invalid;
		OnDragEnd.ExecuteIfBound();
		return FReply::Handled().ReleaseMouseCapture();
	}

	FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		if (!HasMouseCapture() || !DragButton.IsValid())
		{
			return FReply::Unhandled();
		}
		const FVector2D Position = Event.GetScreenSpacePosition();
		OnDrag.ExecuteIfBound(Position - LastPosition, Geometry.GetAbsoluteSize(), DragButton != EKeys::LeftMouseButton);
		LastPosition = Position;
		return FReply::Handled();
	}

	FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		OnZoom.ExecuteIfBound(Event.GetWheelDelta());
		return FReply::Handled();
	}

	FReply OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		OnReset.ExecuteIfBound();
		return FReply::Handled();
	}

	FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override
	{
		return OnKey.IsBound() && OnKey.Execute(Event.GetKey()) ? FReply::Handled() : FReply::Unhandled();
	}

private:
	FOnDrag OnDrag;
	FOnZoom OnZoom;
	FOnEvent OnReset;
	FOnEvent OnDragEnd;
	FOnKey OnKey;
	/** Where a click falls in the picture (0..1 across it), which is fitted inside this widget and centred. */
	FVector2D ToImagePoint(const FGeometry& Geometry, const FPointerEvent& Event) const
	{
		const FVector2D Local = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const FVector2D Area = Geometry.GetLocalSize();
		const FVector2D Image = Brush ? Brush->ImageSize : FVector2D(1.0, 1.0);
		const double Fit = FMath::Min(Area.X / FMath::Max(1.0, Image.X), Area.Y / FMath::Max(1.0, Image.Y));
		const FVector2D Shown = Image * Fit;
		const FVector2D Corner = (Area - Shown) * 0.5;
		return (Local - Corner) / FVector2D(FMath::Max(1.0, Shown.X), FMath::Max(1.0, Shown.Y));
	}

	FOnMark OnMark;
	FOnUnmark OnUnmark;
	const FSlateBrush* Brush = nullptr;
	FKey DragButton = EKeys::Invalid;
	FVector2D LastPosition{FVector2D::ZeroVector};
};

/** One drop-down: a fixed list of names, the current one, and what choosing one does. */
struct FAcStudioChoice
{
	TArray<TSharedPtr<FString>> Names;
	TFunction<FString()> Current;
	TFunction<void(const FString&)> Choose;
};

class SAcItemStudioPanel final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcItemStudioPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		// The batch list narrows the items to one remaster batch; it opens on the newest.
		Batches.Names.Add(MakeShared<FString>(GAcItemStudioAllItems));
		for (const FString& Name : AcItemStudio::ListBatches())
		{
			Batches.Names.Add(MakeShared<FString>(Name));
			Batch = Name;
		}
		Batches.Current = [this] { return Batch.IsEmpty() ? FString(GAcItemStudioAllItems) : Batch; };
		Batches.Choose = [this](const FString& Name) { SelectBatch(Name == GAcItemStudioAllItems ? FString() : Name); };
		ListBatchItems();
		Items.Current = [this] { return Options.Item; };
		Items.Choose = [this](const FString& Name) { SelectItem(Name); };
		// In AcItemStudio::ESide order: the current name is looked up by the enum's value.
		Sides.Names = {MakeShared<FString>(TEXT("remastered")), MakeShared<FString>(TEXT("classic")),
			MakeShared<FString>(TEXT("compare")), MakeShared<FString>(TEXT("candidate"))};
		Sides.Current = [this] { return *Sides.Names[static_cast<int32>(Options.Side)]; };
		Sides.Choose = [this](const FString& Name) { AcItemStudio::ParseSide(Name, Options.Side); Changed(); };
		Lightings.Names = {MakeShared<FString>(TEXT("studio")), MakeShared<FString>(TEXT("overcast")),
			MakeShared<FString>(TEXT("sunset")), MakeShared<FString>(TEXT("torch")), MakeShared<FString>(TEXT("stripes"))};
		Lightings.Current = [this] { return *Lightings.Names[static_cast<int32>(Options.Lighting)]; };
		Lightings.Choose = [this](const FString& Name) { AcItemStudio::ParseLighting(Name, Options.Lighting); Changed(); };
		Views.Names = {MakeShared<FString>(TEXT("lit")), MakeShared<FString>(TEXT("basecolor")),
			MakeShared<FString>(TEXT("normal")), MakeShared<FString>(TEXT("regions"))};
		Views.Current = [this] { return *Views.Names[static_cast<int32>(Options.View)]; };
		Views.Choose = [this](const FString& Name) { AcItemStudio::ParseView(Name, Options.View); Changed(); };
		// Indexed by FOptions::Lod. A mark is a triangle of the LOD it was placed on, so a switch clears them.
		Lods.Names = {MakeShared<FString>(TEXT("detail LOD")), MakeShared<FString>(TEXT("budget LOD"))};
		Lods.Current = [this] { return Lods.Names.IsValidIndex(Options.Lod) ? *Lods.Names[Options.Lod] : FString(); };
		Lods.Choose = [this](const FString& Name)
		{
			const int32 Lod = Lods.Names.IndexOfByPredicate([&Name](const TSharedPtr<FString>& Each) { return *Each == Name; });
			if (Lod != INDEX_NONE && Lod != Options.Lod)
			{
				Options.Lod = Lod;
				Options.Marks.Reset();
				Changed();
			}
		};
		// Filled per item once its palettes are listed (UpdatePaletteChoices); the first entry is the default palette.
		Palettes.Names = {MakeShared<FString>(GAcItemStudioDefaultPalette)};
		Palettes.Current = [this] { return PaletteLabel(Options.Palette); };
		Palettes.Choose = [this](const FString& Name)
		{
			const int32 Index = Palettes.Names.IndexOfByPredicate([&Name](const TSharedPtr<FString>& Each) { return *Each == Name; });
			// Past the default, the names follow PaletteChoices; a placeholder ("listing", "none") chooses nothing.
			const int32 Palette = Index == 0 ? INDEX_NONE
				: PaletteChoices.IsValidIndex(Index - 1) ? PaletteChoices[Index - 1].Template : Options.Palette;
			if (Palette != Options.Palette)
			{
				Options.Palette = Palette;
				Changed();
			}
		};
		Brush.DrawAs = ESlateBrushDrawType::Image;
		Brush.ImageSize = FVector2D(GAcItemStudioRestSize * 2, GAcItemStudioRestSize);

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 8.0f, 0.0f)[MakeChoice(Batches)]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(LOCTEXT("Previous", "<")).OnClicked_Lambda([this] { StepItem(-1); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)[MakeChoice(Items, &ItemsCombo)]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(LOCTEXT("Next", ">")).OnClicked_Lambda([this] { StepItem(1); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12.0f, 0.0f, 2.0f, 0.0f)[MakeChoice(Sides)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)[MakeChoice(Lightings)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)[MakeChoice(Views)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)[MakeChoice(Lods)]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(STextBlock).Text(LOCTEXT("Exposure", "Exposure"))
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(70.0f)
					[
						SNew(SSpinBox<float>)
						.MinValue(-8.0f).MaxValue(8.0f).Delta(0.25f)
						.Value_Lambda([this] { return static_cast<float>(Options.Exposure); })
						.OnValueChanged_Lambda([this](float Value) { Options.Exposure = Value; Changed(); })
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(STextBlock).Text(LOCTEXT("Palette", "Palette"))
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox)
					.ToolTipText_Lambda([this]
					{
						return PaletteListError.IsEmpty()
							? LOCTEXT("PaletteTip", "A loot palette this item offers (wield_item's palette template), drawn on "
								"every side as the game draws it; default for the default palette.")
							: FText::FromString(PaletteListError);
					})
					[
						MakeChoice(Palettes, &PalettesCombo)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(STextBlock).Text(LOCTEXT("Shade", "Shade"))
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(56.0f)
					[
						SNew(SEditableTextBox)
						.HintText(LOCTEXT("ShadeHint", "own"))
						.ToolTipText(LOCTEXT("ShadeTip", "The palette's shade, 0..1; empty for the weenie's own."))
						.Text_Lambda([this]
						{
							// Full precision, so committing the field unedited (focus leaving it) keeps the same shade.
							return Options.Shade < 0.0 ? FText::GetEmpty()
								: FText::FromString(FString::Printf(TEXT("%.17g"), Options.Shade));
						})
						.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type) { SetShade(Text.ToString()); })
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12.0f, 0.0f, 2.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("Reset", "Reset view")).OnClicked_Lambda([this] { ResetView(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("ClearMarks", "Clear marks")).OnClicked_Lambda([this] { Options.Marks.Reset(); Changed(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("Save", "Save shot")).OnClicked_Lambda([this] { SaveShot(); return FReply::Handled(); })
				]
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SAcItemStudioView)
				.Brush(&Brush)
				.OnDrag(this, &SAcItemStudioPanel::Drag)
				.OnZoom(this, &SAcItemStudioPanel::Zoom)
				.OnReset(this, &SAcItemStudioPanel::ResetView)
				.OnDragEnd_Lambda([this] { bDragging = false; Changed(); })
				.OnKey(this, &SAcItemStudioPanel::Key)
				.OnMark(this, &SAcItemStudioPanel::Mark)
				.OnUnmark(this, &SAcItemStudioPanel::Unmark)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
			[
				SNew(STextBlock)
				.Text_Lambda([this] { return FText::FromString(FieldError.IsEmpty() ? Status : FieldError + TEXT("   ") + Status); })
				.AutoWrapText(true)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4.0f, 0.0f, 4.0f, 4.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("Help", "Drag: orbit. Right or middle drag: slide along the item. Wheel: zoom. Double-click or R: "
					"reset. Shift+click: place a numbered mark; Shift+right-click removes one (Backspace the last). Save shot "
					"also writes the marks' triangles and positions. The batch list narrows the items to one remaster batch, or to "
					"the items with a candidate under review (pipeline payload --candidate): compare then shows Classic | "
					"accepted | candidate. "
					"Left / Right: previous / next item. C, L, V: cycle side, lighting, view. "
					"The LOD list shows the detail mesh or the budget mesh the game draws once the item is small on screen "
					"(it stays as items change; switching clears the marks). Palette lists the loot palettes the item offers "
					"(wield_item's templates) and draws every side in one as the game draws it, kept as items change when "
					"the next offers it; shade picks its variant (empty: the weenie's own). Listing an item's palettes and "
					"the first view of each take a few seconds. Needs PIE."))
				.AutoWrapText(true)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];
		Changed();
	}

	void Tick(const FGeometry& Geometry, const double CurrentTime, const float DeltaTime) override
	{
		const bool bPalettesListed = UpdatePaletteChoices();
		if (!bDirty || CurrentTime - LastRenderTime < GAcItemStudioRenderInterval)
		{
			return;
		}
		// A palette carried over from the last item waits to see whether this one offers it.
		if (!bPalettesListed && Options.Palette != INDEX_NONE)
		{
			Status = TEXT("listing the loot palettes");
			return;
		}
		UWorld* World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!World)
		{
			Status = TEXT("Start PIE to use the studio (the client need not run).");
			return;
		}
		LastRenderTime = CurrentTime;
		AcItemStudio::FOptions Preview = Options;
		Preview.Size = bDragging ? GAcItemStudioDragSize : GAcItemStudioRestSize;
		FImage Image;
		FString Note;
		bool bPending = false;
		TArray<AcItemStudio::ESide> Panels;
		if (!AcItemStudio::Render(*World, Preview, Image, Note, bPending, &Panels))
		{
			Status = Note;
			bDirty = bPending;
			// The picture on screen no longer matches the options: no hit tests until a new one is shown.
			DisplayedPanels.Reset();
			return;
		}
		bDirty = false;
		Show(Image);
		DisplayedPanels = MoveTemp(Panels);
		if (!bKeepStatus)
		{
			Status = Describe() + (Note.IsEmpty() ? FString() : TEXT("   ") + Note);
		}
		bKeepStatus = false;
	}

private:
	/** A drop-down for Choice; OutCombo keeps it when its names change later (the item list follows the batch). */
	TSharedRef<SWidget> MakeChoice(FAcStudioChoice& Choice, TSharedPtr<SComboBox<TSharedPtr<FString>>>* OutCombo = nullptr)
	{
		TSharedPtr<SComboBox<TSharedPtr<FString>>> Combo;
		TSharedRef<SWidget> Widget = SAssignNew(Combo, SComboBox<TSharedPtr<FString>>)
			.OptionsSource(&Choice.Names)
			.OnGenerateWidget_Lambda([](TSharedPtr<FString> Name) { return SNew(STextBlock).Text(FText::FromString(*Name)); })
			.OnSelectionChanged_Lambda([&Choice](TSharedPtr<FString> Name, ESelectInfo::Type)
			{
				if (Name.IsValid())
				{
					Choice.Choose(*Name);
				}
			})
			[
				SNew(STextBlock).Text_Lambda([&Choice] { return FText::FromString(Choice.Current()); })
			];
		if (OutCombo)
		{
			*OutCombo = Combo;
		}
		return Widget;
	}

	void Changed()
	{
		bDirty = true;
	}

	/** Fill the item list from the current batch, keeping the current item when it is in it. */
	void ListBatchItems()
	{
		Items.Names.Reset();
		for (const FString& Name : AcItemStudio::ListItemNames(Batch))
		{
			Items.Names.Add(MakeShared<FString>(Name));
		}
		if (ItemsCombo.IsValid())
		{
			ItemsCombo->RefreshOptions();
		}
		const bool bKept = Items.Names.ContainsByPredicate([this](const TSharedPtr<FString>& Name) { return *Name == Options.Item; });
		if (!bKept && !Items.Names.IsEmpty())
		{
			SelectItem(*Items.Names[0]);
		}
	}

	void SelectBatch(const FString& Name)
	{
		Batch = Name;
		ListBatchItems();
	}

	void StepItem(int32 Step)
	{
		if (Items.Names.IsEmpty())
		{
			return;
		}
		const int32 Index = Items.Names.IndexOfByPredicate([this](const TSharedPtr<FString>& Name) { return *Name == Options.Item; });
		const int32 Count = Items.Names.Num();
		SelectItem(*Items.Names[((Index == INDEX_NONE ? 0 : Index) + Step + Count) % Count]);
	}

	/** Another item keeps the LOD in view, so a batch can be stepped through on either mesh; marks are cleared. */
	void SelectItem(const FString& Name)
	{
		Options.Item = Name;
		Options.Marks.Reset();
		Changed();
	}

	/** A palette's entry in the list: "14 Red", or the bare template when ACE has no name for it. */
	FString PaletteLabel(int32 Palette) const
	{
		if (Palette == INDEX_NONE)
		{
			return GAcItemStudioDefaultPalette;
		}
		const AcItemStudio::FPaletteChoice* Choice = PaletteChoices.FindByPredicate(
			[Palette](const AcItemStudio::FPaletteChoice& Each) { return Each.Template == Palette; });
		return Choice && !Choice->Name.IsEmpty() ? FString::Printf(TEXT("%d %s"), Palette, *Choice->Name)
			: FString::FromInt(Palette);
	}

	/** The palette list: the default, PaletteChoices, then Placeholder (which chooses nothing) when given. */
	void ListPaletteNames(const FString& Placeholder)
	{
		Palettes.Names = {MakeShared<FString>(GAcItemStudioDefaultPalette)};
		for (const AcItemStudio::FPaletteChoice& Choice : PaletteChoices)
		{
			Palettes.Names.Add(MakeShared<FString>(PaletteLabel(Choice.Template)));
		}
		if (!Placeholder.IsEmpty())
		{
			Palettes.Names.Add(MakeShared<FString>(Placeholder));
		}
		if (PalettesCombo.IsValid())
		{
			PalettesCombo->RefreshOptions();
		}
	}

	/**
	 * List the current item's loot palettes once it changes (the first time for an item takes a few seconds); false
	 * while they list. The palette in view stays when the new item offers it, so a batch can be stepped through in
	 * one colour, and falls back to the default when it does not.
	 */
	bool UpdatePaletteChoices()
	{
		if (PaletteListItem == Options.Item)
		{
			return true;
		}
		TArray<AcItemStudio::FPaletteChoice> Choices;
		FString Error;
		bool bPending = false;
		const bool bListed = AcItemStudio::ListPalettes(Options.Item, Options.Wcid, Choices, Error, bPending);
		if (bPending)
		{
			if (!bPaletteListPending)
			{
				bPaletteListPending = true;
				// The choices no longer belong to any item: going back to the last one lists it again (from its cache).
				PaletteListItem.Reset();
				PaletteChoices.Reset();
				PaletteListError.Reset();
				ListPaletteNames(TEXT("(listing...)"));
			}
			return false;
		}
		bPaletteListPending = false;
		PaletteListItem = Options.Item;
		PaletteChoices = MoveTemp(Choices);
		PaletteListError = bListed ? FString() : Error;
		ListPaletteNames(bListed ? FString() : FString(TEXT("(no loot palettes)")));
		if (Options.Palette != INDEX_NONE && !PaletteChoices.ContainsByPredicate(
			[this](const AcItemStudio::FPaletteChoice& Each) { return Each.Template == Options.Palette; }))
		{
			Options.Palette = INDEX_NONE;
			Changed();
		}
		return true;
	}

	/** The shade field: 0..1, or empty for the weenie's own. */
	void SetShade(const FString& Text)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		double Shade = -1.0;
		if (!Trimmed.IsEmpty() && (!FDefaultValueHelper::ParseDouble(Trimmed, Shade) || Shade < 0.0 || Shade > 1.0))
		{
			FieldError = FString::Printf(TEXT("'%s' is not a shade (0..1; empty for the weenie's own)."), *Trimmed);
			return;
		}
		FieldError.Reset();
		if (Shade != Options.Shade)
		{
			Options.Shade = Shade;
			if (Options.Palette != INDEX_NONE)
			{
				Changed();
			}
		}
	}

	void ResetView()
	{
		const AcItemStudio::FOptions Defaults;
		Options.Yaw = Defaults.Yaw;
		Options.Pitch = Defaults.Pitch;
		Options.Zoom = Defaults.Zoom;
		Options.Focus = Defaults.Focus;
		Changed();
	}

	void Mark(const FVector2D& ImagePoint)
	{
		// Hit tests use the picture on screen: while a newer one is pending, its camera is not what was clicked.
		if (bDirty || DisplayedPanels.IsEmpty())
		{
			Status = TEXT("The view is updating; click again.");
			return;
		}
		AcItemStudio::FMark Placed;
		if (!AcItemStudio::Pick(Options, ImagePoint, DisplayedPanels, Placed))
		{
			Status = TEXT("No surface there: Shift+click on the item.");
			return;
		}
		Options.Marks.Add(Placed);
		Status = FString::Printf(TEXT("Mark %d: %s triangle %d at (%.1f, %.1f, %.1f)"), Options.Marks.Num(),
			*PanelName(Placed.Side), Placed.Triangle,
			Placed.Position.X, Placed.Position.Y, Placed.Position.Z);
		bDirty = true;
		bKeepStatus = true;
	}

	void Unmark(const FVector2D& ImagePoint)
	{
		if (bDirty || DisplayedPanels.IsEmpty())
		{
			Status = TEXT("The view is updating; click again.");
			return;
		}
		const int32 Found = AcItemStudio::FindMark(Options, ImagePoint, DisplayedPanels);
		if (Found == INDEX_NONE)
		{
			Status = TEXT("No mark there: Shift+right-click on a ring.");
			return;
		}
		Options.Marks.RemoveAt(Found);
		Status = FString::Printf(TEXT("Removed mark %d; the marks after it renumber."), Found + 1);
		bDirty = true;
		bKeepStatus = true;
	}

	void Drag(const FVector2D& Delta, const FVector2D& Size, bool bSlide)
	{
		bDragging = true;
		if (bSlide)
		{
			// The picture follows the pointer: dragging down looks further up the item.
			const double Start = Options.Focus < 0.0 ? 0.5 : Options.Focus;
			Options.Focus = FMath::Clamp(Start + Delta.Y / FMath::Max(1.0, Size.Y) / FMath::Max(1.0, Options.Zoom), 0.0, 1.0);
		}
		else
		{
			Options.Yaw = FMath::Fmod(Options.Yaw + Delta.X * 0.4, 360.0);
			Options.Pitch = FMath::Fmod(Options.Pitch + Delta.Y * 0.4, 360.0);
		}
		Changed();
	}

	void Zoom(float Steps)
	{
		Options.Zoom = FMath::Clamp(Options.Zoom * FMath::Pow(1.15, static_cast<double>(Steps)), 0.5, 25.0);
		Changed();
	}

	bool Key(const FKey& Pressed)
	{
		auto Cycle = [](FAcStudioChoice& Choice)
		{
			const FString Current = Choice.Current();
			const int32 Index = Choice.Names.IndexOfByPredicate([&Current](const TSharedPtr<FString>& Name) { return *Name == Current; });
			Choice.Choose(*Choice.Names[(Index + 1) % Choice.Names.Num()]);
		};
		if (Pressed == EKeys::Left || Pressed == EKeys::Right)
		{
			StepItem(Pressed == EKeys::Left ? -1 : 1);
		}
		else if (Pressed == EKeys::R)
		{
			ResetView();
		}
		else if (Pressed == EKeys::BackSpace)
		{
			if (!Options.Marks.IsEmpty())
			{
				Options.Marks.Pop();
				Changed();
			}
		}
		else if (Pressed == EKeys::C)
		{
			Cycle(Sides);
		}
		else if (Pressed == EKeys::L)
		{
			Cycle(Lightings);
		}
		else if (Pressed == EKeys::V)
		{
			Cycle(Views);
		}
		else
		{
			return false;
		}
		return true;
	}

	void SaveShot()
	{
		UWorld* World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!World)
		{
			Status = TEXT("Start PIE first.");
			return;
		}
		AcItemStudio::FOptions Shot = Options;
		Shot.Size = GAcItemStudioShotSize;
		FImage Image;
		FString Note;
		bool bPending = false;
		if (!AcItemStudio::Render(*World, Shot, Image, Note, bPending))
		{
			Status = bPending ? FString::Printf(TEXT("Still %s; save again in a moment."),
				Note.IsEmpty() ? TEXT("loading") : *Note) : Note;
			return;
		}
		const FString Path = AcItemStudio::Save(Image, AcItemStudio::DefaultStem(Shot));
		if (Path.IsEmpty())
		{
			Status = TEXT("Writing the PNG failed.");
			return;
		}
		FPlatformApplicationMisc::ClipboardCopy(*Path);
		FString MarksNote;
		if (!Options.Marks.IsEmpty())
		{
			const FString MarksPath = AcItemStudio::SaveMarks(Shot, Path);
			MarksNote = MarksPath.IsEmpty() ? FString(TEXT(", but writing the marks file failed"))
				: FString::Printf(TEXT(" and %d mark(s) to %s"), Options.Marks.Num(), *MarksPath);
		}
		Status = FString::Printf(TEXT("Saved %s (path copied)%s"), *Path, *MarksNote);
	}

	void Show(const FImage& Image)
	{
		const int32 Width = static_cast<int32>(Image.SizeX);
		const int32 Height = static_cast<int32>(Image.SizeY);
		if (!Texture.IsValid() || Texture->GetSizeX() != Width || Texture->GetSizeY() != Height)
		{
			UTexture2D* Created = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8);
			if (!Created)
			{
				return;
			}
			Created->SRGB = true;
			Created->UpdateResource();
			Texture.Reset(Created);
			Brush.SetResourceObject(Created);
			Brush.ImageSize = FVector2D(Width, Height);
		}
		// The texture copies asynchronously on the render thread; it owns this copy until then.
		const int64 Bytes = static_cast<int64>(Width) * Height * 4;
		uint8* Pixels = new uint8[Bytes];
		FMemory::Memcpy(Pixels, Image.AsBGRA8().GetData(), Bytes);
		FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, Width, Height);
		Texture->UpdateTextureRegions(0, 1, Region, Width * 4, 4, Pixels,
			[](uint8* Data, const FUpdateTextureRegion2D* Regions)
			{
				delete[] Data;
				delete Regions;
			});
	}

	static FString PanelName(AcItemStudio::ESide Side)
	{
		using AcItemStudio::ESide;
		return Side == ESide::Classic ? TEXT("Classic") : Side == ESide::Candidate ? TEXT("candidate") : TEXT("accepted");
	}

	/** The item and camera, and the panels left to right (a compare shows a candidate only when there is one). */
	FString Describe() const
	{
		FString Order;
		for (const AcItemStudio::ESide Panel : DisplayedPanels)
		{
			Order += (Order.IsEmpty() ? TEXT("") : TEXT(" | ")) + PanelName(Panel);
		}
		return FString::Printf(TEXT("%s   %s   %s   yaw %.0f   pitch %.0f   zoom %.2f%s"), *Options.Item, *Order,
			*Lods.Current(), Options.Yaw, Options.Pitch, Options.Zoom,
			Options.Focus >= 0.0 ? *FString::Printf(TEXT("   focus %.2f"), Options.Focus) : TEXT(""));
	}

	AcItemStudio::FOptions Options;
	/** The remaster batch the item list shows; empty for every item. */
	FString Batch;
	FAcStudioChoice Batches;
	FAcStudioChoice Items;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> ItemsCombo;
	FAcStudioChoice Sides;
	FAcStudioChoice Lightings;
	FAcStudioChoice Views;
	FAcStudioChoice Lods;
	FAcStudioChoice Palettes;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> PalettesCombo;
	/** The loot palettes the current item offers, by template, once listed for PaletteListItem. */
	TArray<AcItemStudio::FPaletteChoice> PaletteChoices;
	FString PaletteListItem;
	/** Why the item lists no palettes (no loot palettes, no ACE world dump): the list's tooltip. */
	FString PaletteListError;
	bool bPaletteListPending = false;
	FSlateBrush Brush;
	TStrongObjectPtr<UTexture2D> Texture;
	FString Status;
	/** Why the shade field's last entry was refused, shown before Status until a valid one, so a render still
	 *  polling (a palette composing) cannot overwrite it. */
	FString FieldError;
	double LastRenderTime = 0.0;
	bool bDirty = false;
	bool bDragging = false;
	/** The next render keeps the status line (a mark's report) instead of the view summary. */
	bool bKeepStatus = false;
	/** The sides in the picture on screen, left to right, for hit tests; empty before the first. */
	TArray<AcItemStudio::ESide> DisplayedPanels;
};
}

static TSharedRef<SDockTab> AcSpawnItemStudioTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).TabRole(ETabRole::NomadTab)[SNew(SAcItemStudioPanel)];
}

void AcItemStudioPanel::Register()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(GAcItemStudioTabName, FOnSpawnTab::CreateStatic(&AcSpawnItemStudioTab))
		.SetDisplayName(LOCTEXT("TabName", "Item Studio"))
		.SetTooltipText(LOCTEXT("TabTooltip", "Inspect Remastered items under studio lights during PIE."))
		.SetMenuType(ETabSpawnerMenuType::Hidden);
}

void AcItemStudioPanel::Unregister()
{
	if (TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(GAcItemStudioTabName)))
	{
		Tab->RequestCloseTab();
	}
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(GAcItemStudioTabName);
}

void AcItemStudioPanel::Open()
{
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(GAcItemStudioTabName));
}

static FAutoConsoleCommand GAcItemStudioPanelCommand(
	TEXT("ac.ItemStudioPanel"),
	TEXT("Open the Item Studio tab (Remastered items under studio lights; needs PIE)."),
	FConsoleCommandDelegate::CreateStatic(&AcItemStudioPanel::Open));

#undef LOCTEXT_NAMESPACE
