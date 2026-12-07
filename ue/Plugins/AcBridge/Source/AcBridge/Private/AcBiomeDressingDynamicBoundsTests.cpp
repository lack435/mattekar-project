#include "AcBiomeDressingArtifact.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "AcBiomeDressingTestHelpers.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <openssl/sha.h>

namespace AcBiomeDressingTestsPrivate
{
static void RehashAcboRecords(TArray<uint8>& Bytes)
{
	static constexpr int32 HeaderBytes = 192;
	static constexpr int32 RecordBytes = 152;
	const uint32 Count = ReadTestU32(Bytes.GetData() + 20);
	SHA256(Bytes.GetData() + HeaderBytes, static_cast<size_t>(Count) * RecordBytes,
		Bytes.GetData() + 116);
}

static void RehashAcboKeys(TArray<uint8>& Bytes)
{
	const uint64 KeyOffset = ReadTestU64(Bytes.GetData() + 32);
	const uint64 KeyBytes = ReadTestU64(Bytes.GetData() + 40);
	SHA256(Bytes.GetData() + KeyOffset, static_cast<size_t>(KeyBytes), Bytes.GetData() + 148);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeDynamicBoundsArtifactTest,
	"Mattekar.Biome.P1BAcboReader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeDynamicBoundsArtifactTest::RunTest(const FString&)
{
	static constexpr int64 PlannerCoordinateCapCm = 100'000'000;
	const FString FixturePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("biome"), TEXT("p0"),
		TEXT("contracts_v1"), TEXT("dynamic_bounds.acbo")));
	TArray<uint8> Bytes;
	TestTrue(TEXT("ACBO fixture loads"), FFileHelper::LoadFileToArray(Bytes, *FixturePath));
	FString Error;
	TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> Artifact =
		FAcBiomeDynamicBoundsArtifact::Parse(Bytes, Error);
	TestTrue(TEXT("ACBO fixture parses"), Artifact.IsValid());
	TestEqual(TEXT("ACBO parse diagnostic"), Error, FString());
	if (!Artifact)
	{
		return false;
	}
	TestEqual(TEXT("ACBO record count"), Artifact->GetRecordCount(), 2);
	TestEqual(TEXT("ACBO producer revision"), Artifact->GetProducerRevision(), 1u);
	TestFalse(TEXT("ACBO source identity is present"), Artifact->GetSourceIdentity().IsZero());
	TestFalse(TEXT("ACBO mesh catalog identity is present"),
		Artifact->GetMeshCatalogIdentity().IsZero());
	TestFalse(TEXT("ACBO artifact identity is present"), Artifact->GetArtifactIdentity().IsZero());
	const FAcBiomeDynamicBound* Capsule =
		Artifact->FindBySemanticKey(TEXT("setup/0x02000001"));
	const FAcBiomeDynamicBound* Circle =
		Artifact->FindBySemanticKey(TEXT("setup/unknown"));
	TestNotNull(TEXT("capsule semantic key resolves"), Capsule);
	TestNotNull(TEXT("circle semantic key resolves"), Circle);
	TestNull(TEXT("semantic lookup is exact"),
		Artifact->FindBySemanticKey(TEXT("Setup/0x02000001")));
	if (!Capsule || !Circle)
	{
		return false;
	}
	TestEqual(TEXT("capsule shape"), static_cast<uint8>(Capsule->Shape),
		static_cast<uint8>(EAcBiomeDynamicBoundShape::Capsule));
	TestEqual(TEXT("capsule radius"), Capsule->RadiusCm, 75u);
	TestEqual(TEXT("circle shape"), static_cast<uint8>(Circle->Shape),
		static_cast<uint8>(EAcBiomeDynamicBoundShape::Circle));
	TestTrue(TEXT("BoundId lookup resolves the same immutable row"),
		Artifact->FindByBoundId(Capsule->BoundId) == Capsule);
	FAcBiomeDigest MissingBoundId;
	MissingBoundId.Bytes[0] = 1;
	TestNull(TEXT("unknown BoundId does not resolve"), Artifact->FindByBoundId(MissingBoundId));

	FAcBiomeDynamicBoundTransform Transform;
	Transform.WorldXcm = 1000;
	Transform.WorldYcm = 2000;
	Transform.WorldZcm = 3000;
	Transform.YawRadians = FMath::DegreesToRadians(90.0);
	Transform.UniformScale = 2.0;
	Transform.bUpright = true;
	FAcBiomeDynamicWorldBound WorldBound;
	Error.Reset();
	TestTrue(TEXT("capsule transforms to AC world space"),
		Capsule->TransformToWorld(Transform, PlannerCoordinateCapCm, WorldBound, Error));
	TestEqual(TEXT("capsule transform diagnostic"), Error, FString());
	TestEqual(TEXT("capsule start X"), WorldBound.StartXcm, int64{1000});
	TestEqual(TEXT("capsule start Y"), WorldBound.StartYcm, int64{1900});
	TestEqual(TEXT("capsule end X"), WorldBound.EndXcm, int64{1000});
	TestEqual(TEXT("capsule end Y"), WorldBound.EndYcm, int64{2100});
	TestEqual(TEXT("capsule conservative radius"), WorldBound.RadiusCm, 151u);
	TestEqual(TEXT("capsule minimum Z"), WorldBound.MinimumZcm, 2800);
	TestEqual(TEXT("capsule maximum Z"), WorldBound.MaximumZcm, 3600);
	Transform.UniformScale = 0.0;
	TestFalse(TEXT("nonpositive object scale fails closed"),
		Capsule->TransformToWorld(Transform, PlannerCoordinateCapCm, WorldBound, Error));
	Transform.UniformScale = 1.0;
	Transform.bUpright = false;
	TestFalse(TEXT("tilted object transform fails closed"),
		Capsule->TransformToWorld(Transform, PlannerCoordinateCapCm, WorldBound, Error));
	Transform.bUpright = true;
	Transform.WorldXcm = PlannerCoordinateCapCm;
	WorldBound.StartXcm = 42;
	TestFalse(TEXT("expanded XY outside the planner cap fails closed"),
		Capsule->TransformToWorld(Transform, PlannerCoordinateCapCm, WorldBound, Error));
	TestEqual(TEXT("failed transform publishes no partial bound"), WorldBound.StartXcm, int64{0});
	TestFalse(TEXT("unrepresentable planner cap fails closed"),
		Capsule->TransformToWorld(Transform, MAX_int64, WorldBound, Error));
	FAcBiomeDynamicBound DegenerateZ = *Circle;
	DegenerateZ.MinimumZcm = 0;
	DegenerateZ.MaximumZcm = 0;
	Transform.WorldXcm = 0;
	Transform.WorldYcm = 0;
	Transform.WorldZcm = 123;
	Transform.YawRadians = 0.0;
	TestTrue(TEXT("degenerate source Z expands to a half-open interval"),
		DegenerateZ.TransformToWorld(
			Transform, PlannerCoordinateCapCm, WorldBound, Error));
	TestEqual(TEXT("degenerate Z minimum"), WorldBound.MinimumZcm, 123);
	TestEqual(TEXT("degenerate Z maximum"), WorldBound.MaximumZcm, 124);

	TArray<uint8> Truncated = Bytes;
	Truncated.SetNum(Truncated.Num() - 1);
	TestFalse(TEXT("truncated ACBO fails closed"),
		FAcBiomeDynamicBoundsArtifact::Parse(Truncated, Error).IsValid());
	TArray<uint8> DuplicateReference = Bytes;
	AcBiomeDressingTestsPrivate::WriteTestU32(DuplicateReference.GetData() + 192 + 152, 0);
	AcBiomeDressingTestsPrivate::RehashAcboRecords(DuplicateReference);
	TestFalse(TEXT("duplicate ACBO key reference fails closed"),
		FAcBiomeDynamicBoundsArtifact::Parse(DuplicateReference, Error).IsValid());
	TArray<uint8> InvalidGeometry = Bytes;
	AcBiomeDressingTestsPrivate::WriteTestU32(InvalidGeometry.GetData() + 192 + 104, 0);
	AcBiomeDressingTestsPrivate::RehashAcboRecords(InvalidGeometry);
	TestFalse(TEXT("invalid ACBO geometry fails closed"),
		FAcBiomeDynamicBoundsArtifact::Parse(InvalidGeometry, Error).IsValid());
	TArray<uint8> WrongBoundId = Bytes;
	WrongBoundId[192 + 36] ^= 0x01;
	AcBiomeDressingTestsPrivate::RehashAcboRecords(WrongBoundId);
	TestFalse(TEXT("nonreproducible ACBO BoundId fails closed"),
		FAcBiomeDynamicBoundsArtifact::Parse(WrongBoundId, Error).IsValid());
	TArray<uint8> WrongKeyDigest = Bytes;
	const uint64 KeyOffset = AcBiomeDressingTestsPrivate::ReadTestU64(WrongKeyDigest.GetData() + 32);
	const uint16 KeyLength = static_cast<uint16>(WrongKeyDigest[KeyOffset] |
		(WrongKeyDigest[KeyOffset + 1] << 8));
	WrongKeyDigest[KeyOffset + 2 + KeyLength] ^= 0x01;
	AcBiomeDressingTestsPrivate::RehashAcboKeys(WrongKeyDigest);
	TestFalse(TEXT("ACBO semantic-key digest mismatch fails closed"),
		FAcBiomeDynamicBoundsArtifact::Parse(WrongKeyDigest, Error).IsValid());
	return true;
}

#endif
