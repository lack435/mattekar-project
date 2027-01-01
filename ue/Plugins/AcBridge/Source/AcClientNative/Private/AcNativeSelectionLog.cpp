#include "AcNativeSelectionLog.h"

#include "AcCore/AcCreateObject.h"
#include "AcNativeWireText.h"
#include "Misc/Char.h"

static constexpr uint32 PlayerDescriptionFlag = 0x8;
static constexpr uint32 CorpseDescriptionFlag = 0x2000;

/** "Somebody's Cottage" or "Travelers' Rest": an apostrophe that ends a word as a possessive does, whatever follows. */
static bool HasPossessive(const FString& Name)
{
	const auto IsLetterAt = [&Name](int32 Index) { return Name.IsValidIndex(Index) && FChar::IsAlpha(Name[Index]); };
	const auto IsSAt = [&Name](int32 Index) { return Name.IsValidIndex(Index) && FChar::ToLower(Name[Index]) == TEXT('s'); };
	for (int32 Index = 0; Index < Name.Len(); ++Index)
	{
		const bool bApostrophe = Name[Index] == TEXT('\'') || Name[Index] == TEXT('`') || Name[Index] == TEXT('\x2019');
		if (bApostrophe && (IsSAt(Index + 1) ? !IsLetterAt(Index + 2) : IsSAt(Index - 1) && !IsLetterAt(Index + 1)))
		{
			return true;
		}
	}
	return false;
}

static bool CanNameAPlayer(const AcCore::FPublicWeenieDesc& Weenie, const FString& Name)
{
	return (Weenie.DescriptionFlags & CorpseDescriptionFlag) || Weenie.PetOwnerId || Weenie.HouseOwnerId ||
		HasPossessive(Name);
}

FString AcDescribeNativeSelection(const AcCore::FCreateObject& Object, std::optional<float> TerrainHeight)
{
	const AcCore::FPublicWeenieDesc& Weenie = Object.Weenie;
	const AcCore::FPhysicsDesc& Physics = Object.Physics;
	if (Weenie.DescriptionFlags & PlayerDescriptionFlag)
	{
		return TEXT(" player");
	}
	FString Name = AcDecodeNativeWireText(Weenie.Name.Text);
	if (CanNameAPlayer(Weenie, Name))
	{
		Name = TEXT("withheld");
	}
	else
	{
		// The server chose the text: it stays on the line.
		constexpr int32 LongestName = 80;
		Name.LeftInline(LongestName);
		for (TCHAR& Character : Name)
		{
			if (FChar::IsControl(Character) || FChar::IsLinebreak(Character) || Character == TEXT('"'))
			{
				Character = TEXT('?');
			}
		}
		Name = FString::Printf(TEXT("\"%s\""), *Name);
	}
	FString Line = FString::Printf(TEXT(" name=%s class=%u setup=0x%08X scale=%.3f state=0x%08X placement=0x%X"), *Name,
		Weenie.WeenieClassId, Physics.SetupId, Physics.Scale, Physics.State, Physics.AnimationFrameId);
	const AcCore::FObjectPosition& Position = Physics.Position;
	if (!Position.CellId)
	{
		return Line + TEXT(" position=none");
	}
	Line += FString::Printf(TEXT(" cell=0x%08X origin=(%.3f, %.3f, %.3f) above_terrain="), Position.CellId,
		Position.Origin.X, Position.Origin.Y, Position.Origin.Z);
	return Line + (TerrainHeight ? FString::Printf(TEXT("%.3f"), Position.Origin.Z - *TerrainHeight) : FString(TEXT("unknown")));
}
