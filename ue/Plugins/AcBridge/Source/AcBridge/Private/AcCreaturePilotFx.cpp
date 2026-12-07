#include "AcCreaturePilotFx.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// A drool point's or flare's bone and bind-space position (cm), from Object's "bone" and "position".
static bool ReadAnchor(const FJsonObject& Object, TConstArrayView<FName> BoneNames, const TCHAR* What, FName& OutBone,
	FVector& OutPosition, FString& OutError)
{
	FString Bone;
	const TArray<TSharedPtr<FJsonValue>>* Position = nullptr;
	if (!Object.TryGetStringField(TEXT("bone"),Bone) || !Object.TryGetArrayField(TEXT("position"),Position) ||
		Position->Num() != 3)
	{ OutError = FString::Printf(TEXT("an fx.json %s needs a bone and a three-number position"),What); return false; }
	OutBone = FName(*Bone);
	if (!BoneNames.Contains(OutBone))
	{ OutError = FString::Printf(TEXT("fx.json %s names %s, which the mesh does not have"),What,*Bone); return false; }
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		double Coordinate = 0;
		if (!(*Position)[Axis] || !(*Position)[Axis]->TryGetNumber(Coordinate) || !FMath::IsFinite(Coordinate) ||
			FMath::Abs(Coordinate) > 1000)
		{ OutError = FString::Printf(TEXT("fx.json %s positions are finite centimetres within 10 m"),What); return false; }
		OutPosition[Axis] = Coordinate;
	}
	return true;
}

static bool ReadDroolPoint(const TSharedPtr<FJsonValue>& Value, TConstArrayView<FName> BoneNames,
	FAcCreaturePilotDroolPoint& OutPoint, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Value || !Value->TryGetObject(Object) || (*Object)->Values.Num() != 2)
	{ OutError = TEXT("an fx.json drool point is a bone and a three-number position"); return false; }
	return ReadAnchor(**Object,BoneNames,TEXT("drool point"),OutPoint.Bone,OutPoint.Position,OutError);
}

// A number field within [Min, Max] (a JSON number, not a string or a bool).
static bool ReadBoundedNumber(const FJsonObject& Object, const TCHAR* Field, double Min, double Max, double& OutValue)
{
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	return Value && Value->Type == EJson::Number && Value->TryGetNumber(OutValue) && FMath::IsFinite(OutValue) &&
		OutValue >= Min && OutValue <= Max;
}

static bool ReadFlare(const TSharedPtr<FJsonValue>& Value, TConstArrayView<FName> BoneNames, FAcCreaturePilotFlare& OutFlare,
	FString& OutError)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	FString Colour;
	if (!Value || !Value->TryGetObject(Object) || (*Object)->Values.Num() != 5 ||
		!(*Object)->TryGetStringField(TEXT("colour"),Colour))
	{ OutError = TEXT("an fx.json flare is a bone, a position, a colour, size_cm and strength"); return false; }
	if (!ReadAnchor(**Object,BoneNames,TEXT("flare"),OutFlare.Bone,OutFlare.Position,OutError)) { return false; }
	// Authored as sRGB, like the creature effect table's tints.
	bool bHex = Colour.Len() == 7 && Colour[0] == TCHAR('#');
	for (int32 Index = 1; bHex && Index < Colour.Len(); ++Index) { bHex = FChar::IsHexDigit(Colour[Index]); }
	if (!bHex) { OutError = TEXT("an fx.json flare colour is #RRGGBB"); return false; }
	OutFlare.Colour = FLinearColor::FromSRGBColor(FColor::FromHex(Colour));
	double Size = 0;
	double Strength = 0;
	if (!ReadBoundedNumber(**Object,TEXT("size_cm"),FAcCreaturePilotFx::MinFlareSizeCm,FAcCreaturePilotFx::MaxFlareSizeCm,Size))
	{ OutError = TEXT("an fx.json flare's size_cm is 2 to 300"); return false; }
	if (!ReadBoundedNumber(**Object,TEXT("strength"),0.0,FAcCreaturePilotFx::MaxFlareStrength,Strength))
	{ OutError = TEXT("an fx.json flare's strength is 0 to 8"); return false; }
	OutFlare.SizeCm = static_cast<float>(Size);
	OutFlare.Strength = static_cast<float>(Strength);
	return true;
}

bool AcReadCreaturePilotFx(const FString& Json, TConstArrayView<FName> BoneNames, FAcCreaturePilotFx& OutFx, FString& OutError)
{
	TSharedPtr<FJsonObject> Root;
	FString Format;
	// fx-2 adds marking_glow, fx-3 translucency, fx-4 flares, fx-5 glow_pulse; the earlier formats stay valid without them.
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root ||
		!Root->TryGetStringField(TEXT("format"),Format) ||
		(Format != TEXT("mattekar-authored-creature-fx-1") && Format != TEXT("mattekar-authored-creature-fx-2") &&
			Format != TEXT("mattekar-authored-creature-fx-3") && Format != TEXT("mattekar-authored-creature-fx-4") &&
			Format != TEXT("mattekar-authored-creature-fx-5")))
	{ OutError = TEXT("fx.json needs format mattekar-authored-creature-fx-1 to -5"); return false; }
	const bool bFx5 = Format == TEXT("mattekar-authored-creature-fx-5");
	const bool bFx4 = bFx5 || Format == TEXT("mattekar-authored-creature-fx-4");
	const bool bFx3 = bFx4 || Format == TEXT("mattekar-authored-creature-fx-3");
	const bool bFx2 = bFx3 || Format == TEXT("mattekar-authored-creature-fx-2");
	for (const TPair<FString,TSharedPtr<FJsonValue>>& Field : Root->Values)
	{
		if (Field.Key != TEXT("format") && Field.Key != TEXT("fur_sway_cm") && Field.Key != TEXT("drool") &&
			!(bFx2 && Field.Key == TEXT("marking_glow")) && !(bFx3 && Field.Key == TEXT("translucency")) &&
			!(bFx4 && Field.Key == TEXT("flares")) && !(bFx5 && Field.Key == TEXT("glow_pulse")))
		{ OutError = FString::Printf(TEXT("fx.json has an unknown field %s"),*Field.Key); return false; }
	}
	FAcCreaturePilotFx Parsed;
	if (Root->HasField(TEXT("glow_pulse")))
	{
		const TSharedPtr<FJsonObject>* Pulse = nullptr;
		double Period = 0;
		double Depth = 0;
		if (!Root->TryGetObjectField(TEXT("glow_pulse"),Pulse) || (*Pulse)->Values.Num() != 2 ||
			!ReadBoundedNumber(**Pulse,TEXT("period_s"),FAcCreaturePilotFx::MinGlowPulsePeriod,
				FAcCreaturePilotFx::MaxGlowPulsePeriod,Period) ||
			!ReadBoundedNumber(**Pulse,TEXT("depth"),0.0,1.0,Depth))
		{ OutError = TEXT("fx.json glow_pulse is period_s 1 to 60 and depth 0 to 1"); return false; }
		Parsed.GlowPulsePeriod = static_cast<float>(Period);
		Parsed.GlowPulseDepth = static_cast<float>(Depth);
	}
	if (Root->HasField(TEXT("flares")))
	{
		const TArray<TSharedPtr<FJsonValue>>* Flares = nullptr;
		if (!Root->TryGetArrayField(TEXT("flares"),Flares) || Flares->Num() > FAcCreaturePilotFx::MaxFlares)
		{ OutError = TEXT("fx.json flares is a list of at most 4"); return false; }
		for (const TSharedPtr<FJsonValue>& Flare : *Flares)
		{
			if (!ReadFlare(Flare,BoneNames,Parsed.Flares.AddDefaulted_GetRef(),OutError)) { return false; }
		}
	}
	if (Root->HasField(TEXT("translucency")))
	{
		const TSharedPtr<FJsonValue> Field = Root->TryGetField(TEXT("translucency"));
		double Translucency = 0;
		if (!Field || Field->Type != EJson::Number || !Field->TryGetNumber(Translucency) || !FMath::IsFinite(Translucency) ||
			Translucency < 0 || Translucency > FAcCreaturePilotFx::MaxTranslucency)
		{ OutError = TEXT("fx.json translucency is 0 to 0.95"); return false; }
		Parsed.Translucency = static_cast<float>(Translucency);
	}
	if (Root->HasField(TEXT("marking_glow")))
	{
		const TSharedPtr<FJsonValue> Field = Root->TryGetField(TEXT("marking_glow"));
		double Glow = 0;
		if (!Field || Field->Type != EJson::Number || !Field->TryGetNumber(Glow) || !FMath::IsFinite(Glow) || Glow < 0 ||
			Glow > FAcCreaturePilotFx::MaxMarkingGlow)
		{ OutError = TEXT("fx.json marking_glow is 0 to 8"); return false; }
		Parsed.MarkingGlow = static_cast<float>(Glow);
	}
	if (Root->HasField(TEXT("fur_sway_cm")))
	{
		double Sway = 0;
		if (!Root->TryGetNumberField(TEXT("fur_sway_cm"),Sway) || !FMath::IsFinite(Sway) || Sway < 0 ||
			Sway > FAcCreaturePilotFx::MaxFurSwayCm)
		{ OutError = TEXT("fx.json fur_sway_cm is 0 to 10 cm"); return false; }
		Parsed.FurSwayCm = static_cast<float>(Sway);
	}
	if (Root->HasField(TEXT("drool")))
	{
		const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
		if (!Root->TryGetArrayField(TEXT("drool"),Points) || Points->Num() > FAcCreaturePilotFx::MaxDroolPoints)
		{ OutError = TEXT("fx.json drool is a list of at most 8 points"); return false; }
		for (const TSharedPtr<FJsonValue>& Point : *Points)
		{
			if (!ReadDroolPoint(Point,BoneNames,Parsed.Drool.AddDefaulted_GetRef(),OutError)) { return false; }
		}
	}
	OutFx = MoveTemp(Parsed);
	return true;
}

bool AcLoadCreaturePilotFx(const FString& Directory, TConstArrayView<FName> BoneNames, TOptional<FAcCreaturePilotFx>& OutFx,
	FString& OutError)
{
	OutFx.Reset();
	const FString Path = FPaths::Combine(Directory,TEXT("fx.json"));
	if (!FPaths::FileExists(Path)) { return true; }
	FString Json;
	FAcCreaturePilotFx Fx;
	if (!FFileHelper::LoadFileToString(Json,*Path) || !AcReadCreaturePilotFx(Json,BoneNames,Fx,OutError))
	{ OutError = FString::Printf(TEXT("authored fx.json rejected: %s"),*OutError); return false; }
	OutFx = MoveTemp(Fx);
	return true;
}
