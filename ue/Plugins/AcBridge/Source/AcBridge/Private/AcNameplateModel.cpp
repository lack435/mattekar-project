#include "AcNameplateModel.h"

#include "AcSettingsModel.h"
#include "MattekarPlayerSettings.h"

#include "Math/UnrealMathUtility.h"

AcNameplates::EGroup AcNameplates::ClassifyGroup(EAcNameplateRelation Relation, bool bFellow)
{
	if (bFellow)
	{
		return EGroup::Player;
	}
	switch (Relation)
	{
	case EAcNameplateRelation::Hostile: return EGroup::Hostile;
	case EAcNameplateRelation::Player: return EGroup::Player;
	case EAcNameplateRelation::Npc: return EGroup::Npc;
	case EAcNameplateRelation::Unknown:
	default: return EGroup::None;
	}
}

bool AcNameplates::IsWanted(EGroup Group, const FToggles& Toggles, bool bSelected)
{
	if (!Toggles.AnyOn())
	{
		return false;
	}
	if (bSelected)
	{
		return true;
	}
	switch (Group)
	{
	case EGroup::Hostile: return Toggles.bHostiles;
	case EGroup::Player: return Toggles.bPlayers;
	case EGroup::Npc: return Toggles.bNpcs;
	case EGroup::None:
	default: return false;
	}
}

bool AcNameplates::IsHurt(float HealthFraction)
{
	// The fraction is clamped to [0, 1] and a full creature reads exactly 1, so any damage counts.
	return HealthFraction < 1.0f;
}

bool AcNameplates::PassesVisibility(EAcNameplateVisibility Mode, bool bInSight, bool bHealthKnown, float HealthFraction)
{
	const bool bHurt = bHealthKnown && IsHurt(HealthFraction);
	switch (Mode)
	{
	case EAcNameplateVisibility::Always: return true;
	case EAcNameplateVisibility::LineOfSight: return bInSight;
	case EAcNameplateVisibility::WhenHurt: return bHurt;
	case EAcNameplateVisibility::LineOfSightAndHurt:
	default: return bInSight && bHurt;
	}
}

bool AcNameplates::NeedsSight(EAcNameplateVisibility Mode)
{
	return Mode == EAcNameplateVisibility::LineOfSight || Mode == EAcNameplateVisibility::LineOfSightAndHurt;
}

void AcNameplates::FHealthCache::ReportLive(int64 Iid, float Fraction, double Now)
{
	if (Iid == 0)
	{
		return;
	}
	FHealth& Entry = Entries.FindOrAdd(Iid);
	Entry.Fraction = FMath::Clamp(Fraction, 0.0f, 1.0f);
	Entry.bLive = true;
	Entry.LastLiveSeconds = Now;
	LiveThisFrame.Add(Iid);
}

void AcNameplates::FHealthCache::EndFrame(double Now, const TSet<int64>& Present, bool bRosterValid)
{
	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		FHealth& Entry = It.Value();
		if (LiveThisFrame.Contains(It.Key()))
		{
			continue;
		}
		Entry.bLive = false;
		if ((bRosterValid && !Present.Contains(It.Key())) || Now - Entry.LastLiveSeconds > StaleSeconds)
		{
			It.RemoveCurrent();
		}
	}
	LiveThisFrame.Reset();
}

void AcNameplates::FHealthCache::Clear()
{
	Entries.Reset();
	LiveThisFrame.Reset();
}

void AcNameplates::FSight::Observe(bool bClear)
{
	if (!bKnown)
	{
		bKnown = true;
		bInSight = bClear;
		Opposed = 0;
		return;
	}
	if (bClear == bInSight)
	{
		Opposed = 0;
		return;
	}
	if (++Opposed >= FlipAfter)
	{
		bInSight = bClear;
		Opposed = 0;
	}
}

TArray<int32> AcNameplates::PickTraces(const TArray<uint64>& LastTraceFrames, int32 Budget)
{
	TArray<int32> Order;
	Order.Reserve(LastTraceFrames.Num());
	for (int32 Index = 0; Index < LastTraceFrames.Num(); ++Index)
	{
		Order.Add(Index);
	}
	// Stable: equal frames keep the nearest first.
	Order.StableSort([&LastTraceFrames](int32 Left, int32 Right)
	{
		return LastTraceFrames[Left] < LastTraceFrames[Right];
	});
	if (Order.Num() > Budget)
	{
		Order.SetNum(FMath::Max(Budget, 0));
	}
	return Order;
}

float AcNameplates::FadeBandMeters(float MaxDistanceMeters)
{
	return FMath::Min(10.0f, FMath::Max(MaxDistanceMeters, 0.0f) * 0.25f);
}

float AcNameplates::DistanceOpacity(float DistanceMeters, float MaxDistanceMeters)
{
	if (DistanceMeters >= MaxDistanceMeters)
	{
		return 0.0f;
	}
	const float Band = FadeBandMeters(MaxDistanceMeters);
	const float FadeStart = MaxDistanceMeters - Band;
	if (Band <= 0.0f || DistanceMeters <= FadeStart)
	{
		return 1.0f;
	}
	return FMath::Clamp((MaxDistanceMeters - DistanceMeters) / Band, 0.0f, 1.0f);
}

TArray<AcNameplates::FPlacedPlate> AcNameplates::Layout(const TArray<FCandidate>& Candidates,
	float MaxDistanceMeters, int32 MaxPlates)
{
	TArray<FPlacedPlate> Placed;
	int32 Others = 0;
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		const FCandidate& Candidate = Candidates[Index];
		if (Candidate.bSelected)
		{
			Placed.Add({Index, 1.0f});
			continue;
		}
		if (Others >= MaxPlates)
		{
			continue;
		}
		const float Opacity = DistanceOpacity(Candidate.DistanceMeters, MaxDistanceMeters);
		if (Opacity <= 0.0f)
		{
			continue;
		}
		Placed.Add({Index, Opacity});
		++Others;
	}
	return Placed;
}

/** The remembered step of a plate that was dropped: past every real step. */
static constexpr int32 GDeclutterDroppedStep = AcNameplates::FDeclutter::MaxSteps + 1;

/** Whether Box lifted to Step comes within the gap (plus Margin) of Other lifted to OtherStep, on both axes. */
static bool AcDeclutterTouches(const AcNameplates::FPlateBox& Box, int32 Step, const AcNameplates::FPlateBox& Other,
	int32 OtherStep, float Margin)
{
	using AcNameplates::FDeclutter;
	const float Reach = FDeclutter::Gap + Margin;
	const float Top = Box.Top - FDeclutter::LiftFor(Box.Height, Step);
	const float OtherTop = Other.Top - FDeclutter::LiftFor(Other.Height, OtherStep);
	return Box.Left < Other.Left + Other.Width + Reach && Other.Left < Box.Left + Box.Width + Reach &&
		Top < OtherTop + Other.Height + Reach && OtherTop < Top + Box.Height + Reach;
}

TArray<AcNameplates::FDeclutterSlot> AcNameplates::FDeclutter::Place(const TArray<FPlateBox>& Boxes, float ScreenTop)
{
	TArray<FDeclutterSlot> Slots;
	Slots.SetNum(Boxes.Num());
	for (FDeclutterSlot& Slot : Slots)
	{
		Slot.bDropped = true; // until placed
	}

	// The selection first (it keeps its true place and wins), then the rest nearest first.
	TArray<int32> Order;
	Order.Reserve(Boxes.Num());
	for (int32 Index = 0; Index < Boxes.Num(); ++Index)
	{
		if (Boxes[Index].bSelected)
		{
			Order.Add(Index);
		}
	}
	for (int32 Index = 0; Index < Boxes.Num(); ++Index)
	{
		if (!Boxes[Index].bSelected)
		{
			Order.Add(Index);
		}
	}

	TArray<int32> Placed;
	Placed.Reserve(Boxes.Num());
	const auto IsFree = [&Boxes, &Slots, &Placed, ScreenTop](int32 Index, int32 Step, float Margin)
	{
		if (Step > 0 && Boxes[Index].Top - LiftFor(Boxes[Index].Height, Step) < ScreenTop)
		{
			return false; // lifted off the top of the screen
		}
		for (const int32 Other : Placed)
		{
			if (Other != Index && AcDeclutterTouches(Boxes[Index], Step, Boxes[Other], Slots[Other].Step, Margin))
			{
				return false;
			}
		}
		return true;
	};

	// Pass 1: the selection at its place; each other plate at last frame's step while that is free,
	// else the lowest free step (a plate coming back from dropped needs the hysteresis margin).
	for (const int32 Index : Order)
	{
		const FPlateBox& Box = Boxes[Index];
		FDeclutterSlot& Slot = Slots[Index];
		if (Box.bSelected)
		{
			Slot = FDeclutterSlot{};
			Placed.Add(Index);
			continue;
		}
		const int32* Previous = Remembered.Find(Box.Iid);
		const bool bWasShown = Previous && *Previous <= MaxSteps;
		if (bWasShown && IsFree(Index, *Previous, 0.0f))
		{
			Slot = FDeclutterSlot{*Previous, false};
			Placed.Add(Index);
			continue;
		}
		const float Margin = Previous && !bWasShown ? Hysteresis : 0.0f;
		for (int32 Step = 0; Step <= MaxSteps; ++Step)
		{
			if (IsFree(Index, Step, Margin))
			{
				Slot = FDeclutterSlot{Step, false};
				Placed.Add(Index);
				break;
			}
		}
	}

	// Pass 2: a lifted plate settles lower only once that step is clear by the hysteresis margin.
	for (const int32 Index : Order)
	{
		FDeclutterSlot& Slot = Slots[Index];
		if (Slot.bDropped || Slot.Step == 0)
		{
			continue;
		}
		for (int32 Step = 0; Step < Slot.Step; ++Step)
		{
			if (IsFree(Index, Step, Hysteresis))
			{
				Slot.Step = Step;
				break;
			}
		}
	}

	Remembered.Reset();
	for (int32 Index = 0; Index < Boxes.Num(); ++Index)
	{
		if (Boxes[Index].Iid != 0)
		{
			Remembered.Add(Boxes[Index].Iid, Slots[Index].bDropped ? GDeclutterDroppedStep : Slots[Index].Step);
		}
	}
	return Slots;
}

AcNameplates::FPlateShape AcNameplates::ShapePlate(float TextWidth, float TextHeight, bool bHealthKnown, bool bBackground,
	float TextOutline)
{
	// Layout units before UI Scale. The bar is at least BarMinWidth so a short name still shows a readable bar.
	constexpr float PlatePadX = 6.0f;
	constexpr float PlatePadY = 2.0f;
	constexpr float BarHeight = 3.0f;
	constexpr float BarGap = 2.0f;
	constexpr float BarMinWidth = 48.0f;
	constexpr float Keyline = 1.0f;

	FPlateShape Shape;
	Shape.bBackground = bBackground;
	Shape.bBar = bHealthKnown;
	const float BarWidth = FMath::Max(TextWidth, bHealthKnown ? BarMinWidth : 0.0f);
	if (bBackground)
	{
		// #2340's plate: the name and the bar inside its padding, no keyline.
		Shape.Width = BarWidth + PlatePadX * 2.0f;
		Shape.Height = TextHeight + PlatePadY * 2.0f + (bHealthKnown ? BarGap + BarHeight : 0.0f);
		Shape.Text = {(Shape.Width - TextWidth) * 0.5f, PlatePadY, TextWidth, TextHeight};
		if (bHealthKnown)
		{
			Shape.Bar = {PlatePadX, PlatePadY + TextHeight + BarGap, BarWidth, BarHeight};
		}
		return Shape;
	}
	// No plate: the visible content alone. The name's outline draws TextOutline outside its measured extent (Slate
	// measures without it), so the name's visible extent is that much larger on every side; the keyline is the bar's
	// outer edge.
	const float Outline = FMath::Max(TextOutline, 0.0f);
	const float TextOuterWidth = TextWidth + Outline * 2.0f;
	const float TextOuterHeight = TextHeight + Outline * 2.0f;
	const float BarOuterWidth = bHealthKnown ? BarWidth + Keyline * 2.0f : 0.0f;
	Shape.Width = FMath::Max(TextOuterWidth, BarOuterWidth);
	Shape.Height = TextOuterHeight + (bHealthKnown ? BarGap + BarHeight + Keyline * 2.0f : 0.0f);
	Shape.Text = {(Shape.Width - TextWidth) * 0.5f, Outline, TextWidth, TextHeight};
	if (bHealthKnown)
	{
		Shape.Keyline = {(Shape.Width - BarOuterWidth) * 0.5f, TextOuterHeight + BarGap, BarOuterWidth,
			BarHeight + Keyline * 2.0f};
		Shape.Bar = {Shape.Keyline.Left + Keyline, Shape.Keyline.Top + Keyline, BarWidth, BarHeight};
	}
	return Shape;
}

float AcNameplates::EffectIconSize(float Percent)
{
	const float Clamped = FMath::IsFinite(Percent)
		? FMath::Clamp(Percent, FMattekarLocalSettingsValues::MinNameplateEffectIconSize,
			FMattekarLocalSettingsValues::MaxNameplateEffectIconSize)
		: FMattekarLocalSettingsValues::DefaultNameplateEffectIconSize;
	// Whole units, so the icons and the gaps between them land on the same pixels.
	return FMath::RoundToFloat(IconSize * Clamped / 100.0f);
}

void AcNameplates::AddIconRow(FPlateShape& Shape, int32 IconCount, float MoreWidth, float MoreHeight, float Size)
{
	if (IconCount <= 0 || Size <= 0.0f)
	{
		return;
	}
	const bool bMore = MoreWidth > 0.0f;
	const float IconsWidth = static_cast<float>(IconCount) * Size + static_cast<float>(IconCount - 1) * IconGap;
	const float RowWidth = IconsWidth + (bMore ? IconMoreGap + MoreWidth : 0.0f);
	const float RowHeight = FMath::Max(Size, bMore ? MoreHeight : 0.0f);
	const float Width = FMath::Max(Shape.Width, FMath::CeilToFloat(RowWidth));
	const float Shift = FMath::RoundToFloat((Width - Shape.Width) * 0.5f);
	Shape.Width = Width;
	for (FPlateRect* Part : {&Shape.Text, &Shape.Bar, &Shape.Keyline})
	{
		Part->Left += Shift;
	}
	const float Top = Shape.Height + IconRowGap;
	float Left = FMath::RoundToFloat((Width - RowWidth) * 0.5f);
	Shape.Icons.Reset(IconCount);
	for (int32 Index = 0; Index < IconCount; ++Index)
	{
		Shape.Icons.Add({Left, Top + FMath::RoundToFloat((RowHeight - Size) * 0.5f), Size, Size});
		Left += Size + IconGap;
	}
	Shape.bMore = bMore;
	if (bMore)
	{
		Shape.More = {Left - IconGap + IconMoreGap, Top + FMath::RoundToFloat((RowHeight - MoreHeight) * 0.5f), MoreWidth,
			MoreHeight};
	}
	Shape.Height = Top + RowHeight;
}

float AcNameplates::OutlineExtent(int32 OutlineSize, float LayoutScale)
{
	if (OutlineSize <= 0 || LayoutScale <= 0.0f)
	{
		return 0.0f;
	}
	return FMath::RoundToFloat(static_cast<float>(OutlineSize) * LayoutScale) / LayoutScale;
}
