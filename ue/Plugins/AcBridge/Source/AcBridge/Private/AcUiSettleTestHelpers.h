#pragma once

// #2475 (review 27: "when first opening a UI it does a re-layout across a couple frames which makes all the elements
// inside of it jump around"): a window lays out on its first paint and stays there. Lifted from Settings'
// SettleOnFirstPaint (#2468). A test steps a window through what the player does (open, a tab, a page, a selection),
// paints ONCE after each step, snapshots every painted rect by its path in the Slate tree (into the kit's own
// widgets), paints twice more and asserts nothing moved by more than half a unit. It also asserts that every wrap
// width a text block paints with fits the column it sits in (a wider one rewraps a frame later).

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudPanel.h"
#include "Components/TextBlock.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Kit/AcUiKitChrome.h"
#include "Layout/Children.h"
#include "Math/Box2D.h"
#include "Misc/AutomationTest.h"
#include "Types/ReflectionMetadata.h"
#include "Widgets/SWidget.h"

namespace AcUiSettleTests
{
	/** Every painted rect under a widget, by path, and what a step's wrap widths got wrong. */
	struct FSnapshot
	{
		TMap<FString, FBox2D> Rects;
		TArray<FString> WrapOverruns;
	};

	/** A step the player takes, and, for a step whose remaining movement is a known site (#2475), why. */
	struct FStep
	{
		FString Name;
		TFunction<void()> Apply;
		/** Set: the step's movement is reported, not failed (a known site a later slice fixes). */
		FString KnownUnsettled;
	};

	/** A Slate widget's name in a path: its UMG name when it has one, else its type, with its index among siblings. */
	inline FString PathSegment(const SWidget& Widget, int32 Index)
	{
		const TSharedPtr<FReflectionMetaData> Meta = Widget.GetMetaData<FReflectionMetaData>();
		const FString Label = Meta.IsValid() ? Meta->Name.ToString() : Widget.GetType().ToString();
		return FString::Printf(TEXT("%s#%d"), *Label, Index);
	}

	inline void CollectRects(const SWidget& Widget, const FString& Path, TMap<FString, FBox2D>& OutRects)
	{
		const FGeometry& Geometry = Widget.GetPaintSpaceGeometry();
		const FVector2D Position(Geometry.GetAbsolutePosition());
		OutRects.Add(Path, FBox2D(Position, Position + FVector2D(Geometry.GetAbsoluteSize())));
		// All of them: a caching invalidation panel (the Inventory's body, #2427) hides its content from GetChildren.
		FChildren* Children = const_cast<SWidget&>(Widget).GetAllChildren();
		for (int32 Index = 0; Children != nullptr && Index < Children->Num(); ++Index)
		{
			const TSharedRef<SWidget> Child = Children->GetChildAt(Index);
			if (Child->GetVisibility().IsVisible())
			{
				CollectRects(*Child, Path + TEXT("/") + PathSegment(*Child, Index), OutRects);
			}
		}
	}

	/** Every text block under Owner, a kit composite's own (a confirmation's question) and nested widgets' included. */
	inline void CollectTextBlocks(const UUserWidget& Owner, TArray<const UTextBlock*>& OutBlocks)
	{
		if (Owner.WidgetTree == nullptr)
		{
			return;
		}
		AcUiKitChrome::ForEachWidgetAndKitControl(*Owner.WidgetTree, [&OutBlocks](UWidget& Item)
		{
			UWidget* Widget = &Item;
			if (const UTextBlock* Text = Cast<UTextBlock>(Widget))
			{
				OutBlocks.Add(Text);
			}
			else if (const UUserWidget* Nested = Cast<UUserWidget>(Widget))
			{
				CollectTextBlocks(*Nested, OutBlocks);
			}
		});
	}

	/** What Panel paints now: its rects by path, and each wrap width wider than its column (its parent's width). */
	inline FSnapshot Snapshot(const UUserWidget& Panel)
	{
		FSnapshot Result;
		const TSharedPtr<SWidget> Root = Panel.GetCachedWidget();
		if (!Root.IsValid())
		{
			return Result;
		}
		CollectRects(*Root, PathSegment(*Root, 0), Result.Rects);
		TArray<const UTextBlock*> Blocks;
		CollectTextBlocks(Panel, Blocks);
		for (const UTextBlock* Text : Blocks)
		{
			const TSharedPtr<SWidget> Slate = Text->GetCachedWidget();
			const TSharedPtr<SWidget> Parent = Slate.IsValid() ? Slate->GetParentWidget() : nullptr;
			if (!Parent.IsValid() || !Text->IsVisible() || Text->GetWrapTextAt() <= 0.0f)
			{
				continue;
			}
			const double Column = Parent->GetPaintSpaceGeometry().GetLocalSize().X;
			// Lines no wider than the block is laid out rewrap to the same lines at its width (a block in a parent
			// sized to its words, as the Map's details plate, #2495): only lines wider than that move.
			const double Laid = Slate->GetPaintSpaceGeometry().GetLocalSize().X;
			if (Column > 1.0 && Text->GetWrapTextAt() > Column + 0.5 && Slate->GetDesiredSize().X > Laid + 0.5)
			{
				Result.WrapOverruns.Add(FString::Printf(TEXT("%s wraps at %.1f in a %.1f column"), *Text->GetName(),
					Text->GetWrapTextAt(), Column));
			}
		}
		return Result;
	}

	/**
	 * A scroll bar's own widgets, which a scroll box shows or hides a frame after its content starts or stops
	 * overflowing (a Slate attribute read at the next prepass). Where the box keeps the bar's room that moves nothing
	 * else, so only its showing or going is let pass; anything the bar's arrival moves is still a change.
	 */
	inline bool IsScrollBarPath(const FString& Path)
	{
		return Path.Contains(TEXT("/SScrollBar#"));
	}

	/** The rects that moved, resized, appeared or went between two snapshots (Tolerance in units). */
	inline TArray<FString> Moved(const FSnapshot& First, const FSnapshot& Later, double Tolerance = 0.5)
	{
		TArray<FString> Out;
		for (const TPair<FString, FBox2D>& Pair : First.Rects)
		{
			const FBox2D* After = Later.Rects.Find(Pair.Key);
			if (After == nullptr && IsScrollBarPath(Pair.Key))
			{
				continue;
			}
			if (After == nullptr || !After->Min.Equals(Pair.Value.Min, Tolerance) || !After->Max.Equals(Pair.Value.Max, Tolerance))
			{
				Out.Add(FString::Printf(TEXT("%s %s -> %s"), *Pair.Key, *Pair.Value.ToString(),
					After != nullptr ? *After->ToString() : TEXT("gone")));
			}
		}
		for (const TPair<FString, FBox2D>& Pair : Later.Rects)
		{
			if (!First.Rects.Contains(Pair.Key) && !IsScrollBarPath(Pair.Key))
			{
				Out.Add(FString::Printf(TEXT("%s appeared %s"), *Pair.Key, *Pair.Value.ToString()));
			}
		}
		return Out;
	}

	/**
	 * Each step, then ONE paint, a snapshot, two more paints and another: nothing may move after the first paint, and
	 * no wrap width may overrun its column. Returns how many steps moved (a known step counts but does not fail).
	 */
	inline int32 CheckSteps(FAutomationTestBase& Test, const UUserWidget& Panel, const TFunctionRef<void()>& PaintOnce,
		const TArray<FStep>& Steps)
	{
		int32 Unsettled = 0;
		for (const FStep& Step : Steps)
		{
			Step.Apply();
			PaintOnce();
			const FSnapshot First = Snapshot(Panel);
			const UAcHudPanel* HudPanel = Cast<UAcHudPanel>(&Panel);
			const int32 SettlesAfterFirst = HudPanel != nullptr ? HudPanel->GetLayoutSettleCountForVerification() : 0;
			const double SettleSeconds = HudPanel != nullptr ? HudPanel->GetLastLayoutSettleSecondsForVerification() : 0.0;
			PaintOnce();
			PaintOnce();
			const FSnapshot Settled = Snapshot(Panel);
			if (HudPanel != nullptr)
			{
				// A settled window runs no pass: the pass is a step's cost, never a steady frame's.
				Test.TestEqual(FString::Printf(TEXT("%s: no settle pass once settled"), *Step.Name),
					HudPanel->GetLayoutSettleCountForVerification(), SettlesAfterFirst);
				Test.AddInfo(FString::Printf(TEXT("%s: settle pass %.3f ms over %d rects"), *Step.Name,
					SettleSeconds * 1000.0, First.Rects.Num()));
			}
			if (!Test.TestTrue(FString::Printf(TEXT("%s: the first paint lays the window out"), *Step.Name),
				First.Rects.Num() > 1))
			{
				continue;
			}
			const TArray<FString> Changes = Moved(First, Settled);
			Unsettled += Changes.Num() > 0 ? 1 : 0;
			const FString Detail = FString::Join(Changes, TEXT("; ")).Left(1500);
			if (!Step.KnownUnsettled.IsEmpty())
			{
				Test.AddInfo(FString::Printf(TEXT("%s: %d rects still move (%s): %s"), *Step.Name, Changes.Num(),
					*Step.KnownUnsettled, *Detail));
			}
			else
			{
				Test.TestEqual(FString::Printf(TEXT("%s: nothing moves after the first paint (%s)"), *Step.Name, *Detail),
					Changes.Num(), 0);
			}
			Test.TestEqual(FString::Printf(TEXT("%s: every wrap width fits its column (%s)"), *Step.Name,
				*FString::Join(First.WrapOverruns, TEXT("; ")).Left(1000)), First.WrapOverruns.Num(), 0);
		}
		return Unsettled;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
