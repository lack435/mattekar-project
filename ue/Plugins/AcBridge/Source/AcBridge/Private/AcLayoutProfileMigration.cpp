#include "AcLayoutProfileStore.h"

#include "AcBridgeLog.h"
#include "Util/AcAtomicFile.h"

#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

// ADR 0046 section 5 migration: the machine-wide [Mattekar.HudLayout] ini section (HUD layout
// V2) becomes a v1 profile seed, once and one way. Each account's default is written from the
// seed at that account's first activation (FAcLayoutProfileStore::Activate).

namespace
{
	/** "V2.<Id>.<Suffix>" -> Id, or empty. */
	FString AcLayoutMigrationPanelId(const FString& Key, const TCHAR* Suffix)
	{
		const FString Prefix = TEXT("V2.");
		const FString Tail = FString(TEXT(".")) + Suffix;
		if (!Key.StartsWith(Prefix, ESearchCase::CaseSensitive) || !Key.EndsWith(Tail, ESearchCase::CaseSensitive) ||
			Key.Len() <= Prefix.Len() + Tail.Len())
		{
			return FString();
		}
		const FString Id = Key.Mid(Prefix.Len(), Key.Len() - Prefix.Len() - Tail.Len());
		return AcLayoutProfileFormat::IsValidPanelKey(Id) ? Id : FString();
	}

	bool AcLayoutMigrationReadVector(const FString& Text, FVector2D& OutValue)
	{
		FVector2D Parsed = FVector2D::ZeroVector;
		if (!Parsed.InitFromString(Text) || !FMath::IsFinite(Parsed.X) || !FMath::IsFinite(Parsed.Y))
		{
			return false;
		}
		OutValue = Parsed;
		return true;
	}
}

FAcLayoutDocument AcLayoutProfileMigration::ConvertHudLayoutSection(const FConfigFile& Config,
	int32& OutDroppedPositionKeys, int32& OutDroppedOtherKeys)
{
	OutDroppedPositionKeys = 0;
	OutDroppedOtherKeys = 0;
	FAcLayoutDocument Seed;
	const FConfigSection* Section = Config.FindSection(HudLayoutSection);
	if (Section == nullptr)
	{
		return Seed;
	}
	for (const TPair<FName, FConfigValue>& Pair : *Section)
	{
		const FString Key = Pair.Key.ToString();
		const FString& Value = Pair.Value.GetValue();
		FString Id;
		FVector2D Vector = FVector2D::ZeroVector;
		if (!(Id = AcLayoutMigrationPanelId(Key, TEXT("Anchor"))).IsEmpty() &&
			AcLayoutMigrationReadVector(Value, Vector))
		{
			FAcLayoutEntry& Entry = Seed.Panels.FindOrAdd(Id);
			Entry.bHasAnchor = true;
			Entry.Anchor = FVector2D(FMath::Clamp(Vector.X, 0.0, 1.0), FMath::Clamp(Vector.Y, 0.0, 1.0));
		}
		else if (!(Id = AcLayoutMigrationPanelId(Key, TEXT("Size"))).IsEmpty() &&
			AcLayoutMigrationReadVector(Value, Vector) && Vector.X > 0.0 && Vector.Y > 0.0)
		{
			FAcLayoutEntry& Entry = Seed.Panels.FindOrAdd(Id);
			Entry.bHasSize = true;
			Entry.Size = FVector2D(FMath::Min(Vector.X, AcLayoutProfileFormat::MaxSize),
				FMath::Min(Vector.Y, AcLayoutProfileFormat::MaxSize));
		}
		else if (Key == TEXT("V2.Chat.Combat.Detached"))
		{
			FAcLayoutEntry& Entry = Seed.Panels.FindOrAdd(TEXT("Chat.Combat"));
			Entry.bHasDetached = true;
			Entry.bDetached = FCString::ToBool(*Value);
		}
		else if (Key.EndsWith(TEXT(".Position"), ESearchCase::CaseSensitive) && !Key.StartsWith(TEXT("V2.")))
		{
			// HUD layout V1 (before 2026-07-19): not migrated (ADR 0046 section 5).
			++OutDroppedPositionKeys;
		}
		else
		{
			++OutDroppedOtherKeys;
		}
	}
	// A panel with only a size (or only a detached flag) keeps it; the size applies at the
	// panel's authored position.
	return Seed;
}

bool AcLayoutProfileMigration::MigrateUserConfig(FConfigFile& Config, const FString& SeedPath, FString& OutLog)
{
	OutLog.Reset();
	if (Config.FindSection(HudLayoutSection) == nullptr)
	{
		OutLog = TEXT("no [Mattekar.HudLayout] section");
		return false;
	}
	if (FPaths::FileExists(SeedPath))
	{
		// A rerun (the section came back, e.g. from an older build): the seed is never rewritten.
		OutLog = TEXT("the seed already exists; the section was emptied");
	}
	else
	{
		int32 DroppedPositions = 0;
		int32 DroppedOther = 0;
		const FAcLayoutDocument Seed = ConvertHudLayoutSection(Config, DroppedPositions, DroppedOther);
		TArray<uint8> Bytes;
		FString Error;
		if (!AcLayoutProfileFormat::Serialize(Seed, TSet<FString>(), Bytes, Error) ||
			AcUtil::AcWriteFileAtomically(SeedPath, Bytes) != AcUtil::EAcAtomicWriteResult::Written)
		{
			OutLog = FString::Printf(TEXT("the seed could not be written (%s); the section is kept"),
				Error.IsEmpty() ? *SeedPath : *Error);
			return false;
		}
		OutLog = FString::Printf(TEXT("seeded %d panels into %s"), Seed.Panels.Num(), *SeedPath);
		if (DroppedPositions > 0)
		{
			OutLog += FString::Printf(TEXT("; dropped %d HUD layout V1 .Position keys (not migrated)"),
				DroppedPositions);
		}
		if (DroppedOther > 0)
		{
			OutLog += FString::Printf(TEXT("; dropped %d unrecognised keys"), DroppedOther);
		}
	}
	Config.Remove(HudLayoutSection);
	Config.Dirty = true;
	return true;
}
