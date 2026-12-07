#include "AcPreWorldArtUtilities.h"

#include "AcBridgeLog.h"
#include "Dom/JsonObject.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace AcPreWorldArtPrivate
{
	const TCHAR* const Texture2DClass = TEXT("/Script/Engine.Texture2D");

	FString PreWorldPointerHash(const FString& Pointer)
	{
		FTCHARToUTF8 Utf8(*Pointer);
		uint8 Digest[SHA256_DIGEST_LENGTH]{};
		SHA256(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Digest);
		FString Result;
		Result.Reserve(SHA256_DIGEST_LENGTH * 2);
		for (uint8 Byte : Digest)
		{
			Result += FString::Printf(TEXT("%02x"), Byte);
		}
		return Result;
	}

	FString PreWorldOptionPointer(
		const TCHAR* Collection, const FString& OptionKey, const TCHAR* AssetField)
	{
		return FString::Printf(TEXT("%s/%s/%s"), Collection, *OptionKey, AssetField);
	}

	uint64 CountFailedCandidateIdentities(
		const TMap<FString, TSet<FString>>& Failures)
	{
		uint64 Count = 0;
		for (const TPair<FString, TSet<FString>>& Entry : Failures)
		{
			Count += Entry.Value.Num();
		}
		return Count;
	}

	FAcPreWorldArtAsset AssetPath(
		const TSharedPtr<FJsonObject>& Object, const TCHAR* Field,
		const FString& Pointer)
	{
		FString Value;
		FAcPreWorldArtAsset Asset;
		if (Object.IsValid() && Object->TryGetStringField(Field, Value) &&
			(Value.StartsWith(TEXT("/Game/")) || Value.StartsWith(TEXT("/AcBridge/"))))
		{
			Asset.PointerHash = PreWorldPointerHash(Pointer);
			Asset.LegacyPath = FSoftObjectPath(Value);
		}
		return Asset;
	}

	FString StringField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		FString Value;
		return Object.IsValid() && Object->TryGetStringField(Field, Value)
			? Value : FString();
	}

	int32 IntField(
		const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, int32 Fallback)
	{
		int32 Value = Fallback;
		return Object.IsValid() && Object->TryGetNumberField(Field, Value)
			? Value : Fallback;
	}

	bool ReadOptions(
		const TSharedPtr<FJsonObject>& Root, const TCHAR* Field,
		EOptionJoin Join, TArray<FAcPreWorldArtOption>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (!Root->TryGetArrayField(Field, Entries) || Entries == nullptr)
		{
			return true;
		}
		if (Entries->Num() > MaxPreWorldOptions)
		{
			// D5 member bound: an over-count option list is a malformed manifest.
			UE_LOG(LogAcCharacter, Warning,
				TEXT("[preworld] %s has %d options, over the %d bound; discarding the manifest"),
				Field, Entries->Num(), MaxPreWorldOptions);
			return false;
		}
		TSet<FString> OptionKeys;
		for (int32 Index = 0; Index < Entries->Num(); ++Index)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			const TSharedPtr<FJsonValue>& Entry = (*Entries)[Index];
			if (!Entry.IsValid() || !Entry->TryGetObject(Object) || Object == nullptr)
			{
				continue;
			}
			FAcPreWorldArtOption Option;
			Option.Key = StringField(*Object, TEXT("key"));
			Option.CatalogName = StringField(*Object, TEXT("catalog_name"));
			Option.DisplayName = StringField(*Object, TEXT("display_name"));
			Option.Tooltip = StringField(*Object, TEXT("tooltip"));
			Option.Lore = StringField(*Object, TEXT("lore"));
			Option.HeritageKey = IntField(*Object, TEXT("heritage_key"), 0);
			Option.TemplateIndex = IntField(*Object, TEXT("template_index"), INDEX_NONE);
			if (Option.Key.IsEmpty())
			{
				continue;
			}
			if (OptionKeys.Contains(Option.Key))
			{
				UE_LOG(LogAcCharacter, Warning,
					TEXT("[preworld] %s repeats semantic key '%s'; the art manifest "
						 "cannot distinguish the options"),
					Field, *Option.Key);
				return false;
			}
			OptionKeys.Add(Option.Key);
			Option.Illustration = AssetPath(*Object, TEXT("illustration"),
				PreWorldOptionPointer(Field, Option.Key, TEXT("illustration")));
			Option.Icon = AssetPath(*Object, TEXT("icon"),
				PreWorldOptionPointer(Field, Option.Key, TEXT("icon")));
			const int32 JoinKey = Join == EOptionJoin::HeritageKey
				? Option.HeritageKey : Option.TemplateIndex;
			const bool bDuplicate = Out.ContainsByPredicate(
				[Join, JoinKey](const FAcPreWorldArtOption& Existing)
				{
					return (Join == EOptionJoin::HeritageKey
						? Existing.HeritageKey : Existing.TemplateIndex) == JoinKey;
				});
			if (bDuplicate)
			{
				UE_LOG(LogAcCharacter, Warning,
					TEXT("[preworld] %s repeats join key %d ('%s'); the art manifest "
						 "cannot say which option owns which art"),
					Field, JoinKey, *Option.Key);
				return false;
			}
			Out.Add(MoveTemp(Option));
		}
		return true;
	}

	bool IsBundleComplete(
		TConstArrayView<FSoftObjectPath> Paths,
		TConstArrayView<FString> ExpectedClasses,
		TConstArrayView<bool> Required)
	{
		if (Paths.Num() != ExpectedClasses.Num() || Paths.Num() != Required.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < Paths.Num(); ++Index)
		{
			if (!Required[Index])
			{
				continue;
			}
			const UObject* Object = Paths[Index].ResolveObject();
			if (!Object || Object->GetClass()->GetPathName() != ExpectedClasses[Index])
			{
				return false;
			}
		}
		return true;
	}
}
