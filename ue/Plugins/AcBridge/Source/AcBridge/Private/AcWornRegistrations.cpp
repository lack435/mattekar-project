#include "AcWornGarments.h"

#include "AcCharacterTextureRemaps.h"
#include "AcItemReplacement.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Dom/JsonObject.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// Which garments and pieces a body wears: reading the registration catalogs and matching them to a wearer.

static bool AcWornParseHex(const FString& Text, uint32& OutId)
{
	if (Text.Len() != 10 || !Text.StartsWith(TEXT("0x")))
	{
		return false;
	}
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index]))
		{
			return false;
		}
	}
	OutId = static_cast<uint32>(FCString::Strtoui64(*Text, nullptr, 16));
	return true;
}

bool AcWornGarments::ParseId(const FString& Text, uint32 Kind, uint32& OutId)
{
	return AcWornParseHex(Text, OutId) && (OutId >> 24) == Kind;
}

// How many parts a garment says something of: of two that match a body, the one that says more goes first.
static int32 AcWornNamedParts(const FAcWornGarmentRegistration& Garment)
{
	return Garment.Entries.Num() + Garment.Beside.Num();
}

static bool AcWornDrawDifferently(TConstArrayView<TPair<int32, uint32>> First, TConstArrayView<TPair<int32, uint32>> Second)
{
	return Algo::AnyOf(First, [Second](const TPair<int32, uint32>& Entry)
	{
		return Algo::AnyOf(Second, [&Entry](const TPair<int32, uint32>& Other) { return Entry.Key == Other.Key && Entry.Value != Other.Value; });
	});
}

// Two garments could both match one body when every part both of them name draws the same GfxObj in both.
static bool AcWornCouldMatchTogether(const FAcWornGarmentRegistration& First, const FAcWornGarmentRegistration& Second,
	bool& bOutSharePart)
{
	bOutSharePart = Algo::AnyOf(First.Entries, [&Second](const TPair<int32, uint32>& Entry)
	{
		return Second.Entries.ContainsByPredicate([&Entry](const TPair<int32, uint32>& Other) { return Entry.Key == Other.Key; });
	});
	return !AcWornDrawDifferently(First.Entries, Second.Entries) && !AcWornDrawDifferently(First.Entries, Second.Beside) &&
		!AcWornDrawDifferently(First.Beside, Second.Entries) && !AcWornDrawDifferently(First.Beside, Second.Beside);
}

/** Whether two garments on the very same parts can never draw on one wearer, because every look of one paints a texture
 *  those parts draw otherwise than every look of the other (Prismatic Celdon beside the dyed one). */
static bool AcWornLooksExclude(const FAcWornGarmentRegistration& First, const FAcWornGarmentRegistration& Second)
{
	const bool bSameParts = Algo::AllOf(First.Entries, [&Second](const TPair<int32, uint32>& Entry)
	{
		return Second.Entries.Contains(Entry);
	});
	if (!First.Looks || !Second.Looks || !bSameParts)
	{
		return false;
	}
	return Algo::AllOf(*First.Looks, [&Second](const FAcWornGarmentLook& Look)
	{
		return Algo::AllOf(*Second.Looks, [&Look](const FAcWornGarmentLook& Other)
		{
			return Algo::AnyOf(Look.Textures, [&Other](const TPair<uint32, uint32>& Texture)
			{
				const uint32* const OtherTarget = Other.Textures.Find(Texture.Key);
				return OtherTarget && *OtherTarget != Texture.Value;
			});
		});
	});
}

static bool AcWornReadDirectory(const FJsonObject& Row, const FString& Root, bool bLocal, FString& OutDirectory,
	FString& OutError)
{
	if (!Row.TryGetStringField(TEXT("directory"), OutDirectory) || OutDirectory.TrimStartAndEnd().IsEmpty() ||
		(!bLocal && (OutDirectory.Contains(TEXT("/")) || OutDirectory.Contains(TEXT("\\")) ||
		OutDirectory.Contains(TEXT(":")) || OutDirectory.Contains(TEXT("..")))))
	{
		OutError = TEXT("a directory is required, and a promoted one must be a simple name");
		return false;
	}
	OutDirectory = FPaths::IsRelative(OutDirectory) ? FPaths::ConvertRelativePathToFull(Root, OutDirectory) : OutDirectory;
	return true;
}

static bool AcWornReadTextures(const FJsonObject& Textures, TMap<uint32, uint32>& Out)
{
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Texture : Textures.Values)
	{
		FString NewText;
		uint32 Old = 0, New = 0;
		if (!AcWornGarments::ParseId(Texture.Key, 0x05, Old) || !Texture.Value || !Texture.Value->TryGetString(NewText) ||
			!AcWornGarments::ParseId(NewText, 0x05, New))
		{
			return false;
		}
		Out.Add(Old, New);
	}
	return true;
}

static TSharedPtr<const FAcWornColors> AcWornReadColors(const FJsonValue& Value)
{
	const TSharedPtr<FJsonObject>* Row = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Range = nullptr;
	TArray<FString> Checks;
	const TSharedRef<FAcWornColors> Colors = MakeShared<FAcWornColors>();
	if (!Value.TryGetObject(Row) || !Row || (*Row)->Values.Num() != 2 || !(*Row)->TryGetArrayField(TEXT("range"), Range) ||
		Range->Num() != 2 || !(*Range)[0]->TryGetNumber(Colors->Offset) || !(*Range)[1]->TryGetNumber(Colors->Count) ||
		Colors->Offset < 0 || Colors->Count <= 0 || Colors->Count > static_cast<int32>(AC_PALETTE_MAX_COLORS) - Colors->Offset ||
		!(*Row)->TryGetStringArrayField(TEXT("checks"), Checks))
	{
		return nullptr;
	}
	for (const FString& Check : Checks)
	{
		uint32 Parsed = 0;
		if (!AcWornParseHex(Check, Parsed))
		{
			return nullptr;
		}
		Colors->Checks.Add(Parsed);
	}
	return Colors;
}

static bool AcWornReadLooks(const TArray<TSharedPtr<FJsonValue>>& Rows, const TMap<FString, TSharedPtr<const FAcWornColors>>& Colors,
	TArray<FAcWornGarmentLook>& Out)
{
	for (const TSharedPtr<FJsonValue>& Value : Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		const TSharedPtr<FJsonObject>* Textures = nullptr;
		FAcWornGarmentLook& Look = Out.AddDefaulted_GetRef();
		if (!Value || !Value->TryGetObject(Row) || !Row || !(*Row)->TryGetObjectField(TEXT("textures"), Textures) ||
			!AcWornReadTextures(**Textures, Look.Textures))
		{
			return false;
		}
		FString Name;
		if ((*Row)->HasField(TEXT("colors")))
		{
			Look.Colors = (*Row)->TryGetStringField(TEXT("colors"), Name) ? Colors.FindRef(Name) : nullptr;
			if (!Look.Colors)
			{
				return false;
			}
		}
		if ((*Row)->Values.Num() != (Look.Colors ? 2 : 1))
		{
			return false;
		}
	}
	return true;
}

static bool AcWornReadPieces(const TArray<TSharedPtr<FJsonValue>>& Rows, const FString& Root, bool bLocal,
	TArray<FAcWornPieceRegistration>& Out, FString& OutError)
{
	for (const TSharedPtr<FJsonValue>& Value : Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		const TSharedPtr<FJsonObject>* Textures = nullptr;
		FString GfxText;
		FAcWornPieceRegistration Piece;
		if (!Value || !Value->TryGetObject(Row) || !Row || !(*Row)->TryGetStringField(TEXT("gfxobj"), GfxText) ||
			!AcWornGarments::ParseId(GfxText, 0x01, Piece.GfxObj) || !(*Row)->TryGetObjectField(TEXT("textures"), Textures) ||
			(*Row)->Values.Num() != 3)
		{
			OutError = TEXT("each piece needs a 0x01 gfxobj, a directory and a textures object");
			return false;
		}
		if (!AcWornReadDirectory(**Row, Root, bLocal, Piece.Directory, OutError))
		{
			return false;
		}
		if (!AcWornReadTextures(**Textures, Piece.Textures))
		{
			OutError = TEXT("piece textures map 0x05 SurfaceTexture ids to 0x05 ids");
			return false;
		}
		const bool bDuplicate = Out.ContainsByPredicate([&Piece](const FAcWornPieceRegistration& Other)
		{
			return Other.GfxObj == Piece.GfxObj && Other.Textures.OrderIndependentCompareEqual(Piece.Textures);
		});
		if (bDuplicate)
		{
			OutError = FString::Printf(TEXT("two pieces for 0x%08X name one texture set"), Piece.GfxObj);
			return false;
		}
		Out.Add(MoveTemp(Piece));
	}
	return true;
}

// [[part, "0x01xxxxxx"], ...] into Out, one of Garment's lists; a garment names a part once over both.
static bool AcWornReadEntries(const TArray<TSharedPtr<FJsonValue>>& Values, const FAcWornGarmentRegistration& Garment,
	TArray<TPair<int32, uint32>>& Out, FString& OutError)
{
	for (const TSharedPtr<FJsonValue>& Value : Values)
	{
		const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
		double Part = -1;
		FString GfxText;
		uint32 GfxObj = 0;
		if (!Value || !Value->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(Part) ||
			Part < 0 || Part > 255 || Part != FMath::FloorToDouble(Part) || !(*Pair)[1]->TryGetString(GfxText) ||
			!AcWornGarments::ParseId(GfxText, 0x01, GfxObj))
		{
			OutError = TEXT("each entry must be [part, \"0x01xxxxxx\"]");
			return false;
		}
		const auto IsPart = [Part](const TPair<int32, uint32>& Seen) { return Seen.Key == static_cast<int32>(Part); };
		if (Garment.Entries.ContainsByPredicate(IsPart) || Garment.Beside.ContainsByPredicate(IsPart))
		{
			OutError = FString::Printf(TEXT("a garment names part %d twice"), static_cast<int32>(Part));
			return false;
		}
		Out.Add({static_cast<int32>(Part), GfxObj});
	}
	return true;
}

bool AcWornGarments::ReadRegistrations(const FString& Json, const FString& Root, bool bLocal, FAcWornCatalog& OutCatalog,
	FString& OutError)
{
	OutCatalog = FAcWornCatalog();
	TArray<FAcWornGarmentRegistration>& Out = OutCatalog.Garments;
	TSharedPtr<FJsonObject> Catalog;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* PieceRows = nullptr;
	const TSharedPtr<FJsonObject>* ColorRows = nullptr;
	double Version = 0;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Catalog) || !Catalog ||
		!Catalog->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
		!Catalog->TryGetArrayField(TEXT("garments"), Rows) ||
		Catalog->Values.Num() != 2 + (Catalog->TryGetArrayField(TEXT("pieces"), PieceRows) ? 1 : 0) +
			(Catalog->TryGetObjectField(TEXT("colors"), ColorRows) ? 1 : 0))
	{
		OutError = TEXT("expected version 1, a garments array, an optional pieces array and an optional colors object");
		return false;
	}
	TMap<FString, TSharedPtr<const FAcWornColors>> Colors;
	if (ColorRows)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Row : (*ColorRows)->Values)
		{
			const TSharedPtr<const FAcWornColors> Read = Row.Value ? AcWornReadColors(*Row.Value) : nullptr;
			if (!Read)
			{
				OutError = FString::Printf(TEXT("colors %s need a [offset, count] range and 0x checks"), *Row.Key);
				return false;
			}
			Colors.Add(Row.Key, Read);
		}
	}
	if (PieceRows && !AcWornReadPieces(*PieceRows, Root, bLocal, OutCatalog.Pieces, OutError))
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Looks = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Beside = nullptr;
		FAcWornGarmentRegistration Garment;
		if (!Value || !Value->TryGetObject(Row) || !Row ||
			!(*Row)->TryGetArrayField(TEXT("entries"), Entries) || Entries->IsEmpty() ||
			(*Row)->Values.Num() != 2 + ((*Row)->TryGetArrayField(TEXT("looks"), Looks) ? 1 : 0) +
				((*Row)->TryGetArrayField(TEXT("beside"), Beside) ? 1 : 0) +
				((*Row)->TryGetBoolField(TEXT("preview"), Garment.bPreview) ? 1 : 0))
		{
			OutError = TEXT("each garment needs a directory and a non-empty entries array, and may have looks and beside arrays and a preview flag");
			return false;
		}
		if (Looks && !AcWornReadLooks(*Looks, Colors, Garment.Looks.Emplace()))
		{
			OutError = TEXT("each look maps 0x05 SurfaceTexture ids to 0x05 ids and may name the catalog's colors");
			return false;
		}
		if (!AcWornReadDirectory(**Row, Root, bLocal, Garment.Directory, OutError))
		{
			return false;
		}
		if (!AcWornReadEntries(*Entries, Garment, Garment.Entries, OutError) ||
			(Beside && !AcWornReadEntries(*Beside, Garment, Garment.Beside, OutError)))
		{
			return false;
		}
		Out.Add(MoveTemp(Garment));
	}
	return !AcWornGarments::FindTie(Out, OutError);
}

bool AcWornGarments::FindTie(TConstArrayView<FAcWornGarmentRegistration> Garments, FString& OutError)
{
	for (int32 First = 0; First < Garments.Num(); ++First)
	{
		for (int32 Second = First + 1; Second < Garments.Num(); ++Second)
		{
			bool bSharePart = false;
			if (AcWornNamedParts(Garments[First]) == AcWornNamedParts(Garments[Second]) &&
				AcWornCouldMatchTogether(Garments[First], Garments[Second], bSharePart) && bSharePart &&
				!AcWornLooksExclude(Garments[First], Garments[Second]))
			{
				OutError = FString::Printf(TEXT("garments %s and %s are the same size, share a part and could match together"),
					*Garments[First].Directory, *Garments[Second].Directory);
				return true;
			}
		}
	}
	return false;
}

int32 AcWornGarments::SelectPiece(TConstArrayView<FAcWornPieceRegistration> Pieces, uint32 GfxObj,
	TConstArrayView<uint32> PartTextures, const TMap<uint32, uint32>& Retarget)
{
	// Only the overrides on textures this GfxObj draws say which material it shows: the object's others belong to
	// its other parts.
	TMap<uint32, uint32> OnPart;
	for (const TPair<uint32, uint32>& Override : Retarget)
	{
		if (PartTextures.Contains(Override.Key))
		{
			OnPart.Add(Override.Key, Override.Value);
		}
	}
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		if (Pieces[Index].GfxObj == GfxObj && AcItemReplacement::DrawsTextureSet(OnPart, Pieces[Index].Textures))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

uint32 AcWornGarments::ColorCheck(TConstArrayView<uint32> Colors)
{
	uint32 Check = 0;
	for (const uint32 Color : Colors)
	{
		const uint32 Opaque = Color & 0x00FFFFFFu;
		Check = FCrc::MemCrc32(&Opaque, sizeof(Opaque), Check);
	}
	return Check;
}

static bool AcWornHasLook(const FAcWornGarmentRegistration& Garment, const FAcWornGarmentLook& Look, const FAcWornWearer& Wearer)
{
	for (const TPair<uint32, uint32>& Texture : Look.Textures)
	{
		bool bDrawn = Texture.Key == Texture.Value;
		for (const TPair<int32, uint32>& Entry : Garment.Entries)
		{
			const uint32 Target = Wearer.Textures ? Wearer.Textures->FindTarget(Entry.Key, Texture.Key) : 0;
			if (Target && Target != Texture.Value)
			{
				return false;
			}
			bDrawn |= Target != 0;
		}
		if (!bDrawn)
		{
			return false;
		}
	}
	return !Look.Colors || Algo::AnyOf(Garment.Entries, [&Look, &Wearer](const TPair<int32, uint32>& Entry)
	{
		const TConstArrayView<uint32> Palette = Wearer.PaletteFor(Entry.Key);
		return Palette.Num() >= Look.Colors->Offset + Look.Colors->Count &&
			Look.Colors->Checks.Contains(AcWornGarments::ColorCheck(Palette.Slice(Look.Colors->Offset, Look.Colors->Count)));
	});
}

TArray<int32> AcWornGarments::Match(TConstArrayView<FAcWornGarmentRegistration> Garments, TConstArrayView<uint32> PartGfx,
	const FAcWornWearer& Wearer)
{
	TArray<int32> Candidates;
	for (int32 Index = 0; Index < Garments.Num(); ++Index)
	{
		const auto IsDrawn = [PartGfx](const TPair<int32, uint32>& Entry)
		{
			return PartGfx.IsValidIndex(Entry.Key) && PartGfx[Entry.Key] == Entry.Value;
		};
		const bool bComplete = Algo::AllOf(Garments[Index].Entries, IsDrawn) && Algo::AllOf(Garments[Index].Beside, IsDrawn);
		const TOptional<TArray<FAcWornGarmentLook>>& Looks = Garments[Index].Looks;
		if (bComplete && (!Looks || (Wearer.Textures && Algo::AnyOf(*Looks, [&](const FAcWornGarmentLook& Look)
			{
				return AcWornHasLook(Garments[Index], Look, Wearer);
			}))))
		{
			Candidates.Add(Index);
		}
	}
	Candidates.StableSort([&Garments](int32 Left, int32 Right) { return AcWornNamedParts(Garments[Left]) > AcWornNamedParts(Garments[Right]); });
	TArray<int32> Chosen;
	TSet<int32> Reserved;
	for (const int32 Index : Candidates)
	{
		const bool bFree = !Algo::AnyOf(Garments[Index].Entries, [&Reserved](const TPair<int32, uint32>& Entry)
		{
			return Reserved.Contains(Entry.Key);
		});
		if (bFree)
		{
			Chosen.Add(Index);
			for (const TPair<int32, uint32>& Entry : Garments[Index].Entries)
			{
				Reserved.Add(Entry.Key);
			}
		}
	}
	return Chosen;
}
