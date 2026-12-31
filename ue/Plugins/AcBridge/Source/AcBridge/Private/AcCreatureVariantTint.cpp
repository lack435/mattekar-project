#include "AcCreatureVariantTint.h"
#include "AcCreaturePilotMaterial.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "ac_bridge_protocol.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

static const TCHAR* const PaletteFormat = TEXT("mattekar-authored-creature-palette-2");
static const TCHAR* const PaletteFormatMarks = TEXT("mattekar-authored-creature-palette-3");
static const TCHAR* const PaletteFormatMarkShifts = TEXT("mattekar-authored-creature-palette-4");
static const TCHAR* const PaletteFormatEyes = TEXT("mattekar-authored-creature-palette-5");
// A mark shift's bounds: a Local part index, and centimetres either way.
static constexpr int32 PaletteMarkShiftPartLimit = 255;
static constexpr double PaletteMarkShiftLimit = 50.0;
static const TCHAR* const PaletteRegions[FAcCreaturePilotPalette::RegionCount] =
	{TEXT("skin"),TEXT("cloth"),TEXT("metal"),TEXT("leather")};

const TCHAR* AcCreaturePilotTintRegionName(int32 Region)
{
	return PaletteRegions[FMath::Clamp(Region,0,FAcCreaturePilotPalette::RegionCount - 1)];
}

static bool ReadColor(const FJsonObject& Object, const TCHAR* Field, FLinearColor& OutColor)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object.TryGetArrayField(Field,Values) || Values->Num() != 3) { return false; }
	float* Channels[] = {&OutColor.R,&OutColor.G,&OutColor.B};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		double Value = 0;
		if (!(*Values)[Index] || !(*Values)[Index]->TryGetNumber(Value) || !FMath::IsFinite(Value) || Value <= 0 || Value > 1)
		{ return false; }
		*Channels[Index] = static_cast<float>(Value);
	}
	OutColor.A = 1.0f;
	return true;
}

static bool ReadRanges(const TArray<TSharedPtr<FJsonValue>>& Values, TArray<TRange<int32>>& OutRanges, FString& OutError)
{
	for (const TSharedPtr<FJsonValue>& Range : Values)
	{
		const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
		double Start = -1, Count = 0;
		if (!Range || !Range->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(Start) ||
			!(*Pair)[1]->TryGetNumber(Count) || Start != FMath::FloorToDouble(Start) || Count != FMath::FloorToDouble(Count) ||
			Start < 0 || Count < 1 || Start + Count > AC_PALETTE_MAX_COLORS)
		{ OutError = TEXT("palette.json ranges are [start, count] pairs inside the 2048-entry palette"); return false; }
		OutRanges.Emplace(TRangeBound<int32>::Inclusive(static_cast<int32>(Start)),
			TRangeBound<int32>::Exclusive(static_cast<int32>(Start + Count)));
	}
	return true;
}

static TArray<TSharedPtr<FJsonValue>> WriteRanges(TConstArrayView<TRange<int32>> Ranges)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const TRange<int32>& Range : Ranges)
	{
		const int32 Start = Range.GetLowerBoundValue();
		Values.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>({
			MakeShared<FJsonValueNumber>(Start),MakeShared<FJsonValueNumber>(Range.GetUpperBoundValue() - Start)})));
	}
	return Values;
}

static bool ReadRegion(const FJsonObject& Object, FAcCreaturePilotTintRegion& OutRegion, FString& OutError)
{
	double Reach = 0;
	if (!Object.TryGetNumberField(TEXT("reach"),Reach) || !FMath::IsFinite(Reach) || Reach < 0 || Reach > 1)
	{ OutError = TEXT("a palette.json region needs a reach in [0, 1]"); return false; }
	OutRegion.Reach = static_cast<float>(Reach);
	if (Object.Values.Num() == 1 && Reach == 0) { return true; }
	const TArray<TSharedPtr<FJsonValue>>* Ranges = nullptr;
	double Curve = 0;
	const bool bCurve = Object.HasField(TEXT("curve"));
	if (bCurve && (!Object.TryGetNumberField(TEXT("curve"),Curve) || !FMath::IsFinite(Curve) || Curve <= 0 || Curve > 1))
	{ OutError = TEXT("a palette.json region's curve is in (0, 1]"); return false; }
	OutRegion.Curve = static_cast<float>(Curve);
	if (Object.Values.Num() != (bCurve ? 5 : 4) || !ReadColor(Object,TEXT("reference"),OutRegion.Reference) ||
		!ReadColor(Object,TEXT("authored"),OutRegion.Authored) || !Object.TryGetArrayField(TEXT("ranges"),Ranges) || Ranges->IsEmpty())
	{ OutError = TEXT("a reaching palette.json region needs linear reference and authored colours in (0, 1] and palette ranges"); return false; }
	return ReadRanges(*Ranges,OutRegion.Ranges,OutError);
}

bool AcReadCreaturePilotPalette(const FString& Json, FAcCreaturePilotPalette& OutPalette, FString& OutError)
{
	TSharedPtr<FJsonObject> Root;
	FString Format;
	const TSharedPtr<FJsonObject>* Regions = nullptr;
	const bool bParsed = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) && Root &&
		Root->TryGetStringField(TEXT("format"),Format);
	const int32 Version = !bParsed ? 0 : Format == PaletteFormat ? 2 : Format == PaletteFormatMarks ? 3 :
		Format == PaletteFormatMarkShifts ? 4 : Format == PaletteFormatEyes ? 5 : 0;
	// Palette-3 adds the markings' ranges (possibly none) beside the regions; palette-4 their per-part shifts; palette-5
	// the eyes' tint.
	if (Version == 0 || Root->Values.Num() != Version || !Root->TryGetObjectField(TEXT("regions"),Regions) ||
		(*Regions)->Values.Num() != FAcCreaturePilotPalette::RegionCount)
	{ OutError = TEXT("palette.json needs format palette-2, -3, -4 or -5 and the skin, cloth, metal and leather regions"); return false; }
	FAcCreaturePilotPalette Parsed;
	Parsed.Version = Version;
	if (Version >= 3)
	{
		const TArray<TSharedPtr<FJsonValue>>* Marks = nullptr;
		if (!Root->TryGetArrayField(TEXT("marks"),Marks)) { OutError = TEXT("palette-3 needs a marks list"); return false; }
		if (!ReadRanges(*Marks,Parsed.Marks,OutError)) { return false; }
	}
	if (Version >= 4)
	{
		const TSharedPtr<FJsonObject>* Shifts = nullptr;
		if (!Root->TryGetObjectField(TEXT("mark_shift"),Shifts))
		{ OutError = TEXT("palette-4 needs a mark_shift object"); return false; }
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Shift : (*Shifts)->Values)
		{
			int32 Part = INDEX_NONE;
			double Centimetres = 0;
			if (!Shift.Key.IsNumeric() || !LexTryParseString(Part,*Shift.Key) || LexToString(Part) != Shift.Key ||
				Part < 0 || Part > PaletteMarkShiftPartLimit || !Shift.Value || Shift.Value->Type != EJson::Number ||
				!Shift.Value->TryGetNumber(Centimetres) || !FMath::IsFinite(Centimetres) || FMath::Abs(Centimetres) > PaletteMarkShiftLimit)
			{ OutError = TEXT("palette-4 mark_shift maps Local part indices to centimetres within 50"); return false; }
			Parsed.MarkShifts.Add(Part,static_cast<float>(Centimetres));
		}
	}
	if (Version == 5)
	{
		const TSharedPtr<FJsonObject>* Eyes = nullptr;
		if (!Root->TryGetObjectField(TEXT("eyes"),Eyes)) { OutError = TEXT("palette-5 needs an eyes tint"); return false; }
		if (!ReadRegion(**Eyes,Parsed.Eyes,OutError)) { return false; }
	}
	for (int32 Index = 0; Index < FAcCreaturePilotPalette::RegionCount; ++Index)
	{
		const TSharedPtr<FJsonObject>* Region = nullptr;
		if (!(*Regions)->TryGetObjectField(PaletteRegions[Index],Region) || !ReadRegion(**Region,Parsed.Regions[Index],OutError))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("palette.json regions must be skin, cloth, metal and leather"); }
			return false;
		}
	}
	OutPalette = MoveTemp(Parsed);
	return true;
}

FString AcWriteCreaturePilotPalette(const FAcCreaturePilotPalette& Palette)
{
	auto Color = [](const FLinearColor& Value)
	{
		TArray<TSharedPtr<FJsonValue>> Channels;
		for (const float Channel : {Value.R,Value.G,Value.B}) { Channels.Add(MakeShared<FJsonValueNumber>(Channel)); }
		return Channels;
	};
	auto WriteRegion = [&Color](const FAcCreaturePilotTintRegion& Source)
	{
		const TSharedRef<FJsonObject> Region = MakeShared<FJsonObject>();
		Region->SetNumberField(TEXT("reach"),Source.Reach);
		if (Source.Reach > 0 || !Source.Ranges.IsEmpty())
		{
			Region->SetArrayField(TEXT("reference"),Color(Source.Reference));
			Region->SetArrayField(TEXT("authored"),Color(Source.Authored));
			Region->SetArrayField(TEXT("ranges"),WriteRanges(Source.Ranges));
			if (Source.Curve > 0) { Region->SetNumberField(TEXT("curve"),Source.Curve); }
		}
		return Region;
	};
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("format"),Palette.Version == 5 ? PaletteFormatEyes : Palette.Version == 4 ? PaletteFormatMarkShifts : Palette.Version == 3 ? PaletteFormatMarks : PaletteFormat);
	if (Palette.Version >= 3) { Root->SetArrayField(TEXT("marks"),WriteRanges(Palette.Marks)); }
	if (Palette.Version >= 4)
	{
		const TSharedRef<FJsonObject> Shifts = MakeShared<FJsonObject>();
		for (const TPair<int32, float>& Shift : Palette.MarkShifts) { Shifts->SetNumberField(LexToString(Shift.Key),Shift.Value); }
		Root->SetObjectField(TEXT("mark_shift"),Shifts);
	}
	if (Palette.Version == 5) { Root->SetObjectField(TEXT("eyes"),WriteRegion(Palette.Eyes)); }
	const TSharedRef<FJsonObject> Regions = MakeShared<FJsonObject>();
	for (int32 Index = 0; Index < FAcCreaturePilotPalette::RegionCount; ++Index)
	{
		Regions->SetObjectField(PaletteRegions[Index],WriteRegion(Palette.Regions[Index]));
	}
	Root->SetObjectField(TEXT("regions"),Regions);
	FString Json;
	FJsonSerializer::Serialize(Root,TJsonWriterFactory<>::Create(&Json));
	return Json + TEXT("\n");
}

bool AcLoadCreaturePilotPalette(const FString& Directory, TOptional<FAcCreaturePilotPalette>& OutPalette, FString& OutError)
{
	OutPalette.Reset();
	const FString Path = FPaths::Combine(Directory,TEXT("palette.json"));
	if (!FPaths::FileExists(Path)) { return true; }
	// The tint lives in the PBR master and reaches only the region mask's weighted regions.
	for (const TCHAR* Companion : {TEXT("regions-skin-cloth-metal.png"),TEXT("normal.png"),TEXT("roughness.png"),TEXT("metallic.png")})
	{
		if (!AcPayloadMapExists(Directory,Companion))
		{ OutError = FString::Printf(TEXT("palette.json needs %s beside it"),Companion); return false; }
	}
	FString Json;
	FAcCreaturePilotPalette Palette;
	if (!FFileHelper::LoadFileToString(Json,*Path) || !AcReadCreaturePilotPalette(Json,Palette,OutError))
	{ OutError = FString::Printf(TEXT("authored palette.json rejected: %s"),*OutError); return false; }
	OutPalette = MoveTemp(Palette);
	return true;
}

void AcAccumulatePaletteTexels(const FAcRuntimePaletteIndexMap& Map, TConstArrayView<uint32> Colors, bool bClipmap,
	FAcPaletteTexels& InOutTexels)
{
	// Count each index once, then weight its colour: a palette has at most 2048 entries, a
	// texture many thousands of texels.
	TArray<uint32> Counts;
	AcCountPaletteIndices(Map,bClipmap,Counts);
	AcAccumulatePaletteCounts(Counts,Colors,InOutTexels);
}

void AcCountPaletteIndices(const FAcRuntimePaletteIndexMap& Map, bool bClipmap, TArray<uint32>& InOutCounts)
{
	const TConstArrayView<uint32> Counts = Map.Indices.Counts();
	const int32 First = bClipmap ? 8 : 0;
	if (Counts.Num() <= First) { return; }
	if (InOutCounts.Num() < Counts.Num()) { InOutCounts.SetNumZeroed(Counts.Num()); }
	for (int32 Index = First; Index < Counts.Num(); ++Index)
	{
		InOutCounts[Index] += Counts[Index];
	}
}

void AcAccumulatePaletteCounts(TConstArrayView<uint32> Counts, TConstArrayView<uint32> Colors, FAcPaletteTexels& InOutTexels)
{
	const int32 ColorCount = FMath::Min<int32>(Colors.Num(),AC_PALETTE_MAX_COLORS);
	if (ColorCount <= 0) { return; }
	for (int32 Index = 0; Index < Counts.Num(); ++Index)
	{
		if (Counts[Index] == 0) { continue; }
		const int32 Drawn = FMath::Min(Index,ColorCount - 1);
		const uint32 Argb = Colors[Drawn];
		const FLinearColor Linear = FLinearColor::FromSRGBColor(FColor(
			static_cast<uint8>(Argb >> 16),static_cast<uint8>(Argb >> 8),static_cast<uint8>(Argb)));
		FLinearColor& Entry = InOutTexels.FindOrAdd(static_cast<uint16>(Drawn),FLinearColor(0.0f,0.0f,0.0f,0.0f));
		Entry += FLinearColor(Linear.R,Linear.G,Linear.B,1.0f) * static_cast<float>(Counts[Index]);
	}
}

void AcAccumulatePaletteEntries(TConstArrayView<uint32> Colors, FAcPaletteTexels& InOutTexels)
{
	const int32 ColorCount = FMath::Min<int32>(Colors.Num(),AC_PALETTE_MAX_COLORS);
	for (int32 Index = 0; Index < ColorCount; ++Index)
	{
		const uint32 Argb = Colors[Index];
		const FLinearColor Linear = FLinearColor::FromSRGBColor(FColor(
			static_cast<uint8>(Argb >> 16),static_cast<uint8>(Argb >> 8),static_cast<uint8>(Argb)));
		InOutTexels.FindOrAdd(static_cast<uint16>(Index),FLinearColor(0.0f,0.0f,0.0f,0.0f)) +=
			FLinearColor(Linear.R,Linear.G,Linear.B,1.0f);
	}
}

TOptional<FLinearColor> AcPaletteTexelsMean(const FAcPaletteTexels& Texels, TConstArrayView<TRange<int32>> Ranges)
{
	FLinearColor Sum(0.0f,0.0f,0.0f,0.0f);
	for (const TPair<uint16,FLinearColor>& Entry : Texels)
	{
		if (Ranges.IsEmpty() || Ranges.ContainsByPredicate([Index = Entry.Key](const TRange<int32>& Range) { return Range.Contains(Index); }))
		{
			Sum += Entry.Value;
		}
	}
	if (Sum.A <= 0) { return {}; }
	return FLinearColor(Sum.R / Sum.A,Sum.G / Sum.A,Sum.B / Sum.A,1.0f);
}

TArray<int32> AcShiftedSlotPalettes(int32 SlotCount, const TMap<int32,TArray<int32>>& PartToSlots,
	TConstArrayView<TPair<int32,int32>> Shifts)
{
	TArray<int32> SlotPalettes;
	SlotPalettes.Init(INDEX_NONE,FMath::Max(SlotCount,0));
	for (const TPair<int32,int32>& Shift : Shifts)
	{
		if (const TArray<int32>* PartSlots = PartToSlots.Find(Shift.Key))
		{
			for (const int32 SlotIndex : *PartSlots)
			{
				if (SlotPalettes.IsValidIndex(SlotIndex)) { SlotPalettes[SlotIndex] = Shift.Value; }
			}
		}
	}
	return SlotPalettes;
}

FLinearColor AcCreatureRegionTint(const FLinearColor& Live, const FLinearColor& Reference, const FLinearColor& Authored,
	float Curve)
{
	if (Curve > 0)
	{
		auto Peak = [](const FLinearColor& Color) { return FMath::Max3(Color.R,Color.G,Color.B); };
		const float LivePeak = FMath::Max(Peak(Live),1e-5f);
		const float Share = FMath::Clamp(FMath::Pow(LivePeak / FMath::Max(Peak(Reference),1e-5f),Curve),0.05f,2.0f);
		const float Scale = Peak(Authored) * Share / LivePeak;
		auto Multiplier = [Scale](float Value, float Base) { return FMath::Max(Value * Scale / FMath::Max(Base,0.002f),0.0f); };
		return FLinearColor(Multiplier(Live.R,Authored.R),Multiplier(Live.G,Authored.G),Multiplier(Live.B,Authored.B),1.0f);
	}
	auto Luma = [](const FLinearColor& Color) { return 0.2126f * Color.R + 0.7152f * Color.G + 0.0722f * Color.B; };
	const float LiveLuma = FMath::Max(Luma(Live),1e-5f);
	const float Brightness = FMath::Clamp(LiveLuma / FMath::Max(Luma(Reference),1e-5f),0.05f,2.0f);
	const FLinearColor Target = Live * (Luma(Authored) * Brightness / LiveLuma);
	auto Channel = [](float Value, float Base) { return FMath::Clamp(Value / FMath::Max(Base,0.002f),0.0f,4.0f); };
	return FLinearColor(Channel(Target.R,Authored.R),Channel(Target.G,Authored.G),Channel(Target.B,Authored.B),1.0f);
}

FLinearColor AcCreatureEyeTint(const FAcCreaturePilotPalette& Palette, const TOptional<FLinearColor>& Live)
{
	if (Palette.Version < 5) { return FLinearColor(1.0f,1.0f,1.0f,0.0f); }
	FLinearColor Tint = FLinearColor::White;
	if (Live.IsSet())
	{
		Tint = FMath::Lerp(Tint,AcCreatureRegionTint(Live.GetValue(),Palette.Eyes.Reference,Palette.Eyes.Authored),Palette.Eyes.Reach);
	}
	Tint.A = 1.0f;
	return Tint;
}
