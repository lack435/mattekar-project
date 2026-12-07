#include "MattekarRenditionCatalog.h"
#include "MattekarRenditionCatalogUtilities.h"

#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarRenditionCatalogTest,
	"Mattekar.Rendition.P0CatalogParser",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCatalogTest::RunTest(const FString&)
{
	const FString FixtureDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("fixtures"), TEXT("rendition")));
	struct FCase { const TCHAR* Name; bool bExpected; const TCHAR* ExpectedError = nullptr; };
	const FCase Cases[] = {
		{TEXT("valid-minimal.mtrd"), true},
		{TEXT("valid-full.mtrd"), true},
		{TEXT("bad-magic.mtrd"), false},
		{TEXT("bad-file-bytes.mtrd"), false},
		{TEXT("bad-record-stride.mtrd"), false},
		{TEXT("bad-record-core-id.mtrd"), false},
		{TEXT("bad-record-index.mtrd"), false},
		{TEXT("bad-dependency-range.mtrd"), false},
		{TEXT("bad-dependency-missing.mtrd"), false, TEXT("MTRD dependency closure is missing")},
		{TEXT("bad-dependency-cycle.mtrd"), false, TEXT("MTRD dependency graph contains a cycle")},
		{TEXT("bad-family-closure.mtrd"), false,
			TEXT("MTRD bundle family mask does not match transitive closure")},
		{TEXT("bad-compatibility-digest.mtrd"), false},
		{TEXT("bad-compatibility-upward.mtrd"), false},
		{TEXT("truncated.mtrd"), false},
	};
	for (const FCase& Case : Cases)
	{
		TArray<uint8> Bytes;
		const FString Path = FPaths::Combine(FixtureDir, Case.Name);
		TestTrue(*FString::Printf(TEXT("fixture loads: %s"), Case.Name),
			FFileHelper::LoadFileToArray(Bytes, *Path));
		FMattekarRenditionCatalogSummary Parsed;
		FString Error;
		const bool bParsed = FMattekarRenditionCatalog::Parse(Bytes, Parsed, Error);
		TestEqual(*FString::Printf(TEXT("fixture result: %s"), Case.Name), bParsed, Case.bExpected);
		if (Case.bExpected)
		{
			TestTrue(TEXT("valid fixture has strings"), Parsed.Strings.Num() >= 2);
			TestTrue(TEXT("valid fixture has keys"), Parsed.CanonicalKeys.Num() >= 1);
			TestEqual(TEXT("runtime projection covers every asset record"),
				Parsed.RuntimeRecords.Num(), static_cast<int32>(Parsed.SectionCounts[2]));
			TestEqual(TEXT("runtime projection covers every bundle candidate"),
				Parsed.RuntimeCandidates.Num(), static_cast<int32>(Parsed.SectionCounts[4]));
			TestEqual(TEXT("composite preimage projection follows the key table"),
				Parsed.CompositePreimages.Num(), Parsed.CanonicalKeys.Num());
			for (const FMattekarRenditionCatalogSummary::FRuntimeRecord& Record :
				Parsed.RuntimeRecords)
			{
				TestEqual(TEXT("runtime candidate identity is SHA-256 sized"),
					Record.CandidateCoreId.Num(), 32);
				TestTrue(TEXT("runtime bundle member count is retained"),
					Record.BundleMemberCount > 0);
				TestTrue(TEXT("runtime target key index is valid"),
					Parsed.CanonicalKeys.IsValidIndex(Record.TargetKeyIndex));
				TestTrue(TEXT("runtime expected class index is valid"),
					Parsed.Strings.IsValidIndex(Record.ExpectedClassIndex));
				TestTrue(TEXT("runtime object paths are present"), Record.PathCount > 0);
			}
			for (const FMattekarRenditionCatalogSummary::FRuntimeCandidate& Candidate :
				Parsed.RuntimeCandidates)
			{
				TestEqual(TEXT("runtime candidate core identity is SHA-256 sized"),
					Candidate.CandidateCoreId.Num(), 32);
				TestTrue(TEXT("runtime candidate bundle key is valid"),
					Parsed.CanonicalKeys.IsValidIndex(Candidate.BundleKeyIndex));
				TestTrue(TEXT("runtime candidate retains its complete member set"),
					!Candidate.Members.IsEmpty());
				for (const FMattekarRenditionCatalogSummary::FRuntimeBundleMember& Member :
					Candidate.Members)
				{
					TestTrue(TEXT("runtime candidate member names a record"),
						Parsed.RuntimeRecords.IsValidIndex(Member.RecordIndex));
				}
				for (const FMattekarRenditionCatalogSummary::FRuntimeDependency& Dependency :
					Candidate.Dependencies)
				{
					TestTrue(TEXT("runtime dependency bundle key is valid"),
						Parsed.CanonicalKeys.IsValidIndex(Dependency.BundleKeyIndex));
					TestTrue(TEXT("runtime dependency label is valid"),
						Parsed.Strings.IsValidIndex(Dependency.LabelStringIndex));
				}
			}
			TestTrue(TEXT("valid fixture has no diagnostic"), Error.IsEmpty());
		}
		else
		{
			TestFalse(*FString::Printf(TEXT("failure diagnostic: %s"), Case.Name), Error.IsEmpty());
			if (Case.ExpectedError != nullptr)
			{
				TestTrue(*FString::Printf(TEXT("exact validator: %s"), Case.Name),
					Error.Contains(Case.ExpectedError, ESearchCase::CaseSensitive));
			}
		}
	}
	TArray<uint8> CatalogBytes;
	TestTrue(TEXT("envelope catalog fixture loads"), FFileHelper::LoadFileToArray(
		CatalogBytes, *FPaths::Combine(FixtureDir, TEXT("valid-full.mtrd"))));
	const FCase EnvelopeCases[] = {
		{TEXT("valid-envelope.json"), true},
		{TEXT("bad-envelope-duplicate.json"), false},
		{TEXT("bad-envelope-role.json"), false},
		{TEXT("bad-envelope-float.json"), false},
		{TEXT("bad-envelope-exponent.json"), false},
		{TEXT("bad-envelope-negative-zero.json"), false},
		{TEXT("bad-envelope-provenance.json"), false},
		{TEXT("bad-envelope-surrogate.json"), false},
	};
	for (const FCase& Case : EnvelopeCases)
	{
		TArray<uint8> Bytes;
		TestTrue(*FString::Printf(TEXT("envelope fixture loads: %s"), Case.Name),
			FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(FixtureDir, Case.Name)));
		FMattekarRenditionEnvelopeSummary Parsed;
		FString Error;
		const bool bParsed = FMattekarRenditionCatalog::ParseEnvelope(
			Bytes, CatalogBytes, 2, Parsed, Error);
		TestEqual(*FString::Printf(TEXT("envelope fixture result: %s"), Case.Name),
			bParsed, Case.bExpected);
		TestEqual(*FString::Printf(TEXT("envelope diagnostic polarity: %s"), Case.Name),
			Error.IsEmpty(), Case.bExpected);
	}
	TArray<uint8> CatalogV2Bytes;
	const FString V2FixtureDir = FPaths::Combine(FixtureDir, TEXT("adr0033-v2"));
	TestTrue(TEXT("schema-v2 catalog fixture loads"), FFileHelper::LoadFileToArray(
		CatalogV2Bytes, *FPaths::Combine(V2FixtureDir, TEXT("valid-v2.mtrd"))));
	for (const FCase& Case : {
		FCase{TEXT("valid-v2.mtrd"), true},
		FCase{TEXT("bad-v2-route-id.mtrd"), false},
		FCase{TEXT("bad-v2-dependency-order.mtrd"), false},
	})
	{
		TArray<uint8> Bytes;
		TestTrue(*FString::Printf(TEXT("schema-v2 fixture loads: %s"), Case.Name),
			FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(V2FixtureDir, Case.Name)));
		FMattekarRenditionCatalogSummary Parsed;
		FString Error;
		const bool bParsed = FMattekarRenditionCatalog::Parse(Bytes, Parsed, Error);
		TestEqual(*FString::Printf(TEXT("schema-v2 fixture result: %s"), Case.Name),
			bParsed, Case.bExpected);
		if (Case.bExpected)
		{
			TestEqual(TEXT("schema-v2 catalog version is projected"), Parsed.SchemaVersion, 2);
			TestEqual(TEXT("schema-v2 candidates bind the semantic table"),
				Parsed.RepresentationCandidates.Num(), Parsed.RuntimeCandidates.Num());
			TestEqual(TEXT("schema-v2 section count includes representations"),
				Parsed.SectionCounts.Num(), 11);
		}
	}
	for (const FCase& Case : {
		FCase{TEXT("valid-envelope-v2.json"), true},
		FCase{TEXT("bad-envelope-v2-count.json"), false},
	})
	{
		TArray<uint8> Bytes;
		TestTrue(*FString::Printf(TEXT("schema-v2 envelope loads: %s"), Case.Name),
			FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(V2FixtureDir, Case.Name)));
		FMattekarRenditionEnvelopeSummary Parsed;
		FString Error;
		const bool bParsed = FMattekarRenditionCatalog::ParseEnvelope(
			Bytes, CatalogV2Bytes, 2, Parsed, Error);
		TestEqual(*FString::Printf(TEXT("schema-v2 envelope result: %s"), Case.Name),
			bParsed, Case.bExpected);
		if (Case.bExpected)
		{
			TestEqual(TEXT("schema-v2 envelope version is projected"), Parsed.SchemaVersion, 2);
		}
	}
	for (const FCase& Case : {
		FCase{TEXT("valid-representation-policy.json"), true},
		FCase{TEXT("bad-representation-policy-field.json"), false},
	})
	{
		TArray<uint8> Bytes;
		TestTrue(*FString::Printf(TEXT("representation policy loads: %s"), Case.Name),
			FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(V2FixtureDir, Case.Name)));
		FMattekarRepresentationPolicyV1 Policy;
		FString Error;
		const bool bParsed = FMattekarRenditionRecords::ParseRepresentationPolicy(
			Bytes, Error, &Policy);
		TestEqual(*FString::Printf(TEXT("representation policy result: %s"), Case.Name),
			bParsed, Case.bExpected);
		if (Case.bExpected)
		{
			TestEqual(TEXT("representation policy revision is 8"),
				Policy.DeclaredContentContractRevision, 8u);
			TestEqual(TEXT("representation policy projects one scope"), Policy.Scopes.Num(), 1);
		}
	}

	enum class ERecordKind : uint8 { Authority, Manifest, Install, Active };
	struct FRecordCase { const TCHAR* Name; ERecordKind Kind; bool bExpected; };
	const FRecordCase RecordCases[] = {
		{TEXT("valid-authority.json"), ERecordKind::Authority, true},
		{TEXT("bad-authority-duplicate.json"), ERecordKind::Authority, false},
		{TEXT("bad-authority-checksum.json"), ERecordKind::Authority, false},
		{TEXT("bad-authority-unknown-mode.json"), ERecordKind::Authority, false},
		{TEXT("bad-authority-coexistence.json"), ERecordKind::Authority, false},
		{TEXT("bad-authority-overlap.json"), ERecordKind::Authority, false},
		{TEXT("bad-authority-dup-exact.json"), ERecordKind::Authority, false},
		{TEXT("bad-authority-string-revision.json"), ERecordKind::Authority, false},
		{TEXT("bad-authority-schema-case.json"), ERecordKind::Authority, false},
		{TEXT("valid-base-manifest.json"), ERecordKind::Manifest, true},
		{TEXT("bad-base-manifest-duplicate.json"), ERecordKind::Manifest, false},
		{TEXT("bad-base-manifest-checksum.json"), ERecordKind::Manifest, false},
		{TEXT("bad-base-manifest-reserved.json"), ERecordKind::Manifest, false},
		{TEXT("bad-base-manifest-reserved-case.json"), ERecordKind::Manifest, false},
		{TEXT("bad-base-manifest-envelope-name.json"), ERecordKind::Manifest, false},
		{TEXT("bad-base-manifest-unsorted.json"), ERecordKind::Manifest, false},
		{TEXT("bad-base-manifest-suffix-case.json"), ERecordKind::Manifest, false},
		{TEXT("valid-install.json"), ERecordKind::Install, true},
		{TEXT("valid-install-cookless.json"), ERecordKind::Install, true},
		{TEXT("bad-install-partial-trio.json"), ERecordKind::Install, false},
		{TEXT("bad-install-duplicate.json"), ERecordKind::Install, false},
		{TEXT("bad-install-checksum.json"), ERecordKind::Install, false},
		{TEXT("bad-install-reserved.json"), ERecordKind::Install, false},
		{TEXT("bad-install-version.json"), ERecordKind::Install, false},
		{TEXT("bad-install-dup-capability.json"), ERecordKind::Install, false},
		{TEXT("bad-install-number-packid.json"), ERecordKind::Install, false},
		{TEXT("bad-install-member-case.json"), ERecordKind::Install, false},
		{TEXT("valid-active.json"), ERecordKind::Active, true},
		{TEXT("bad-active-duplicate.json"), ERecordKind::Active, false},
		{TEXT("bad-active-checksum.json"), ERecordKind::Active, false},
		{TEXT("bad-active-setpath.json"), ERecordKind::Active, false},
		{TEXT("bad-active-previous.json"), ERecordKind::Active, false},
		{TEXT("bad-active-version.json"), ERecordKind::Active, false},
		{TEXT("bad-active-string-generation.json"), ERecordKind::Active, false},
	};
	for (const FRecordCase& Case : RecordCases)
	{
		TArray<uint8> Bytes;
		TestTrue(*FString::Printf(TEXT("record fixture loads: %s"), Case.Name),
			FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(FixtureDir, Case.Name)));
		FString Error;
		bool bParsed = false;
		switch (Case.Kind)
		{
		case ERecordKind::Authority:
			bParsed = FMattekarRenditionRecords::ParseAuthorityPolicy(Bytes, false, Error);
			break;
		case ERecordKind::Manifest:
			bParsed = FMattekarRenditionRecords::ParseBaseManifest(Bytes, Error);
			break;
		case ERecordKind::Install:
			bParsed = FMattekarRenditionRecords::ParseInstallRecord(Bytes, Error);
			break;
		default:
			bParsed = FMattekarRenditionRecords::ParseActiveRecord(Bytes, Error);
			break;
		}
		TestEqual(*FString::Printf(TEXT("record fixture result: %s"), Case.Name), bParsed, Case.bExpected);
		TestEqual(*FString::Printf(TEXT("record diagnostic polarity: %s"), Case.Name),
			Error.IsEmpty(), Case.bExpected);
	}
	TArray<uint8> AuthorityBytes;
	TestTrue(TEXT("authority summary fixture loads"), FFileHelper::LoadFileToArray(
		AuthorityBytes, *FPaths::Combine(FixtureDir, TEXT("valid-authority.json"))));
	FMattekarRenditionAuthorityPolicySummary Authority;
	FString AuthorityError;
	TestTrue(TEXT("authority summary fixture parses"),
		FMattekarRenditionRecords::ParseAuthorityPolicy(
			AuthorityBytes, false, AuthorityError, &Authority));
	TestEqual(TEXT("authority summary retains contract revision"),
		Authority.ContentContractRevision, 7u);
	TestEqual(TEXT("authority summary retains scope defaults"), Authority.ScopeDefaults.Num(), 1);
	TestEqual(TEXT("authority summary retains exact overrides"), Authority.ExactOverrides.Num(), 1);
	const uint8 ExactTarget[] = {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x4e, 0, 0, 2};
	TestEqual(TEXT("exact override prefers Local"), Authority.EvaluateProvider(
		MakeArrayView(ExactTarget), 0, 2,
		static_cast<uint8>(EMattekarRenditionPackRole::Local), false), 1);
	TestEqual(TEXT("exact override retains Base as alternate"), Authority.EvaluateProvider(
		MakeArrayView(ExactTarget), 0, 2,
		static_cast<uint8>(EMattekarRenditionPackRole::Base), false), 0);
	const uint8 ScopeTarget[] = {1, 0, 5, 7};
	TestEqual(TEXT("scope default prefers Base"), Authority.EvaluateProvider(
		MakeArrayView(ScopeTarget), 0, 2,
		static_cast<uint8>(EMattekarRenditionPackRole::Base), false), 1);
	TestEqual(TEXT("scope default retains Local as alternate"), Authority.EvaluateProvider(
		MakeArrayView(ScopeTarget), 0, 2,
		static_cast<uint8>(EMattekarRenditionPackRole::Local), false), 0);
	const FMattekarRenditionAuthorityPolicySummary BaselineAuthority;
	TestEqual(TEXT("baseline Classic AC target authorizes Local"),
		BaselineAuthority.EvaluateProvider(
			MakeArrayView(ExactTarget), 0, 0,
			static_cast<uint8>(EMattekarRenditionPackRole::Local), false), 1);
	TestEqual(TEXT("baseline Classic AC target denies Base"),
		BaselineAuthority.EvaluateProvider(
			MakeArrayView(ExactTarget), 0, 0,
			static_cast<uint8>(EMattekarRenditionPackRole::Base), false), -1);
	TestEqual(TEXT("baseline Mattekar target authorizes Base"),
		BaselineAuthority.EvaluateProvider(
			MakeArrayView(ScopeTarget), 0, 0,
			static_cast<uint8>(EMattekarRenditionPackRole::Base), false), 1);
	TestEqual(TEXT("baseline Mattekar target denies Local"),
		BaselineAuthority.EvaluateProvider(
			MakeArrayView(ScopeTarget), 0, 0,
			static_cast<uint8>(EMattekarRenditionPackRole::Local), false), -1);
	FMattekarRenditionAuthorityPolicySummary DevelopmentAuthority;
	FMattekarRenditionAuthorityExact& DevelopmentExact =
		DevelopmentAuthority.ExactOverrides.AddDefaulted_GetRef();
	DevelopmentExact.TargetKey.Append(ExactTarget, UE_ARRAY_COUNT(ExactTarget));
	DevelopmentExact.Family = 0;
	DevelopmentExact.Rendition = 0;
	DevelopmentExact.Mode = EMattekarRenditionAuthorityMode::DevelopmentOnly;
	TestEqual(TEXT("Development policy still obeys the preview gate"),
		DevelopmentAuthority.EvaluateProvider(
			MakeArrayView(ExactTarget), 0, 0,
			static_cast<uint8>(EMattekarRenditionPackRole::Development), false), -1);
	TestEqual(TEXT("Development policy authorizes an enabled preview"),
		DevelopmentAuthority.EvaluateProvider(
			MakeArrayView(ExactTarget), 0, 0,
			static_cast<uint8>(EMattekarRenditionPackRole::Development), true), 1);

	const FCase ProviderPlanCases[] = {
		{TEXT("valid-provider-plan.json"), true},
		{TEXT("valid-provider-plan-reordered.json"), true},
		{TEXT("bad-provider-plan-snapshot.json"), false},
		{TEXT("bad-provider-plan-provider.json"), false},
		{TEXT("bad-provider-plan-upward.json"), false},
		{TEXT("bad-provider-plan-reason.json"), false},
		{TEXT("bad-provider-plan-duplicate-assignment.json"), false},
		{TEXT("bad-provider-plan-unknown-assignment.json"), false},
		{TEXT("bad-provider-plan-family-mask.json"), false},
		{TEXT("bad-provider-plan-hidden-tuple-family.json"), false},
		{TEXT("bad-provider-plan-exact-invalid-tuple.json"), false},
	};
	for (const FCase& Case : ProviderPlanCases)
	{
		TArray<uint8> Bytes;
		TestTrue(*FString::Printf(TEXT("provider-plan fixture loads: %s"), Case.Name),
			FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(FixtureDir, Case.Name)));
		FString Error;
		const bool bParsed = FMattekarRenditionRecords::ParseProviderPlanFixture(Bytes, Error);
		TestEqual(*FString::Printf(TEXT("provider-plan fixture result: %s"), Case.Name),
			bParsed, Case.bExpected);
		TestEqual(*FString::Printf(TEXT("provider-plan diagnostic polarity: %s"), Case.Name),
			Error.IsEmpty(), Case.bExpected);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarRenditionCanonicalHasherTest,
	"Mattekar.Rendition.CanonicalHasher",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCanonicalHasherTest::RunTest(const FString&)
{
	using MattekarRenditionCatalogPrivate::FCanonicalHasher;
	const TArray<TArray<uint8>> Fields = {{1, 2, 3}, {}, {0x2A, 0, 0, 0}};
	uint8 Expected[SHA256_DIGEST_LENGTH];
	TestTrue(TEXT("whole fields hash"), MattekarRenditionCatalogPrivate::CanonicalHash("TestDomain", Fields, Expected));

	// The same preimage streamed in parts gives the same digest.
	FCanonicalHasher Streamed("TestDomain", 3);
	Streamed.BeginField(3);
	Streamed.AppendU8(1);
	Streamed.Append(TArrayView<const uint8>(Fields[0]).Slice(1, 2));
	Streamed.AddField(Fields[1]);
	Streamed.AddU32Field(0x2A);
	uint8 Digest[SHA256_DIGEST_LENGTH];
	TestTrue(TEXT("streamed hash finishes"), Streamed.Finish(Digest));
	TestTrue(TEXT("streamed digest matches"), MattekarRenditionCatalogPrivate::EqualDigest(Expected, Digest));

	// A field short of its declared length, a missing field or an extra one never yields a digest.
	FCanonicalHasher Short("TestDomain", 1);
	Short.BeginField(3);
	Short.AppendU8(1);
	TestFalse(TEXT("short field fails"), Short.Finish(Digest));
	FCanonicalHasher Missing("TestDomain", 2);
	Missing.AddField(Fields[0]);
	TestFalse(TEXT("missing field fails"), Missing.Finish(Digest));
	FCanonicalHasher Extra("TestDomain", 1);
	Extra.AddField(Fields[0]);
	Extra.AddField(Fields[0]);
	TestFalse(TEXT("extra field fails"), Extra.Finish(Digest));
	FCanonicalHasher Long("TestDomain", 1);
	Long.BeginField(1);
	Long.Append(Fields[0]);
	TestFalse(TEXT("overlong field fails"), Long.Finish(Digest));
	return true;
}

#endif
