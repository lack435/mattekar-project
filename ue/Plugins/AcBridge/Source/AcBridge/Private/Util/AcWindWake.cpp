#include "Util/AcWindWake.h"

#include "Materials/MaterialParameterCollectionInstance.h"
#include "Math/Box2D.h"

// Each slot's three vectors in MPC_AcWeather: its start, its end and its shape.
static constexpr int32 AcWakeStart = 0;
static constexpr int32 AcWakeEnd = 1;
static constexpr int32 AcWakeShape = 2;

static const FName& AcWakeName(int32 Vector, int32 Index)
{
	// Several readers ask for them every frame: build them once.
	static const TArray<FName> Names = []
	{
		TArray<FName> Built;
		for (const TCHAR* Stem : {TEXT("WindWake"), TEXT("WindWakeEnd"), TEXT("WindWakeShape")})
		{
			for (int32 Slot = 0; Slot < AcWindWake::MaxSlots; ++Slot)
			{
				Built.Add(FName(*FString::Printf(TEXT("%s%d"), Stem, Slot)));
			}
		}
		return Built;
	}();
	return Names[Vector * AcWindWake::MaxSlots + Index];
}

void AcWindWake::UpdateBounds(FState& State)
{
	FBox2D Reach(ForceInit);
	for (const FSlot& Slot : State.Slots)
	{
		const FVector2D Extent(Slot.ReachCm, Slot.ReachCm);
		Reach += FBox2D(FVector2D(Slot.Start.X, Slot.Start.Y) - Extent, FVector2D(Slot.Start.X, Slot.Start.Y) + Extent);
		Reach += FBox2D(FVector2D(Slot.End.X, Slot.End.Y) - Extent, FVector2D(Slot.End.X, Slot.End.Y) + Extent);
	}
	State.BoundsCenter = Reach.bIsValid ? Reach.GetCenter() : FVector2D::ZeroVector;
	State.BoundsRadius = Reach.bIsValid ? static_cast<float>(Reach.GetExtent().Size()) : 0.0f;
}

void AcWindWake::Read(const UMaterialParameterCollectionInstance& Weather, FState& OutState)
{
	OutState.Slots.Reset();
	FLinearColor Bounds = FLinearColor::Transparent;
	Weather.GetVectorParameterValue(TEXT("WindWakeBounds"), Bounds);
	OutState.BoundsCenter = FVector2D(Bounds.R, Bounds.G);
	OutState.BoundsRadius = Bounds.A > 0.0f ? Bounds.B : 0.0f;
	if (OutState.BoundsRadius <= 0.0f)
	{
		return;
	}
	for (int32 Index = 0; Index < MaxSlots; ++Index)
	{
		FLinearColor Start = FLinearColor::Transparent;
		FLinearColor End = FLinearColor::Transparent;
		FLinearColor Shape = FLinearColor::Transparent;
		Weather.GetVectorParameterValue(AcWakeName(AcWakeShape, Index), Shape);
		if (!(Shape.R > 0.0f))
		{
			continue;
		}
		Weather.GetVectorParameterValue(AcWakeName(AcWakeStart, Index), Start);
		Weather.GetVectorParameterValue(AcWakeName(AcWakeEnd, Index), End);
		FSlot& Slot = OutState.Slots.AddDefaulted_GetRef();
		Slot.Start = FVector(Start.R, Start.G, Start.B);
		Slot.StartAge = Start.A;
		Slot.End = FVector(End.R, End.G, End.B);
		Slot.EndAge = End.A;
		Slot.Strength = Shape.R;
		Slot.ReachCm = Shape.G;
		Slot.Spread = Shape.B;
	}
	if (OutState.Slots.IsEmpty())
	{
		OutState.BoundsRadius = 0.0f;
	}
}

void AcWindWake::Write(UMaterialParameterCollectionInstance& Weather, const FState& State)
{
	for (int32 Index = 0; Index < MaxSlots; ++Index)
	{
		FLinearColor Start = FLinearColor::Transparent;
		FLinearColor End = FLinearColor::Transparent;
		FLinearColor Shape = FLinearColor::Transparent;
		if (State.Slots.IsValidIndex(Index))
		{
			const FSlot& Slot = State.Slots[Index];
			Start = FLinearColor(Slot.Start.X, Slot.Start.Y, Slot.Start.Z, Slot.StartAge);
			End = FLinearColor(Slot.End.X, Slot.End.Y, Slot.End.Z, Slot.EndAge);
			Shape = FLinearColor(Slot.Strength, Slot.ReachCm, Slot.Spread, 0.0f);
		}
		Weather.SetVectorParameterValue(AcWakeName(AcWakeStart, Index), Start);
		Weather.SetVectorParameterValue(AcWakeName(AcWakeEnd, Index), End);
		Weather.SetVectorParameterValue(AcWakeName(AcWakeShape, Index), Shape);
	}
	const bool bLive = State.BoundsRadius > 0.0f && !State.Slots.IsEmpty();
	Weather.SetVectorParameterValue(TEXT("WindWakeBounds"), bLive
		? FLinearColor(State.BoundsCenter.X, State.BoundsCenter.Y, State.BoundsRadius, 1.0f) : FLinearColor::Transparent);
}
