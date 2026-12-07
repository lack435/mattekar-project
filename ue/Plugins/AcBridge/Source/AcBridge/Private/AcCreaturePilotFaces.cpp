#include "AcCreaturePilotFaces.h"
#include "AcCreaturePilotMaterial.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static const TCHAR* const FacesFormat = TEXT("mattekar-authored-creature-faces-1");
// faces-2 adds setup_surfaces.
static const TCHAR* const FacesFormatSetups = TEXT("mattekar-authored-creature-faces-2");

// A retail id written as 0xTTXXXXXX of dat type TT.
static bool AcReadRetailId(const FString& Text, uint32 Type, uint32& OutId)
{
	if (Text.Len() != 10 || !Text.StartsWith(TEXT("0x"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index])) { return false; }
	}
	OutId = static_cast<uint32>(FCString::Strtoui64(*Text + 2, nullptr, 16));
	return (OutId >> 24) == Type;
}

// A retail SurfaceTexture id written as 0x05XXXXXX.
static bool AcReadSurfaceTexture(const TSharedPtr<FJsonValue>& Value, uint32& OutTexture)
{
	FString Text;
	return Value && Value->TryGetString(Text) && AcReadRetailId(Text, 0x05, OutTexture);
}

bool AcReadCreaturePilotFaces(const FString& Json, FAcCreaturePilotFaces& OutFaces, FString& OutError)
{
	TSharedPtr<FJsonObject> Root;
	FString Format;
	const TArray<TSharedPtr<FJsonValue>>* Rect = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Tiles = nullptr;
	FAcCreaturePilotFaces Parsed;
	const bool bRead = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) && Root &&
		Root->TryGetStringField(TEXT("format"), Format);
	const bool bSetups = bRead && Format == FacesFormatSetups;
	const int32 Fields = bSetups && Root->HasField(TEXT("setup_surfaces")) ? 5 : 4;
	if (!bRead || (Format != FacesFormat && !bSetups) || Root->Values.Num() != Fields ||
		!AcReadSurfaceTexture(Root->TryGetField(TEXT("surface")), Parsed.Surface) ||
		!Root->TryGetArrayField(TEXT("rect"), Rect) || !Root->TryGetArrayField(TEXT("tiles"), Tiles))
	{
		OutError = TEXT("faces.json needs format faces-1 or -2, the face's retail surface texture, its rect and its tiles");
		return false;
	}
	if (Fields == 5)
	{
		const TSharedPtr<FJsonObject>* Setups = nullptr;
		if (!Root->TryGetObjectField(TEXT("setup_surfaces"), Setups))
		{
			OutError = TEXT("faces.json setup_surfaces maps setups (0x02XXXXXX) to retail surface textures");
			return false;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Setup : (*Setups)->Values)
		{
			uint32 SetupId = 0, Texture = 0;
			if (!AcReadRetailId(Setup.Key, 0x02, SetupId) || !AcReadSurfaceTexture(Setup.Value, Texture) ||
				Parsed.SetupSurfaces.Contains(SetupId))
			{
				OutError = TEXT("faces.json setup_surfaces maps setups (0x02XXXXXX) to retail surface textures");
				return false;
			}
			Parsed.SetupSurfaces.Add(SetupId, Texture);
		}
	}
	double Corners[4] = {};
	for (int32 Index = 0; Index < 4 && Rect->Num() == 4; ++Index)
	{
		if (!(*Rect)[Index] || (*Rect)[Index]->Type != EJson::Number) { Corners[2] = -1.0; break; }
		Corners[Index] = (*Rect)[Index]->AsNumber();
	}
	if (Rect->Num() != 4 || Corners[0] < 0 || Corners[1] < 0 || Corners[2] > 1 || Corners[3] > 1 ||
		Corners[2] <= Corners[0] || Corners[3] <= Corners[1])
	{
		OutError = TEXT("faces.json rect is u0, v0, u1, v1 inside the authored UVs, u0 < u1 and v0 < v1");
		return false;
	}
	Parsed.Rect = FVector4f(static_cast<float>(Corners[0]), static_cast<float>(Corners[1]),
		static_cast<float>(Corners[2]), static_cast<float>(Corners[3]));
	for (const TSharedPtr<FJsonValue>& Tile : *Tiles)
	{
		uint32 Texture = 0;
		if (!AcReadSurfaceTexture(Tile, Texture) || Parsed.Tiles.Contains(Texture))
		{
			OutError = TEXT("faces.json tiles are distinct retail surface textures (0x05XXXXXX)");
			return false;
		}
		Parsed.Tiles.Add(Texture);
	}
	if (Parsed.Tiles.IsEmpty() || Parsed.Tiles.Num() > FAcCreaturePilotFaces::MaxTiles)
	{
		OutError = FString::Printf(TEXT("faces.json needs 1 to %d tiles"), FAcCreaturePilotFaces::MaxTiles);
		return false;
	}
	OutFaces = MoveTemp(Parsed);
	return true;
}

bool AcLoadCreaturePilotFaces(const FString& Directory, TOptional<FAcCreaturePilotFaces>& OutFaces, FString& OutError)
{
	OutFaces.Reset();
	const FString Path = FPaths::Combine(Directory, TEXT("faces.json"));
	if (!FPaths::FileExists(Path))
	{
		if (!AcPayloadMapExists(Directory, TEXT("faces.png")) && !AcPayloadMapExists(Directory, TEXT("faces-glow.png")))
		{
			return true;
		}
		OutError = TEXT("faces.png and faces-glow.png need faces.json to say which retail texture each tile stands for");
		return false;
	}
	// The faces draw in the PBR master.
	for (const TCHAR* Companion : {TEXT("faces.png"), TEXT("normal.png"), TEXT("roughness.png"), TEXT("metallic.png")})
	{
		if (!AcPayloadMapExists(Directory, Companion))
		{
			OutError = FString::Printf(TEXT("faces.json needs %s beside it"), Companion);
			return false;
		}
	}
	FString Json;
	FAcCreaturePilotFaces Faces;
	if (!FFileHelper::LoadFileToString(Json, *Path) || !AcReadCreaturePilotFaces(Json, Faces, OutError))
	{
		OutError = FString::Printf(TEXT("authored faces.json rejected: %s"), *OutError);
		return false;
	}
	OutFaces = MoveTemp(Faces);
	return true;
}
