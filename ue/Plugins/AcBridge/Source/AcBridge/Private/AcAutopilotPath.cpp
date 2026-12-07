#include "AcAutopilotPath.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Math/UnrealMathUtility.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

static const TCHAR* const AutopilotKnownKeys[] = {TEXT("version"), TEXT("gait"), TEXT("arrive_cm"), TEXT("anchor"),
	TEXT("waypoints")};
// Far enough that a typo'd point (a missing digit, metres for cm) is caught before the character runs off.
static constexpr double AutopilotMaxSegmentCm = 50000.0;

static bool AutopilotReadVector(const FJsonObject& Object, const TCHAR* Field, const FString& Context,
	FVector& OutValue, FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Object.TryGetArrayField(Field, Items) || !Items || Items->Num() != 3)
	{
		OutError = FString::Printf(TEXT("%s%s must be an array of 3 numbers"), *Context, Field);
		return false;
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const TSharedPtr<FJsonValue>& Item = (*Items)[Index];
		if (!Item.IsValid() || Item->Type != EJson::Number || !FMath::IsFinite(Item->AsNumber()))
		{
			OutError = FString::Printf(TEXT("%s%s[%d] is not a finite number"), *Context, Field, Index);
			return false;
		}
		OutValue[Index] = Item->AsNumber();
	}
	return true;
}

bool FAcAutopilotPath::Parse(const FString& Json, FAcAutopilotPath& OutPath, FString& OutError)
{
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("not a JSON object: %s"), *Reader->GetErrorMessage());
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Root->Values)
	{
		bool bKnown = false;
		for (const TCHAR* Key : AutopilotKnownKeys)
		{
			bKnown |= Pair.Key == Key;
		}
		if (!bKnown)
		{
			OutError = FString::Printf(TEXT("unknown key %s"), *Pair.Key);
			return false;
		}
	}
	double FileVersion = 0.0;
	if (!Root->TryGetNumberField(TEXT("version"), FileVersion))
	{
		OutError = TEXT("version is required");
		return false;
	}
	if (FileVersion != static_cast<double>(FAcAutopilotPath::Version))
	{
		OutError = FString::Printf(TEXT("unsupported version %g (expected 1)"), FileVersion);
		return false;
	}

	FAcAutopilotPath Path;
	FString GaitText;
	if (Root->TryGetStringField(TEXT("gait"), GaitText))
	{
		if (GaitText == TEXT("run"))
		{
			Path.Gait = EAcAutopilotGait::Run;
		}
		else if (GaitText == TEXT("walk"))
		{
			Path.Gait = EAcAutopilotGait::Walk;
		}
		else
		{
			OutError = FString::Printf(TEXT("gait must be run or walk, not %s"), *GaitText);
			return false;
		}
	}
	if (Root->HasField(TEXT("arrive_cm")))
	{
		if (!Root->TryGetNumberField(TEXT("arrive_cm"), Path.ArriveCm) || !FMath::IsFinite(Path.ArriveCm) ||
			Path.ArriveCm < 10.0 || Path.ArriveCm > 1000.0)
		{
			OutError = TEXT("arrive_cm must be a number from 10 to 1000");
			return false;
		}
	}
	const TSharedPtr<FJsonObject>* Anchor = nullptr;
	if (Root->TryGetObjectField(TEXT("anchor"), Anchor) && Anchor && Anchor->IsValid())
	{
		FString KindText;
		(*Anchor)->TryGetStringField(TEXT("kind"), KindText);
		if (KindText == TEXT("world"))
		{
			Path.AnchorKind = EAcAutopilotAnchorKind::World;
		}
		else if (KindText == TEXT("player"))
		{
			Path.AnchorKind = EAcAutopilotAnchorKind::Player;
		}
		else
		{
			OutError = FString::Printf(TEXT("anchor.kind must be world or player, not '%s'"), *KindText);
			return false;
		}
	}
	else if (Root->HasField(TEXT("anchor")))
	{
		OutError = TEXT("anchor must be an object");
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* Waypoints = nullptr;
	if (!Root->TryGetArrayField(TEXT("waypoints"), Waypoints) || !Waypoints || Waypoints->IsEmpty())
	{
		OutError = TEXT("waypoints must be a non-empty array");
		return false;
	}
	const TCHAR* Field = Path.AnchorKind == EAcAutopilotAnchorKind::World ? TEXT("absolute_cm") : TEXT("offset_cm");
	for (int32 Index = 0; Index < Waypoints->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Waypoint = nullptr;
		const FString Context = FString::Printf(TEXT("waypoints[%d]."), Index);
		if (!(*Waypoints)[Index].IsValid() || !(*Waypoints)[Index]->TryGetObject(Waypoint) || !Waypoint)
		{
			OutError = FString::Printf(TEXT("waypoints[%d] must be an object"), Index);
			return false;
		}
		FVector Point{FVector::ZeroVector};
		if (!AutopilotReadVector(**Waypoint, Field, Context, Point, OutError))
		{
			return false;
		}
		if (!Path.Waypoints.IsEmpty() && FVector::Dist2D(Path.Waypoints.Last(), Point) > AutopilotMaxSegmentCm)
		{
			OutError = FString::Printf(TEXT("waypoints[%d] is over %.0f m from the one before"), Index,
				AutopilotMaxSegmentCm / 100.0);
			return false;
		}
		Path.Waypoints.Add(Point);
	}
	OutPath = MoveTemp(Path);
	return true;
}

FString FAcAutopilotPath::ToJson(const TArray<FVector>& AbsoluteWaypointsCm, EAcAutopilotGait Gait)
{
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("version"), FAcAutopilotPath::Version);
	Writer->WriteValue(TEXT("gait"), Gait == EAcAutopilotGait::Walk ? TEXT("walk") : TEXT("run"));
	Writer->WriteObjectStart(TEXT("anchor"));
	Writer->WriteValue(TEXT("kind"), TEXT("world"));
	Writer->WriteObjectEnd();
	Writer->WriteArrayStart(TEXT("waypoints"));
	for (const FVector& Point : AbsoluteWaypointsCm)
	{
		Writer->WriteObjectStart();
		Writer->WriteArrayStart(TEXT("absolute_cm"));
		Writer->WriteValue(FMath::RoundToDouble(Point.X));
		Writer->WriteValue(FMath::RoundToDouble(Point.Y));
		Writer->WriteValue(FMath::RoundToDouble(Point.Z));
		Writer->WriteArrayEnd();
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectEnd();
	Writer->Close();
	return Out;
}

TArray<FVector> FAcAutopilotPath::Resolve(const FTransform& PlayerFrameAbsolute) const
{
	if (AnchorKind == EAcAutopilotAnchorKind::World)
	{
		return Waypoints;
	}
	TArray<FVector> Points;
	Points.Reserve(Waypoints.Num());
	for (const FVector& Offset : Waypoints)
	{
		Points.Add(PlayerFrameAbsolute.TransformPosition(Offset));
	}
	return Points;
}

float AcAutopilotHeadingForDirection(const FVector& Direction)
{
	// The bridge heading is the player's UE yaw (AcPresentationFrameDomain: both are -2 atan2(qz, qw)),
	// and the character faces that yaw - 90 (the follow camera's CamYawOffsetDeg), so travel along
	// UE yaw Y needs heading Y + 90.
	const double YawDeg = FMath::RadiansToDegrees(FMath::Atan2(Direction.Y, Direction.X));
	double Heading = FMath::Fmod(YawDeg + 90.0, 360.0);
	if (Heading < 0.0)
	{
		Heading += 360.0;
	}
	return static_cast<float>(Heading);
}

FAcAutopilotStep AcAutopilotSteer(const FVector& Start, const TArray<FVector>& Points, int32 WaypointIndex,
	const FVector& PlayerAbsoluteCm, double ArriveCm)
{
	FAcAutopilotStep Step;
	int32 Index = FMath::Clamp(WaypointIndex, 0, Points.Num());
	const auto SegmentStart = [&](int32 Segment) { return Segment == 0 ? Start : Points[Segment - 1]; };
	while (Index < Points.Num())
	{
		const FVector ToPoint = (Points[Index] - PlayerAbsoluteCm) * FVector(1.0, 1.0, 0.0);
		const FVector Segment = (Points[Index] - SegmentStart(Index)) * FVector(1.0, 1.0, 0.0);
		const bool bClose = ToPoint.Size() <= ArriveCm;
		// Past the waypoint along its segment: the character went by it, so do not circle back.
		const bool bPast = Segment.SizeSquared() > 1.0 && FVector::DotProduct(ToPoint, Segment) <= 0.0;
		if (!bClose && !bPast)
		{
			break;
		}
		++Index;
	}
	Step.WaypointIndex = Index;
	Step.bArrived = Index >= Points.Num();

	double Total = 0.0;
	double Walked = 0.0;
	for (int32 Segment = 0; Segment < Points.Num(); ++Segment)
	{
		const double Length = FVector::Dist2D(SegmentStart(Segment), Points[Segment]);
		Total += Length;
		if (Segment < Index)
		{
			Walked += Length;
		}
		else if (Segment == Index)
		{
			Walked += FMath::Max(0.0, Length - FVector::Dist2D(PlayerAbsoluteCm, Points[Segment]));
		}
	}
	Step.Progress = Step.bArrived ? 1.0 : (Total > 0.0 ? FMath::Clamp(Walked / Total, 0.0, 1.0) : 0.0);
	if (!Step.bArrived)
	{
		const FVector ToPoint = Points[Index] - PlayerAbsoluteCm;
		Step.RemainingCm = ToPoint.Size2D();
		Step.HeadingDeg = AcAutopilotHeadingForDirection(ToPoint);
	}
	return Step;
}

bool AcAutopilotShouldRecord(const TArray<FVector>& Recorded, const FVector& PlayerAbsoluteCm, double SpacingCm)
{
	return Recorded.IsEmpty() || FVector::Dist2D(Recorded.Last(), PlayerAbsoluteCm) >= SpacingCm;
}
