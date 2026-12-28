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

static bool ParseDroolStyle(const FString& Style, EAcCreatureDroolStyle& OutStyle)
{
	if (Style == TEXT("saliva"))
	{
		OutStyle = EAcCreatureDroolStyle::Saliva;
		return true;
	}
	if (Style == TEXT("acid"))
	{
		OutStyle = EAcCreatureDroolStyle::Acid;
		return true;
	}
	if (Style == TEXT("blood"))
	{
		OutStyle = EAcCreatureDroolStyle::Blood;
		return true;
	}
	return false;
}

static bool ReadDroolPoint(const TSharedPtr<FJsonValue>& Value, TConstArrayView<FName> BoneNames, bool bAllowStyle,
	EAcCreatureDroolStyle DefaultStyle, FAcCreaturePilotDroolPoint& OutPoint, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Value || !Value->TryGetObject(Object))
	{
		OutError = TEXT("an fx.json drool point is a bone and a three-number position");
		return false;
	}
	const bool bHasStyle = (*Object)->HasField(TEXT("style"));
	const int32 ExpectedFields = bHasStyle ? 3 : 2;
	if ((bHasStyle && !bAllowStyle) || (*Object)->Values.Num() != ExpectedFields)
	{
		OutError = bAllowStyle
			? TEXT("an fx.json drool point is a bone, a three-number position and an optional style")
			: TEXT("an fx.json drool point is a bone and a three-number position");
		return false;
	}
	if (!ReadAnchor(**Object,BoneNames,TEXT("drool point"),OutPoint.Bone,OutPoint.Position,OutError)) { return false; }
	OutPoint.Style = DefaultStyle;
	if (bHasStyle)
	{
		FString Style;
		if (!(*Object)->TryGetStringField(TEXT("style"),Style) || !ParseDroolStyle(Style,OutPoint.Style))
		{
			OutError = TEXT("an fx.json drool point style must be saliva, acid or blood");
			return false;
		}
	}
	return true;
}

// A number field within [Min, Max] (a JSON number, not a string or a bool).
static bool ReadBoundedNumber(const FJsonObject& Object, const TCHAR* Field, double Min, double Max, double& OutValue)
{
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	return Value && Value->Type == EJson::Number && Value->TryGetNumber(OutValue) && FMath::IsFinite(OutValue) &&
		OutValue >= Min && OutValue <= Max;
}

// An authored #RRGGBB sRGB colour converted to linear, like the creature effect table's tints.
static bool ReadHexColour(const FJsonObject& Object, const TCHAR* Field, FLinearColor& OutColour)
{
	FString Colour;
	if (!Object.TryGetStringField(Field,Colour) || Colour.Len() != 7 || Colour[0] != TCHAR('#'))
	{
		return false;
	}
	for (int32 Index = 1; Index < Colour.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Colour[Index]))
		{
			return false;
		}
	}
	OutColour = FLinearColor::FromSRGBColor(FColor::FromHex(Colour));
	return true;
}

static bool ReadWholeInt(const FJsonObject& Object, const TCHAR* Field, int32 Min, int32 Max, int32& OutValue)
{
	double Value = 0.0;
	if (!ReadBoundedNumber(Object,Field,static_cast<double>(Min),static_cast<double>(Max),Value))
	{
		return false;
	}
	const double Rounded = FMath::RoundToDouble(Value);
	if (FMath::Abs(Value - Rounded) > 1e-6)
	{
		return false;
	}
	OutValue = static_cast<int32>(Rounded);
	return true;
}

static bool ReadNamedAnchor(const FJsonObject& Object, const TCHAR* BoneField, const TCHAR* PositionField,
	TConstArrayView<FName> BoneNames, const TCHAR* What, FName& OutBone, FVector& OutPosition, FString& OutError)
{
	FString Bone;
	const TArray<TSharedPtr<FJsonValue>>* Position = nullptr;
	if (!Object.TryGetStringField(BoneField,Bone) || !Object.TryGetArrayField(PositionField,Position) ||
		Position->Num() != 3)
	{
		OutError = FString::Printf(TEXT("an fx.json %s needs %s and a three-number %s"),What,BoneField,PositionField);
		return false;
	}
	OutBone = FName(*Bone);
	if (!BoneNames.Contains(OutBone))
	{
		OutError = FString::Printf(TEXT("fx.json %s names %s, which the mesh does not have"),What,*Bone);
		return false;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		double Coordinate = 0.0;
		if (!(*Position)[Axis] || !(*Position)[Axis]->TryGetNumber(Coordinate) || !FMath::IsFinite(Coordinate) ||
			FMath::Abs(Coordinate) > 1000.0)
		{
			OutError = FString::Printf(TEXT("fx.json %s positions are finite centimetres within 10 m"),What);
			return false;
		}
		OutPosition[Axis] = Coordinate;
	}
	return true;
}

static bool ReadBindingLink(const TSharedPtr<FJsonValue>& Value, TConstArrayView<FName> BoneNames,
	FAcCreaturePilotBindingLink& OutLink, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Value || !Value->TryGetObject(Object) || (*Object)->Values.Num() != 4)
	{
		OutError = TEXT("an fx.json binding link needs bone_a, position_a, bone_b and position_b");
		return false;
	}
	if (!ReadNamedAnchor(**Object,TEXT("bone_a"),TEXT("position_a"),BoneNames,TEXT("binding link"),
			OutLink.BoneA,OutLink.PositionA,OutError) ||
		!ReadNamedAnchor(**Object,TEXT("bone_b"),TEXT("position_b"),BoneNames,TEXT("binding link"),
			OutLink.BoneB,OutLink.PositionB,OutError))
	{
		return false;
	}
	OutLink.RestLengthCm = FVector::Dist(OutLink.PositionA,OutLink.PositionB);
	return true;
}

static bool ReadDustPoint(const TSharedPtr<FJsonValue>& Value, TConstArrayView<FName> BoneNames,
	FAcCreaturePilotDustPoint& OutPoint, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Value || !Value->TryGetObject(Object) || (*Object)->Values.Num() != 3)
	{
		OutError = TEXT("an fx.json dust point needs bone, position and radius_cm");
		return false;
	}
	if (!ReadAnchor(**Object,BoneNames,TEXT("dust point"),OutPoint.Bone,OutPoint.Position,OutError))
	{
		return false;
	}
	double Radius = 0.0;
	if (!ReadBoundedNumber(**Object,TEXT("radius_cm"),FAcCreaturePilotFx::MinDustRadiusCm,
			FAcCreaturePilotFx::MaxDustRadiusCm,Radius))
	{
		OutError = TEXT("an fx.json dust point radius_cm is 1 to 80");
		return false;
	}
	OutPoint.RadiusCm = static_cast<float>(Radius);
	return true;
}

static bool ReadWaterRim(const TSharedPtr<FJsonValue>& Value, TConstArrayView<FName> BoneNames,
	FAcCreaturePilotWaterRim& OutRim, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Value || !Value->TryGetObject(Object) || (*Object)->Values.Num() != 4)
	{
		OutError = TEXT("each fx.json water_rim needs bone, center, radius_cm and slosh_hz");
		return false;
	}
	if (!ReadNamedAnchor(**Object,TEXT("bone"),TEXT("center"),BoneNames,TEXT("water rim"),
			OutRim.Bone,OutRim.Center,OutError))
	{
		return false;
	}
	double Radius = 0.0;
	if (!ReadBoundedNumber(**Object, TEXT("radius_cm"), FAcCreaturePilotFx::MinWaterRadiusCm,
		FAcCreaturePilotFx::MaxWaterRadiusCm, Radius))
	{
		OutError = TEXT("fx.json water_rim radius_cm must be 1 to 80");
		return false;
	}
	double SloshHz = 0.0;
	if (!ReadBoundedNumber(**Object,TEXT("slosh_hz"),FAcCreaturePilotFx::MinWaterSloshHz,
			FAcCreaturePilotFx::MaxWaterSloshHz,SloshHz))
	{
		OutError = TEXT("fx.json water_rim slosh_hz must be 0.3 to 3.0");
		return false;
	}
	OutRim.RadiusCm = static_cast<float>(Radius);
	OutRim.SloshHz = static_cast<float>(SloshHz);
	return true;
}

static bool ReadBindings(const FJsonObject& Object, TConstArrayView<FName> BoneNames,
	FAcCreaturePilotBindings& OutBindings, FString& OutError)
{
	int32 ExpectedFields = 10;
	OutBindings.Style = EAcCreatureBindingStyle::Stone;
	if (Object.HasField(TEXT("style")))
	{
		FString StyleName;
		if (!Object.TryGetStringField(TEXT("style"),StyleName))
		{
			OutError = TEXT("fx.json bindings style must be stone, magma, crystal or water");
			return false;
		}
		if (StyleName == TEXT("stone"))
		{
			OutBindings.Style = EAcCreatureBindingStyle::Stone;
		}
		else if (StyleName == TEXT("magma"))
		{
			OutBindings.Style = EAcCreatureBindingStyle::Magma;
		}
		else if (StyleName == TEXT("crystal"))
		{
			OutBindings.Style = EAcCreatureBindingStyle::Crystal;
		}
		else if (StyleName == TEXT("water"))
		{
			OutBindings.Style = EAcCreatureBindingStyle::Water;
		}
		else
		{
			OutError = TEXT("fx.json bindings style must be stone, magma, crystal or water");
			return false;
		}
		ExpectedFields += 1;
	}
	const bool bWater = OutBindings.Style == EAcCreatureBindingStyle::Water;
	if (Object.Values.Num() != (bWater ? 4 : ExpectedFields))
	{
		OutError = bWater ? TEXT("water bindings need style, colour, strength and water_rims")
			: TEXT("fx.json bindings needs colour, strength, width_cm, strands, dust_colour, dust_rate, "
				"pebble_colour, pebble_count, links and dust_points (plus optional style)");
		return false;
	}
	double Strength = 0.0;
	double WidthCm = 0.0;
	double DustRate = 0.0;
	int32 Strands = 0;
	int32 PebbleCount = 0;
	if (!ReadHexColour(Object,TEXT("colour"),OutBindings.Colour))
	{
		OutError = TEXT("fx.json bindings colour is #RRGGBB");
		return false;
	}
	if (!ReadBoundedNumber(Object,TEXT("strength"),0.0,FAcCreaturePilotFx::MaxBindingStrength,Strength))
	{
		OutError = TEXT("fx.json bindings strength is 0 to 8");
		return false;
	}
	OutBindings.Strength = static_cast<float>(Strength);
	if (bWater)
	{
		const TArray<TSharedPtr<FJsonValue>>* Rims = nullptr;
		if (!Object.TryGetArrayField(TEXT("water_rims"),Rims) || Rims->IsEmpty() ||
			Rims->Num() > FAcCreaturePilotFx::MaxWaterRims)
		{
			OutError = TEXT("fx.json bindings water_rims must be a list of 1 to 8 water outlets");
			return false;
		}
		OutBindings.WaterRims.Reset(Rims->Num());
		for (const TSharedPtr<FJsonValue>& Entry : *Rims)
		{
			if (!ReadWaterRim(Entry,BoneNames,OutBindings.WaterRims.AddDefaulted_GetRef(),OutError))
			{
				return false;
			}
		}
		return true;
	}
	if (!ReadBoundedNumber(Object,TEXT("width_cm"),FAcCreaturePilotFx::MinBindingWidthCm,
			FAcCreaturePilotFx::MaxBindingWidthCm,WidthCm))
	{
		OutError = TEXT("fx.json bindings width_cm is 0.5 to 20");
		return false;
	}
	if (!ReadWholeInt(Object,TEXT("strands"),1,FAcCreaturePilotFx::MaxBindingStrands,Strands))
	{
		OutError = TEXT("fx.json bindings strands is an integer from 1 to 4");
		return false;
	}
	if (!ReadHexColour(Object,TEXT("dust_colour"),OutBindings.DustColour))
	{
		OutError = TEXT("fx.json bindings dust_colour is #RRGGBB");
		return false;
	}
	if (!ReadBoundedNumber(Object,TEXT("dust_rate"),0.0,FAcCreaturePilotFx::MaxBindingDustRate,DustRate))
	{
		OutError = TEXT("fx.json bindings dust_rate is 0 to 4");
		return false;
	}
	if (!ReadHexColour(Object,TEXT("pebble_colour"),OutBindings.PebbleColour))
	{
		OutError = TEXT("fx.json bindings pebble_colour is #RRGGBB");
		return false;
	}
	if (!ReadWholeInt(Object,TEXT("pebble_count"),0,FAcCreaturePilotFx::MaxBindingPebblesPerLink,PebbleCount))
	{
		OutError = TEXT("fx.json bindings pebble_count is an integer from 0 to 16");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Links = nullptr;
	if (!Object.TryGetArrayField(TEXT("links"),Links) || Links->IsEmpty() ||
		Links->Num() > FAcCreaturePilotFx::MaxBindingLinks)
	{
		OutError = TEXT("fx.json bindings links is a list of 1 to 16 bone pairs");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Link : *Links)
	{
		if (!ReadBindingLink(Link,BoneNames,OutBindings.Links.AddDefaulted_GetRef(),OutError))
		{
			return false;
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* DustPoints = nullptr;
	if (!Object.TryGetArrayField(TEXT("dust_points"),DustPoints) ||
		DustPoints->Num() > FAcCreaturePilotFx::MaxBindingDustPoints)
	{
		OutError = TEXT("fx.json bindings dust_points is a list of at most 16 points");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Point : *DustPoints)
	{
		if (!ReadDustPoint(Point,BoneNames,OutBindings.DustPoints.AddDefaulted_GetRef(),OutError))
		{
			return false;
		}
	}
	OutBindings.WidthCm = static_cast<float>(WidthCm);
	OutBindings.Strands = Strands;
	OutBindings.DustRate = static_cast<float>(DustRate);
	OutBindings.PebbleCount = PebbleCount;
	return true;
}

static bool ReadFlare(const TSharedPtr<FJsonValue>& Value, TConstArrayView<FName> BoneNames, FAcCreaturePilotFlare& OutFlare,
	FString& OutError)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Value || !Value->TryGetObject(Object) || (*Object)->Values.Num() != 5)
	{ OutError = TEXT("an fx.json flare is a bone, a position, a colour, size_cm and strength"); return false; }
	if (!ReadAnchor(**Object,BoneNames,TEXT("flare"),OutFlare.Bone,OutFlare.Position,OutError)) { return false; }
	if (!ReadHexColour(**Object,TEXT("colour"),OutFlare.Colour))
	{ OutError = TEXT("an fx.json flare colour is #RRGGBB"); return false; }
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
	// fx-2 adds marking_glow, fx-3 translucency, fx-4 flares, fx-5 glow_pulse, fx-6 biological surface response,
	// fx-7 floating-construct bindings/dust/pebbles; earlier formats stay valid without them.
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root ||
		!Root->TryGetStringField(TEXT("format"),Format) ||
		(Format != TEXT("mattekar-authored-creature-fx-1") && Format != TEXT("mattekar-authored-creature-fx-2") &&
			Format != TEXT("mattekar-authored-creature-fx-3") && Format != TEXT("mattekar-authored-creature-fx-4") &&
			Format != TEXT("mattekar-authored-creature-fx-5") && Format != TEXT("mattekar-authored-creature-fx-6") &&
			Format != TEXT("mattekar-authored-creature-fx-7")))
	{ OutError = TEXT("fx.json needs format mattekar-authored-creature-fx-1 to -7"); return false; }
	const bool bFx7 = Format == TEXT("mattekar-authored-creature-fx-7");
	const bool bFx6 = bFx7 || Format == TEXT("mattekar-authored-creature-fx-6");
	const bool bFx5 = bFx6 || Format == TEXT("mattekar-authored-creature-fx-5");
	const bool bFx4 = bFx5 || Format == TEXT("mattekar-authored-creature-fx-4");
	const bool bFx3 = bFx4 || Format == TEXT("mattekar-authored-creature-fx-3");
	const bool bFx2 = bFx3 || Format == TEXT("mattekar-authored-creature-fx-2");
	for (const TPair<FString,TSharedPtr<FJsonValue>>& Field : Root->Values)
	{
		if (Field.Key != TEXT("format") && Field.Key != TEXT("fur_sway_cm") && Field.Key != TEXT("drool") &&
			!(bFx2 && Field.Key == TEXT("marking_glow")) && !(bFx3 && Field.Key == TEXT("translucency")) &&
			!(bFx4 && Field.Key == TEXT("flares")) && !(bFx5 && Field.Key == TEXT("glow_pulse")) &&
			!(bFx6 && (Field.Key == TEXT("surface_specular") || Field.Key == TEXT("emissive_tint_cloth") ||
				Field.Key == TEXT("glow_wave_speed") || Field.Key == TEXT("wet_coat") ||
				Field.Key == TEXT("drool_style"))) &&
			!(bFx7 && (Field.Key == TEXT("bindings") || Field.Key == TEXT("magma_flow") ||
				Field.Key == TEXT("crystal_optical") || Field.Key == TEXT("water_optical"))))
		{ OutError = FString::Printf(TEXT("fx.json has an unknown field %s"),*Field.Key); return false; }
	}
	FAcCreaturePilotFx Parsed;
	if (Root->HasField(TEXT("surface_specular")))
	{
		double Specular = 0.0;
		if (!ReadBoundedNumber(*Root,TEXT("surface_specular"),0.0,1.0,Specular))
		{ OutError = TEXT("fx.json surface_specular is 0 to 1"); return false; }
		Parsed.SurfaceSpecular = static_cast<float>(Specular);
	}
	if (Root->HasField(TEXT("emissive_tint_cloth")))
	{
		const TSharedPtr<FJsonValue> Field = Root->TryGetField(TEXT("emissive_tint_cloth"));
		bool bTintCloth = false;
		if (!Field || Field->Type != EJson::Boolean || !Field->TryGetBool(bTintCloth))
		{ OutError = TEXT("fx.json emissive_tint_cloth must be a boolean"); return false; }
		Parsed.bEmissiveTintCloth = bTintCloth;
	}
	if (Root->HasField(TEXT("glow_wave_speed")))
	{
		double WaveSpeed = 0.0;
		if (!ReadBoundedNumber(*Root,TEXT("glow_wave_speed"),0.0,FAcCreaturePilotFx::MaxGlowWaveSpeed,WaveSpeed))
		{ OutError = TEXT("fx.json glow_wave_speed is 0 to 2"); return false; }
		Parsed.GlowWaveSpeed = static_cast<float>(WaveSpeed);
	}
	if (Root->HasField(TEXT("magma_flow")))
	{
		double MagmaFlow = 0.0;
		if (!ReadBoundedNumber(*Root,TEXT("magma_flow"),0.0,FAcCreaturePilotFx::MaxMagmaFlow,MagmaFlow))
		{ OutError = TEXT("fx.json magma_flow is 0 to 2"); return false; }
		Parsed.MagmaFlow = static_cast<float>(MagmaFlow);
	}
	if (Root->HasField(TEXT("crystal_optical")))
	{
		double CrystalOptical = 0.0;
		if (!ReadBoundedNumber(*Root,TEXT("crystal_optical"),0.0,FAcCreaturePilotFx::MaxCrystalOptical,CrystalOptical))
		{ OutError = TEXT("fx.json crystal_optical is 0 to 2"); return false; }
		Parsed.CrystalOptical = static_cast<float>(CrystalOptical);
	}
	if (Root->HasField(TEXT("water_optical")))
	{
		double WaterOptical = 0.0;
		if (!ReadBoundedNumber(*Root,TEXT("water_optical"),0.0,FAcCreaturePilotFx::MaxWaterOptical,WaterOptical))
		{ OutError = TEXT("fx.json water_optical is 0 to 2"); return false; }
		Parsed.WaterOptical = static_cast<float>(WaterOptical);
	}
	if (Root->HasField(TEXT("drool_style")))
	{
		FString Style;
		if (!Root->TryGetStringField(TEXT("drool_style"),Style) || !ParseDroolStyle(Style,Parsed.DroolStyle))
		{ OutError = TEXT("fx.json drool_style must be saliva, acid or blood"); return false; }
	}
	if (Root->HasField(TEXT("wet_coat")))
	{
		const TSharedPtr<FJsonObject>* Wet = nullptr;
		double Strength = 0.0;
		double FlowSpeed = 0.0;
		double Darkening = 0.0;
		if (!Root->TryGetObjectField(TEXT("wet_coat"),Wet) || (*Wet)->Values.Num() != 3 ||
			!ReadBoundedNumber(**Wet,TEXT("strength"),0.0,1.0,Strength) ||
			!ReadBoundedNumber(**Wet,TEXT("flow_speed"),0.0,FAcCreaturePilotFx::MaxWetFlowSpeed,FlowSpeed) ||
			!ReadBoundedNumber(**Wet,TEXT("darkening"),0.0,FAcCreaturePilotFx::MaxWetDarkening,Darkening))
		{ OutError = TEXT("fx.json wet_coat needs strength 0 to 1, flow_speed 0 to 2 and darkening 0 to 0.6"); return false; }
		Parsed.WetStrength = static_cast<float>(Strength);
		Parsed.WetFlowSpeed = static_cast<float>(FlowSpeed);
		Parsed.WetDarkening = static_cast<float>(Darkening);
	}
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
			if (!ReadDroolPoint(Point,BoneNames,bFx6,Parsed.DroolStyle,Parsed.Drool.AddDefaulted_GetRef(),OutError)) { return false; }
		}
	}
	if (Root->HasField(TEXT("bindings")))
	{
		const TSharedPtr<FJsonObject>* BindingsObject = nullptr;
		if (!Root->TryGetObjectField(TEXT("bindings"),BindingsObject))
		{ OutError = TEXT("fx.json bindings must be an object"); return false; }
		FAcCreaturePilotBindings Bindings;
		if (!ReadBindings(**BindingsObject,BoneNames,Bindings,OutError)) { return false; }
		Parsed.Bindings = MoveTemp(Bindings);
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
