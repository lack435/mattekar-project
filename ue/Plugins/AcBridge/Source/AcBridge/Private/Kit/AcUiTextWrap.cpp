#include "Kit/AcUiTextWrap.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"

#include "Components/Border.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WrapBox.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStateBlock.h"
#include "Layout/Children.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWidget.h"

namespace
{
	/**
	 * A settle box (AcUiTextWrap::MakeLayoutSettleBox). Slate ticks a widget inside its paint, before it arranges its
	 * children, and this box paints after its owner's tick: its tick is where the owner's content is settled (#2475).
	 */
	class SAcLayoutSettleBox final : public SCompoundWidget
	{
	public:
		// As the SBox it replaced in a HUD panel: the box itself takes no hits (UMG may set its visibility later).
		SLATE_BEGIN_ARGS(SAcLayoutSettleBox)
		{
			_Visibility = EVisibility::SelfHitTestInvisible;
		}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, AcUiTextWrap::FOnSettle InOnSettle)
		{
			OnSettle = MoveTemp(InOnSettle);
			ChildSlot
			[
				InArgs._Content.Widget
			];
		}

		void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
			SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
			FChildren* Children = GetChildren();
			if (OnSettle && Children && Children->Num() > 0)
			{
				// The one child fills this box: it is laid out in this box's geometry.
				OnSettle(Children->GetChildAt(0).Get(), AllottedGeometry);
			}
		}

	private:
		AcUiTextWrap::FOnSettle OnSettle;
	};
}

namespace AcUiTextWrap
{
	TSharedRef<SWidget> MakeLayoutSettleBox(const TSharedRef<SWidget>& Content, FOnSettle OnSettle)
	{
		return SNew(SAcLayoutSettleBox, MoveTemp(OnSettle))
			[
				Content
			];
	}

	void SetKnownWrapWidth(UTextBlock& Text, float Width)
	{
		// Whole units, rounded down: a fraction over the column would rewrap a frame later.
		const float Known = FMath::FloorToFloat(Width);
		if (Known < 1.0f)
		{
			return;
		}
		if (!FMath::IsNearlyEqual(Text.GetWrapTextAt(), Known))
		{
			Text.SetWrapTextAt(Known);
		}
	}

	void SetKnownWrapWidthUnder(UWidget& Root, float Width)
	{
		if (UTextBlock* Text = Cast<UTextBlock>(&Root))
		{
			if (Text->GetAutoWrapText())
			{
				SetKnownWrapWidth(*Text, Width);
			}
			return;
		}
		if (UVerticalBox* Box = Cast<UVerticalBox>(&Root))
		{
			for (int32 Index = 0; Index < Box->GetChildrenCount(); ++Index)
			{
				UWidget* Child = Box->GetChildAt(Index);
				if (Child == nullptr)
				{
					continue;
				}
				const UVerticalBoxSlot* ChildSlot = Cast<UVerticalBoxSlot>(Child->Slot);
				const FMargin Padding = ChildSlot != nullptr ? ChildSlot->GetPadding() : FMargin(0.0f);
				SetKnownWrapWidthUnder(*Child, Width - Padding.Left - Padding.Right);
			}
			return;
		}
		if (USizeBox* Size = Cast<USizeBox>(&Root))
		{
			if (Size->IsWidthOverride() && Size->GetContent() != nullptr)
			{
				const USizeBoxSlot* ContentSlot = Cast<USizeBoxSlot>(Size->GetContent()->Slot);
				const FMargin Padding = ContentSlot != nullptr ? ContentSlot->GetPadding() : FMargin(0.0f);
				SetKnownWrapWidthUnder(*Size->GetContent(), Size->GetWidthOverride() - Padding.Left - Padding.Right);
			}
			return;
		}
		if (UBorder* Border = Cast<UBorder>(&Root))
		{
			if (Border->GetContent() != nullptr)
			{
				const FMargin Padding = Border->GetPadding();
				SetKnownWrapWidthUnder(*Border->GetContent(), Width - Padding.Left - Padding.Right);
			}
		}
	}

	float ReserveScrollBarRoom(UScrollBox& ScrollBox)
	{
		if (ScrollBox.GetOrientation() != Orient_Vertical)
		{
			return 0.0f;
		}
		// SScrollBox is one horizontal box: the scrolled panel, then the bar in an auto-width slot. Only that level
		// is searched, so a scroll box inside the content is never touched.
		static const FName ScrollBarType(TEXT("SScrollBar"));
		const TSharedRef<SWidget> Slate = ScrollBox.TakeWidget();
		TSharedPtr<SScrollBar> Bar;
		FChildren* Outer = Slate->GetChildren();
		for (int32 OuterIndex = 0; Outer != nullptr && OuterIndex < Outer->Num() && !Bar.IsValid(); ++OuterIndex)
		{
			FChildren* Inner = Outer->GetChildAt(OuterIndex)->GetChildren();
			for (int32 Index = 0; Inner != nullptr && Index < Inner->Num(); ++Index)
			{
				const TSharedRef<SWidget> Child = Inner->GetChildAt(Index);
				if (Child->GetType() == ScrollBarType)
				{
					Bar = StaticCastSharedRef<SScrollBar>(Child);
					break;
				}
			}
		}
		if (!Bar.IsValid())
		{
			return 0.0f;
		}
		// Hidden keeps its room in the box beside the content and draws nothing; the default, Collapsed, gives it up.
		Bar->SetScrollbarDisabledVisibility(EVisibility::Hidden);
		Bar->SlatePrepass(1.0f);
		const FMargin Padding = ScrollBox.GetScrollbarPadding();
		return static_cast<float>(Bar->GetDesiredSize().X) + Padding.Left + Padding.Right;
	}

	/** What a settle pass lays out by the width it is arranged at, by Slate widget. */
	struct FSettleCandidates
	{
		/** Visible text blocks that wrap automatically with no width of their own. */
		TMap<const SWidget*, UTextBlock*> Texts;
		/** Visible wrap boxes that wrap at the width they are given (no explicit wrap size). */
		TMap<const SWidget*, SWrapBox*> WrapBoxes;
		/** A kit state block's lines (#2495), which fill its width: Slate text with no UMG text block of its own. */
		TMap<const SWidget*, STextBlock*> SlateTexts;

		int32 Num() const { return Texts.Num() + WrapBoxes.Num() + SlateTexts.Num(); }
	};

	/**
	 * The candidates under Owner: its tree, each kit composite's own parts (a confirmation's question, IAcUiKitChrome)
	 * and nested user widgets' trees.
	 */
	static void CollectSettleCandidates(const UUserWidget& Owner, FSettleCandidates& OutCandidates)
	{
		if (Owner.WidgetTree == nullptr)
		{
			return;
		}
		AcUiKitChrome::ForEachWidgetAndKitControl(*Owner.WidgetTree, [&OutCandidates](UWidget& Widget)
		{
			if (UTextBlock* Text = Cast<UTextBlock>(&Widget))
			{
				const TSharedPtr<SWidget> Slate = Text->GetCachedWidget();
				if (Slate.IsValid() && Text->IsVisible() && Text->GetAutoWrapText() && Text->GetWrapTextAt() < 1.0f)
				{
					OutCandidates.Texts.Add(Slate.Get(), Text);
				}
			}
			else if (const UWrapBox* Wrap = Cast<UWrapBox>(&Widget))
			{
				// A wrap box that wraps at its allotted width takes it from its last paint (a new one wraps at 100
				// units on its first), so it wraps a frame late as an AutoWrapText block does.
				static const FName WrapBoxType(TEXT("SWrapBox"));
				const TSharedPtr<SWidget> Slate = Wrap->GetCachedWidget();
				if (Slate.IsValid() && Slate->GetType() == WrapBoxType && Wrap->IsVisible() && !Wrap->UseExplicitWrapSize())
				{
					OutCandidates.WrapBoxes.Add(Slate.Get(), static_cast<SWrapBox*>(Slate.Get()));
				}
			}
			else if (const UAcUiStateBlock* State = Cast<UAcUiStateBlock>(&Widget))
			{
				if (State->IsVisible())
				{
					State->ForEachWrappingText([&OutCandidates](STextBlock& Line)
					{
						OutCandidates.SlateTexts.Add(&Line, &Line);
					});
				}
			}
			else if (const UUserWidget* Nested = Cast<UUserWidget>(&Widget))
			{
				CollectSettleCandidates(*Nested, OutCandidates);
			}
		});
	}

	/** Where Widget last painted, in absolute space. */
	static FBox2D PaintedRect(const SWidget& Widget)
	{
		const FGeometry& Painted = Widget.GetPaintSpaceGeometry();
		const FVector2D Position(Painted.GetAbsolutePosition());
		return FBox2D(Position, Position + FVector2D(Painted.GetAbsoluteSize()));
	}

	/** Give each candidate under Widget the width it is arranged at in Geometry, removing it from Candidates. */
	static void SeedArrangedWidths(const SWidget& Widget, const FGeometry& Geometry, FSettleCandidates& Candidates,
		FSettleSeeds& OutSeeds)
	{
		if (Candidates.Num() == 0)
		{
			return;
		}
		UTextBlock* Text = nullptr;
		if (Candidates.Texts.RemoveAndCopyValue(&Widget, Text))
		{
			const float Width = FMath::FloorToFloat(static_cast<float>(Geometry.GetLocalSize().X));
			if (Width >= 1.0f)
			{
				Text->SetWrapTextAt(Width);
				FAcUiLayoutSettleSeed& Seed = OutSeeds.AddDefaulted_GetRef();
				Seed.Text = Text;
				Seed.Width = Width;
				Seed.PaintedBefore = PaintedRect(Widget);
			}
			else
			{
				Text->SetAutoWrapText(true);
			}
			return;
		}
		STextBlock* Line = nullptr;
		if (Candidates.SlateTexts.RemoveAndCopyValue(&Widget, Line))
		{
			// A state block's line wraps at the width it fills from this paint on (as a wrap box keeps its width);
			// AutoWrapText stays on, so a narrower column still wraps it.
			const float Width = FMath::FloorToFloat(static_cast<float>(Geometry.GetLocalSize().X));
			if (Width >= 1.0f)
			{
				Line->SetWrapTextAt(Width);
			}
			return;
		}
		SWrapBox* Wrap = nullptr;
		if (Candidates.WrapBoxes.RemoveAndCopyValue(&Widget, Wrap))
		{
			// The width its own tick gives it in this paint (it keeps it from then on): no seed to release.
			const float Width = static_cast<float>(Geometry.GetLocalSize().X);
			if (Width >= 1.0f)
			{
				Wrap->SetWrapSize(Width);
			}
		}
		FArrangedChildren Arranged(EVisibility::Visible);
		Widget.ArrangeChildren(Geometry, Arranged);
		for (int32 Index = 0; Index < Arranged.Num(); ++Index)
		{
			const FArrangedWidget& Child = Arranged[Index];
			SeedArrangedWidths(Child.Widget.Get(), Child.Geometry, Candidates, OutSeeds);
		}
	}

	int32 SettleLayout(const UUserWidget& Owner, SWidget& Root, const FGeometry& Geometry, FSettleSeeds& InOutSeeds)
	{
		ReleaseSettleSeeds(InOutSeeds, true);
		FSettleSeeds& OutSeeds = InOutSeeds;
		FSettleCandidates Candidates;
		CollectSettleCandidates(Owner, Candidates);
		if (Candidates.Num() == 0)
		{
			return 0;
		}
		// While seeded a block wraps at its seed alone: AutoWrapText would also take its last paint's size, which is
		// stale for a block whose words or column changed (a pooled row's), and its first desired size would be wrong.
		// Unwrapped, a block asks for its whole line, so the walk below reads the width its column gives it.
		for (const TPair<const SWidget*, UTextBlock*>& Pair : Candidates.Texts)
		{
			Pair.Value->SetAutoWrapText(false);
		}
		// At the scale this paint lays out at (the panel's tick-space geometry is last frame's, or none on a first paint).
		const float LayoutScale = Geometry.Scale;
		Root.MarkPrepassAsDirty();
		Root.SlatePrepass(LayoutScale);
		SeedArrangedWidths(Root, Geometry, Candidates, OutSeeds);
		// Blocks the walk did not reach are not arranged this frame (under a collapsed or inactive parent).
		for (const TPair<const SWidget*, UTextBlock*>& Pair : Candidates.Texts)
		{
			Pair.Value->SetAutoWrapText(true);
		}
		Root.MarkPrepassAsDirty();
		Root.SlatePrepass(LayoutScale);
		return OutSeeds.Num();
	}

	bool FindArrangedGeometry(const SWidget& Root, const FGeometry& Geometry, const SWidget& Target, FGeometry& OutGeometry)
	{
		if (&Root == &Target)
		{
			OutGeometry = Geometry;
			return true;
		}
		FArrangedChildren Arranged(EVisibility::Visible);
		Root.ArrangeChildren(Geometry, Arranged);
		for (int32 Index = 0; Index < Arranged.Num(); ++Index)
		{
			const FArrangedWidget& Child = Arranged[Index];
			if (FindArrangedGeometry(Child.Widget.Get(), Child.Geometry, Target, OutGeometry))
			{
				return true;
			}
		}
		return false;
	}

	void ReleaseSettleSeeds(FSettleSeeds& Seeds, bool bAll)
	{
		for (int32 Index = Seeds.Num() - 1; Index >= 0; --Index)
		{
			const FAcUiLayoutSettleSeed& Seed = Seeds[Index];
			UTextBlock* Text = Seed.Text.Get();
			const TSharedPtr<SWidget> Slate = Text != nullptr ? Text->GetCachedWidget() : nullptr;
			if (Text != nullptr && Slate.IsValid() && !bAll)
			{
				// Painted since it was seeded: it moved or resized, or it paints at its seed's width.
				const FBox2D Painted = PaintedRect(*Slate);
				const bool bPainted = !Painted.Min.Equals(Seed.PaintedBefore.Min, 0.01) ||
					!Painted.Max.Equals(Seed.PaintedBefore.Max, 0.01) ||
					FMath::IsNearlyEqual(static_cast<float>(Slate->GetPaintSpaceGeometry().GetLocalSize().X), Seed.Width, 0.5f);
				if (!bPainted)
				{
					continue;
				}
			}
			if (Text != nullptr)
			{
				if (FMath::IsNearlyEqual(Text->GetWrapTextAt(), Seed.Width))
				{
					Text->SetWrapTextAt(0.0f);
				}
				Text->SetAutoWrapText(true);
			}
			Seeds.RemoveAtSwap(Index);
		}
	}
}
