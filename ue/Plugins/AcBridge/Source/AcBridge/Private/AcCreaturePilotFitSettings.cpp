#include "AcCreaturePilotFitSettings.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

bool AcReadCreaturePilotFitSettings(const FString& Json, FAcCreaturePilotFitSettings& Out, FString& Error)
{
	Out = {};
	Error = TEXT("invalid authored fit payload");
	TSharedPtr<FJsonObject> Root;
	if (Json.Len() > 64 * 1024 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
	{ return false; }
	FString Format;
	// fit-2 dropped fit-1's right-hand carry (roll, tilt, lift, outward): the arm no longer depends
	// on what the hand holds, and a held item's placement is corrected in grips.json. fit-3 adds the
	// hand pull-in; fit-2 keeps the default. fit-4 adds the per-side wrist limits; older formats keep theirs.
	if (!Root->TryGetStringField(TEXT("format"), Format)) { return false; }
	const bool bFit4 = Format == TEXT("mattekar-authored-creature-fit-4");
	const bool bFit3 = bFit4 || Format == TEXT("mattekar-authored-creature-fit-3");
	if ((!bFit3 && Format != TEXT("mattekar-authored-creature-fit-2")) || Root->Values.Num() != (bFit4 ? 9 : bFit3 ? 7 : 6))
	{ return false; }
	const auto Number = [&Root](const TCHAR* Name, double Limit, double& Value)
	{
		const TSharedPtr<FJsonValue> Field = Root->TryGetField(Name);
		return Field && Field->Type == EJson::Number && Field->TryGetNumber(Value) &&
			FMath::IsFinite(Value) && FMath::Abs(Value) <= Limit;
	};
	const auto Offset = [&Root](const TCHAR* Name, FVector& Value)
	{
		const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
		if (!Root->TryGetArrayField(Name, Row) || Row->Num() != 3) { return false; }
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			double Coordinate = 0;
			const auto& Field = (*Row)[Axis];
			if (!Field || Field->Type != EJson::Number || !Field->TryGetNumber(Coordinate) ||
				!FMath::IsFinite(Coordinate) || FMath::Abs(Coordinate) > 50) { return false; }
			Value[Axis] = Coordinate;
		}
		return true;
	};
	FAcCreaturePilotFitSettings Parsed;
	if (!Number(TEXT("left_tilt_degrees"), 180, Parsed.LeftTiltDegrees) ||
		!Number(TEXT("left_elbow_degrees"), 180, Parsed.ElbowSwivelDegrees[0]) ||
		!Number(TEXT("right_elbow_degrees"), 180, Parsed.ElbowSwivelDegrees[1]) ||
		!Offset(TEXT("left_hand_offset"), Parsed.HandOffset[0]) ||
		!Offset(TEXT("right_hand_offset"), Parsed.HandOffset[1])) { return false; }
	if (bFit3 && (!Number(TEXT("hand_pull_in"), 0.3, Parsed.HandPullIn) || Parsed.HandPullIn < 0)) { return false; }
	if (bFit4 && (!Number(TEXT("left_wrist_limit_degrees"), 180, Parsed.WristLimitDegrees[0]) ||
		!Number(TEXT("right_wrist_limit_degrees"), 180, Parsed.WristLimitDegrees[1]) ||
		Parsed.WristLimitDegrees[0] <= 0 || Parsed.WristLimitDegrees[1] <= 0)) { return false; }
	Out = Parsed;
	Error.Reset();
	return true;
}

bool AcLoadCreaturePilotFitSettings(const FString& Directory, FAcCreaturePilotFitSettings& Out, FString& Error)
{
	Out = {};
	Error.Reset();
	const FString Path = FPaths::Combine(Directory, TEXT("fit.json"));
	if (!FPaths::FileExists(Path)) { return true; }
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *Path) || !AcReadCreaturePilotFitSettings(Json, Out, Error))
	{ Error = TEXT("authored fit.json rejected"); return false; }
	return true;
}
