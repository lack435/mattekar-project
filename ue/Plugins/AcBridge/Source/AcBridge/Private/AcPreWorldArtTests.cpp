// Automation tests for UAcPreWorldArtSubsystem's interface-art rendition model, extracted from
// AcPreWorldArt.cpp. The two test classes are friended by simple name in AcPreWorldArt.h, so they
// keep their names and reach the subsystem's private plan/state through Owner and BuildTexturePlan.
// File-local helpers moved to AcPreWorldArtPrivate; the tests qualify them explicitly.

#include "AcPreWorldArt.h"
#include "AcPreWorldArtTypes.h"
#include "AcPreWorldArtUtilities.h"
#include "AcPreWorldArtParticipants.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "UObject/SoftObjectPath.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcPreWorldArtRenditionOwnerPolicyTest,
	"Mattekar.Rendition.P2.PreWorldArtOwnerPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldArtRenditionOwnerPolicyTest::RunTest(const FString&)
{
	TestEqual(TEXT("JSON pointer hash matches the catalog authoring contract"),
		AcPreWorldArtPrivate::PreWorldPointerHash(TEXT("map/image")),
		FString(TEXT("5501aaf0b1d5e5323e1bd2470668188b3201430d8de34ed08199d595639f1bb5")));
	TestEqual(TEXT("option art identity uses its semantic key rather than array position"),
		AcPreWorldArtPrivate::PreWorldOptionPointer(
			TEXT("heritages"), TEXT("aluvian"), TEXT("illustration")),
		FString(TEXT("heritages/aluvian/illustration")));
	TSharedPtr<FJsonObject> DuplicateRoot = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> DuplicateEntries;
	for (int32 HeritageKey = 1; HeritageKey <= 2; ++HeritageKey)
	{
		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("key"), TEXT("aluvian"));
		Entry->SetNumberField(TEXT("heritage_key"), HeritageKey);
		DuplicateEntries.Add(MakeShared<FJsonValueObject>(Entry));
	}
	DuplicateRoot->SetArrayField(TEXT("heritages"), DuplicateEntries);
	TArray<FAcPreWorldArtOption> DuplicateOutput;
	TestFalse(TEXT("duplicate semantic option keys reject an ambiguous art model"),
		AcPreWorldArtPrivate::ReadOptions(
			DuplicateRoot, TEXT("heritages"),
			AcPreWorldArtPrivate::EOptionJoin::HeritageKey, DuplicateOutput));
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UAcPreWorldArtSubsystem* Art =
		NewObject<UAcPreWorldArtSubsystem>(GameInstance);
	Art->State = MakeShared<FAcPreWorldArtState>();
	FAcPreWorldArtAsset Asset;
	Asset.PointerHash = AcPreWorldArtPrivate::PreWorldPointerHash(TEXT("map/image"));
	Asset.LegacyPath = FSoftObjectPath(TEXT("/Game/Test/Map.Map"));
	Art->State->ResidentKeysByHash.Add(Asset.PointerHash, 7);
	Art->State->HashesByResidentKey.Add(7, Asset.PointerHash);
	FAcPreWorldArtPlan Plan;
	TestFalse(TEXT("Classic art has no imported-package load plan"),
		Art->BuildTexturePlan(Asset, 1, Plan));
	TestTrue(TEXT("Classic art queues no package paths"), Plan.Paths.IsEmpty());
	TestEqual(TEXT("Classic plan still carries the resident key"), Plan.ResidentKey, 7ull);
	TestFalse(TEXT("Classic plan is not a catalog candidate"), Plan.bCatalogCandidate);
	Art->RecordFailedCatalogCandidate(Asset.PointerHash, TEXT("candidate-a"), 3);
	Art->RecordFailedCatalogCandidate(Asset.PointerHash, TEXT("candidate-b"), 4);
	TestFalse(TEXT("catalog epoch change clears stale failed candidates"),
		Art->State->FailedCandidateIdentities.FindChecked(Asset.PointerHash).Contains(
			TEXT("candidate-a")));
	TestTrue(TEXT("current catalog failure remains excluded"),
		Art->State->FailedCandidateIdentities.FindChecked(Asset.PointerHash).Contains(
			TEXT("candidate-b")));
	Art->State->FailedCandidateIdentities.Reset();
	const int32 NegativeLimit = static_cast<int32>(
		FMattekarRenditionCacheBudget().NegativeEntries);
	for (int32 Index = 0; Index <= NegativeLimit; ++Index)
	{
		Art->RecordFailedCatalogCandidate(
			Asset.PointerHash, FString::Printf(TEXT("candidate-%d"), Index), 4);
	}
	TestEqual(TEXT("pre-world negatives count candidate identities rather than pointers"),
		AcPreWorldArtPrivate::CountFailedCandidateIdentities(Art->State->FailedCandidateIdentities),
		static_cast<uint64>(NegativeLimit));
	TestTrue(TEXT("pre-world negative pressure preserves the newly failed candidate"),
		Art->State->FailedCandidateIdentities.FindChecked(Asset.PointerHash).Contains(
			FString::Printf(TEXT("candidate-%d"), NegativeLimit)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcPreWorldArtRenditionParticipantStateTest,
	"Mattekar.Rendition.P2.PreWorldArtParticipantState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldArtRenditionParticipantStateTest::RunTest(const FString&)
{
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UAcPreWorldArtSubsystem* Art =
		NewObject<UAcPreWorldArtSubsystem>(GameInstance);
	Art->State = MakeShared<FAcPreWorldArtState>();
	Art->State->ResidentKeysByHash.Add(TEXT("hash-b"), 2);
	Art->State->ResidentKeysByHash.Add(TEXT("hash-a"), 1);
	Art->State->HashesByResidentKey.Add(2, TEXT("hash-b"));
	Art->State->HashesByResidentKey.Add(1, TEXT("hash-a"));
	Art->State->LoadedTextures.Add(TEXT("hash-b"), nullptr);
	Art->State->LoadedTextures.Add(TEXT("hash-a"), nullptr);
	FAcPreWorldArtPendingLoad StalePending;
	StalePending.Plan.CatalogEpoch = 3;
	Art->State->PendingLoads.Add(TEXT("stale"), MoveTemp(StalePending));
	FAcPreWorldArtPendingLoad CurrentPending;
	CurrentPending.Plan.CatalogEpoch = 4;
	Art->State->PendingLoads.Add(TEXT("current"), MoveTemp(CurrentPending));
	Art->State->FailedCatalogEpoch = 3;
	Art->State->FailedCandidateIdentities.FindOrAdd(TEXT("stale")).Add(TEXT("provider"));
	Art->RepairCatalogEpoch(4);
	TestFalse(TEXT("catalog repair releases an unrequested stale art load"),
		Art->State->PendingLoads.Contains(TEXT("stale")));
	TestTrue(TEXT("catalog repair retains a current art load"),
		Art->State->PendingLoads.Contains(TEXT("current")));
	TestTrue(TEXT("catalog repair clears epoch-specific art negatives"),
		Art->State->FailedCandidateIdentities.IsEmpty());
	TSharedRef<FAcPreWorldArtRenditionParticipant> Participant =
		MakeShared<FAcPreWorldArtRenditionParticipant>(*Art);
	TArray<uint64> Keys;
	Participant->GetResidentKeys(Keys);
	TestEqual(TEXT("participant reports only owner-resident entries"), Keys.Num(), 2);
	TestEqual(TEXT("resident keys are stable and sorted"), Keys[0], 1ull);
	TestEqual(TEXT("second resident key follows deterministically"), Keys[1], 2ull);
	TestEqual(TEXT("pre-world owner participates in InterfaceArt only"),
		Participant->GetFamilyMask(),
		static_cast<uint8>(
			1u << static_cast<uint8>(EMattekarRenditionFamily::InterfaceArt)));
	return true;
}
// #2156: the v2 appearance block reads into lookups keyed as the client publishes its choices; anything malformed
// drops the appearance data alone (the caller keeps the art and map), never a partial set of colours.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcPreWorldArtAppearanceReadTest,
	"Mattekar.Rendition.P2.PreWorldArtAppearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldArtAppearanceReadTest::RunTest(const FString&)
{
	const FString Valid = TEXT(R"json({
		"appearance": {
			"palette_sets": {
				"0x0F000013": ["6B4F3A", "765740", "805F46"],
				"0x0F000B50": ["3C3814", "423E0F"],
				"0x0F000400": ["153A51", "331751"],
				"0x0F000401": ["4F3319"]
			},
			"palettes": {"0x04000A10": "7D99A8", "0x04000A11": "72769F"},
			"bodies": [{
				"heritage_key": 1, "gender_key": 2, "skin": "0x0F000013",
				"hair_colors": ["0x0F000B50"], "eye_colors": ["0x04000A10", "0x04000A11"],
				"headgear": [],
				"shirt": [{"kind": 13, "style_index": 0, "name": "Shirt", "colors": ["0x0F000401", "0x0F000400"]}],
				"trousers": [], "footwear": []
			}]
		}
	})json");
	const auto Parse = [](const FString& Text)
	{
		TSharedPtr<FJsonObject> Root;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root);
		return Root;
	};
	FAcPreWorldArtAppearance Appearance;
	TestTrue(TEXT("a v2 appearance block reads"), AcPreWorldArtPrivate::ReadAppearance(Parse(Valid), Appearance));
	const TArray<FColor> Skin = Appearance.FindSkinStops(1, 2);
	TestTrue(TEXT("the skin's stops in the set's order"), Skin.Num() == 3 && Skin[1] == FColor(0x76, 0x57, 0x40));
	TestEqual(TEXT("one hair colour of two stops"), Appearance.FindHairColors(1, 2).Num(), 1);
	const TArray<FColor> Eyes = Appearance.FindEyeColors(1, 2);
	TestTrue(TEXT("each eye colour in order"), Eyes.Num() == 2 && Eyes[1] == FColor(0x72, 0x76, 0x9F));
	const TArray<TArray<FColor>> Shirt =
		Appearance.FindClothingColors(1, 2, AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE, 0);
	TestTrue(TEXT("a style's colours in its own order, not the sets' key order"), Shirt.Num() == 2 &&
		Shirt[0].Num() == 1 && Shirt[0][0] == FColor(0x4F, 0x33, 0x19) && Shirt[1][1] == FColor(0x33, 0x17, 0x51));
	TestTrue(TEXT("another body, kind or style has none"), Appearance.FindSkinStops(2, 2).IsEmpty() &&
		Appearance.FindClothingColors(1, 2, AC_PREWORLD_CREATION_OPTION_TROUSERS_STYLE, 0).IsEmpty() &&
		Appearance.FindClothingColors(1, 2, AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE, 1).IsEmpty());

	const TPair<const TCHAR*, FString> Malformed[] = {
		{TEXT("no appearance block (a v1 manifest)"), TEXT(R"json({"map": {}})json")},
		{TEXT("a stop that is not a colour"), Valid.Replace(TEXT("\"6B4F3A\""), TEXT("\"#6B4F3A\""))},
		{TEXT("a set key of another type"), Valid.Replace(TEXT("\"0x0F000013\": ["), TEXT("\"0x04000013\": ["))},
		{TEXT("a body naming a set the block lacks"), Valid.Replace(TEXT("\"skin\": \"0x0F000013\""),
			TEXT("\"skin\": \"0x0F009999\""))},
		{TEXT("a style under another kind"), Valid.Replace(TEXT("\"kind\": 13"), TEXT("\"kind\": 14"))},
		{TEXT("a style out of its place"), Valid.Replace(TEXT("\"style_index\": 0"), TEXT("\"style_index\": 1"))},
		{TEXT("an eye colour the block lacks"), Valid.Replace(TEXT("\"0x04000A10\", \"0x04000A11\"]"),
			TEXT("\"0x04000A10\", \"0x04009999\"]"))},
	};
	for (const TPair<const TCHAR*, FString>& Case : Malformed)
	{
		FAcPreWorldArtAppearance Dropped;
		Dropped.SetPalette(0x04000001u, FColor::Red);
		TestFalse(FString::Printf(TEXT("%s is refused"), Case.Key),
			AcPreWorldArtPrivate::ReadAppearance(Parse(Case.Value), Dropped));
		TestTrue(FString::Printf(TEXT("%s leaves no appearance data"), Case.Key), Dropped.IsEmpty() &&
			Dropped.FindEyeColors(1, 2).IsEmpty());
	}
	return true;
}
#endif
