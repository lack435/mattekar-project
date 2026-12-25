#include "Util/AcWinterFestive.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Class.h"

bool AcWinterFestive::IsGeneratedName(FName Name, const UClass& Class)
{
	return Name.GetNumber() != NAME_NO_NUMBER_INTERNAL && FName(Name, NAME_NO_NUMBER_INTERNAL) == Class.GetFName();
}

/** A part spelled like a generated component name (StaticMeshComponent_1) binds in no packaged game. */
static bool IsGeneratedPart(FName Part)
{
	return Part.GetNumber() != NAME_NO_NUMBER_INTERNAL && Part.GetPlainNameString().EndsWith(TEXT("Component"));
}

static bool ParseHex(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field, uint32 Max, uint32& OutValue)
{
	FString Text;
	if (!Row->TryGetStringField(Field, Text) || !Text.StartsWith(TEXT("0x")) || Text.Len() < 3)
	{
		return false;
	}
	uint64 Value = 0;
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		const TCHAR Char = Text[Index];
		if (!FChar::IsHexDigit(Char))
		{
			return false;
		}
		Value = Value * 16 + FParse::HexDigit(Char);
		if (Value > Max)
		{
			return false;
		}
	}
	OutValue = static_cast<uint32>(Value);
	return true;
}

static bool ParseCoordinates(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, int32 Axes, FVector& OutValue)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object->TryGetArrayField(Field, Values) || !Values || Values->Num() != Axes)
	{
		return false;
	}
	double Coordinates[3] = {0.0, 0.0, 0.0};
	for (int32 Axis = 0; Axis < Axes; ++Axis)
	{
		if (!(*Values)[Axis].IsValid() || !(*Values)[Axis]->TryGetNumber(Coordinates[Axis]) ||
			!FMath::IsFinite(Coordinates[Axis]))
		{
			return false;
		}
	}
	OutValue = FVector(Coordinates[0], Coordinates[1], Coordinates[2]);
	return true;
}

static bool InLandblock(const FVector& Position)
{
	return Position.X >= 0.0 && Position.X <= 192.0 && Position.Y >= 0.0 && Position.Y <= 192.0;
}

bool AcWinterFestive::Parse(const FString& Text, TArray<FPlacement>& OutPlacements, TArray<FString>& OutErrors)
{
	OutPlacements.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	FString FileSchema;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), FileSchema) || FileSchema != Schema())
	{
		OutErrors.Add(TEXT("not a mattekar.seasons.festive.v1 file"));
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (!Root->TryGetArrayField(TEXT("placements"), Rows) || !Rows)
	{
		OutErrors.Add(TEXT("no placements array"));
		return false;
	}
	for (int32 Index = 0; Index < Rows->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject> Row = (*Rows)[Index].IsValid() ? (*Rows)[Index]->AsObject() : nullptr;
		FPlacement Placement;
		if (!Row.IsValid() || !ParseHex(Row, TEXT("landblock"), 0xFFFFu, Placement.Landblock))
		{
			OutErrors.Add(FString::Printf(TEXT("placement %d: needs a landblock"), Index));
			continue;
		}
		// The piece: a retail model's remastered prop, or remastered meshes by object path.
		const bool bModel = Row->HasField(TEXT("model"));
		if (bModel && (!ParseHex(Row, TEXT("model"), MAX_uint32, Placement.ModelId) || Placement.ModelId == 0))
		{
			OutErrors.Add(FString::Printf(TEXT("placement %d: model must be a hex id"), Index));
			continue;
		}
		const TArray<TSharedPtr<FJsonValue>>* Meshes = nullptr;
		bool bMeshes = true;
		if (Row->TryGetArrayField(TEXT("meshes"), Meshes) && Meshes)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Meshes)
			{
				FString Path;
				bMeshes &= Value.IsValid() && Value->TryGetString(Path) && Path.StartsWith(TEXT("/Game/"));
				Placement.Meshes.Add(Path);
			}
		}
		if (!bMeshes)
		{
			OutErrors.Add(FString::Printf(TEXT("placement %d: meshes are /Game/ object paths"), Index));
			continue;
		}
		const TSharedPtr<FJsonObject>* Host = nullptr;
		Placement.bHosted = Row->HasField(TEXT("host"));
		FString Season;
		if (Row->HasField(TEXT("season")))
		{
			if (!Row->TryGetStringField(TEXT("season"), Season) ||
				(Season != TEXT("winter") && Season != TEXT("spring") && Season != TEXT("autumn") &&
				 Season != TEXT("default")))
			{
				OutErrors.Add(FString::Printf(TEXT("placement %d: unknown season"), Index));
				continue;
			}
			if (Season != TEXT("winter"))
			{
				if (!Placement.bHosted || Row->HasField(TEXT("light")))
				{
					OutErrors.Add(FString::Printf(TEXT("placement %d: %s needs a host and no light"), Index, *Season));
					continue;
				}
				Placement.Season = Season == TEXT("default") ? EAcSeason::Default :
					Season == TEXT("spring") ? EAcSeason::Spring : EAcSeason::Autumn;
				bool bDissolve = false;
				Row->TryGetBoolField(TEXT("dissolve"), bDissolve);
				Placement.bDissolve = Placement.Season == EAcSeason::Default || bDissolve;
			}
		}
		if (Placement.bHosted)
		{
			// Hosted: the host by model and where it stands, the remastered part of it the piece hangs on, and the
			// mount point in that part's frame. A malformed host never falls back to standing free.
			double WithinM = Placement.Host.WithinM;
			FString Part;
			if (!Row->TryGetObjectField(TEXT("host"), Host) || !Host || !Host->IsValid() ||
				!(*Host)->TryGetStringField(TEXT("part"), Part) || Part.IsEmpty() ||
				!ParseHex(*Host, TEXT("model"), MAX_uint32, Placement.Host.ModelId) || Placement.Host.ModelId == 0 ||
				!ParseCoordinates(*Host, TEXT("at"), 3, Placement.Host.At) || !InLandblock(Placement.Host.At) ||
				!ParseCoordinates(Row, TEXT("mount"), 3, Placement.Position) ||
				((*Host)->TryGetNumberField(TEXT("within_m"), WithinM) && !(WithinM > 0.0 && WithinM <= 8.0)))
			{
				OutErrors.Add(FString::Printf(TEXT("placement %d: a hosted row needs host {model, at [x, y, z] in the ")
					TEXT("landblock, part, within_m 0..8} and mount [x, y, z]"), Index));
				continue;
			}
			if (IsGeneratedPart(FName(*Part)))
			{
				OutErrors.Add(FString::Printf(TEXT("placement %d: host part %s is a generated name, which a packaged ")
					TEXT("game numbers differently; ac.Seasons.FestiveMount names the parts"), Index, *Part));
				continue;
			}
			if (Placement.Meshes.IsEmpty())
			{
				OutErrors.Add(FString::Printf(TEXT("placement %d: a hosted piece is remastered meshes"), Index));
				continue;
			}
			Placement.Host.WithinM = static_cast<float>(WithinM);
			Placement.Host.Part = FName(*Part);
			Placement.bHasZ = true;
		}
		else
		{
			const TArray<TSharedPtr<FJsonValue>>* At = nullptr;
			if (!bModel)
			{
				OutErrors.Add(FString::Printf(TEXT("placement %d: a free-standing piece needs a model"), Index));
				continue;
			}
			const int32 Axes = Row->TryGetArrayField(TEXT("at"), At) && At ? At->Num() : 0;
			// Landblock-local: a spot outside its own landblock belongs in the next one's rows.
			if ((Axes != 2 && Axes != 3) || !ParseCoordinates(Row, TEXT("at"), Axes, Placement.Position) ||
				!InLandblock(Placement.Position))
			{
				OutErrors.Add(FString::Printf(TEXT("placement %d: at must be landblock-local metres (0..192)"), Index));
				continue;
			}
			Placement.bHasZ = Axes == 3;
		}
		const TSharedPtr<FJsonObject>* Light = nullptr;
		if (Row->TryGetObjectField(TEXT("light"), Light) && Light && Light->IsValid())
		{
			double Candelas = 0.0;
			double RadiusM = Placement.Light.RadiusM;
			FVector Colour{FVector::OneVector};
			(*Light)->TryGetNumberField(TEXT("radius_m"), RadiusM);
			if (!(*Light)->TryGetNumberField(TEXT("intensity_cd"), Candelas) || !(Candelas > 0.0 && Candelas <= 100.0) ||
				!(RadiusM > 0.0 && RadiusM <= 8.0) ||
				((*Light)->HasField(TEXT("at")) && !ParseCoordinates(*Light, TEXT("at"), 3, Placement.Light.Offset)) ||
				((*Light)->HasField(TEXT("color")) && !ParseCoordinates(*Light, TEXT("color"), 3, Colour)))
			{
				OutErrors.Add(FString::Printf(TEXT("placement %d: light needs intensity_cd 0..100, radius_m 0..8, ")
					TEXT("and at / color as [x, y, z]"), Index));
				continue;
			}
			Placement.Light.bPresent = true;
			Placement.Light.IntensityCd = static_cast<float>(Candelas);
			Placement.Light.RadiusM = static_cast<float>(RadiusM);
			if ((*Light)->HasField(TEXT("color")))
			{
				Placement.Light.Color = FLinearColor(Colour.X, Colour.Y, Colour.Z, 1.0f);
			}
		}
		double Heading = 0.0;
		if (Row->TryGetNumberField(TEXT("heading_deg"), Heading) && FMath::IsFinite(Heading))
		{
			Placement.HeadingDegrees = static_cast<float>(Heading);
		}
		double Scale = 1.0;
		if (Row->TryGetNumberField(TEXT("scale"), Scale) && FMath::IsFinite(Scale) && Scale > 0.0)
		{
			Placement.Scale = static_cast<float>(FMath::Clamp(Scale, 0.25, 4.0));
		}
		OutPlacements.Add(Placement);
	}
	// Keep each shared building exclusive during the handoff, including early Winter lamp light.
	for (const FPlacement& Shade : OutPlacements)
	{
		if (Shade.Season == EAcSeason::Default)
		{
			for (FPlacement& Row : OutPlacements)
			{
				if (Row.bHosted && Row.Season != EAcSeason::Default && Row.Landblock == Shade.Landblock &&
					Row.Host.ModelId == Shade.Host.ModelId && Row.Host.At.Equals(Shade.Host.At))
				{
					Row.bSharesDefaultHost = true;
				}
			}
		}
	}
	return true;
}

FQuat AcWinterFestive::AcRotation(float HeadingDegrees)
{
	// AC's heading turns clockwise from north (+Y) about +Z: a negative angle in its right-handed frame.
	const float HalfRadians = FMath::DegreesToRadians(-HeadingDegrees) * 0.5f;
	return FQuat(0.0f, 0.0f, FMath::Sin(HalfRadians), FMath::Cos(HalfRadians));
}

int32 AcWinterFestive::MatchHost(const FPlacement& Placement, TConstArrayView<FVector> CandidatesAcLocal)
{
	int32 Best = INDEX_NONE;
	double BestSquared = FMath::Square(static_cast<double>(Placement.Host.WithinM));
	for (int32 Index = 0; Index < CandidatesAcLocal.Num(); ++Index)
	{
		const double Squared = FVector::DistSquared(CandidatesAcLocal[Index], Placement.Host.At);
		if (Squared <= BestSquared)
		{
			Best = Index;
			BestSquared = Squared;
		}
	}
	return Best;
}

FTransform AcWinterFestive::MountTransform(const FPlacement& Placement)
{
	// The streamer's placement frame: C = (x, -y, z) * 100, the AC rotation conjugated by C.
	const FQuat AcRot = AcRotation(Placement.HeadingDegrees);
	return FTransform(FQuat(AcRot.X, -AcRot.Y, AcRot.Z, -AcRot.W),
		FVector(Placement.Position.X, -Placement.Position.Y, Placement.Position.Z) * 100.0, FVector(Placement.Scale));
}
